"""Размытие под масками во время проигрывания — в отдельном потоке.

Перевод кадра в картинку и размытие раньше шли в окне программы, и на слабом компьютере окно переставало
успевать: видео дёргалось. Теперь окно только отдаёт кадр помощнику и сразу возвращается к своим делам,
а готовые заплатки приходят сигналом. Пока помощник занят, новые кадры не копятся: берётся только самый свежий.
"""
from __future__ import annotations

import copy
import threading
import traceback

import numpy as np
from PySide6.QtCore import QObject, Qt, Signal
from PySide6.QtGui import QImage

from .masks import preview_patches

LIMIT = 960        # ширина копии кадра: в стороне от окна можно позволить ту же, что и на паузе


def frame_rgb(video_frame, limit: int = LIMIT) -> np.ndarray | None:
    """QVideoFrame → массив RGB шириной не больше limit."""
    if video_frame is None or not video_frame.isValid():
        return None
    image = video_frame.toImage()
    if image.isNull():
        return None
    if image.width() > limit:
        image = image.scaledToWidth(limit, Qt.TransformationMode.FastTransformation)
    image = image.convertToFormat(QImage.Format.Format_RGB888)
    data = np.frombuffer(image.constBits(), dtype=np.uint8).reshape(image.height(), image.bytesPerLine())
    return data[:, : image.width() * 3].reshape(image.height(), image.width(), 3).copy()


class MaskPreview(QObject):
    ready = Signal(object, object, object)      # serial, active, patches

    def __init__(self, parent=None) -> None:
        super().__init__(parent)
        self._cond = threading.Condition()
        self._job = None
        self._serial = 0
        self.busy = False
        threading.Thread(target=self._loop, daemon=True, name="mask-preview").start()

    def request(self, video_frame, active: list, covers: list) -> int:
        """Отдать кадр. active — маски с рамками для слоя; covers — те, под которыми нужно размытие.
        Возвращает номер запроса: ответ с меньшим номером, чем последний показанный, можно не показывать."""
        # маски копируем: пока помощник считает, их могут двигать мышью
        # …но копируем налегке, без ключей: у маски от нейросети их сотни (контур на каждом кадре), и полная копия
        # на каждый кадр видео сама тормозила проигрывание. Помощнику нужны только форма, точки и настройки.
        snapshot = []
        for m, box in covers:
            light = copy.copy(m)
            light.keys = []
            light.points = [list(pt) for pt in m.points]
            snapshot.append((light, list(box)))
        with self._cond:
            self._serial += 1
            self._job = (self._serial, video_frame, active, snapshot)
            self._cond.notify()
            return self._serial

    def _loop(self) -> None:
        while True:
            with self._cond:
                while self._job is None:
                    self._cond.wait()
                job, self._job = self._job, None
                self.busy = True
            serial, video_frame, active, covers = job
            try:
                need_frame = any(m.fill != "color" for m, _b in covers)
                frame = frame_rgb(video_frame) if need_frame else None
                patches = preview_patches(frame, covers)
                self.ready.emit(serial, active, (frame is not None, patches))
            except Exception:  # noqa: BLE001 — один неудачный кадр не должен останавливать помощника
                traceback.print_exc()
            finally:
                with self._cond:
                    self.busy = self._job is not None
