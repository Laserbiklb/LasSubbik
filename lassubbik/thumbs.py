"""Миниатюры кадров для видеоклипов на таймлайне. Считаются в фоне, по одному файлу за раз."""
from __future__ import annotations

import threading

from PySide6.QtCore import QObject, Signal
from PySide6.QtGui import QImage

from .proxy import view_path

HEIGHT = 44
MAX_COUNT = 90


class Thumbs(QObject):
    ready = Signal()                 # появились новые миниатюры — таймлайн перерисовывается

    def __init__(self) -> None:
        super().__init__()
        self.store: dict[str, dict] = {}     # файл → {"step": мс между кадрами, "images": [QImage | None]}
        self.queue: list[str] = []
        self.lock = threading.Lock()
        self.thread: threading.Thread | None = None

    def get(self, path: str) -> dict | None:
        """Миниатюры файла, если уже есть; иначе ставит файл в очередь и возвращает None."""
        entry = self.store.get(path)
        if entry is None:
            self.store[path] = {"step": 0, "images": []}
            with self.lock:
                self.queue.append(path)
                if self.thread is None or not self.thread.is_alive():
                    self.thread = threading.Thread(target=self._work, daemon=True)
                    self.thread.start()
            return None
        return entry if entry["images"] else None

    def _work(self) -> None:
        while True:
            with self.lock:
                if not self.queue:
                    return
                path = self.queue.pop(0)
            try:
                self._load(path)
            except Exception:  # noqa: BLE001 — нет миниатюр, значит клип останется одноцветным
                pass

    def _load(self, path: str) -> None:
        import av
        with av.open(view_path(path)) as container:       # у 4K берём лёгкую копию: так быстрее
            stream = container.streams.video[0]
            stream.thread_type = "AUTO"
            duration = int((container.duration or 0) / 1000)
            if duration <= 0:
                return
            count = int(max(4, min(MAX_COUNT, duration / 1500)))
            step = duration / count
            width = max(2, int(round(stream.width * HEIGHT / max(1, stream.height) / 2)) * 2)
            entry = self.store[path]
            entry["step"], entry["width"] = step, width
            images: list = [None] * count
            entry["images"] = images
            for k in range(count):
                container.seek(int(k * step * 1000), backward=True)
                frame = next(container.decode(stream), None)
                if frame is None:
                    continue
                rgb = frame.reformat(width, HEIGHT, "rgb24").to_ndarray()
                images[k] = QImage(rgb.tobytes(), width, HEIGHT, width * 3, QImage.Format.Format_RGB888).copy()
                if k % 8 == 7:
                    self.ready.emit()
            self.ready.emit()
