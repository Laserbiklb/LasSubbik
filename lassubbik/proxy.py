"""Лёгкие копии больших видео (4K и выше) для окна просмотра.

Плеер показывает уменьшенную копию 720p — перемотка и проигрывание идут плавно. Рендер, слежение, поиск текста
и кадр обложки всегда берут оригинал, так что на готовом видео это никак не сказывается.
"""
from __future__ import annotations

import hashlib
import os

from .paths import APP_DIR

PROXY_DIR = os.path.join(APP_DIR, "cache", "proxy")
PROXY_HEIGHT = 720
BIG_HEIGHT, BIG_WIDTH = 1200, 2100          # копия нужна только видео заметно больше Full HD
_big: dict[str, bool] = {}


_marked: set = set()


def proxy_path(path: str) -> str:
    try:
        st = os.stat(path)
        key = f"{os.path.abspath(path)}|{st.st_size}|{int(st.st_mtime)}"
    except OSError:
        key = os.path.abspath(path)
    return os.path.join(PROXY_DIR, hashlib.sha1(key.encode("utf-8")).hexdigest()[:20] + ".mp4")


def view_path(path: str) -> str:
    """Файл, который показывает плеер: лёгкая копия, если она есть, иначе сам исходник."""
    proxy = proxy_path(path)
    if not os.path.exists(proxy):
        return path
    if proxy not in _marked:                # раз за запуск отмечаем копию как нужную — для автоочистки давних
        _marked.add(proxy)
        from .paths import mark_used
        mark_used(proxy)
    return proxy


def is_big(path: str) -> bool:
    if path not in _big:
        try:
            import av
            with av.open(path) as container:
                stream = container.streams.video[0]
                _big[path] = stream.height > BIG_HEIGHT or stream.width > BIG_WIDTH
        except Exception:  # noqa: BLE001 — не видео или файл не читается
            _big[path] = False
    return _big[path]


def missing(paths: list[str]) -> list[str]:
    # сначала — есть ли уже копия (это быстро); открывать видео, чтобы узнать его размер, нужно только без неё
    return [p for p in dict.fromkeys(paths) if os.path.exists(p) and not os.path.exists(proxy_path(p)) and is_big(p)]


def _duration_ms(path: str) -> int:
    import av
    with av.open(path) as container:
        return int((container.duration or 0) / 1000)


def _with_ffmpeg(report, ffmpeg: str, path: str, tmp: str, label: str) -> None:
    from .fast_render import _log, _run
    duration = _duration_ms(path)
    head = [ffmpeg, "-y", "-hide_banner", "-loglevel", "error", "-nostats", "-progress", "pipe:1"]
    tail = ["-an", "-sn", "-vf", f"scale=-2:{PROXY_HEIGHT}", "-g", "12", "-bf", "0", "-pix_fmt", "yuv420p", "-fps_mode", "passthrough", tmp]
    attempts = [(["-hwaccel", "cuda"], ["-c:v", "h264_nvenc", "-preset", "p1", "-rc", "constqp", "-qp", "24"]),
                ([], ["-c:v", "libx264", "-preset", "ultrafast", "-crf", "21"])]
    error = None
    for before, codec in attempts:
        try:
            _run(report, head + before + ["-i", path] + codec + tail, duration, label)
            return
        except RuntimeError as exc:             # нет видеокарты NVIDIA или драйвер не дал — пробуем процессором
            error = exc
            _log(f"лёгкая копия ({codec[1]}): {exc}")
    raise error


def _with_pyav(report, path: str, tmp: str, label: str) -> None:
    import av
    with av.open(path) as src, av.open(tmp, "w") as dst:
        stream = src.streams.video[0]
        stream.thread_type = "AUTO"
        width = max(2, int(round(stream.width * PROXY_HEIGHT / stream.height / 2)) * 2)
        out = dst.add_stream("libx264", rate=stream.average_rate or 25)
        out.width, out.height, out.pix_fmt = width, PROXY_HEIGHT, "yuv420p"
        out.options = {"preset": "ultrafast", "crf": "21", "g": "12", "bf": "0"}
        out.codec_context.time_base = stream.time_base
        total = float(src.duration or 0) / 1_000_000 or 1.0
        for n, frame in enumerate(src.decode(stream)):
            if n % 15 == 0:
                report(min(99, int((frame.time or 0) / total * 100)), label)
            small = frame.reformat(width, PROXY_HEIGHT, "yuv420p")
            small.pts, small.time_base = frame.pts, stream.time_base
            dst.mux(out.encode(small))
        dst.mux(out.encode(None))


def build_proxies(report, paths: list[str]) -> list[str]:
    """Фоновая задача: делает лёгкие копии для больших видео, у которых их ещё нет."""
    from .fast_render import find_ffmpeg
    todo = missing(paths)
    os.makedirs(PROXY_DIR, exist_ok=True)
    ffmpeg = find_ffmpeg()
    for n, path in enumerate(todo):
        label = f"Лёгкая копия для плавного просмотра · {os.path.basename(path)}"

        def part(percent: int, text: str = "", n=n) -> None:
            report(int((n * 100 + percent) / len(todo)), text or label)

        final = proxy_path(path)
        tmp = final + ".part.mp4"
        try:
            if ffmpeg:
                try:
                    _with_ffmpeg(part, ffmpeg, path, tmp, label)
                except RuntimeError:
                    _with_pyav(part, path, tmp, label)
            else:
                _with_pyav(part, path, tmp, label)
            os.replace(tmp, final)
        finally:
            if os.path.exists(tmp):
                try:
                    os.remove(tmp)
                except OSError:
                    pass
    report(100, "Готово")
    return todo
