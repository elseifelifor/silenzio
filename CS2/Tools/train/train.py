#!/usr/bin/env python3
"""Silenzio AI trainer CLI (optional external tool, section 10.7).

Guarantees:
  * video is never written to disk (stream pipe -> vision features -> RAM);
  * external deps (ffmpeg, optional yt-dlp, Python/PyTorch) are checked with
    clear errors; the C++ runtime works without them;
  * all artifacts live in %LOCALAPPDATA%\\Silenzio\\Training\\: compact .slzt
    shards, checkpoints (.slzckpt), .slznet models, logs and registry.json.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Dict, List, Optional

from .dataset import Sample, check_no_leakage, samples_from_feature_rows, split_samples
from .model import (
    TrainConfig,
    evaluate_policy,
    export_candidate,
    export_slznet,
    import_slznet,
    train_policy,
)
from .self_training import (
    CandidateMetrics,
    ModelRegistry,
    RegistryEntry,
    evaluate_candidate,
    can_promote,
)
from .stream_ingest import (
    IngestConfig,
    IngestSession,
    StreamError,
    find_dependencies,
    list_media_files,
    open_ffmpeg_frame_stream,
    training_root,
)


def check_environment() -> Dict[str, object]:
    deps = find_dependencies()
    info: Dict[str, object] = {
        "ffmpeg": deps["ffmpeg"],
        "yt_dlp": deps["yt-dlp"],
        "python": sys.version.split()[0],
    }
    try:
        import torch  # noqa: F401
        info["torch"] = getattr(torch, "__version__", "ok")
    except Exception as e:  # pragma: no cover - environment dependent
        info["torch"] = None
        info["torch_error"] = str(e)
    missing: List[str] = []
    if not deps["ffmpeg"]:
        missing.append("ffmpeg")
    if info["torch"] is None:
        missing.append("torch")
    info["missing"] = missing
    return info


def require_training_deps() -> None:
    info = check_environment()
    if info["ffmpeg"] is None:
        raise StreamError(
            "ffmpeg не найден: потоковое декодирование видео недоступно. "
            "Установите ffmpeg в PATH. Рантайм Silenzio и существующие модели работают без него.")
    if info["torch"] is None:
        raise StreamError("PyTorch не установлен: обучение недоступно (pip install torch)")


def ingest_urls(urls: List[str], style: str = "pro", quality_cap: int = 720,
                buffer_mb: int = 64, memory_only: bool = True, fps: int = 12,
                width: int = 160, height: int = 90,
                training_dir: Optional[Path] = None) -> List[Sample]:
    """Streams public URLs and returns extracted samples; never stores video."""
    require_training_deps()
    root = Path(training_dir) if training_dir else training_root()
    samples: List[Sample] = []
    for idx, url in enumerate(urls):
        cfg = IngestConfig(quality_cap=quality_cap, buffer_mb=buffer_mb, fps=fps,
                           width=width, height=height, memory_only=memory_only,
                           style=style, video_id=f"video_{idx}",
                           shard_dir=root / "shards")
        session = IngestSession(cfg, training_dir=root)
        frames = open_ffmpeg_frame_stream(url, cfg)
        session.run_frames(frames)
        samples.extend(samples_from_feature_rows(session.feature_rows, player_id=style,
                                                 video_id=f"video_{idx}", style_id=style))
        if list_media_files([root, root.parent]):
            raise StreamError("обнаружены медиафайлы в Training/temp — сессия остановлена")
    return samples


def run_training(samples: List[Sample], style: str = "average_pro", seed: int = 1337,
                 epochs: int = 4, training_dir: Optional[Path] = None,
                 device: str = "cpu", threads: int = 1,
                 candidate_id: Optional[str] = None) -> Dict[str, object]:
    root = Path(training_dir) if training_dir else training_root()
    split = split_samples(samples, seed=seed)
    leak = check_no_leakage(split)
    if not leak["ok"]:
        raise StreamError("утечка данных между train/val/test")
    model, metrics = train_policy(
        split, TrainConfig(seed=seed, epochs=epochs, style=style, device=device, threads=threads),
        checkpoint_dir=root / "checkpoints")
    val = metrics.get("val_eval", CandidateMetrics())
    test = metrics.get("test_eval", CandidateMetrics())
    cid = candidate_id or f"cand_{style}_seed{seed}"
    exported = export_candidate(model, root, cid, style=style, metrics=val)
    reg = ModelRegistry(root)
    entry = RegistryEntry(
        id=cid, version=str(exported["hash"])[:8], hash=str(exported["hash"]),
        metrics={
            "angle_error_deg": val.angle_error_deg, "hit_rate": val.hit_rate,
            "ttk_ms": val.ttk_ms, "residual_recoil_deg": val.residual_recoil_deg,
            "trigger_precision": val.trigger_precision, "trigger_recall": val.trigger_recall,
        },
        candidate=True, safety_passed=False, active=False)
    reg.add(entry)
    result = {
        "candidate_id": cid,
        "model": exported,
        "val_metrics": val.__dict__,
        "test_metrics": test.__dict__,
        "split": {"train": len(split.train), "val": len(split.val), "test": len(split.test)},
        "leakage_free": bool(leak["ok"]),
        "auto_promoted": False,
    }
    log_dir = root / "logs"
    log_dir.mkdir(parents=True, exist_ok=True)
    (log_dir / f"{cid}.json").write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    # Reproducibility: training config/schema/seed saved next to the model.
    train_cfg = {
        "schema": 1, "arch": "policy_mlp_v1", "style": style,
        "seed": int(seed), "epochs": int(epochs), "device": device,
        "threads": int(threads), "candidate_id": cid,
    }
    cfg_path = root / "models" / f"{cid}.train.json"
    tmp_cfg = cfg_path.with_suffix(".json.part")
    tmp_cfg.write_text(json.dumps(train_cfg, ensure_ascii=False, indent=2), encoding="utf-8")
    tmp_cfg.replace(cfg_path)
    return result


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Silenzio offline AI trainer")
    ap.add_argument("--check", action="store_true", help="print dependency status and exit")
    ap.add_argument("--urls", nargs="*", default=[], help="public video/playlist/channel URLs")
    ap.add_argument("--style", default="average_pro")
    ap.add_argument("--quality-cap", type=int, default=720)
    ap.add_argument("--buffer-mb", type=int, default=64)
    ap.add_argument("--memory-only", action="store_true")
    ap.add_argument("--seed", type=int, default=1337)
    ap.add_argument("--epochs", type=int, default=4)
    ap.add_argument("--device", default="cpu")
    ap.add_argument("--threads", type=int, default=1)
    ap.add_argument("--training-dir", default=None)
    args = ap.parse_args(argv)
    if args.check:
        info = check_environment()
        print(json.dumps(info, ensure_ascii=False, indent=2))
        return 0 if not info["missing"] else 2
    try:
        samples = ingest_urls(args.urls, style=args.style, quality_cap=args.quality_cap,
                              buffer_mb=args.buffer_mb, memory_only=args.memory_only)
        if not samples:
            print("Нет извлечённых кадров (проверьте ссылки/зависимости).", file=sys.stderr)
            return 1
        res = run_training(samples, style=args.style, seed=args.seed, epochs=args.epochs,
                           training_dir=Path(args.training_dir) if args.training_dir else None,
                           device=args.device, threads=args.threads)
        print(json.dumps(res, ensure_ascii=False, indent=2))
        return 0
    except StreamError as e:
        print(f"Ошибка обучения: {e}", file=sys.stderr)
        return 2
    except Exception as e:
        print(f"Ошибка обучения: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
