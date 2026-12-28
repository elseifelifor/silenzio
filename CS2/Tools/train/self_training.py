"""Self-training: shadow comparison, candidate acceptance, registry (10.4)."""

from __future__ import annotations

import dataclasses
import json
import os
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence


@dataclass
class CandidateMetrics:
    angle_error_deg: float = 0.0
    hit_rate: float = 0.0
    ttk_ms: float = 0.0
    residual_recoil_deg: float = 0.0
    residual_recoil: float = 0.0
    trigger_precision: float = 0.0
    trigger_recall: float = 0.0

    def sanitized(self) -> "CandidateMetrics":
        m = CandidateMetrics(**dataclasses.asdict(self))
        for f in dataclasses.fields(m):
            v = getattr(m, f.name)
            if not isinstance(v, (int, float)) or v != v or v in (float("inf"), float("-inf")):
                setattr(m, f.name, 0.0)
        m.angle_error_deg = max(0.0, m.angle_error_deg)
        m.hit_rate = min(1.0, max(0.0, m.hit_rate))
        m.ttk_ms = max(0.0, m.ttk_ms)
        m.residual_recoil_deg = max(0.0, m.residual_recoil_deg)
        m.residual_recoil = max(0.0, m.residual_recoil)
        m.trigger_precision = min(1.0, max(0.0, m.trigger_precision))
        m.trigger_recall = min(1.0, max(0.0, m.trigger_recall))
        return m


@dataclass
class AcceptanceThresholds:
    max_angle_regression: float = 0.05
    max_hit_rate_drop: float = 0.02
    max_ttk_regression: float = 0.05
    max_recoil_regression: float = 0.05
    max_trigger_metric_drop: float = 0.02


@dataclass
class AcceptanceResult:
    accepted: bool = False
    safety_regression_passed: bool = False
    metric_regression: bool = False
    reason: str = ""


def evaluate_candidate(baseline: CandidateMetrics, candidate: CandidateMetrics,
                       safety_regression_passed: bool,
                       thresholds: Optional[AcceptanceThresholds] = None) -> AcceptanceResult:
    th = thresholds or AcceptanceThresholds()
    r = AcceptanceResult(safety_regression_passed=bool(safety_regression_passed))
    if not safety_regression_passed:
        r.reason = "safety regression failed"
        return r
    b = baseline.sanitized()
    c = candidate.sanitized()
    base_recoil = b.residual_recoil_deg if b.residual_recoil_deg > 1e-6 else max(b.residual_recoil, 1e-6)
    cand_recoil = c.residual_recoil_deg if c.residual_recoil_deg > 0 else c.residual_recoil

    def rel_worse(cand: float, base: float, tol: float) -> bool:
        return cand > base * (1.0 + tol) + 1e-6

    if rel_worse(c.angle_error_deg, b.angle_error_deg, th.max_angle_regression):
        r.metric_regression = True; r.reason = "angle error regression"; return r
    if c.hit_rate + th.max_hit_rate_drop < b.hit_rate:
        r.metric_regression = True; r.reason = "hit rate regression"; return r
    if rel_worse(c.ttk_ms, b.ttk_ms, th.max_ttk_regression):
        r.metric_regression = True; r.reason = "TTK regression"; return r
    if rel_worse(cand_recoil, base_recoil, th.max_recoil_regression):
        r.metric_regression = True; r.reason = "residual recoil regression"; return r
    if c.trigger_precision + th.max_trigger_metric_drop < b.trigger_precision:
        r.metric_regression = True; r.reason = "trigger precision regression"; return r
    if c.trigger_recall + th.max_trigger_metric_drop < b.trigger_recall:
        r.metric_regression = True; r.reason = "trigger recall regression"; return r
    r.accepted = True
    r.reason = "accepted"
    return r


def can_promote(decision: AcceptanceResult, auto_promote_enabled: bool = False,
                manual_approval: bool = False) -> bool:
    if not decision.accepted:
        return False
    if manual_approval:
        return True
    return bool(auto_promote_enabled)


@dataclass
class ShadowSample:
    actual: List[float] = field(default_factory=lambda: [0.0, 0.0])
    candidate: List[float] = field(default_factory=lambda: [0.0, 0.0])
    target_visible: bool = True
    candidate_trigger: bool = False
    actual_trigger: bool = False
    candidate_sent_input: bool = False


@dataclass
class ShadowSummary:
    samples: int = 0
    invalid: int = 0
    candidate_angle_error_deg: float = 0.0
    trigger_precision: float = 1.0
    trigger_recall: float = 1.0
    input_sent: bool = False


def shadow_evaluate(candidate_fn, samples: Sequence[ShadowSample]) -> ShadowSummary:
    """Runs the candidate on shadow samples without ever sending input.
    `candidate_fn(sample)` returns candidate action list; its return value is
    only measured, never applied. Any attempt to send input invalidates a sample.
    """
    s = ShadowSummary()
    errs: List[float] = []
    tp = fp = fn = 0
    for sample in samples:
        if sample.candidate_sent_input:
            s.invalid += 1
            s.input_sent = True
            continue
        cand = list(candidate_fn(sample))
        if not sample.target_visible and sample.candidate_trigger:
            s.invalid += 1
            continue
        if not all(isinstance(v, (int, float)) and v == v for v in cand):
            s.invalid += 1
            continue
        err = abs(cand[0] - sample.actual[0]) + abs(cand[1] - sample.actual[1])
        errs.append(err)
        s.samples += 1
        if sample.actual_trigger and sample.candidate_trigger:
            tp += 1
        elif not sample.actual_trigger and sample.candidate_trigger:
            fp += 1
        elif sample.actual_trigger and not sample.candidate_trigger:
            fn += 1
    if errs:
        s.candidate_angle_error_deg = sum(errs) / len(errs)
    s.trigger_precision = tp / (tp + fp) if (tp + fp) > 0 else 1.0
    s.trigger_recall = tp / (tp + fn) if (tp + fn) > 0 else 1.0
    return s


@dataclass
class RegistryEntry:
    id: str
    version: str = "1"
    hash: str = ""
    date: str = ""
    metrics: Dict[str, float] = field(default_factory=dict)
    candidate: bool = True
    safety_passed: bool = False
    active: bool = False

    def to_dict(self) -> Dict[str, Any]:
        return dataclasses.asdict(self)

    @classmethod
    def from_dict(cls, d: Dict[str, Any]) -> "RegistryEntry":
        return cls(**{k: d.get(k) for k in cls.__dataclass_fields__ if k in d})


class ModelRegistry:
    """Persistent registry in Training/models/registry.json with atomic writes.
    Candidate is never promoted automatically; explicit apply/rollback/delete.
    """

    def __init__(self, training_dir: Optional[Path] = None) -> None:
        self.training_dir = Path(training_dir) if training_dir else None
        self.entries: List[RegistryEntry] = []
        self.rollback_id: str = ""
        if self.training_dir is not None:
            self.load()

    @property
    def registry_path(self) -> Optional[Path]:
        if self.training_dir is None:
            return None
        return self.training_dir / "models" / "registry.json"

    def load(self) -> None:
        p = self.registry_path
        if p is None or not p.exists():
            return
        try:
            data = json.loads(p.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return
        self.entries = [RegistryEntry.from_dict(x) for x in data.get("entries", [])]
        self.rollback_id = str(data.get("rollback_id", ""))

    def save(self) -> None:
        p = self.registry_path
        if p is None:
            return
        p.parent.mkdir(parents=True, exist_ok=True)
        tmp = p.with_suffix(".json.part")
        data = {"entries": [e.to_dict() for e in self.entries],
                "rollback_id": self.rollback_id}
        tmp.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")
        os.replace(tmp, p)

    def add(self, entry: RegistryEntry) -> None:
        for i, e in enumerate(self.entries):
            if e.id == entry.id:
                self.entries[i] = entry
                self.save()
                return
        self.entries.append(entry)
        self.save()

    def active(self) -> Optional[RegistryEntry]:
        for e in self.entries:
            if e.active:
                return e
        return None

    def apply(self, entry_id: str, decision: AcceptanceResult) -> bool:
        if not decision.accepted:
            return False
        for e in self.entries:
            if e.id == entry_id:
                if e.candidate and not e.safety_passed:
                    return False
                cur = self.active()
                if cur is not None and cur.id != entry_id:
                    self.rollback_id = cur.id
                for x in self.entries:
                    x.active = False
                e.active = True
                e.candidate = False
                self.save()
                return True
        return False

    def rollback(self) -> bool:
        if not self.rollback_id:
            return False
        for e in self.entries:
            if e.id == self.rollback_id:
                for x in self.entries:
                    x.active = False
                e.active = True
                e.candidate = False
                self.save()
                return True
        return False

    def delete(self, entry_id: str) -> bool:
        for i, e in enumerate(self.entries):
            if e.id == entry_id:
                del self.entries[i]
                if self.rollback_id == entry_id:
                    self.rollback_id = ""
                self.save()
                return True
        return False
