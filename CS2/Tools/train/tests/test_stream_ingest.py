"""Synthetic streaming ingest tests: HTTP chunks, bounded ring buffer/backpressure,
disconnect handling, zero video/media files in Training and temp (section 10.8)."""

from __future__ import annotations

import http.server
import socketserver
import tempfile
import threading
import time
import unittest
from pathlib import Path

import numpy as np

from train.stream_ingest import (
    FeatureShardWriter,
    HttpChunkStream,
    IngestConfig,
    IngestSession,
    MissingDependencyError,
    RawFrameAssembler,
    RingBuffer,
    StreamError,
    build_ffmpeg_command,
    decoder_plan,
    list_media_files,
    run_chunked_ingest,
    scan_media_clean,
)
from train.vision import FeatureExtractor, draw_digit


def make_frame(idx: int = 0, w: int = 160, h: int = 90) -> np.ndarray:
    f = np.full((h, w, 3), 24, dtype=np.uint8)
    # Background variation so the frame is not blank/pause.
    f[:, :, 0] = (np.arange(w)[None, :] + idx) % 40 + 15
    # Green crosshair at center.
    cy, cx = h // 2, w // 2
    f[cy - 4:cy + 5, cx] = (40, 255, 60)
    f[cy, cx - 4:cx + 5] = (40, 255, 60)
    # Red enemy rectangle moving with idx.
    ex = 100 + (idx % 5) * 2
    f[30:52, ex:ex + 14] = (235, 45, 45)
    # Ammo HUD digits "27".
    draw_digit(f, "2", 112, 74, (255, 255, 255))
    draw_digit(f, "7", 120, 74, (255, 255, 255))
    if idx % 3 == 0:
        # Muzzle flash block.
        f[50:60, 76:88] = (255, 235, 140)
    return f


class _StreamHandler(http.server.BaseHTTPRequestHandler):
    payload = b""
    truncate = False
    chunk_delay = 0.0

    def log_message(self, fmt, *args):  # keep test output quiet
        pass

    def do_GET(self):
        data = self.payload
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        if self.path.startswith("/truncated"):
            try:
                self.wfile.write(data[:len(data) // 3])
                self.wfile.flush()
            except OSError:
                pass
            self.close_connection = True
            return
        step = 8192
        for i in range(0, len(data), step):
            if self.chunk_delay:
                time.sleep(self.chunk_delay)
            try:
                self.wfile.write(data[i:i + step])
                self.wfile.flush()
            except OSError:
                return


class _Server:
    def __init__(self, payload: bytes, delay: float = 0.0):
        handler = type("Handler", (_StreamHandler,), {"payload": payload, "chunk_delay": delay})
        self.httpd = socketserver.ThreadingTCPServer(("127.0.0.1", 0), handler)
        self.httpd.daemon_threads = True
        self.thread = threading.Thread(target=self.httpd.serve_forever, daemon=True)

    @property
    def base(self) -> str:
        return f"http://127.0.0.1:{self.httpd.server_address[1]}"

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *exc):
        self.httpd.shutdown()
        self.httpd.server_close()
        self.thread.join(timeout=2.0)


class StreamIngestTests(unittest.TestCase):
    def test_ring_buffer_bounded_and_backpressure(self):
        ring = RingBuffer(1024)
        self.assertTrue(ring.put(b"a" * 700))
        self.assertEqual(ring.used_bytes(), 700)
        put_done = threading.Event()

        def producer():
            ring.put(b"b" * 600)
            put_done.set()

        t = threading.Thread(target=producer)
        t.start()
        time.sleep(0.08)
        # Full: producer must be blocked/backpressured, never exceeding capacity.
        self.assertFalse(put_done.is_set())
        self.assertLessEqual(ring.used_bytes(), ring.capacity)
        self.assertEqual(ring.peak_bytes, 700)
        first = ring.get(max_bytes=400)
        self.assertEqual(len(first), 400)
        self.assertTrue(put_done.wait(timeout=1.0))
        self.assertLessEqual(ring.peak_bytes, ring.capacity)
        ring.close()
        rest = b""
        while True:
            c = ring.get(timeout=0.5)
            if not c:
                break
            rest += c
        self.assertEqual(len(rest), 900)
        t.join(timeout=1.0)

    def test_synthetic_http_stream_chunks_and_no_media_files(self):
        frames = b"".join(make_frame(i).tobytes() for i in range(6))
        with tempfile.TemporaryDirectory() as td:
            training = Path(td) / "Training"
            temp_dir = Path(td) / "temp"
            temp_dir.mkdir()
            with _Server(frames) as srv:
                chunks = HttpChunkStream(srv.base + "/stream", chunk_size=4096)
                seen_chunks = []
                cfg = IngestConfig(buffer_mb=8, memory_only=True, video_id="synthetic")
                session = IngestSession(cfg, training_dir=training)
                status = session.run_chunks(iter(chunks))
                self.assertEqual(status.state, "done")
                self.assertGreater(status.processed, 0)
                self.assertEqual(len(session.feature_rows), status.processed)
                self.assertGreater(status.bytes_ingested, 0)
                # No video/media fragments in Training or temp after the session.
                self.assertEqual(list_media_files([training, temp_dir]), [])
                self.assertTrue(scan_media_clean(training, temp_dir))
                # No shard files in memory-only mode.
                self.assertFalse((training / "shards").exists() and
                                 any((training / "shards").glob("*.slzt")))
            # Non-memory mode writes only compact .slzt shards atomically.
            training2 = Path(td) / "Training2"
            with _Server(frames) as srv:
                cfg = IngestConfig(buffer_mb=8, memory_only=False, video_id="synth2",
                                   shard_dir=training2 / "shards")
                session = IngestSession(cfg, training_dir=training2)
                session.run_chunks(iter(HttpChunkStream(srv.base + "/stream", chunk_size=2048)))
                shards = list((training2 / "shards").glob("*.slzt"))
                self.assertGreaterEqual(len(shards), 1)
                self.assertEqual(list((training2 / "shards").glob("*.part")), [])
                self.assertEqual(list_media_files([training2]), [])

    def test_disconnect_and_error_cleanup(self):
        frames = b"".join(make_frame(i).tobytes() for i in range(8))
        with tempfile.TemporaryDirectory() as td:
            training = Path(td) / "Training"
            temp_dir = Path(td) / "temp"
            temp_dir.mkdir()
            with _Server(frames) as srv:
                chunks = HttpChunkStream(srv.base + "/truncated", chunk_size=4096)
                cfg = IngestConfig(buffer_mb=8, memory_only=False, video_id="broken",
                                   shard_dir=training / "shards")
                session = IngestSession(cfg, training_dir=training)
                with self.assertRaises(StreamError):
                    session.run_chunks(iter(chunks))
                self.assertEqual(session.status.state, "error")
                # No fragments/media left behind after a failed stream.
                self.assertEqual(list_media_files([training, temp_dir]), [])
                self.assertEqual(list((training / "shards").glob("*.part")), [])
                self.assertEqual(list((training / "shards").glob("*.slzt")), [])

    def test_chunk_ingest_propagates_producer_error(self):
        def bad_chunks():
            yield b"first"
            raise StreamError("network drop")

        got = []
        with self.assertRaises(StreamError):
            run_chunked_ingest(bad_chunks(), 1024, got.append)
        self.assertTrue(got)
        self.assertIn(b"first", got)

    def test_decoder_plan_no_files_and_dependency_errors(self):
        with self.assertRaises(MissingDependencyError):
            decoder_plan("https://example.com/live.m3u8", ffmpeg_path="", ytdlp_path="")
        with self.assertRaises(MissingDependencyError):
            decoder_plan("https://youtube.com/watch?v=abc", ffmpeg_path="ffmpeg", ytdlp_path="")
        with self.assertRaises(StreamError):
            decoder_plan("file:///C:/secret.mp4", ffmpeg_path="ffmpeg", ytdlp_path="")
        url = "https://example.com/public/live.m3u8"
        plan = decoder_plan(url, quality_cap=480, fps=10, ffmpeg_path="ffmpeg", ytdlp_path="")
        self.assertEqual(plan["kind"], "http")
        self.assertFalse(plan["writes_files"])
        cmd = plan["ffmpeg"]
        self.assertEqual(cmd[-1], "pipe:1")
        self.assertIn("rawvideo", cmd)
        self.assertNotIn("-y", cmd)
        joined = " ".join(cmd)
        self.assertNotIn(".mp4", joined)
        self.assertNotIn(".mkv", joined)
        self.assertNotIn(".webm", joined)
        # Platform plan uses yt-dlp stdout (-o -) and ffmpeg stdin pipe.
        plan2 = decoder_plan("https://youtube.com/watch?v=pub", quality_cap=360, fps=12,
                             ffmpeg_path="ffmpeg", ytdlp_path="yt-dlp")
        self.assertEqual(plan2["kind"], "yt-dlp")
        self.assertIn("-", plan2["yt_dlp"])
        self.assertNotIn("--part", plan2["yt_dlp"])
        self.assertIn("pipe:0", plan2["ffmpeg"])
        self.assertEqual(plan2["ffmpeg"][-1], "pipe:1")
        self.assertFalse(plan2["writes_files"])

    def test_raw_frame_assembler_discards_partial_without_disk(self):
        asm = RawFrameAssembler(4, 2, 3)
        chunk = bytes(4 * 2 * 3 + 5)  # one full frame + partial fragment
        got = list(asm.feed(chunk))
        self.assertEqual(len(got), 1)
        self.assertEqual(len(got[0]), 24)
        asm.flush_partial()  # partial frame is dropped, not stored

    def test_shard_writer_atomic_and_no_temp_left(self):
        with tempfile.TemporaryDirectory() as td:
            w = FeatureShardWriter(Path(td), prefix="s", memory_only=False, max_rows=10)
            w.append({"x": [1, 2]})
            w.append({"x": [3, 4]})
            p = w.flush()
            self.assertIsNotNone(p)
            self.assertEqual(p.suffix, ".slzt")
            self.assertEqual(list(Path(td).glob("*.part")), [])
            self.assertEqual(list_media_files([Path(td)]), [])
            mem = FeatureShardWriter(Path(td), prefix="m", memory_only=True)
            mem.append({"x": [1]})
            self.assertIsNone(mem.flush())
            self.assertEqual(list(Path(td).glob("m_*")), [])


if __name__ == "__main__":
    unittest.main()
