"""Слой окна просмотра для режима ASS: субтитры рисует libass — с любыми тегами, как в плеерах.

Строку можно взять мышью и перетащить (это \\pos), двойной щелчок — правка текста. Рамка показывает строку,
которую сейчас двигают или которая выбрана на таймлайне.
"""
from __future__ import annotations

import hashlib
import math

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
        self.persp_id: str | None = None                     # строка в режиме перспективы: тянем четыре угла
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
        state = self._persp_state()
        if state is not None:                                   # перспектива: четыре угла текста, тянуть по одному
            unit = self.project.height / 1080.0
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing)
            from PySide6.QtGui import QPolygonF
            painter.setPen(QPen(QColor("#ffb347"), 1.5 * unit, Qt.PenStyle.DashLine))
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.drawPolygon(QPolygonF(state[3]))
            painter.setPen(QPen(QColor("#ffb347"), 2 * unit))
            painter.setBrush(QColor("#ffffff"))
            for pin in state[3]:
                painter.drawEllipse(pin, 8.4 * unit, 8.4 * unit)
            painter.restore()
            return
        box = self._box_of(self.selected_id)
        if box is not None and not box.isEmpty():
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing)
            unit = self.project.height / 1080.0
            frame = box.adjusted(-6 * unit, -6 * unit, 6 * unit, 6 * unit)
            painter.setPen(QPen(QColor("#5b8be0"), 2 * unit, Qt.PenStyle.DashLine))
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.drawRect(frame)
            knob, corner = self._handles(box)
            painter.setPen(QPen(QColor("#5b8be0"), 2 * unit))
            painter.drawLine(QPointF(frame.center().x(), frame.top()), knob)
            painter.setBrush(QColor("#ffffff"))
            size = 7 * unit
            painter.drawEllipse(knob, size * 1.2, size * 1.2)                  # кружок — поворот (\frz)
            painter.drawRect(QRectF(corner.x() - size, corner.y() - size, size * 2, size * 2))   # уголок — масштаб
            anchor = self._anchor()
            if anchor is not None:                                              # точка, вокруг которой вращает libass
                painter.setBrush(QColor("#5b8be0"))
                painter.drawEllipse(anchor, size * 0.6, size * 0.6)
            painter.restore()

    # ---------- перспектива ----------
    def set_persp(self, sub_id: str | None) -> None:
        self.persp_id = sub_id
        if sub_id:
            self.selected_id = sub_id
        self.prepareGeometryChange()
        self.update()

    def _scale(self) -> tuple[float, float]:
        rx, ry = ass_mode.play_res(self.project)
        return self.project.width / rx, self.project.height / ry

    def _flat_box(self, sub) -> tuple[float, float, float, float] | None:
        """Где текст строки без поворотов и масштаба — относительно её \\pos, в единицах скрипта."""
        import copy
        meta = copy.deepcopy(sub.ass or {})
        over = meta.setdefault("over", {})
        rel = self.t - sub.start
        pos = ass_mode.value_at(self.project, sub, rel, "pos")
        for prop in ("frx", "fry", "frz", "fax", "fay", "org"):
            over.pop(prop, None)
        over.update({"pos": pos, "fscx": 100.0, "fscy": 100.0})
        meta.pop("anim", None)
        flat = copy.copy(sub)
        flat.ass, flat.keys, flat.attach = meta, [], None
        key = (flat.text, repr(sorted(meta.items(), key=lambda kv: kv[0])), repr(self.project.ass.get("styles") if self.project.ass else None))
        cache = getattr(self, "_flat_cache", {})
        if key in cache:
            return cache[key]
        probe = self._probe_renderer()
        if probe is None:
            return None
        probe.set_script(ass_mode.build_script(self.project, [(0, flat)]))
        w, h = self.project.width, self.project.height
        res = probe.render(flat.start + flat.duration // 2, w, h, (w, h))
        box = None
        if res is not None:
            arr, x, y = res
            ys, xs = np.nonzero(arr[..., 3] > 8)
            if len(xs):
                kx, ky = self._scale()
                box = ((x + xs.min()) / kx - pos[0], (y + ys.min()) / ky - pos[1],
                       (x + xs.max() + 1) / kx - pos[0], (y + ys.max() + 1) / ky - pos[1])
        if len(cache) > 64:
            cache.clear()
        cache[key] = box
        self._flat_cache = cache
        return box

    def _persp_state(self):
        """(строка, углы текста на плоскости, видимые значения тегов, углы на сцене) для строки в режиме перспективы."""
        if not self.persp_id:
            return None
        found = self.project.find(self.persp_id)
        sub = found[1] if found else None
        if sub is None or sub.ass is None or not (sub.start <= self.t < sub.end):
            return None
        box = self._flat_box(sub)
        if box is None:
            return None
        u0, v0, u1, v1 = box
        plane = [(u0, v0), (u1, v0), (u1, v1), (u0, v1)]
        rel = self.t - sub.start
        own = {p: ass_mode.value_at(self.project, sub, rel, p) for p in ass_mode.TRANSFORM + ("fs",)}
        shown = {**own, **ass_mode.attached_values(self.project, sub, rel, values=dict(own))}
        kx, ky = self._scale()
        pts = ass_mode.project_points(shown, plane, ass_mode.camera(self.project))
        return sub, plane, shown, [QPointF(x * kx, y * ky) for x, y in pts]

    def _pin_at(self, pos: QPointF) -> int | None:
        state = self._persp_state()
        if state is None:
            return None
        reach = 16 * self.project.height / 1080.0
        for i, pin in enumerate(state[3]):
            if abs(pos.x() - pin.x()) <= reach and abs(pos.y() - pin.y()) <= reach:
                return i
        return None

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
        path.setFillRule(Qt.FillRule.WindingFill)          # рамки строк и ручки перекрываются — без «дырок»
        if self.project.subs_mode != "ass":
            return path
        state = self._persp_state()
        if state is not None:
            reach = 22 * self.project.height / 1080.0
            for pin in state[3]:
                path.addEllipse(pin, reach, reach)
        sub = self._selected_sub()
        box = self._box_of(sub.id) if sub else None
        if box is not None and state is None:                      # ручки тоже ловят мышь
            knob, corner = self._handles(box)
            reach = 22 * self.project.height / 1080.0
            path.addEllipse(knob, reach, reach)
            path.addRect(QRectF(corner.x() - reach, corner.y() - reach, reach * 2, reach * 2))
        for sub in self.project.subs_at(self.t):
            box = self._box_of(sub.id)
            if box is not None:
                pad = 10 * self.project.height / 1080.0
                path.addRect(box.adjusted(-pad, -pad, pad, pad))
        return path

    # ---------- ручки ----------
    def _handles(self, box: QRectF) -> tuple[QPointF, QPointF]:
        unit = self.project.height / 1080.0
        frame = box.adjusted(-6 * unit, -6 * unit, 6 * unit, 6 * unit)
        return QPointF(frame.center().x(), frame.top() - 34 * unit), frame.bottomRight()

    def _selected_sub(self):
        found = self.project.find(self.selected_id) if self.selected_id else None
        sub = found[1] if found else None
        return sub if sub is not None and sub.ass is not None and sub.start <= self.t < sub.end else None

    def _anchor(self, sub=None) -> QPointF | None:
        """Точка привязки строки (\\pos) на сцене: вокруг неё libass вращает и от неё растягивает текст."""
        sub = sub or self._selected_sub()
        if sub is None:
            return None
        rx, ry = ass_mode.play_res(self.project)
        x, y = ass_mode.attached_values(self.project, sub, self.t - sub.start)["pos"]     # с учётом трекера
        return QPointF(x * self.project.width / rx, y * self.project.height / ry)

    def _handle_at(self, pos: QPointF) -> str | None:
        sub = self._selected_sub()
        box = self._box_of(sub.id) if sub else None
        if box is None or self.project.is_locked(sub.id):
            return None
        knob, corner = self._handles(box)
        reach = 14 * self.project.height / 1080.0
        if (pos - knob).manhattanLength() <= reach * 1.6:
            return "rotate"
        if (pos - corner).manhattanLength() <= reach * 1.6:
            return "scale"
        return None

    # ---------- мышь ----------
    def hoverMoveEvent(self, e) -> None:
        handle = self._handle_at(e.pos())
        if handle == "rotate":
            from .icons import rotate_cursor
            self.setCursor(rotate_cursor())
        elif handle == "scale":
            self.setCursor(Qt.CursorShape.SizeFDiagCursor)
        else:
            self.setCursor(Qt.CursorShape.SizeAllCursor if self.sub_at(e.pos()) else Qt.CursorShape.ArrowCursor)

    def mousePressEvent(self, e) -> None:
        pin = self._pin_at(e.pos())
        if pin is not None:
            sub, plane, shown, pins = self._persp_state()
            self._drag = {"sub": sub, "mode": f"pin{pin}", "moved": False, "plane": plane, "shown": shown,
                          "pins": [(p.x(), p.y()) for p in pins], "from": e.pos()}
            if self.on_press:
                self.on_press(sub)
            e.accept()
            return
        handle = None if self.persp_id else self._handle_at(e.pos())
        sub = self._selected_sub() if handle else self.sub_at(e.pos())
        if sub is None:
            e.ignore()
            return
        self.selected_id = sub.id
        shown = ass_mode.attached_values(self.project, sub, self.t - sub.start)   # как видно на кадре (с трекером)
        self._drag = {"sub": sub, "from": e.pos(), "mode": handle or "move", "moved": False,
                      "pos": shown["pos"], "frz": float(shown["frz"]),
                      "fscx": float(shown["fscx"]), "fscy": float(shown["fscy"]),
                      "anchor": self._anchor(sub)}
        if self.on_press:
            self.on_press(sub)
        e.accept()

    def mouseMoveEvent(self, e) -> None:
        d = self._drag
        if d is None:
            return
        d["moved"] = True
        if d["mode"].startswith("pin"):                 # угол перспективы: подбираем теги, чтобы текст лёг в новый четырёхугольник
            i = int(d["mode"][3:])
            kx, ky = self._scale()
            target = [(x / kx, y / ky) for x, y in d["pins"]]
            target[i] = (e.pos().x() / kx, e.pos().y() / ky)
            values = ass_mode.fit_quad(self.project, d["plane"], target, d["shown"])
            d["shown"] = {**d["shown"], **values}
            if self.on_move:
                self.on_move(d["sub"], values)
            self.prepareGeometryChange()
            return
        shift = bool(e.modifiers() & Qt.KeyboardModifier.ShiftModifier)
        if d["mode"] == "rotate":
            a = d["anchor"]
            start = math.atan2(d["from"].y() - a.y(), d["from"].x() - a.x())
            now = math.atan2(e.pos().y() - a.y(), e.pos().x() - a.x())
            # на экране y растёт вниз: поворот мыши по часовой — это минус для \frz (он против часовой)
            angle = d["frz"] - math.degrees(now - start)
            angle = (angle + 180) % 360 - 180
            if shift:                                              # Shift — шагами по 15°
                angle = round(angle / 15) * 15
            if self.on_move:
                self.on_move(d["sub"], {"frz": round(angle, 2)})
            return
        if d["mode"] == "scale":
            a = d["anchor"]
            phi = math.radians(d["frz"])

            def local(p: QPointF) -> tuple[float, float]:     # в осях самого текста (без его поворота)
                x, y = p.x() - a.x(), p.y() - a.y()
                return x * math.cos(phi) - y * math.sin(phi), x * math.sin(phi) + y * math.cos(phi)
            x0, y0 = local(d["from"])
            x1, y1 = local(e.pos())
            if shift:                                              # Shift — без искажения пропорций
                k = math.hypot(x1, y1) / max(1e-6, math.hypot(x0, y0))
                kx = ky = k
            else:
                kx = abs(x1) / abs(x0) if abs(x0) > 3 else 1.0
                ky = abs(y1) / abs(y0) if abs(y0) > 3 else 1.0
            if self.on_move:
                self.on_move(d["sub"], {"fscx": round(max(1.0, d["fscx"] * kx), 1), "fscy": round(max(1.0, d["fscy"] * ky), 1)})
            return
        rx, ry = ass_mode.play_res(self.project)
        dx = (e.pos().x() - d["from"].x()) * rx / self.project.width
        dy = (e.pos().y() - d["from"].y()) * ry / self.project.height
        x, y = d["pos"][0] + dx, d["pos"][1] + dy
        if shift:                                                  # Shift — только по одной оси
            if abs(dx) >= abs(dy):
                y = d["pos"][1]
            else:
                x = d["pos"][0]
        if self.on_move:
            self.on_move(d["sub"], {"pos": (round(x, 1), round(y, 1))})

    def mouseReleaseEvent(self, _e) -> None:
        d, self._drag = self._drag, None
        if d and self.on_release:
            self.on_release(d["sub"], d["moved"])

    def mouseDoubleClickEvent(self, e) -> None:
        sub = self.sub_at(e.pos())
        if sub is not None and self.on_double:
            self.on_double(sub)
        e.accept()
