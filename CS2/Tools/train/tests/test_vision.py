"""Vision extractor tests on synthetic frames/fixtures (section 10.8)."""

from __future__ import annotations

import math
import unittest

import numpy as np

from train.vision import (
    FEATURE_DIM,
    FeatureExtractor,
    classify_frame,
    detect_crosshair,
    detect_enemies,
    detect_hitmarker,
    detect_killfeed,
    detect_muzzle_flash,
    draw_digit,
    estimate_optical_flow,
    ocr_ammo,
)


def base_frame(w: int = 160, h: int = 90) -> np.ndarray:
    f = np.full((h, w, 3), 26, dtype=np.uint8)
    # Add a gradient so frame is not blank.
    f[:, :, 1] = (np.arange(w)[None, :] % 30 + 20).astype(np.uint8)
    cy, cx = h // 2, w // 2
    f[cy - 4:cy + 5, cx] = (40, 255, 60)
    f[cy, cx - 4:cx + 5] = (40, 255, 60)
    return f


class VisionTests(unittest.TestCase):
    def test_detects_crosshair_enemy_flash_hud_ammo(self):
        f = base_frame()
        f[20:44, 108:126] = (235, 45, 45)  # red enemy right of center
        f[48:58, 76:88] = (255, 238, 140)  # muzzle flash
        draw_digit(f, "2", 112, 74, (255, 255, 255))
        draw_digit(f, "7", 120, 74, (255, 255, 255))
        self.assertEqual(classify_frame(f), "")
        cross, (cx, cy) = detect_crosshair(f)
        self.assertTrue(cross)
        self.assertAlmostEqual(cx, 0.5, delta=0.05)
        enemies = detect_enemies(f)
        self.assertGreaterEqual(len(enemies), 1)
        flash, intensity = detect_muzzle_flash(f)
        self.assertTrue(flash)
        self.assertGreater(intensity, 0.0)
        ammo, hud = ocr_ammo(f)
        self.assertTrue(hud)
        self.assertEqual(ammo, 27)
        ext = FeatureExtractor(width=160, height=90, fps=12)
        feat = ext.process(f)
        self.assertTrue(feat.valid, feat.discard_reason)
        self.assertTrue(feat.crosshair)
        self.assertGreaterEqual(feat.enemy_count, 1)
        self.assertTrue(feat.enemy_visible)
        self.assertGreater(feat.enemy_dx, 0.0)
        self.assertTrue(feat.muzzle_flash)
        self.assertTrue(feat.fire)
        self.assertTrue(feat.weapon_hud)
        self.assertEqual(feat.ammo, 27)
        self.assertEqual(len(feat.features), FEATURE_DIM)
        self.assertTrue(feat.finite())
        self.assertTrue(all(math.isfinite(v) for v in feat.features))
        self.assertEqual(feat.label_trigger, 1.0)

    def test_motion_labels_and_optical_flow(self):
        f1 = base_frame()
        f2 = base_frame()
        # Shift a bright block right by 4 px between frames.
        f1[20:30, 40:48] = (240, 240, 240)
        f2[20:30, 44:52] = (240, 240, 240)
        ext = FeatureExtractor(width=160, height=90, fps=12)
        a = ext.process(f1)
        b = ext.process(f2)
        self.assertTrue(a.valid and b.valid)
        self.assertGreater(b.flow_dx, 0.0)
        self.assertGreater(b.flow_mag, 0.0)
        self.assertTrue(math.isfinite(b.label_aim_dx) and math.isfinite(b.label_aim_dy))
        g1 = f1.astype(np.float32).mean(axis=2)
        g2 = f2.astype(np.float32).mean(axis=2)
        dx, dy, _ = estimate_optical_flow(g1, g2)
        self.assertGreater(dx, 0)
        # Moving enemy changes target dx label deterministically.
        e1 = base_frame(); e1[20:44, 80:96] = (235, 45, 45)
        e2 = base_frame(); e2[20:44, 100:116] = (235, 45, 45)
        ext.reset()
        p1 = ext.process(e1)
        p2 = ext.process(e2)
        self.assertTrue(p1.valid and p2.valid)
        self.assertGreater(p2.enemy_dx, p1.enemy_dx)

    def test_discards_corrupt_blank_ad_menu(self):
        self.assertEqual(classify_frame(None), "corrupt")
        self.assertEqual(classify_frame(np.zeros((4, 4, 3), dtype=np.uint8)), "corrupt")
        blank = np.zeros((90, 160, 3), dtype=np.uint8)
        self.assertEqual(classify_frame(blank), "blank_or_pause")
        green = np.zeros((90, 160, 3), dtype=np.uint8)
        green[:, :, 1] = 180
        self.assertEqual(classify_frame(green), "ad_or_menu")
        ext = FeatureExtractor()
        bad = ext.process(None)
        self.assertFalse(bad.valid)
        self.assertEqual(bad.discard_reason, "corrupt")
        self.assertTrue(all(v == 0.0 for v in bad.features))
        self.assertTrue(bad.finite())

    def test_hitmarker_killfeed_and_ocr_variants(self):
        f = base_frame()
        # White X arms near center.
        cy, cx = 45, 80
        for k in range(5):
            f[cy - 8 + k, cx - 8 + k] = (255, 255, 255)
            f[cy - 8 + k, cx + 8 - k] = (255, 255, 255)
        self.assertTrue(detect_hitmarker(f, True))
        self.assertFalse(detect_hitmarker(f, False))
        # Killfeed top-right bright pixels.
        f[2:14, 120:150] = (240, 120, 60)
        self.assertTrue(detect_killfeed(f))
        # OCR other digits.
        f2 = base_frame()
        draw_digit(f2, "9", 112, 74)
        draw_digit(f2, "0", 120, 74)
        ammo, hud = ocr_ammo(f2)
        self.assertTrue(hud)
        self.assertEqual(ammo, 90)

    def test_no_nan_across_varied_frames(self):
        rng = np.random.default_rng(7)
        ext = FeatureExtractor()
        for _ in range(10):
            f = rng.integers(0, 256, size=(90, 160, 3), dtype=np.uint8)
            feat = ext.process(f)
            self.assertTrue(feat.finite())
            if feat.valid:
                self.assertEqual(len(feat.features), FEATURE_DIM)


if __name__ == "__main__":
    unittest.main()
