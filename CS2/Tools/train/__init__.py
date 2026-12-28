"""Silenzio offline AI trainer and streaming video ingest (section 10).

This package is an optional external tool: the C++ runtime never imports Python,
PyTorch, ffmpeg or yt-dlp. Video is never written to disk: streams are decoded
through pipes into a bounded RAM ring buffer and only compact feature shards
(.slzt), checkpoints, .slznet models and logs may be persisted.
"""

__all__ = ["stream_ingest", "vision", "dataset", "model", "self_training"]
__version__ = "1.0"
