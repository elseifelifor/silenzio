# Silenzio AI trainer (`CS2/Tools/train`)

Optional offline tool (Python 3.10+, PyTorch, NumPy) for section 10 of
`GUI-PLAN2.md`. The C++ overlay build/runtime never imports Python and never
makes network requests.

## Dependencies (not required to build/run the overlay)

- `ffmpeg` in `PATH` — decodes streams through a rawvideo stdout pipe.
- `yt-dlp` (optional) — platform links, stdout/pipe mode only (`-o -`, no cache).
- Python + PyTorch (+ NumPy) — training and `.slznet` export.
- Public user-provided video/playlist/channel links; no DRM/paid/private bypass.

Check status: `python -m train.train --check` from `CS2/Tools`.

## Guarantees

- **No video is written to disk**: resolve → `ffmpeg` rawvideo pipe → bounded
  RAM ring buffer with backpressure → vision extractor / online batches.
- Only compact artifacts under `%LOCALAPPDATA%\Silenzio\Training\`:
  `.slzt` feature shards, `.slzckpt` checkpoints, `.slznet` models, logs and
  `models/registry.json`; writes are atomic (`.part` then `os.replace`).
- Memory-only mode (`IngestConfig.memory_only=True`, `--memory-only`) persists
  no feature shards at all.
- `vision.py` extracts crosshair/enemies/weapon+ammo HUD OCR/muzzle flash/ammo
  drop/hitmarker/killfeed/optical flow and spray history while discarding
  corrupt/blank/ad/menu frames; output 12-float features match
  `Silenzio::Nn::PolicyInput`.
- `dataset.py`: perceptual-hash dedup, deterministic split grouped by
  player/style/video so no group or style crosses train/val/test, unseen-player
  report.
- `model.py`: deterministic seed/threads, imitation deltas + trigger BCE +
  recoil aux loss + FiLM style adapters + reward-weighted offline-RL phase,
  held-out metrics (angle error, hit rate, TTK, residual recoil, trigger P/R),
  checkpoint save/load and `.slznet` export with manifest/hash/dims.
- `self_training.py`: shadow evaluation (never sends input), regression
  rejection, safety-regression gate, default-no-auto-promote, atomic model
  registry with apply / rollback / delete.

## `.slznet` format (matches `CS2/Include/Silenzio/Nn/PolicyNet.h`)

```
SLZNET 1
arch policy_mlp_v1
schema 1
version 1
style average_pro
dims 12 16
metric_<name> <value>        # optional trainer metrics
weights <293 float32 values>
adapter <style_id> <32 values: gamma[16] + beta[16]>   # optional
hash <fnv1a-32 of little-endian float32 weights>
```

The C++ loader validates schema, architecture, dimensions, finite weights and
hash; any mismatch fails closed to the analytic path with a clear message.

## Tests

From `CS2/Tools`: `python -m unittest discover -s train/tests -p "test_*.py"`.
CMake adds `ai_tools_test` to CTest only when Python + PyTorch + NumPy are found.
