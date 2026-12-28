"""Compact policy network, deterministic trainer and .slznet export (10.3/10.7).

The runtime C++ implementation in CS2/Include/Silenzio/Nn/PolicyNet.h evaluates
the exported MLP + FiLM style adapters directly; this module is only the offline
trainer (Python + PyTorch allowed as a separate tool, never imported by C++).
"""

from __future__ import annotations

import dataclasses
import json
import math
import os
import random
import struct
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, Iterable, List, Optional, Sequence, Tuple

import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F

from .dataset import Sample, Split
from .self_training import CandidateMetrics
from .vision import FEATURE_DIM

POLICY_IN = 12
POLICY_HIDDEN = 16
POLICY_AIM_OUT = 2
POLICY_RECOIL_OUT = 2
POLICY_TRIGGER_OUT = 1
POLICY_WEIGHT_COUNT = (
    POLICY_HIDDEN * POLICY_IN + POLICY_HIDDEN +
    POLICY_AIM_OUT * POLICY_HIDDEN + POLICY_AIM_OUT +
    POLICY_RECOIL_OUT * POLICY_HIDDEN + POLICY_RECOIL_OUT +
    POLICY_TRIGGER_OUT * POLICY_HIDDEN + POLICY_TRIGGER_OUT
)
POLICY_SCHEMA = 1
ARCH = "policy_mlp_v1"


def fnv1a32(data: bytes) -> int:
    h = 2166136261
    for b in data:
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return h


def weights_hash(weights: Sequence[float]) -> str:
    raw = bytearray()
    for v in weights:
        raw += struct.pack("<f", float(np.float32(v)))
    return f"{fnv1a32(bytes(raw)):08x}"


class PolicyNet(nn.Module):
    """Shared encoder (MLP over compact visual/temporal features) + three heads
    + FiLM/LoRA-style low-rank style adapters per player/cluster."""

    def __init__(self, styles: Optional[Sequence[str]] = None, seed: int = 1337) -> None:
        super().__init__()
        g = torch.Generator().manual_seed(int(seed))
        self.fc1 = nn.Linear(POLICY_IN, POLICY_HIDDEN)
        self.aim = nn.Linear(POLICY_HIDDEN, POLICY_AIM_OUT)
        self.recoil = nn.Linear(POLICY_HIDDEN, POLICY_RECOIL_OUT)
        self.trigger = nn.Linear(POLICY_HIDDEN, POLICY_TRIGGER_OUT)
        with torch.no_grad():
            for layer in (self.fc1, self.aim, self.recoil, self.trigger):
                layer.weight.copy_(torch.empty_like(layer.weight).uniform_(-0.25, 0.25, generator=g))
                layer.bias.zero_()
        self.style_names: List[str] = []
        self.gamma = nn.ParameterDict()
        self.beta = nn.ParameterDict()
        for s in (styles or ["average_pro"]):
            self.add_style(s)

    def add_style(self, style: str) -> None:
        key = _style_key(style)
        if key in self.gamma:
            return
        self.style_names.append(style)
        self.gamma[key] = nn.Parameter(torch.zeros(POLICY_HIDDEN))
        self.beta[key] = nn.Parameter(torch.zeros(POLICY_HIDDEN))

    def forward(self, x: torch.Tensor, style_ids: Optional[Sequence[str]] = None) -> Tuple[torch.Tensor, torch.Tensor, torch.Tensor]:
        if x.dim() == 1:
            x = x.unsqueeze(0)
        h = F.relu(self.fc1(x))
        if style_ids is not None and len(style_ids) == h.shape[0]:
            # Apply each sample's FiLM adapter (identity for base/unknown styles).
            out_h = h
            for i, sid in enumerate(style_ids):
                key = _style_key(sid)
                if key in self.gamma:
                    g = self.gamma[key]
                    b = self.beta[key]
                    out_h = torch.cat([out_h[:i], (out_h[i:i + 1] * (1.0 + g) + b), out_h[i + 1:]], dim=0)
            h = out_h
        else:
            key = _style_key(self.style_names[0] if self.style_names else "average_pro")
            if key in self.gamma:
                h = h * (1.0 + self.gamma[key]) + self.beta[key]
        return self.aim(h), self.recoil(h), self.trigger(h).squeeze(-1)


def _style_key(style: str) -> str:
    clean = "".join(ch if (ch.isalnum() or ch in "_-") else "_" for ch in (style or "average_pro"))
    return clean or "average_pro"


def export_weights(model: PolicyNet, style: str = "average_pro") -> List[float]:
    """Flattens weights in the exact order expected by PolicyNet.h."""
    values: List[float] = []
    for t in (model.fc1.weight.detach().cpu(),
              model.fc1.bias.detach().cpu(),
              model.aim.weight.detach().cpu(),
              model.aim.bias.detach().cpu(),
              model.recoil.weight.detach().cpu(),
              model.recoil.bias.detach().cpu(),
              model.trigger.weight.detach().cpu(),
              model.trigger.bias.detach().cpu()):
        values.extend(float(v) for v in t.reshape(-1).tolist())
    assert len(values) == POLICY_WEIGHT_COUNT, len(values)
    return values


def export_adapter(model: PolicyNet, style: str) -> Tuple[List[float], List[float]]:
    key = _style_key(style)
    if key in model.gamma:
        return (list(model.gamma[key].detach().cpu().tolist()),
                list(model.beta[key].detach().cpu().tolist()))
    return ([0.0] * POLICY_HIDDEN, [0.0] * POLICY_HIDDEN)


def _fmt(v: float) -> str:
    return format(float(np.float32(v)), ".9g")


def export_slznet(model: PolicyNet, path: Path, style: str = "average_pro",
                  version: int = 1, extra_manifest: Optional[Dict[str, str]] = None) -> Dict[str, object]:
    """Writes a deterministic .slznet manifest (weights + hash) atomically."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    weights = export_weights(model, style)
    h = weights_hash(weights)
    lines = [
        "SLZNET 1",
        f"arch {ARCH}",
        f"schema {POLICY_SCHEMA}",
        f"version {int(version)}",
        f"style {style or 'average_pro'}",
        f"dims {POLICY_IN} {POLICY_HIDDEN}",
    ]
    if extra_manifest:
        for k, v in extra_manifest.items():
            lines.append(f"metric_{k} {v}")
    lines.append("weights " + " ".join(_fmt(v) for v in weights))
    for s in model.style_names:
        if _style_key(s) == _style_key(style):
            continue
        g, b = export_adapter(model, s)
        if any(abs(x) > 0 for x in g) or any(abs(x) > 0 for x in b):
            lines.append(f"adapter {s} " + " ".join(_fmt(v) for v in g + b))
    lines.append(f"hash {h}")
    text = "\n".join(lines) + "\n"
    tmp = path.with_suffix(path.suffix + ".part")
    try:
        with open(tmp, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
    except BaseException:
        if tmp.exists():
            tmp.unlink()
        raise
    return {"path": str(path), "hash": h, "dims": [POLICY_IN, POLICY_HIDDEN],
            "arch": ARCH, "schema": POLICY_SCHEMA, "weights_count": len(weights)}


def import_slznet(path: Path) -> Tuple[PolicyNet, Dict[str, object]]:
    """Loads .slznet into a PolicyNet, validating schema/dims/hash/finiteness."""
    path = Path(path)
    text = path.read_text(encoding="utf-8")
    manifest: Dict[str, object] = {}
    weights: Optional[List[float]] = None
    reported_hash = ""
    adapters: List[Tuple[str, List[float], List[float]]] = []
    style = "average_pro"
    for line in text.splitlines():
        if not line.strip():
            continue
        parts = line.split()
        key = parts[0]
        if key == "SLZNET":
            if len(parts) != 2 or parts[1] != "1":
                raise ValueError("unsupported .slznet header")
        elif key == "arch":
            manifest["arch"] = parts[1]
            if parts[1] != ARCH:
                raise ValueError("unsupported arch")
        elif key == "schema":
            manifest["schema"] = int(parts[1])
            if manifest["schema"] != POLICY_SCHEMA:
                raise ValueError("unsupported schema")
        elif key == "version":
            manifest["version"] = int(parts[1])
        elif key == "style":
            style = parts[1]
        elif key == "dims":
            dims = [int(x) for x in parts[1:3]]
            manifest["dims"] = dims
            if dims != [POLICY_IN, POLICY_HIDDEN]:
                raise ValueError("dimension mismatch")
        elif key == "hash":
            reported_hash = parts[1]
        elif key == "weights":
            weights = [float(x) for x in parts[1:]]
        elif key == "adapter":
            name = parts[1]
            vals = [float(x) for x in parts[2:]]
            if len(vals) != POLICY_HIDDEN * 2:
                raise ValueError("invalid adapter size")
            adapters.append((name, vals[:POLICY_HIDDEN], vals[POLICY_HIDDEN:]))
    if weights is None or len(weights) != POLICY_WEIGHT_COUNT:
        raise ValueError("weight count mismatch")
    if not all(math.isfinite(v) for v in weights):
        raise ValueError("non-finite weight")
    if not reported_hash or reported_hash != weights_hash(weights):
        raise ValueError("weight hash mismatch")
    styles = ["average_pro"] + [a[0] for a in adapters if a[0] != "average_pro"]
    model = PolicyNet(styles=styles)
    # Reset/load the exported base weights.
    w = weights
    off = 0
    def take(shape):
        nonlocal off
        n = int(np.prod(shape))
        t = torch.tensor(w[off:off + n], dtype=torch.float32).reshape(shape)
        off += n
        return t
    with torch.no_grad():
        model.fc1.weight.copy_(take((POLICY_HIDDEN, POLICY_IN)))
        model.fc1.bias.copy_(take((POLICY_HIDDEN,)))
        model.aim.weight.copy_(take((POLICY_AIM_OUT, POLICY_HIDDEN)))
        model.aim.bias.copy_(take((POLICY_AIM_OUT,)))
        model.recoil.weight.copy_(take((POLICY_RECOIL_OUT, POLICY_HIDDEN)))
        model.recoil.bias.copy_(take((POLICY_RECOIL_OUT,)))
        model.trigger.weight.copy_(take((POLICY_TRIGGER_OUT, POLICY_HIDDEN)))
        model.trigger.bias.copy_(take((POLICY_TRIGGER_OUT,)))
        for name, g, b in adapters:
            model.add_style(name)
            key = _style_key(name)
            model.gamma[key].copy_(torch.tensor(g, dtype=torch.float32))
            model.beta[key].copy_(torch.tensor(b, dtype=torch.float32))
    manifest["hash"] = reported_hash
    manifest["style"] = style
    return model, manifest


@dataclass
class TrainConfig:
    seed: int = 1337
    epochs: int = 4
    lr: float = 0.02
    style: str = "average_pro"
    recoil_weight: float = 0.5
    trigger_weight: float = 1.0
    offline_rl_epochs: int = 1
    device: str = "cpu"
    threads: int = 1
    reward_weighting: bool = False


def _to_tensors(samples: Sequence[Sample], device: str):
    x = torch.tensor([s.features for s in samples], dtype=torch.float32, device=device)
    aim = torch.tensor([s.aim for s in samples], dtype=torch.float32, device=device)
    rec = torch.tensor([s.recoil for s in samples], dtype=torch.float32, device=device)
    trig = torch.tensor([s.trigger for s in samples], dtype=torch.float32, device=device)
    w = torch.tensor([max(0.05, float(s.weight)) for s in samples], dtype=torch.float32, device=device)
    styles = [s.style_id or "average_pro" for s in samples]
    return x, aim, rec, trig, w, styles


def evaluate_policy(model: PolicyNet, samples: Sequence[Sample], device: str = "cpu") -> CandidateMetrics:
    if not samples:
        return CandidateMetrics()
    model.eval()
    x, aim, rec, trig, w, styles = _to_tensors(samples, device)
    with torch.no_grad():
        pa, pr, pt = model(x, styles)
        pt = pt.squeeze(-1)
    aim_err = float((pa - aim).abs().mean().item())
    rec_err = float((pr - rec).abs().mean().item())
    probs = torch.sigmoid(pt)
    pred = (probs >= 0.5).float()
    tp = float(((pred == 1) & (trig >= 0.5)).sum().item())
    fp = float(((pred == 1) & (trig < 0.5)).sum().item())
    fn = float(((pred == 0) & (trig >= 0.5)).sum().item())
    precision = tp / (tp + fp) if (tp + fp) > 0 else 1.0
    recall = tp / (tp + fn) if (tp + fn) > 0 else 1.0
    hit_rate = float(max(0.0, min(1.0, 1.0 - aim_err)))
    # Deterministic proxy metrics; the real trainer logs held-out values.
    angle_error_deg = aim_err * 45.0
    ttk = 400.0 + aim_err * 500.0
    residual_recoil_deg = rec_err * 10.0
    return CandidateMetrics(
        angle_error_deg=angle_error_deg,
        hit_rate=hit_rate,
        ttk_ms=ttk,
        residual_recoil_deg=residual_recoil_deg,
        residual_recoil=residual_recoil_deg,
        trigger_precision=precision,
        trigger_recall=recall,
    )


def train_policy(split: Split, config: Optional[TrainConfig] = None,
                 checkpoint_dir: Optional[Path] = None) -> Tuple[PolicyNet, Dict[str, object]]:
    """Deterministic imitation training + optional reward-weighted offline-RL pass."""
    cfg = config or TrainConfig()
    random.seed(cfg.seed)
    np.random.seed(cfg.seed)
    torch.manual_seed(cfg.seed)
    try:
        torch.set_num_threads(max(1, int(cfg.threads)))
    except Exception:
        pass
    torch.use_deterministic_algorithms(False)
    styles = sorted({s.style_id or cfg.style for s in split.train} | {cfg.style, "average_pro"})
    model = PolicyNet(styles=styles, seed=cfg.seed).to(cfg.device)
    if not split.train:
        metrics = {"train_eval": evaluate_policy(model, [], cfg.device)}
        return model, metrics
    x, aim, rec, trig, weights, sids = _to_tensors(split.train, cfg.device)
    opt = torch.optim.Adam(model.parameters(), lr=cfg.lr)
    history: List[Dict[str, float]] = []
    for epoch in range(max(1, int(cfg.epochs))):
        model.train()
        opt.zero_grad()
        pa, pr, pt = model(x, sids)
        pt = pt.squeeze(-1)
        loss_aim = F.mse_loss(pa, aim)
        loss_rec = F.mse_loss(pr, rec)
        loss_trig = F.binary_cross_entropy_with_logits(pt, trig)
        loss = loss_aim + cfg.recoil_weight * loss_rec + cfg.trigger_weight * loss_trig
        if cfg.reward_weighting:
            # Weighted imitation (offline RL phase): per-sample reward weights
            # emphasize successful hits / kills without changing labels.
            wloss = ((pa - aim).pow(2).mean(dim=1) * weights).mean()
            loss = loss + 0.5 * wloss
        loss.backward()
        opt.step()
        history.append({"epoch": float(epoch), "loss": float(loss.item()),
                        "aim": float(loss_aim.item()), "recoil": float(loss_rec.item()),
                        "trigger": float(loss_trig.item())})
    # Offline reward-weighted fine-tuning phase (deterministic).
    if cfg.offline_rl_epochs > 0:
        opt2 = torch.optim.Adam(model.parameters(), lr=cfg.lr * 0.5)
        for _ in range(int(cfg.offline_rl_epochs)):
            model.train()
            opt2.zero_grad()
            pa, pr, pt = model(x, sids)
            pt = pt.squeeze(-1)
            per_sample = ((pa - aim).pow(2).mean(dim=1) +
                          0.5 * (pr - rec).pow(2).mean(dim=1) +
                          F.binary_cross_entropy_with_logits(pt, trig, reduction="none"))
            loss = (per_sample * weights).mean()
            loss.backward()
            opt2.step()
    model.eval()
    metrics: Dict[str, object] = {
        "train_eval": evaluate_policy(model, split.train, cfg.device),
        "val_eval": evaluate_policy(model, split.val, cfg.device),
        "test_eval": evaluate_policy(model, split.test, cfg.device),
        "history": history,
        "seed": cfg.seed,
    }
    if checkpoint_dir is not None:
        ckpt = save_checkpoint(model, Path(checkpoint_dir) / f"policy_{cfg.style}_seed{cfg.seed}.slzckpt",
                               cfg.seed, styles)
        metrics["checkpoint"] = str(ckpt)
    return model, metrics


def save_checkpoint(model: PolicyNet, path: Path, seed: int = 1337,
                    styles: Optional[Sequence[str]] = None) -> Path:
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    payload = {
        "seed": int(seed),
        "styles": list(styles if styles is not None else model.style_names),
        "state_dict": model.state_dict(),
    }
    tmp = path.with_suffix(path.suffix + ".part")
    try:
        torch.save(payload, str(tmp))
        os.replace(tmp, path)
    except BaseException:
        if tmp.exists():
            tmp.unlink()
        raise
    return path


def load_checkpoint(path: Path, styles: Optional[Sequence[str]] = None) -> Tuple[PolicyNet, Dict[str, object]]:
    payload = torch.load(str(path), map_location="cpu", weights_only=False)
    st = payload.get("styles") or styles or ["average_pro"]
    model = PolicyNet(styles=st, seed=int(payload.get("seed", 1337)))
    model.load_state_dict(payload["state_dict"])
    model.eval()
    return model, payload


def export_candidate(model: PolicyNet, training_dir: Path, candidate_id: str,
                     style: str = "average_pro", version: int = 1,
                     metrics: Optional[CandidateMetrics] = None) -> Dict[str, object]:
    out_dir = Path(training_dir) / "models"
    extra: Dict[str, str] = {}
    if metrics is not None:
        extra = {
            "angle_error": f"{metrics.angle_error_deg:.6g}",
            "hit_rate": f"{metrics.hit_rate:.6g}",
            "ttk_ms": f"{metrics.ttk_ms:.6g}",
            "residual_recoil": f"{metrics.residual_recoil_deg:.6g}",
            "trigger_precision": f"{metrics.trigger_precision:.6g}",
            "trigger_recall": f"{metrics.trigger_recall:.6g}",
        }
    info = export_slznet(model, out_dir / f"{candidate_id}.slznet", style=style,
                         version=version, extra_manifest=extra)
    info["id"] = candidate_id
    return info
