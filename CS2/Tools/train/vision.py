"""Vision feature extractor for video frames (section 10.2).

Turns compact RGB frames (numpy uint8 HxWx3) into finite normalized features:
crosshair, enemies, weapon/ammo HUD/OCR, muzzle flash, hits/killfeed, optical
flow and spray trajectory. Ad/menu/pause/corrupt frames are rejected.

The 12-feature vector matches Silenzio::Nn::PolicyInput in PolicyNet.h so the
trainer and the C++ runtime always agree on layout.
"""

from __future__ import annotations

import math
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Tuple

import numpy as np

FEATURE_DIM = 12

# 5x7 digit glyphs used by the lightweight ammo OCR (synthetic fixtures and
# clean HUD captures; uncertain digits simply produce ammo=None).
_DIGITS: Dict[str, Tuple[str, ...]] = {
    "0": ("01110", "10001", "10001", "10001", "10001", "10001", "01110"),
    "1": ("00100", "01100", "00100", "00100", "00100", "00100", "01110"),
    "2": ("01110", "10001", "00001", "00010", "00100", "01000", "11111"),
    "3": ("11110", "00001", "00001", "01110", "00001", "00001", "11110"),
    "4": ("00010", "00110", "01010", "10010", "11111", "00010", "00010"),
    "5": ("11111", "10000", "11110", "00001", "00001", "10001", "01110"),
    "6": ("00110", "01000", "10000", "11110", "10001", "10001", "01110"),
    "7": ("11111", "00001", "00010", "00100", "01000", "01000", "01000"),
    "8": ("01110", "10001", "10001", "01110", "10001", "10001", "01110"),
    "9": ("01110", "10001", "10001", "01111", "00001", "00010", "01100"),
}


@dataclass
class FrameFeatures:
    valid: bool = False
    discard_reason: str = ""
    features: List[float] = field(default_factory=lambda: [0.0] * FEATURE_DIM)
    # Detection details
    crosshair: bool = False
    crosshair_xy: Tuple[float, float] = (0.5, 0.5)
    enemy_count: int = 0
    enemy_dx: float = 0.0
    enemy_dy: float = 0.0
    enemy_visible: bool = False
    weapon_hud: bool = False
    ammo: Optional[int] = None
    muzzle_flash: bool = False
    flash_intensity: float = 0.0
    fire: bool = False
    hitmarker: bool = False
    killfeed: bool = False
    flow_dx: float = 0.0
    flow_dy: float = 0.0
    flow_mag: float = 0.0
    target_angle_deg: float = 0.0
    target_distance: float = 0.0
    # Training labels (next-frame deltas / trigger / recoil)
    label_aim_dx: float = 0.0
    label_aim_dy: float = 0.0
    label_recoil_dx: float = 0.0
    label_recoil_dy: float = 0.0
    label_trigger: float = 0.0
    spray_index: int = 0
    fps: float = 12.0

    def finite(self) -> bool:
        vals = list(self.features) + [
            self.enemy_dx, self.enemy_dy, self.flow_dx, self.flow_dy,
            self.label_aim_dx, self.label_aim_dy, self.label_trigger,
            self.label_recoil_dx, self.label_recoil_dy,
        ]
        return all(isinstance(v, (int, float)) and math.isfinite(float(v)) for v in vals)


def _rgb(frame: np.ndarray) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    return frame[:, :, 0].astype(np.int16), frame[:, :, 1].astype(np.int16), frame[:, :, 2].astype(np.int16)


def classify_frame(frame: Optional[np.ndarray]) -> str:
    """Returns '' for a usable frame or a discard reason."""
    if frame is None:
        return "corrupt"
    if not isinstance(frame, np.ndarray) or frame.ndim != 3 or frame.shape[2] != 3:
        return "corrupt"
    if frame.dtype != np.uint8:
        return "corrupt"
    if frame.shape[0] < 16 or frame.shape[1] < 16:
        return "corrupt"
    if not np.isfinite(frame.astype(np.float32)).all():
        return "corrupt"
    h, w = frame.shape[:2]
    lum = frame.astype(np.float32).mean(axis=2)
    std = float(lum.std())
    mean = float(lum.mean())
    r, g, b = _rgb(frame)
    if mean < 2.0:
        return "blank_or_pause"
    # Full-screen green/black menu/ad card: dominant saturated green and no
    # crosshair-like structure in the center.
    green_frac = float(((g > 110) & (r < 90) & (b < 90)).mean())
    if green_frac > 0.35:
        return "ad_or_menu"
    # Large flat colored overlays (ads/loading screens).
    dark_frac = float((lum < 8).mean())
    if dark_frac > 0.92:
        return "ad_or_menu"
    if std < 2.0:
        return "blank_or_pause"
    return ""


def detect_crosshair(frame: np.ndarray) -> Tuple[bool, Tuple[float, float]]:
    h, w = frame.shape[:2]
    cx, cy = w // 2, h // 2
    y0, y1 = max(0, cy - 12), min(h, cy + 13)
    x0, x1 = max(0, cx - 12), min(w, cx + 13)
    roi = frame[y0:y1, x0:x1]
    if roi.size == 0:
        return False, (0.5, 0.5)
    r, g, b = _rgb(roi)
    # Bright green crosshair (or pure white thin cross).
    mask = (g > 150) & (r < 160) & (b < 160)
    mask |= (r > 170) & (g > 170) & (b > 170)
    count = int(mask.sum())
    if count < 3:
        return False, (0.5, 0.5)
    ys, xs = np.nonzero(mask)
    px = float(x0 + xs.mean()) / w
    py = float(y0 + ys.mean()) / h
    return True, (px, py)


def _components(mask: np.ndarray, min_area: int = 8, max_components: int = 8) -> List[Tuple[int, int, int, int, int]]:
    """Simple deterministic 4-connected component labels via row runs.
    Returns boxes (x0,y0,x1,y1,area) sorted by area desc then coordinates.
    """
    h, w = mask.shape
    visited = np.zeros((h, w), dtype=bool)
    boxes: List[Tuple[int, int, int, int, int]] = []
    for y in range(h):
        x = 0
        while x < w:
            if not mask[y, x] or visited[y, x]:
                x += 1
                continue
            stack = [(x, y)]
            visited[y, x] = True
            minx = maxx = x
            miny = maxy = y
            area = 0
            while stack:
                px, py = stack.pop()
                area += 1
                if px < minx: minx = px
                if px > maxx: maxx = px
                if py < miny: miny = py
                if py > maxy: maxy = py
                for nx, ny in ((px + 1, py), (px - 1, py), (px, py + 1), (px, py - 1)):
                    if 0 <= nx < w and 0 <= ny < h and mask[ny, nx] and not visited[ny, nx]:
                        visited[ny, nx] = True
                        stack.append((nx, ny))
            if area >= min_area:
                boxes.append((minx, miny, maxx, maxy, area))
    boxes.sort(key=lambda b: (-b[4], b[1], b[0]))
    return boxes[:max_components]


def detect_enemies(frame: np.ndarray) -> List[Tuple[int, int, int, int]]:
    r, g, b = _rgb(frame)
    mask = (r > 150) & (g < 110) & (b < 110) & ((r - g) > 70)
    boxes = _components(mask, min_area=12)
    out = []
    for x0, y0, x1, y1, area in boxes:
        bw, bh = x1 - x0 + 1, y1 - y0 + 1
        if bw >= 3 and bh >= 3:
            out.append((x0, y0, x1, y1))
    return out


def detect_muzzle_flash(frame: np.ndarray) -> Tuple[bool, float]:
    h, w = frame.shape[:2]
    y0, y1 = int(h * 0.18), int(h * 0.85)
    x0, x1 = int(w * 0.20), int(w * 0.80)
    roi = frame[y0:y1, x0:x1]
    if roi.size == 0:
        return False, 0.0
    r, g, b = _rgb(roi)
    mask = (r > 220) & (g > 200) & (b > 110) & (r + g > 470)
    count = int(mask.sum())
    area = max(1, roi.shape[0] * roi.shape[1])
    intensity = min(1.0, count / max(1.0, area * 0.004))
    return count >= 6, float(intensity)


def detect_hitmarker(frame: np.ndarray, crosshair: bool) -> bool:
    if not crosshair:
        return False
    h, w = frame.shape[:2]
    cx, cy = w // 2, h // 2
    y0, y1 = max(0, cy - 14), min(h, cy + 15)
    x0, x1 = max(0, cx - 14), min(w, cx + 15)
    roi = frame[y0:y1, x0:x1]
    r, g, b = _rgb(roi)
    # White pixels away from the exact center (the X arms of a hitmarker).
    white = (r > 190) & (g > 190) & (b > 190)
    cnt = int(white.sum())
    return cnt >= 10


def detect_killfeed(frame: np.ndarray) -> bool:
    h, w = frame.shape[:2]
    roi = frame[0:int(h * 0.25), int(w * 0.60):w]
    if roi.size == 0:
        return False
    r, g, b = _rgb(roi)
    bright = (r > 170) & (g > 70) & (b > 40) & ((r > 190) | (g > 160))
    return int(bright.sum()) >= 18


def _match_digit(glyph: np.ndarray) -> Optional[str]:
    best = None
    best_score = -1
    gh, gw = glyph.shape
    if gh < 5 or gw < 3:
        return None
    for ch, rows in _DIGITS.items():
        tmpl = np.array([[1 if c == "1" else 0 for c in row] for row in rows], dtype=np.uint8)
        # Nearest-neighbor resize template to glyph box.
        ty = np.clip((np.arange(gh) * 7 // max(1, gh)), 0, 6)
        tx = np.clip((np.arange(gw) * 5 // max(1, gw)), 0, 4)
        resized = tmpl[np.ix_(ty, tx)]
        score = float((resized == glyph).mean())
        if score > best_score:
            best_score = score
            best = ch
    return best if best_score >= 0.72 else None


def ocr_ammo(frame: np.ndarray) -> Tuple[int, bool]:
    """Returns (parsed ammo, weapon_hud_present). Region: bottom-right HUD."""
    h, w = frame.shape[:2]
    y0, x0 = int(h * 0.72), int(w * 0.55)
    roi = frame[y0:h, x0:w]
    if roi.size == 0:
        return 0, False
    r, g, b = _rgb(roi)
    white = (r > 185) & (g > 185) & (b > 185)
    present = int(white.sum()) >= 12
    if not present:
        return 0, False
    # Find column runs with white pixels and split into glyphs.
    cols = white.any(axis=0)
    runs: List[Tuple[int, int]] = []
    in_run = False
    start = 0
    for x, on in enumerate(cols):
        if on and not in_run:
            in_run = True
            start = x
        elif not on and in_run:
            in_run = False
            if x - start >= 2:
                runs.append((start, x))
    if in_run:
        runs.append((start, len(cols)))
    # Merge runs that belong to the same digit (gap <= 1).
    merged: List[Tuple[int, int]] = []
    for a, bb in runs:
        if merged and a - merged[-1][1] <= 1:
            merged[-1] = (merged[-1][0], bb)
        else:
            merged.append((a, bb))
    digits: List[str] = []
    for a, bb in merged[-4:]:
        rows = np.nonzero(white[:, a:bb].any(axis=1))[0]
        if rows.size == 0:
            continue
        ry0, ry1 = int(rows[0]), int(rows[-1]) + 1
        if ry1 - ry0 < 5:
            continue
        glyph = white[ry0:ry1, a:bb].astype(np.uint8)
        ch = _match_digit(glyph)
        if ch is not None:
            digits.append(ch)
    if not digits:
        return 0, True
    try:
        return int("".join(digits)), True
    except ValueError:
        return 0, True


def _to_gray(frame: np.ndarray) -> np.ndarray:
    return frame.astype(np.float32).mean(axis=2)


def estimate_optical_flow(prev_gray: Optional[np.ndarray], cur_gray: np.ndarray,
                          max_shift: int = 5) -> Tuple[int, int, float]:
    """Block-matching shift of the image content from prev -> cur.
    Returns integer pixel shift (dx, dy) and normalized magnitude (dx/W, dy/H) via caller.
    """
    if prev_gray is None or prev_gray.shape != cur_gray.shape:
        return 0, 0, 0.0
    h, w = cur_gray.shape
    # Downsample by 2 for speed and robustness.
    p = prev_gray[::2, ::2]
    c = cur_gray[::2, ::2]
    if p.shape[0] < 8 or p.shape[1] < 8:
        return 0, 0, 0.0
    # Search window on central patch.
    ph, pw = p.shape
    margin = max_shift
    y0, y1 = margin, ph - margin
    x0, x1 = margin, pw - margin
    ref = p[y0:y1, x0:x1]
    ref_z = ref - ref.mean()
    ref_norm = float((ref_z * ref_z).sum()) + 1e-6
    best = (0, 0)
    best_score = -1e18
    for dy in range(-max_shift, max_shift + 1):
        for dx in range(-max_shift, max_shift + 1):
            cand = c[y0 + dy:y1 + dy, x0 + dx:x1 + dx]
            cand_z = cand - cand.mean()
            score = float((ref_z * cand_z).sum()) / (ref_norm + float((cand_z * cand_z).sum()) + 1e-6)
            if score > best_score:
                best_score = score
                best = (dx, dy)
    # dx>0 means content moved right in cur relative to prev (search shift +).
    return best[0] * 2, best[1] * 2, float(best_score)


class FeatureExtractor:
    """Stateful extractor: keeps previous frame, ammo and spray history."""

    def __init__(self, width: int = 160, height: int = 90, fps: float = 12.0,
                 fov_deg: float = 90.0) -> None:
        self.width = int(width)
        self.height = int(height)
        self.fps = float(fps)
        self.dt = 1.0 / max(1e-3, self.fps)
        self.fov_deg = float(fov_deg)
        self._prev_gray: Optional[np.ndarray] = None
        self._prev_crosshair: Tuple[float, float] = (0.5, 0.5)
        self._prev_enemy: Optional[Tuple[float, float]] = None
        self._prev_ammo: Optional[int] = None
        self._spray_index = 0
        self._prev_aim_vx = 0.0
        self._prev_aim_vy = 0.0

    def reset(self) -> None:
        self._prev_gray = None
        self._prev_crosshair = (0.5, 0.5)
        self._prev_enemy = None
        self._prev_ammo = None
        self._spray_index = 0
        self._prev_aim_vx = 0.0
        self._prev_aim_vy = 0.0

    def process(self, frame: Optional[np.ndarray]) -> FrameFeatures:
        out = FrameFeatures(fps=self.fps)
        reason = classify_frame(frame)
        if reason:
            out.discard_reason = reason
            return out
        assert frame is not None
        h, w = frame.shape[:2]
        out.crosshair, cxy = detect_crosshair(frame)
        out.crosshair_xy = cxy
        enemies = detect_enemies(frame)
        out.enemy_count = len(enemies)
        if enemies:
            # Prefer the enemy closest to the crosshair.
            def dist(box: Tuple[int, int, int, int]) -> float:
                ex = (box[0] + box[2]) * 0.5 / w
                ey = (box[1] + box[3]) * 0.5 / h
                return (ex - 0.5) ** 2 + (ey - 0.5) ** 2
            bx = min(enemies, key=dist)
            ex = (bx[0] + bx[2]) * 0.5 / w
            ey = (bx[1] + bx[3]) * 0.5 / h
            out.enemy_dx = ex - 0.5
            out.enemy_dy = ey - 0.5
            out.enemy_visible = True
            out.target_angle_deg = 0.0  # filled below with FOV scaling
            out.target_angle_deg = math.hypot(out.enemy_dx, out.enemy_dy) * self.fov_deg
            bw = (bx[2] - bx[0] + 1) / w
            bh = (bx[3] - bx[1] + 1) / h
            out.target_distance = float(max(0.1, min(100.0, 1.0 / max(0.02, (bw + bh) * 0.5))))
        flash, intensity = detect_muzzle_flash(frame)
        out.muzzle_flash = flash
        out.flash_intensity = intensity
        ammo, hud = ocr_ammo(frame)
        out.weapon_hud = hud
        out.ammo = ammo if (hud and ammo > 0) else None
        ammo_drop = (self._prev_ammo is not None and out.ammo is not None and
                     out.ammo < self._prev_ammo)
        out.fire = bool(flash or ammo_drop)
        if out.ammo is not None:
            self._prev_ammo = out.ammo
        elif not hud:
            self._prev_ammo = None
        out.hitmarker = detect_hitmarker(frame, out.crosshair)
        out.killfeed = detect_killfeed(frame)
        gray = _to_gray(frame)
        dx, dy, _score = estimate_optical_flow(self._prev_gray, gray)
        out.flow_dx = float(dx) / float(w)
        out.flow_dy = float(dy) / float(h)
        out.flow_mag = float(math.hypot(out.flow_dx, out.flow_dy))

        # Labels from motion between previous and current frames.
        aim_dx = cxy[0] - self._prev_crosshair[0]
        aim_dy = cxy[1] - self._prev_crosshair[1]
        if abs(aim_dx) < 1e-9 and abs(aim_dy) < 1e-9:
            # Fall back to enemy/background optical flow as aim motion proxy.
            aim_dx = out.flow_dx
            aim_dy = out.flow_dy
        out.label_aim_dx = float(math.tanh(aim_dx * 8.0))
        out.label_aim_dy = float(math.tanh(aim_dy * 8.0))
        out.label_trigger = 1.0 if out.fire else 0.0
        if out.fire:
            out.label_recoil_dx = out.flow_dx
            out.label_recoil_dy = out.flow_dy
            self._spray_index += 1
        else:
            out.label_recoil_dx = 0.0
            out.label_recoil_dy = 0.0
            self._spray_index = 0
        out.spray_index = self._spray_index

        # 12-float runtime-compatible feature vector.
        out.features = [
            float(out.enemy_dx) if out.enemy_visible else 0.0,
            float(out.enemy_dy) if out.enemy_visible else 0.0,
            1.0 if out.enemy_visible else 0.0,
            float(out.target_angle_deg),
            float(out.target_distance),
            float(out.label_recoil_dy),
            float(out.label_recoil_dx),
            float(self._spray_index),
            float(self.dt),
            float(self._prev_aim_vx),
            float(self._prev_aim_vy),
            1.0 if (out.enemy_visible and math.hypot(out.enemy_dx, out.enemy_dy) < 0.06) else 0.0,
        ]
        if not out.finite():
            out.valid = False
            out.discard_reason = "non_finite_features"
            out.features = [0.0] * FEATURE_DIM
            return out
        out.valid = True
        self._prev_gray = gray
        self._prev_crosshair = cxy
        self._prev_enemy = (out.enemy_dx, out.enemy_dy) if out.enemy_visible else None
        self._prev_aim_vx = out.label_aim_dx
        self._prev_aim_vy = out.label_aim_dy
        return out


def draw_digit(canvas: np.ndarray, digit: str, x: int, y: int, color=(255, 255, 255)) -> None:
    """Draws a 5x7 digit glyph into an uint8 RGB canvas (for synthetic fixtures/tests)."""
    rows = _DIGITS[str(digit)]
    h, w = canvas.shape[:2]
    for ry, row in enumerate(rows):
        for rx, c in enumerate(row):
            if c == "1" and 0 <= y + ry < h and 0 <= x + rx < w:
                canvas[y + ry, x + rx] = color
