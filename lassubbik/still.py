"""«Сохранить кадр»: один кадр ролика в PNG — в полном размере видео и со всем, что попадёт в рендер
(субтитры, маски, рисунки, картинки, водяной знак).

Кадр делает тот же код, что и рендер, поэтому на картинке ровно то, что будет в готовом видео."""
from __future__ import annotations

import os
import tempfile
import uuid

from . import chunks
from .project import Project
from .render import RenderSettings


def frame_window(t: int, fps: float) -> tuple[int, int]:
    """Начало и конец кадра, в который попадает момент t (мс)."""
    index = int(t * fps / 1000.0 + 1e-6)
    return int(round(index * 1000.0 / fps)), int(round((index + 1) * 1000.0 / fps))


def save_frame(report, ffmpeg: str, data: dict, t: int, width: int, height: int, fps: float, path: str) -> str:
    """Фоновая задача: рендерит кадр в момент t и сохраняет его в PNG. Возвращает путь к файлу."""
    import av
    from PySide6.QtGui import QImage

    from .fast_render import fast_render

    report(5, "Готовлю кадр")
    start, end = frame_window(t, fps)
    project = Project()
    project.load_dict(chunks.window_dict(data, start, end, True))
    clip = os.path.join(tempfile.gettempdir(), f"lassubbik-frame-{uuid.uuid4().hex[:8]}.mp4")
    piece = RenderSettings(path=clip, crf=2, use_gpu=False, chunked=False, burn_subs=True)
    piece.video_only, piece.frames, piece.quiet = True, 1, True      # один кадр, почти без сжатия, без звука
    try:
        def inner(p: int, text: str = "") -> None:
            report(5 + p * 85 // 100, text or "Рисую кадр")
        inner.check = report.check
        fast_render(inner, ffmpeg, project, piece, width, height, fps)
        report.check()
        report(92, "Сохраняю")
        with av.open(clip) as container:
            frame = next(container.decode(video=0))
            pixels = frame.to_ndarray(format="rgb24")
        h, w = pixels.shape[:2]
        image = QImage(pixels.tobytes(), w, h, w * 3, QImage.Format.Format_RGB888)
        if not image.save(path, "PNG"):
            raise RuntimeError(f"Не удалось записать файл: {path}")
    finally:
        for leftover in (clip, clip + ".part.mp4"):
            if os.path.exists(leftover):
                try:
                    os.remove(leftover)
                except OSError:
                    pass
    report(100, "Готово")
    return path
