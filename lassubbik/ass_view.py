"""Слой окна просмотра для режима ASS: субтитры рисует libass — с любыми тегами, как в плеерах.

Строку можно взять мышью и перетащить (это \\pos), двойной щелчок — правка текста. Рамка показывает строку,
которую сейчас двигают или которая выбрана на таймлайне.
"""
from __future__ import annotations

import hashlib

import numpy as np
from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QImage, QPainter, QPen
from PySide6.QtWidgets import QGraphicsItem

from . import ass_mode, libass


class AssLayer(QGraphicsItem):
    def __init__(self, project) -> None:
        super().__init__()
        self.project = project
        self.t = 0
        self.selected_id: str | None = None
        self.error = ""
        self._renderer: libass.AssRenderer | None = None
        self._probe: libass.AssRenderer | None = None       # отдельный — для поиска строки под мышью
        self._script_key = ""
        self._image: tuple | None = None                     # (ключ кадра, QImage, место на сцене)
        self._drag: dict | None = None
        self.on_press = self.on_move = self.on_release = self.on_double = None
        self.setAcceptedMouseButtons(Qt.MouseButton.LeftButton)
        self.setAcceptHoverEvents(True)

    # ---------- скрипт ----------
    def renderer(self) -> libass.AssRenderer | None:
        if self._renderer is None:
            ok, why = libass.available()
            if not ok:
                self.error = why
                return None
            try:
                self._renderer = libass.AssRenderer()
            except RuntimeError as exc:
                self.error = str(exc)
                return None
        return self._renderer

    def refresh(self) -> None:
        """Проект изменился: пересобираем скрипт (если он правда другой) и перерисовываем."""
        if self.project.subs_mode != "ass":
            self.setVisible(False)
            return
        self.setVisible(True)
        r = self.renderer()
        if r is None:
            self.update()
            return
        script = ass_mode.build_script(self.project)
        key = hashlib.md5(script.encode("utf-8")).hexdigest()
        if key != self._script_key:
            self._script_key = key
            r.set_script(script)
            self._image = None
        self.update()

    def set_time(self, t: int) -> None:
        if t != self.t:
            self.t = t
            self.update()

    # ---------- рисование ----------
    def boundingRect(self) -> QRectF:
        return QRectF(0, 0, self.project.width, self.project.height)

    def paint(self, painter: QPainter, _option, _widget=None) -> None:
        r = self.renderer()
        if r is None:
            return
        device = painter.device()
        ratio = device.devicePixelRatioF() if device is not None else 1.0
        zoom = abs(painter.deviceTransform().m11()) * ratio
        zoom = max(0.1, min(2.0, zoom))
        w, h = max(16, round(self.project.width * zoom)), max(16, round(self.project.height * zoom))
        key = (self._script_key, self.t, w, h)
        if self._image is None or self._image[0] != key:
            res = r.render(self.t, w, h, (self.project.width, self.project.height))
            image, place = None, QRectF()
            if res is not None:
                arr, x, y = res
                arr = np.ascontiguousarray(arr)
                image = QImage(arr.data, arr.shape[1], arr.shape[0], arr.shape[1] * 4,
                               QImage.Format.Format_ARGB32_Premultiplied).copy()
                place = QRectF(x / zoom, y / zoom, arr.shape[1] / zoom, arr.shape[0] / zoom)
            self._image = (key, image, place)
        _key, image, place = self._image
        if image is not None:
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
            painter.drawImage(place, image)
            painter.restore()
        box = self._box_of(self.selected_id)
        if box is not None and not box.isEmpty():
            painter.save()
            unit = self.project.height / 1080.0
            painter.setPen(QPen(QColor("#5b8be0"), 2 * unit, Qt.PenStyle.DashLine))
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.drawRect(box.adjusted(-6 * unit, -6 * unit, 6 * unit, 6 * unit))
            painter.restore()

    # ---------- где какая строка ----------
    def _probe_renderer(self) -> libass.AssRenderer | None:
        if self._probe is None and libass.available()[0]:
            self._probe = libass.AssRenderer()
        return self._probe

    def _box_of(self, sub_id: str | None) -> QRectF | None:
        """Где на кадре строка sub_id в текущий момент (рисуем её одну в уменьшенном виде)."""
        if not sub_id:
            return None
        found = self.project.find(sub_id)
        if not found or not found[1].ass or not (found[1].start <= self.t < found[1].end):
            return None
        cache = getattr(self, "_box_cache", None)
        key = (self._script_key, self.t, sub_id)
        if cache and cache[0] == key:
            return cache[1]
        probe = self._probe_renderer()
        if probe is None:
            return None
        probe.set_script(ass_mode.build_script(self.project, [(0, found[1])]))
        scale = 0.5
        w, h = max(16, round(self.project.width * scale)), max(16, round(self.project.height * scale))
        res = probe.render(self.t, w, h, (self.project.width, self.project.height))
        box = None
        if res is not None:
            arr, x, y = res
            ys, xs = np.nonzero(arr[..., 3] > 8)
            if len(xs):
                box = QRectF((x + xs.min()) / scale, (y + ys.min()) / scale,
                             (xs.max() - xs.min() + 1) / scale, (ys.max() - ys.min() + 1) / scale)
        self._box_cache = (key, box)
        return box

    def sub_at(self, pos: QPointF):
        """Верхняя строка под точкой pos (сцена) в текущий момент."""
        subs = [s for s in self.project.subs_at(self.t) if s.ass is not None and not self.project.is_locked(s.id)]
        pad = 10 * self.project.height / 1080.0
        for sub in subs:                              # subs_at — сверху вниз
            box = self._box_of(sub.id)
            if box is not None and box.adjusted(-pad, -pad, pad, pad).contains(pos):
                return sub
        return None

    def shape(self):
        from PySide6.QtGui import QPainterPath
        path = QPainterPath()
        if self.project.subs_mode != "ass":
            return path
        for sub in self.project.subs_at(self.t):
            box = self._box_of(sub.id)
            if box is not None:
                pad = 10 * self.project.height / 1080.0
                path.addRect(box.adjusted(-pad, -pad, pad, pad))
        return path

    # ---------- мышь ----------
    def hoverMoveEvent(self, e) -> None:
        self.setCursor(Qt.CursorShape.SizeAllCursor if self.sub_at(e.pos()) else Qt.CursorShape.ArrowCursor)

    def mousePressEvent(self, e) -> None:
        sub = self.sub_at(e.pos())
        if sub is None:
            e.ignore()
            return
        self.selected_id = sub.id
        self._drag = {"sub": sub, "from": e.pos(), "pos": ass_mode.base_value(self.project, sub, "pos"), "moved": False}
        if self.on_press:
            self.on_press(sub)
        e.accept()

    def mouseMoveEvent(self, e) -> None:
        d = self._drag
        if d is None:
            return
        rx, ry = ass_mode.play_res(self.project)
        dx = (e.pos().x() - d["from"].x()) * rx / self.project.width
        dy = (e.pos().y() - d["from"].y()) * ry / self.project.height
        d["moved"] = True
        x, y = d["pos"][0] + dx, d["pos"][1] + dy
        if e.modifiers() & Qt.KeyboardModifier.ShiftModifier:        # Shift — только по одной оси
            if abs(dx) >= abs(dy):
                y = d["pos"][1]
            else:
                x = d["pos"][0]
        if self.on_move:
            self.on_move(d["sub"], (round(x, 1), round(y, 1)))

    def mouseReleaseEvent(self, _e) -> None:
        d, self._drag = self._drag, None
        if d and self.on_release:
            self.on_release(d["sub"], d["moved"])

    def mouseDoubleClickEvent(self, e) -> None:
        sub = self.sub_at(e.pos())
        if sub is not None and self.on_double:
            self.on_double(sub)
        e.accept()
