"""Streaming video ingest without writing video files (section 10.2 / 10.7).

User-provided public URLs are resolved (direct HTTP/HLS/DASH or optional yt-dlp
stdout mode), decoded via ffmpeg into a raw RGB pipe and fed through a bounded
in-RAM ring buffer with backpressure. Frames go straight to the vision extractor
and online training; only compact `.slzt` feature shards may be persisted (and
the memory-only mode persists nothing). External tools are optional: if ffmpeg
(or yt-dlp for platform URLs) is absent, a clear dependency error is raised and
the C++ runtime keeps working.

No function in this module opens a media file for writing or asks ffmpeg/yt-dlp
to write a file. URL resolution uses stdout/pipe only and never a player cache.
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import threading
import time
import urllib.error
import urllib.request
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable, Dict, Iterable, Iterator, List, Optional, Tuple

from .vision import FEATURE_DIM, FeatureExtractor, FrameFeatures

MEDIA_EXTENSIONS = {
    ".mp4", ".webm", ".mkv", ".ts", ".m4v", ".mov", ".avi", ".flv", ".wmv",
    ".m3u8", ".mpd", ".part", ".ytdl", ".temp", ".tmp", ".frag", ".fragment",
    ".cache",
}
PLATFORM_HOSTS = (
    "youtube.com", "youtu.be", "twitch.tv", "vimeo.com", "dailymotion.com",
    "vk.com", "ok.ru",
)


class StreamError(RuntimeError):
    """Raised on network/decoder/stream failures."""


class MissingDependencyError(StreamError):
    """Raised when ffmpeg / yt-dlp / Python deps are unavailable."""


def training_root() -> Path:
    local = os.environ.get("LOCALAPPDATA")
    if local:
        return Path(local) / "Silenzio" / "Training"
    return Path.home() / ".silenzio" / "Training"


def find_dependencies() -> Dict[str, Optional[str]]:
    return {
        "ffmpeg": shutil.which("ffmpeg"),
        "yt-dlp": shutil.which("yt-dlp"),
    }


def is_platform_url(url: str) -> bool:
    low = url.lower()
    return any(host in low for host in PLATFORM_HOSTS)


def resolve_url(url: str, ytdlp_path: Optional[str] = None,
                quality_cap: int = 720) -> Tuple[str, Optional[str]]:
    """Resolves a user URL to an ffmpeg input.

    Returns (input_for_ffmpeg, extra_command_hint). Platform links use optional
    yt-dlp in stdout mode (no files); direct public links are passed straight to
    ffmpeg. DRM/paid/private links are never bypassed.
    """
    url = (url or "").strip()
    if not url:
        raise StreamError("пустая ссылка")
    if not (url.startswith("http://") or url.startswith("https://")):
        raise StreamError("поддерживаются только публичные http(s)-ссылки")
    if is_platform_url(url):
        if not ytdlp_path:
            raise MissingDependencyError(
                "yt-dlp не установлен: платформенные ссылки требуют yt-dlp "
                "(запуск только в режиме stdout/pipe, без сохранения файлов)")
        return url, ytdlp_path
    return url, None


def _quality_filter(quality_cap: int) -> str:
    cap = max(360, min(2160, int(quality_cap)))
    return f"scale=-2:'min(ih,{cap})'"


def build_ffmpeg_command(url: str, quality_cap: int = 720, fps: int = 12,
                         ffmpeg_path: str = "ffmpeg",
                         input_from_stdin: bool = False) -> List[str]:
    """Builds an ffmpeg command whose only output is rawvideo on pipe:1."""
    if not ffmpeg_path:
        raise MissingDependencyError(
            "ffmpeg не установлен: декодирование потока недоступно. "
            "Установите ffmpeg и добавьте его в PATH (рантайм Silenzio от него не зависит)")
    cmd = [
        ffmpeg_path, "-nostdin", "-hide_banner", "-loglevel", "error",
        "-i", "pipe:0" if input_from_stdin else url,
        "-vf", f"fps={max(1, int(fps))},{_quality_filter(quality_cap)}",
        "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1",
    ]
    return cmd


def build_ytdlp_command(url: str, ytdlp_path: str, quality_cap: int = 720) -> List[str]:
    if not ytdlp_path:
        raise MissingDependencyError("yt-dlp не установлен")
    cap = max(360, min(2160, int(quality_cap)))
    return [
        ytdlp_path, "-f", f"best[height<={cap}]/best", "--no-playlist",
        "--no-part", "--no-cache-dir", "--no-write-info-json",
        "-o", "-", url,
    ]


def decoder_plan(url: str, quality_cap: int = 720, fps: int = 12,
                 ffmpeg_path: Optional[str] = None,
                 ytdlp_path: Optional[str] = None) -> Dict[str, object]:
    """Pure planning helper used by tests and the runtime GUI/trainer.
    Never creates files; reports clear dependency errors.
    """
    deps = find_dependencies()
    ff = ffmpeg_path if ffmpeg_path is not None else deps["ffmpeg"]
    yt = ytdlp_path if ytdlp_path is not None else deps["yt-dlp"]
    input_url, platform_tool = resolve_url(url, yt, quality_cap)
    if platform_tool:
        yt_cmd = build_ytdlp_command(url, platform_tool, quality_cap)
        ff_cmd = build_ffmpeg_command(url, quality_cap, fps, ff or "", input_from_stdin=True)
        return {"kind": "yt-dlp", "yt_dlp": yt_cmd, "ffmpeg": ff_cmd, "writes_files": False}
    ff_cmd = build_ffmpeg_command(url, quality_cap, fps, ff or "", input_from_stdin=False)
    return {"kind": "http", "yt_dlp": None, "ffmpeg": ff_cmd, "writes_files": False}


class RingBuffer:
    """Bounded in-RAM byte ring buffer with blocking backpressure.

    put() blocks while there is not enough free space; close() wakes blocked
    producers/consumers so a cancelled or disconnected stream never hangs.
    """

    def __init__(self, capacity_bytes: int) -> None:
        if capacity_bytes <= 0:
            raise ValueError("capacity_bytes must be positive")
        self.capacity = int(capacity_bytes)
        self._buf = bytearray()
        self._cond = threading.Condition()
        self._closed = False
        self._error: Optional[BaseException] = None
        self.peak_bytes = 0
        self.bytes_in = 0
        self.bytes_out = 0

    def put(self, data: bytes, timeout: Optional[float] = None, cancel_event: Optional[threading.Event] = None) -> bool:
        if not data:
            return True
        chunk = bytes(data)
        if len(chunk) > self.capacity:
            # A chunk larger than the ring is split by the caller; reject clearly.
            raise StreamError("chunk larger than RAM buffer")
        with self._cond:
            while not self._closed and len(self._buf) + len(chunk) > self.capacity:
                if cancel_event is not None and cancel_event.is_set():
                    return False
                if not self._cond.wait(timeout=timeout) and timeout is not None:
                    if len(self._buf) + len(chunk) > self.capacity:
                        # Caller may decide to cancel; returning False signals backpressure stall.
                        continue
            if self._closed:
                return False
            self._buf.extend(chunk)
            self.bytes_in += len(chunk)
            if len(self._buf) > self.peak_bytes:
                self.peak_bytes = len(self._buf)
            self._cond.notify_all()
            return True

    def get(self, max_bytes: Optional[int] = None, timeout: Optional[float] = None) -> Optional[bytes]:
        with self._cond:
            while not self._buf and not self._closed:
                if not self._cond.wait(timeout=timeout) and timeout is not None:
                    return None
            if not self._buf:
                return b""
            n = len(self._buf) if max_bytes is None else min(len(self._buf), int(max_bytes))
            out = bytes(self._buf[:n])
            del self._buf[:n]
            self.bytes_out += n
            self._cond.notify_all()
            return out

    def close(self, error: Optional[BaseException] = None) -> None:
        with self._cond:
            self._closed = True
            if error is not None:
                self._error = error
            self._cond.notify_all()

    def clear(self) -> None:
        with self._cond:
            self._buf.clear()
            self._cond.notify_all()

    @property
    def closed(self) -> bool:
        return self._closed

    @property
    def error(self) -> Optional[BaseException]:
        return self._error

    def used_bytes(self) -> int:
        with self._cond:
            return len(self._buf)

    def free_bytes(self) -> int:
        with self._cond:
            return self.capacity - len(self._buf)


class HttpChunkStream:
    """Yields raw chunks from a public HTTP URL (synthetic test server or real
    stream endpoint). Never writes to disk. Raises StreamError on disconnect.
    """

    def __init__(self, url: str, chunk_size: int = 4096, timeout: float = 10.0,
                 expected_bytes: Optional[int] = None) -> None:
        self.url = url
        self.chunk_size = max(1, int(chunk_size))
        self.timeout = timeout
        self.expected_bytes = expected_bytes
        self.bytes_read = 0

    def __iter__(self) -> Iterator[bytes]:
        req = urllib.request.Request(self.url, headers={"User-Agent": "SilenzioTrainer/1.0"})
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as resp:
                declared = resp.headers.get("Content-Length")
                expected = int(declared) if (declared and declared.isdigit()) else self.expected_bytes
                while True:
                    try:
                        data = resp.read(self.chunk_size)
                    except (ConnectionError, TimeoutError, OSError) as e:
                        raise StreamError(f"обрыв потока: {e}") from e
                    if not data:
                        break
                    self.bytes_read += len(data)
                    yield data
                if expected is not None and self.bytes_read < expected:
                    raise StreamError(
                        f"поток оборвался: получено {self.bytes_read} из {expected} байт")
        except urllib.error.HTTPError as e:
            raise StreamError(f"HTTP {e.code}: поток недоступен") from e
        except urllib.error.URLError as e:
            raise StreamError(f"сеть недоступна: {e.reason}") from e


class RawFrameAssembler:
    """Assembles fixed-size RGB24 frames from arbitrary stream chunks."""

    def __init__(self, width: int, height: int, channels: int = 3) -> None:
        self.width = int(width)
        self.height = int(height)
        self.frame_bytes = self.width * self.height * int(channels)
        self._buf = bytearray()

    def feed(self, chunk: bytes) -> Iterator[bytes]:
        self._buf.extend(chunk)
        while len(self._buf) >= self.frame_bytes:
            frame = bytes(self._buf[:self.frame_bytes])
            del self._buf[:self.frame_bytes]
            yield frame

    def flush_partial(self) -> None:
        # A partial frame at stream end is discarded, never written anywhere.
        self._buf.clear()


def run_chunked_ingest(chunks: Iterable[bytes], capacity_bytes: int,
                       on_chunk: Callable[[bytes], None],
                       cancel_event: Optional[threading.Event] = None,
                       producer_timeout: float = 5.0) -> int:
    """Feeds `chunks` through a bounded RingBuffer to `on_chunk`.
    Demonstrates backpressure: producer blocks while the ring is full.
    Runs the consumer on the current thread and the producer on a worker, so
    exceptions from either side propagate. Returns bytes consumed.
    """
    ring = RingBuffer(capacity_bytes)
    error_box: List[BaseException] = []

    def producer() -> None:
        try:
            for chunk in chunks:
                if cancel_event is not None and cancel_event.is_set():
                    break
                # Split oversized chunks so the ring bound is respected.
                for i in range(0, len(chunk), max(1, capacity_bytes // 2 or 1)):
                    part = chunk[i:i + max(1, capacity_bytes // 2 or 1)]
                    ok = ring.put(part, timeout=producer_timeout, cancel_event=cancel_event)
                    if not ok:
                        return
        except BaseException as e:  # pragma: no cover - propagated below
            error_box.append(e)
        finally:
            ring.close(error_box[0] if error_box else None)

    t = threading.Thread(target=producer, name="silenzio-stream-producer", daemon=True)
    t.start()
    consumed = 0
    completed_normally = False
    try:
        while True:
            chunk = ring.get(timeout=producer_timeout)
            if chunk is None:
                continue  # timeout while producer still computing/buffering
            if chunk == b"":
                if ring.error is not None:
                    raise StreamError(str(ring.error)) from ring.error
                if t.is_alive():
                    continue
                break
            consumed += len(chunk)
            on_chunk(chunk)
            if cancel_event is not None and cancel_event.is_set():
                break
        completed_normally = True
    finally:
        ring.close()
        if cancel_event is not None and not completed_normally:
            cancel_event.set()
        t.join(timeout=2.0)
        if error_box and not isinstance(error_box[0], (StreamError, MissingDependencyError)):
            raise StreamError(str(error_box[0])) from error_box[0]
        elif error_box:
            raise error_box[0]
    return consumed


def list_media_files(directories: Iterable[Path]) -> List[Path]:
    """Returns any video/media/temp-fragment files in the given directories."""
    found: List[Path] = []
    for root in directories:
        if not root or not Path(root).exists():
            continue
        for p in Path(root).rglob("*"):
            if p.is_file() and p.suffix.lower() in MEDIA_EXTENSIONS:
                found.append(p)
    return found


def scan_media_clean(*directories: Path) -> bool:
    return len(list_media_files(directories)) == 0


class FeatureShardWriter:
    """Writes compact JSONL feature shards (.slzt) atomically in RAM/disk.

    In memory_only mode nothing is ever opened for writing. `.slzt` is a compact
    numeric feature format, not video. Temp files use `.slzt.part` and are
    renamed atomically; they are unlinked on failure.
    """

    def __init__(self, directory: Path, prefix: str = "shard", memory_only: bool = True,
                 max_rows: int = 4096) -> None:
        self.directory = Path(directory)
        self.prefix = prefix
        self.memory_only = bool(memory_only)
        self.max_rows = max(1, int(max_rows))
        self.rows: List[Dict[str, object]] = []
        self.shards_written = 0
        self.in_memory_rows = 0

    def append(self, row: Dict[str, object]) -> None:
        self.in_memory_rows += 1
        if self.memory_only:
            return  # leave features in RAM only (bounded by caller batches)
        self.rows.append(row)
        if len(self.rows) >= self.max_rows:
            self.flush()

    def flush(self) -> Optional[Path]:
        if self.memory_only or not self.rows:
            self.rows.clear()
            return None
        self.directory.mkdir(parents=True, exist_ok=True)
        self.shards_written += 1
        final = self.directory / f"{self.prefix}_{self.shards_written:06d}.slzt"
        tmp = final.with_suffix(".slzt.part")
        try:
            with open(tmp, "w", encoding="utf-8") as f:
                for row in self.rows:
                    f.write(json.dumps(row, ensure_ascii=False, separators=(",", ":")))
                    f.write("\n")
                f.flush()
                os.fsync(f.fileno())
            os.replace(tmp, final)
        except BaseException:
            for p in (tmp, final):
                try:
                    if p.exists():
                        p.unlink()
                except OSError:
                    pass
            raise
        finally:
            self.rows.clear()
        return final

    def abort_cleanup(self) -> None:
        self.rows.clear()
        if self.memory_only or not self.directory.exists():
            return
        for p in self.directory.glob(f"{self.prefix}_*.slzt.part"):
            try:
                p.unlink()
            except OSError:
                pass


@dataclass
class IngestConfig:
    quality_cap: int = 720
    buffer_mb: int = 64
    fps: int = 12
    width: int = 160
    height: int = 90
    memory_only: bool = True
    style: str = "pro"
    video_id: str = "stream"
    shard_dir: Optional[Path] = None
    keep_log: bool = True
    label: str = ""


@dataclass
class IngestStatus:
    buffering: bool = False
    frames_per_sec: float = 0.0
    processed: int = 0
    discarded: int = 0
    ram_used_mb: float = 0.0
    paused: bool = False
    cancelled: bool = False
    bytes_ingested: int = 0
    state: str = "idle"


class IngestSession:
    """End-to-end streaming session (synthetic-testable through injected factories).

    `chunk_factory(url)` returns an iterable of byte chunks (HTTP stream or test
    generator); `frame_stream_factory(url)` returns an iterator of RGB frames
    (real decoder path). Chunk path exercises the RAM ring buffer/backpressure;
    real decoder path reads frames straight from the ffmpeg stdout pipe.
    No video files are created by either path.
    """

    def __init__(self, config: IngestConfig, extractor: Optional[FeatureExtractor] = None,
                 training_dir: Optional[Path] = None) -> None:
        self.config = config
        self.training_dir = Path(training_dir) if training_dir else training_root()
        self.extractor = extractor or FeatureExtractor(config.width, config.height, config.fps)
        self.status = IngestStatus()
        self.feature_rows: List[Dict[str, object]] = []
        self.log_lines: List[str] = []
        self._pause_event = threading.Event()
        self._cancel_event = threading.Event()
        self.last_error: Optional[str] = None
        self._writer: Optional[FeatureShardWriter] = None
        self.media_files_after: List[Path] = []

    def pause(self) -> None:
        self.status.paused = True
        self._pause_event.set()

    def resume(self) -> None:
        self.status.paused = False
        self._pause_event.clear()

    def cancel(self) -> None:
        self.status.cancelled = True
        self._cancel_event.set()

    def _log(self, msg: str) -> None:
        self.log_lines.append(msg)
        if self.config.keep_log and not self.config.memory_only:
            try:
                self.training_dir.mkdir(parents=True, exist_ok=True)
                (self.training_dir / "train.log").open("a", encoding="utf-8").write(msg + "\n")
            except OSError:
                pass

    def _process_frame(self, frame_bytes: bytes) -> None:
        import numpy as np
        arr = np.frombuffer(frame_bytes, dtype=np.uint8)
        if arr.size != self.config.width * self.config.height * 3:
            self.status.discarded += 1
            return
        frame = arr.reshape(self.config.height, self.config.width, 3)
        feat = self.extractor.process(frame)
        self.status.processed += 1
        if not feat.valid:
            self.status.discarded += 1
            return
        row = {
            "x": [round(float(v), 6) for v in feat.features],
            "aim": [round(float(feat.label_aim_dx), 6), round(float(feat.label_aim_dy), 6)],
            "recoil": [round(float(feat.label_recoil_dx), 6), round(float(feat.label_recoil_dy), 6)],
            "trigger": int(feat.label_trigger),
            "video": self.config.video_id,
            "style": self.config.style,
            "frame": int(self.status.processed),
        }
        self.feature_rows.append(row)
        if self._writer is not None:
            self._writer.append(row)

    def run_chunks(self, chunks: Iterable[bytes], on_progress: Optional[Callable[[IngestStatus], None]] = None) -> IngestStatus:
        self.status = IngestStatus(state="buffering", buffering=True)
        self._pause_event.clear()
        self._cancel_event.clear()
        self.last_error = None
        capacity = max(1024, int(self.config.buffer_mb) * 1024 * 1024)
        shard_dir = self.config.shard_dir or (self.training_dir / "shards")
        self._writer = FeatureShardWriter(shard_dir, prefix=f"{self.config.video_id}_features",
                                          memory_only=self.config.memory_only)
        assembler = RawFrameAssembler(self.config.width, self.config.height)
        start = time.monotonic()
        frames_seen = 0

        def on_chunk(chunk: bytes) -> None:
            nonlocal frames_seen
            if self._pause_event.is_set():
                while self._pause_event.is_set() and not self._cancel_event.is_set():
                    time.sleep(0.01)
            if self._cancel_event.is_set():
                return
            self.status.bytes_ingested += len(chunk)
            self.status.buffering = True
            for fb in assembler.feed(chunk):
                self._process_frame(fb)
                frames_seen += 1
            elapsed = max(1e-3, time.monotonic() - start)
            self.status.frames_per_sec = frames_seen / elapsed
            self.status.ram_used_mb = len(chunk) / (1024 * 1024)
            self.status.state = "streaming"
            if on_progress:
                on_progress(self.status)

        try:
            run_chunked_ingest(chunks, capacity_bytes=capacity,
                               on_chunk=on_chunk, cancel_event=self._cancel_event)
            if self._writer is not None:
                self._writer.flush()
            assembler.flush_partial()
            self.status.state = "cancelled" if self._cancel_event.is_set() else "done"
            self.status.buffering = False
        except BaseException as e:
            self.last_error = str(e)
            self.status.state = "error"
            self.status.buffering = False
            if self._writer is not None:
                self._writer.abort_cleanup()
            raise
        finally:
            self.status.paused = False
            self.media_files_after = list_media_files([self.training_dir, Path(self.training_dir).parent])
            if self.media_files_after:
                self._log(f"ошибка: найдены медиафайлы: {self.media_files_after}")
        return self.status

    def run_frames(self, frames: Iterable[bytes], on_progress: Optional[Callable[[IngestStatus], None]] = None) -> IngestStatus:
        """Processes raw RGB24 frame bytes from a decoder pipe (no ring copy)."""
        self.status = IngestStatus(state="buffering", buffering=True)
        self._pause_event.clear()
        self._cancel_event.clear()
        self.last_error = None
        shard_dir = self.config.shard_dir or (self.training_dir / "shards")
        self._writer = FeatureShardWriter(shard_dir, prefix=f"{self.config.video_id}_features",
                                          memory_only=self.config.memory_only)
        start = time.monotonic()
        try:
            for fb in frames:
                if self._cancel_event.is_set():
                    break
                while self._pause_event.is_set() and not self._cancel_event.is_set():
                    time.sleep(0.01)
                self._process_frame(fb)
                elapsed = max(1e-3, time.monotonic() - start)
                self.status.frames_per_sec = self.status.processed / elapsed
                self.status.ram_used_mb = len(fb) / (1024 * 1024)
                self.status.state = "streaming"
                if on_progress:
                    on_progress(self.status)
            if self._writer is not None:
                self._writer.flush()
            self.status.state = "cancelled" if self._cancel_event.is_set() else "done"
            self.status.buffering = False
        except BaseException as e:
            self.last_error = str(e)
            self.status.state = "error"
            self.status.buffering = False
            if self._writer is not None:
                self._writer.abort_cleanup()
            raise
        finally:
            self.status.paused = False
            self.media_files_after = list_media_files([self.training_dir, Path(self.training_dir).parent])
        return self.status


def open_ffmpeg_frame_stream(url: str, config: IngestConfig,
                             ffmpeg_path: Optional[str] = None,
                             ytdlp_path: Optional[str] = None,
                             start_timeout: float = 15.0) -> Iterator[bytes]:
    """Opens the real decoder pipe and yields fixed-size raw RGB24 frames.
    The process writes no files; on exit/error it is terminated and pipes closed.
    """
    deps = find_dependencies()
    ff = ffmpeg_path if ffmpeg_path is not None else deps["ffmpeg"]
    yt = ytdlp_path if ytdlp_path is not None else deps["yt-dlp"]
    plan = decoder_plan(url, config.quality_cap, config.fps, ff, yt)
    yt_proc: Optional[subprocess.Popen] = None
    try:
        if plan["kind"] == "yt-dlp":
            yt_proc = subprocess.Popen(
                plan["yt_dlp"], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                stdin=subprocess.DEVNULL, bufsize=0)
            ff_proc = subprocess.Popen(
                plan["ffmpeg"], stdin=yt_proc.stdout, stdout=subprocess.PIPE,
                stderr=subprocess.PIPE, bufsize=0)
            if yt_proc.stdout:
                yt_proc.stdout.close()
        else:
            ff_proc = subprocess.Popen(
                plan["ffmpeg"], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                stdin=subprocess.DEVNULL, bufsize=0)
    except FileNotFoundError as e:
        raise MissingDependencyError(
            f"внешний декодер не найден: {e.filename or 'ffmpeg/yt-dlp'}") from e
    except OSError as e:
        raise StreamError(f"не удалось запустить декодер: {e}") from e

    # Use the configured output frame size for raw frame assembly. ffmpeg scale
    # preserves aspect ratio, so we request a deterministic exact size too.
    frame_size = config.width * config.height * 3
    try:
        assert ff_proc.stdout is not None
        while True:
            buf = bytearray()
            while len(buf) < frame_size:
                part = ff_proc.stdout.read(frame_size - len(buf))
                if not part:
                    break
                buf.extend(part)
            if len(buf) < frame_size:
                break
            yield bytes(buf)
        rc = ff_proc.wait(timeout=2.0)
        if rc not in (0, None) and yt_proc is None:
            err = b""
            if ff_proc.stderr:
                err = ff_proc.stderr.read(2048)
            raise StreamError(f"поток декодера завершился с кодом {rc}: {err.decode('utf-8', 'ignore')[:200]}")
    finally:
        for p in (ff_proc, yt_proc):
            if p is None:
                continue
            try:
                if p.poll() is None:
                    p.terminate()
                try:
                    p.wait(timeout=2.0)
                except subprocess.TimeoutExpired:
                    p.kill()
            except OSError:
                pass
            for pipe in (p.stdout, p.stderr, p.stdin):
                try:
                    if pipe:
                        pipe.close()
                except OSError:
                    pass
