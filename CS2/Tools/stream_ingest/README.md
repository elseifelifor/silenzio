# CS2/Tools/stream_ingest

Streaming video ingest pipeline (section 10.2). The implementation lives in
`../train/stream_ingest.py` (together with the vision extractor and trainer);
this directory provides a CLI entry point and documents the guarantees:

- public user-provided URLs only; no DRM/paid/private bypass;
- resolve/direct stream or optional `yt-dlp` stdout/pipe mode;
- decode with `ffmpeg` into a rawvideo stdout pipe;
- bounded RAM ring buffer with backpressure;
- frames go straight to the vision extractor / trainer;
- **no video files are ever written** to Training, temp or program folders;
  only compact `.slzt` feature shards (optional, disabled in memory-only mode),
  checkpoints, `.slznet` models and logs may be stored in
  `%LOCALAPPDATA%\Silenzio\Training\`.

The C++ runtime and build never require Python, PyTorch, ffmpeg or yt-dlp.
Run `python -m train.train --check` from `CS2/Tools` to see dependency status.
