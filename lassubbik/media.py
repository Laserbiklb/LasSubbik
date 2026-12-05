"""Чтение сведений о видеофайлах (длина, размер кадра, FPS)."""
from __future__ import annotations

import os

VIDEO_EXT = (".mp4", ".mov", ".mkv", ".avi", ".webm", ".m4v", ".wmv", ".flv", ".ts")


def is_video(path: str) -> bool:
    return path.lower().endswith(VIDEO_EXT)


def probe_files(report, paths: list[str]) -> list[dict]:
    """Фоновая задача: возвращает список {path, kind, duration, width, height, fps}.

    kind — "video" или "audio" (файл без картинки: музыка, озвучка).
    """
    import av

    out = []
    for i, path in enumerate(paths):
        report(int(i / len(paths) * 100), f"Читаю {os.path.basename(path)}")
        with av.open(path) as container:
            video = next((s for s in container.streams if s.type == "video"), None)
            if video is None and not container.streams.audio:
                raise ValueError(f"В файле {os.path.basename(path)} нет ни видео, ни звука.")
            if video is None:
                if not container.duration:
                    raise ValueError(f"Не удалось определить длину файла {os.path.basename(path)}.")
                out.append({"path": os.path.abspath(path), "kind": "audio", "duration": int(container.duration / 1000),
                            "width": 0, "height": 0, "fps": 0.0})
                continue
            if container.duration:
                duration = int(container.duration / 1000)  # микросекунды → мс
            elif video.duration and video.time_base:
                duration = int(video.duration * video.time_base * 1000)
            else:
                raise ValueError(f"Не удалось определить длину файла {os.path.basename(path)}.")
            rate = video.average_rate or video.guessed_rate
            out.append({
                "path": os.path.abspath(path),
                "kind": "video",
                "duration": duration,
                "width": video.codec_context.width,
                "height": video.codec_context.height,
                "fps": float(rate) if rate else 30.0,
            })
    report(100, "Готово")
    return out
