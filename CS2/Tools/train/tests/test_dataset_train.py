"""Dataset split, deterministic training, checkpoint, .slznet export and self-training tests."""

from __future__ import annotations

import math
import tempfile
import unittest
from pathlib import Path

import torch

from train.dataset import (
    Sample,
    check_no_leakage,
    dedup_samples,
    perceptual_hash,
    split_samples,
    unseen_player_report,
)
from train.model import (
    POLICY_IN,
    TrainConfig,
    evaluate_policy,
    export_candidate,
    export_slznet,
    import_slznet,
    load_checkpoint,
    save_checkpoint,
    train_policy,
)
from train.self_training import (
    AcceptanceResult,
    CandidateMetrics,
    ModelRegistry,
    RegistryEntry,
    ShadowSample,
    can_promote,
    evaluate_candidate,
    shadow_evaluate,
)
from train.stream_ingest import list_media_files


def make_samples() -> list[Sample]:
    out = []
    for p in range(6):
        player = f"player{p}"
        style = f"style{p}"
        for v in range(2):
            vid = f"video_{p}_{v}"
            for i in range(3):
                x = [0.1 * (p - 2), 0.05 * (i - 1), 1.0, 0.2 * i, 10.0 + p,
                     0.01 * i, -0.02 * v, float(i), 1 / 12, 0.0, 0.0, 1.0]
                out.append(Sample(features=x,
                                  aim=(0.1 * (i - 1), -0.05 * (p - 2)),
                                  recoil=(0.01 * (i % 2), -0.02 * v),
                                  trigger=float(i >= 2),
                                  video_id=vid, player_id=player, style_id=style,
                                  frame_index=i))
    return out


class DatasetTrainTests(unittest.TestCase):
    def test_dedup_and_leakage_free_split(self):
        samples = make_samples()
        # Add exact duplicates; must be dropped.
        samples.append(Sample(**{**samples[0].__dict__}))
        samples.append(Sample(**{**samples[5].__dict__}))
        deduped, dropped = dedup_samples(samples)
        self.assertEqual(dropped, 2)
        split = split_samples(samples, seed=1337)
        self.assertGreater(len(split.train), 0)
        self.assertGreater(len(split.val), 0)
        self.assertGreater(len(split.test), 0)
        report = check_no_leakage(split)
        self.assertTrue(report["ok"], report)
        self.assertTrue(report["style_train_test"] and report["player_train_test"])
        unseen = unseen_player_report(split)
        self.assertGreater(unseen["unseen_fraction"], 0.0)
        # Determinism: same seed produces the same split.
        split2 = split_samples(samples, seed=1337)
        self.assertEqual([s.phash for s in split.train], [s.phash for s in split2.train])
        self.assertEqual([s.trigger for s in split.test], [s.trigger for s in split2.test])

    def test_deterministic_training_checkpoint_export_import(self):
        split = split_samples(make_samples(), seed=42)
        cfg = TrainConfig(seed=42, epochs=3, lr=0.02, style="average_pro", threads=1)
        m1, met1 = train_policy(split, cfg)
        m2, met2 = train_policy(split, cfg)
        with tempfile.TemporaryDirectory() as td:
            td = Path(td)
            info1 = export_candidate(m1, td, "cand1", "average_pro", version=1,
                                     metrics=met1["val_eval"])
            info2 = export_candidate(m2, td, "cand2", "average_pro", version=1,
                                     metrics=met2["val_eval"])
            # Deterministic seed -> identical weight hash.
            self.assertEqual(info1["hash"], info2["hash"])
            self.assertEqual(info1["weights_count"], 293)
            manifest = import_slznet(Path(info1["path"]))[1]
            self.assertEqual(manifest["arch"], "policy_mlp_v1")
            self.assertEqual(manifest["schema"], 1)
            self.assertEqual(manifest["dims"], [POLICY_IN, 16])
            self.assertEqual(manifest["hash"], info1["hash"])
            # Corrupting a weight is detected by the hash check.
            txt = Path(info1["path"]).read_text(encoding="utf-8")
            corrupt = txt.replace("weights ", "weights 999999 ", 1)
            bad_path = td / "corrupt.slznet"
            bad_path.write_text(corrupt, encoding="utf-8")
            with self.assertRaises(ValueError):
                import_slznet(bad_path)
            bad_dims = td / "dims.slznet"
            bad_dims.write_text(txt.replace("dims 12 16", "dims 12 15"), encoding="utf-8")
            with self.assertRaises(ValueError):
                import_slznet(bad_dims)

            # Checkpoint save/load reproduces outputs exactly.
            ck = save_checkpoint(m1, td / "model.slzckpt", seed=42, styles=m1.style_names)
            loaded, payload = load_checkpoint(ck)
            x = torch.tensor([s.features for s in split.test[:3]], dtype=torch.float32)
            sids = [s.style_id for s in split.test[:3]]
            with torch.no_grad():
                a1 = m1(x, sids)
                a2 = loaded(x, sids)
            for u, v in zip(a1, a2):
                self.assertTrue(torch.allclose(u, v, atol=1e-6))
            # Imported slznet matches exported model outputs.
            imported, _ = import_slznet(Path(info1["path"]))
            with torch.no_grad():
                a3 = imported(x, ["average_pro"] * x.shape[0])
                a0 = m1(x, ["average_pro"] * x.shape[0])
            for u, v in zip(a0, a3):
                self.assertTrue(torch.allclose(u, v, atol=1e-5))
            # No media files anywhere in the training directory.
            self.assertEqual(list_media_files([td]), [])
        # Metrics are finite and candidate evaluation can consume them.
        val = met1["val_eval"]
        self.assertTrue(all(math.isfinite(v) for v in val.__dict__.values()))

    def test_self_training_rejects_regression_shadow_and_registry(self):
        base = CandidateMetrics(angle_error_deg=1.0, hit_rate=0.6, ttk_ms=500.0,
                                residual_recoil_deg=0.3, trigger_precision=0.8,
                                trigger_recall=0.7)
        good = CandidateMetrics(angle_error_deg=0.8, hit_rate=0.65, ttk_ms=470.0,
                                residual_recoil_deg=0.25, trigger_precision=0.82,
                                trigger_recall=0.72)
        bad = CandidateMetrics(angle_error_deg=1.5, hit_rate=0.6, ttk_ms=500.0,
                               residual_recoil_deg=0.3, trigger_precision=0.8,
                               trigger_recall=0.7)
        self.assertFalse(evaluate_candidate(base, bad, True).accepted)
        self.assertFalse(evaluate_candidate(base, good, False).accepted)
        r_good = evaluate_candidate(base, good, True)
        self.assertTrue(r_good.accepted)
        # Default auto-promote off; requires manual approval.
        self.assertFalse(can_promote(r_good))
        self.assertTrue(can_promote(r_good, manual_approval=True))
        self.assertTrue(can_promote(r_good, auto_promote_enabled=True))
        self.assertFalse(can_promote(evaluate_candidate(base, bad, True), auto_promote_enabled=True))

        samples = [
            ShadowSample(actual=[0.5, 0.0], candidate=[0.4, 0.0], target_visible=True,
                         actual_trigger=True, candidate_trigger=True),
            ShadowSample(actual=[0.2, 0.1], candidate=[0.2, 0.1], target_visible=False,
                         candidate_trigger=True, candidate_sent_input=True),
        ]
        summary = shadow_evaluate(lambda s: s.candidate, samples)
        self.assertEqual(summary.samples, 1)
        self.assertEqual(summary.invalid, 1)
        self.assertTrue(summary.input_sent)
        self.assertAlmostEqual(summary.candidate_angle_error_deg, 0.1, places=5)

        with tempfile.TemporaryDirectory() as td:
            reg = ModelRegistry(Path(td))
            reg.add(RegistryEntry(id="base", version="1", hash="aaaa", safety_passed=True,
                                  candidate=False, active=True))
            reg.add(RegistryEntry(id="cand", version="2", hash="bbbb", safety_passed=True))
            self.assertEqual(reg.active().id, "base")
            self.assertFalse(reg.apply("cand", evaluate_candidate(base, bad, True)))
            self.assertEqual(reg.active().id, "base")
            self.assertTrue(reg.apply("cand", r_good))
            self.assertEqual(reg.active().id, "cand")
            self.assertTrue(reg.rollback())
            self.assertEqual(reg.active().id, "base")
            self.assertTrue(reg.delete("cand"))
            self.assertEqual([e.id for e in reg.entries], ["base"])
            reg2 = ModelRegistry(Path(td))
            self.assertEqual(reg2.active().id, "base")
            self.assertEqual(list(Path(td).rglob("*.part")), [])
            self.assertEqual(list_media_files([Path(td)]), [])


if __name__ == "__main__":
    unittest.main()
