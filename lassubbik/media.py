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
                "subs": subtitle_streams(container),
            })
    report(100, "Готово")
    return out


TEXT_SUBS = {"subrip": "srt", "srt": "srt", "text": "srt", "ass": "ass", "ssa": "ass", "mov_text": "srt", "webvtt": "srt"}
IMAGE_SUBS = {"hdmv_pgs_subtitle", "dvd_subtitle", "dvb_subtitle", "xsub"}


def subtitle_streams(container) -> list[dict]:
    """Дорожки субтитров внутри файла (как в .mkv и .mp4): номер, формат, язык, название, текстом ли они."""
    out = []
    for s in container.streams:
        if s.type != "subtitle":
            continue
        codec = (s.codec_context.name if s.codec_context else "") or ""
        meta = dict(s.metadata or {})
        out.append({"index": s.index, "codec": codec, "language": meta.get("language", ""),
                    "title": meta.get("title", ""), "text": codec in TEXT_SUBS,
                    "default": bool(getattr(s, "disposition", 0) and "default" in str(s.disposition).lower())})
    return out


def _stamp_srt(ms: int) -> str:
    h, ms = divmod(max(0, int(ms)), 3600000)
    m, ms = divmod(ms, 60000)
    sec, ms = divmod(ms, 1000)
    return f"{h:02d}:{m:02d}:{sec:02d},{ms:03d}"


def _stamp_ass(ms: int) -> str:
    cs = max(0, int(round(ms / 10)))
    h, cs = divmod(cs, 360000)
    m, cs = divmod(cs, 6000)
    sec, cs = divmod(cs, 100)
    return f"{h}:{m:02d}:{sec:02d}.{cs:02d}"


def extract_subs(path: str, index: int) -> tuple[str, str]:
    """Достаёт дорожку субтитров из файла видео: (расширение «srt» или «ass», текст файла)."""
    import av

    with av.open(path) as container:
        stream = container.streams[index]
        codec = stream.codec_context.name
        kind = TEXT_SUBS.get(codec)
        if kind is None:
            raise ValueError("Эти субтитры — картинки, а не текст.")
        tb = float(stream.time_base or 0) or 0.001
        cues = []
        for packet in container.demux(stream):
            if packet.pts is None or packet.size == 0:
                continue
            start = int(packet.pts * tb * 1000)
            dur = int((packet.duration or 0) * tb * 1000)
            data = bytes(packet)
            if codec == "mov_text":                         # в .mp4: 2 байта длины, потом текст
                n = int.from_bytes(data[:2], "big") if len(data) >= 2 else 0
                data = data[2:2 + n]
            cues.append([start, dur, data.decode("utf-8", "replace").rstrip("\x00")])
        cues.sort(key=lambda c: c[0])
        for i, cue in enumerate(cues):                      # без длины — до следующей реплики (но не дольше 7 с)
            if cue[1] <= 0:
                nxt = cues[i + 1][0] if i + 1 < len(cues) else cue[0] + 3000
                cue[1] = max(300, min(7000, nxt - cue[0]))
        if kind == "srt":
            body = "\n".join(f"{i}\n{_stamp_srt(a)} --> {_stamp_srt(a + d)}\n{t.strip()}\n"
                             for i, (a, d, t) in enumerate((c for c in cues if c[2].strip()), 1))
            return "srt", body
        header = bytes(stream.codec_context.extradata or b"").decode("utf-8", "replace").strip()
        if "[Events]" not in header:
            header += "\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text"
        lines = []
        for a, d, t in cues:
            # в .mkv строка ASS хранится без времени: ReadOrder, Layer, Style, Name, MarginL, MarginR, MarginV, Effect, Text
            parts = t.split(",", 8)
            if len(parts) == 9 and parts[0].strip().isdigit():
                rest = parts[1:]
                lines.append(f"Dialogue: {rest[0]},{_stamp_ass(a)},{_stamp_ass(a + d)},{','.join(rest[1:])}")
            elif t.startswith("Dialogue:"):
                lines.append(t)
        return "ass", header + "\n" + "\n".join(lines) + "\n"
