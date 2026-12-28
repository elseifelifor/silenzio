"""Dataset utilities: dedup and leakage-free split by video/player/style (10.2/10.8)."""

from __future__ import annotations

import hashlib
import random
from dataclasses import dataclass, field
from typing import Dict, Iterable, List, Optional, Sequence, Set, Tuple

from .vision import FEATURE_DIM


@dataclass
class Sample:
    features: List[float]
    aim: Tuple[float, float] = (0.0, 0.0)
    recoil: Tuple[float, float] = (0.0, 0.0)
    trigger: float = 0.0
    video_id: str = "video"
    player_id: str = "player"
    style_id: str = "style"
    frame_index: int = 0
    phash: str = ""
    weight: float = 1.0
    footstep: bool = False


def perceptual_hash(features: Sequence[float]) -> str:
    """Compact deterministic perceptual hash over quantized features."""
    q = bytearray()
    for v in features:
        iv = int(round(max(-9.999, min(9.999, float(v))) * 1000.0)) + 10000
        q += iv.to_bytes(2, "little", signed=False)
    return hashlib.blake2b(bytes(q), digest_size=8).hexdigest()


def dedup_samples(samples: Iterable[Sample]) -> Tuple[List[Sample], int]:
    """Drops duplicate frames by perceptual hash; returns (kept, dropped)."""
    seen: Set[str] = set()
    kept: List[Sample] = []
    dropped = 0
    for s in samples:
        ph = s.phash or perceptual_hash(s.features)
        if ph in seen:
            dropped += 1
            continue
        seen.add(ph)
        s.phash = ph
        kept.append(s)
    return kept, dropped


@dataclass
class Split:
    train: List[Sample] = field(default_factory=list)
    val: List[Sample] = field(default_factory=list)
    test: List[Sample] = field(default_factory=list)
    groups: Dict[str, str] = field(default_factory=dict)
    dropped_duplicates: int = 0


def group_key(sample: Sample) -> str:
    """A split group is a player/style (fallback video): frames of one style /
    video never cross splits, so held-out evaluation checks unseen players and
    held-out videos separately."""
    if sample.player_id:
        return f"player:{sample.player_id}"
    if sample.style_id:
        return f"style:{sample.style_id}"
    return f"video:{sample.video_id}"


def split_samples(samples: Iterable[Sample], seed: int = 1337,
                  train_frac: float = 0.7, val_frac: float = 0.15,
                  allowed_val_players: Optional[Set[str]] = None,
                  allowed_test_players: Optional[Set[str]] = None) -> Split:
    """Deterministic group split. No video/player/style leaks across splits."""
    deduped, dropped = dedup_samples(samples)
    # Preserve input order per group, then deterministic shuffle of groups.
    # Union player and style identities so neither a player nor a style ID can
    # cross splits (a style shared by several videos stays on one side).
    parent: Dict[str, str] = {}

    def find(x: str) -> str:
        parent.setdefault(x, x)
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    def union(a: str, b: str) -> None:
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[rb] = ra

    for s in deduped:
        p = f"player:{s.player_id}" if s.player_id else f"video:{s.video_id}"
        st = f"style:{s.style_id}" if s.style_id else p
        find(p)
        find(st)
        union(p, st)
    groups: Dict[str, List[Sample]] = {}
    for s in deduped:
        p = f"player:{s.player_id}" if s.player_id else f"video:{s.video_id}"
        root = find(p)
        groups.setdefault(root, []).append(s)
    keys = list(groups.keys())
    rng = random.Random(int(seed))
    rng.shuffle(keys)
    # Optional explicit player-based split support.
    if allowed_test_players is not None or allowed_val_players is not None:
        test_keys = [k for k in keys if k in (allowed_test_players or set())]
        val_keys = [k for k in keys if k in (allowed_val_players or set()) and k not in test_keys]
        train_keys = [k for k in keys if k not in test_keys and k not in val_keys]
        if not train_keys:
            train_keys = [k for k in keys if k not in test_keys] or keys
    else:
        n = len(keys)
        if n == 0:
            train_keys, val_keys, test_keys = [], [], []
        else:
            n_test = max(1, int(round(n * (1.0 - train_frac - val_frac))))
            n_val = max(1, int(round(n * val_frac)))
            if n < 3:
                # Not enough groups for all three splits: put groups in train
                # and test only (still no leakage).
                n_test = 1
                n_val = 0
            n_train = max(1, n - n_val - n_test)
            while n_train + n_val + n_test > n:
                if n_val > 0:
                    n_val -= 1
                elif n_test > 1:
                    n_test -= 1
                else:
                    n_train -= 1
            train_keys = keys[:n_train]
            val_keys = keys[n_train:n_train + n_val]
            test_keys = keys[n_train + n_val:n_train + n_val + n_test]
    out = Split(dropped_duplicates=dropped)
    for k in train_keys:
        out.train.extend(groups[k])
        out.groups[k] = "train"
    for k in val_keys:
        out.val.extend(groups[k])
        out.groups[k] = "val"
    for k in test_keys:
        out.test.extend(groups[k])
        out.groups[k] = "test"
    return out


def check_no_leakage(split: Split) -> Dict[str, object]:
    """Verifies group (player/style) and perceptual-hash disjointness."""
    def ids(samples: List[Sample]) -> Set[str]:
        out: Set[str] = set()
        for s in samples:
            out.add(s.phash or perceptual_hash(s.features))
        return out

    def meta(samples: List[Sample], attr: str) -> Set[str]:
        return {getattr(s, attr) for s in samples if getattr(s, attr)}

    h_train, h_val, h_test = ids(split.train), ids(split.val), ids(split.test)
    p_train, p_val, p_test = meta(split.train, "player_id"), meta(split.val, "player_id"), meta(split.test, "player_id")
    v_train, v_val, v_test = meta(split.train, "video_id"), meta(split.val, "video_id"), meta(split.test, "video_id")
    st_train, st_val, st_test = meta(split.train, "style_id"), meta(split.val, "style_id"), meta(split.test, "style_id")
    checks = {
        "hash_train_val": len(h_train & h_val) == 0,
        "hash_train_test": len(h_train & h_test) == 0,
        "hash_val_test": len(h_val & h_test) == 0,
        "player_train_val": len(p_train & p_val) == 0,
        "player_train_test": len(p_train & p_test) == 0,
        "player_val_test": len(p_val & p_test) == 0,
        "video_train_val": len(v_train & v_val) == 0,
        "video_train_test": len(v_train & v_test) == 0,
        "video_val_test": len(v_val & v_test) == 0,
        "style_train_val": len(st_train & st_val) == 0,
        "style_train_test": len(st_train & st_test) == 0,
        "style_val_test": len(st_val & st_test) == 0,
    }
    checks["ok"] = all(checks.values())
    return checks


def unseen_player_report(split: Split) -> Dict[str, object]:
    train_players = {s.player_id for s in split.train}
    test_players = {s.player_id for s in split.test}
    return {
        "train_players": sorted(train_players),
        "test_players": sorted(test_players),
        "unseen": sorted(test_players - train_players),
        "unseen_fraction": (len(test_players - train_players) / len(test_players)) if test_players else 0.0,
    }


def samples_from_feature_rows(rows: Iterable[Dict[str, object]], player_id: str = "player",
                              video_id: str = "video", style_id: str = "style") -> List[Sample]:
    out: List[Sample] = []
    for i, r in enumerate(rows):
        x = list(r.get("x", []))
        if len(x) != FEATURE_DIM:
            continue
        aim = list(r.get("aim", [0.0, 0.0]))
        rec = list(r.get("recoil", [0.0, 0.0]))
        out.append(Sample(
            features=[float(v) for v in x],
            aim=(float(aim[0]), float(aim[1])),
            recoil=(float(rec[0]), float(rec[1])),
            trigger=float(r.get("trigger", 0.0)),
            video_id=str(r.get("video", video_id)),
            player_id=player_id,
            style_id=style_id,
            frame_index=int(r.get("frame", i)),
        ))
    return out
