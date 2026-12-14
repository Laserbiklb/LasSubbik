"""Маски в окне просмотра: показ заплаток, рамка с ручками для правки и рисование новых масок."""
from __future__ import annotations

import math
import time

from PySide6.QtCore import QPointF, QRectF, Qt, QTimer
from PySide6.QtGui import QColor, QImage, QPainter, QPainterPath, QPen, QPolygonF, QTransform
from PySide6.QtWidgets import QGraphicsItem

import numpy as np

from . import meshwarp
from .masks import limit_mesh, mesh_grid, poly_of, shape_path, warp_of
from .project import Mask, Project, corners_of, full_box, move_outline

MIN_SIZE = 0.01     # наименьшая сторона маски в долях кадра


class OverPatch(QGraphicsItem):
    """Заплатка маски с заливкой цветом, которую подняли над надписями: рисуется отдельным слоем на своей высоте
    (по порядку дорожек), а не вместе с остальными масками под текстом. Мышью не ловится — рамку двигает MaskLayer."""

    def __init__(self, project: Project) -> None:
        super().__init__()
        self.project = project
        self.image: QImage | None = None
        self.box: list | None = None
        self.cut = None                                     # область, где заплатку закрывают маски и трекеры выше неё
        self.setAcceptedMouseButtons(Qt.MouseButton.NoButton)

    def set_patch(self, image, box) -> None:
        self.prepareGeometryChange()
        self.image, self.box = image, box
        self.update()

    def boundingRect(self) -> QRectF:
        w, h = float(self.project.width), float(self.project.height)
        return QRectF(-w, -h, w * 3, h * 3)

    def paint(self, painter: QPainter, _option, _widget=None) -> None:
        if self.image is None or self.box is None:
            return
        w, h = float(self.project.width), float(self.project.height)
        box = self.box
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        if self.cut is not None:                            # выше стоит маска или трекер: там заплатки не видно
            from PySide6.QtGui import QPainterPath
            seen = QPainterPath()
            seen.addRect(QRectF(-w, -h, w * 3, h * 3))
            painter.setClipPath(seen.subtracted(self.cut))
        painter.drawImage(QRectF((box[0] - box[2] / 2) * w, (box[1] - box[3] / 2) * h, box[2] * w, box[3] * h), self.image)


def _dist_to_segment(p: QPointF, a: QPointF, b: QPointF) -> float:
    dx, dy = b.x() - a.x(), b.y() - a.y()
    length = dx * dx + dy * dy
    k = 0.0 if length <= 1e-12 else max(0.0, min(1.0, ((p.x() - a.x()) * dx + (p.y() - a.y()) * dy) / length))
    return math.hypot(p.x() - (a.x() + k * dx), p.y() - (a.y() + k * dy))


class MaskLayer(QGraphicsItem):
    """Рисует заплатки всех активных масок и даёт двигать их мышью: за середину — перенос, за углы — размер."""

    def __init__(self, project: Project) -> None:
        super().__init__()
        self.project = project
        self.patches: list[tuple[QImage, list]] = []        # (картинка, рамка в долях кадра)
        self.active: list[tuple[Mask, list]] = []           # (маска, её рамка сейчас)
        self.selected: str | None = None
        self.on_select = self.on_press = self.on_edit = self.on_release = None   # задаёт главное окно
        self.on_mesh = None                                 # главное окно: новая сетка деформации маски (id, сетка)
        self.on_mesh_struct = None                          # главное окно: разрез или удаление линии сетки (маска, функция)
        self.mesh_edit: str | None = None                   # маска, у которой открыта сетка деформации
        self._hover_id: str | None = None
        self._drag: dict | None = None
        self.setZValue(50)                                  # над видео, под субтитрами
        self._ants = 0.0                                    # сдвиг пунктира выбранной маски — «бегущие муравьи»
        self._reveal: tuple[str, float] | None = None       # (id, время) — контур «рисуется» после «Проверить на кадре»
        self._timer = QTimer()
        self._timer.setInterval(60)
        self._timer.timeout.connect(self._tick)
        self.setAcceptedMouseButtons(Qt.MouseButton.LeftButton)
        self.setAcceptHoverEvents(True)

    # ---------- геометрия ----------
    def _size(self) -> tuple[float, float]:
        return float(self.project.width), float(self.project.height)

    def _rect(self, box: list) -> QRectF:
        w, h = self._size()
        return QRectF((box[0] - box[2] / 2) * w, (box[1] - box[3] / 2) * h, box[2] * w, box[3] * h)

    def _corners(self, box: list) -> list[QPointF]:
        w, h = self._size()
        return [QPointF(x * w, y * h) for x, y in corners_of(box)]

    def _warp_transform(self, box: list) -> QTransform:
        """Из ровной рамки маски — в её перспективу (если углы не тянули — ничего не меняется)."""
        rect = self._rect(box)
        warp = warp_of(box)
        out = QTransform()
        if warp:
            square = QPolygonF([rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft()])
            quad = QPolygonF([QPointF(rect.left() + warp[2 * i] * rect.width(), rect.top() + warp[2 * i + 1] * rect.height())
                              for i in range(4)])
            QTransform.quadToQuad(square, quad, out)
        return out

    def _mesh_pins(self, mask: Mask, box: list) -> list[QPointF]:
        """16 точек сетки деформации маски на кадре."""
        rect, warp = self._rect(box), self._warp_transform(box)
        grid = mesh_grid(mask.mesh)
        return [warp.map(QPointF(rect.left() + float(x) * rect.width(), rect.top() + float(y) * rect.height()))
                for x, y in grid.reshape(-1, 2)]

    def mesh_pin_at(self, pos: QPointF):
        """(маска, номер точки) открытой сетки деформации под мышью — или None."""
        g = self._grab()
        for mask, box in self.active:
            if mask.id == self.mesh_edit and mask.id == self.selected:
                for n, pin in enumerate(self._mesh_pins(mask, box)):
                    if abs(pos.x() - pin.x()) <= g and abs(pos.y() - pin.y()) <= g:
                        return mask, n
        return None

    def _sheet_uv(self, mask: Mask, box: list, pos: QPointF) -> tuple[float, float] | None:
        """Какое место ровного листа маски сетка перенесла в точку pos (ищем перебором, всё мельче)."""
        inverse, ok = self._warp_transform(box).inverted()
        if not ok:
            return None
        spot = inverse.map(pos)
        rect = self._rect(box)
        if rect.width() <= 0 or rect.height() <= 0:
            return None
        us, vs, pts = meshwarp.net(mask.mesh)
        x, y = (spot.x() - rect.left()) / rect.width(), (spot.y() - rect.top()) / rect.height()
        lo_u, hi_u, lo_v, hi_v, best = 0.0, 1.0, 0.0, 1.0, (0.5, 0.5)
        for _round in range(5):
            gu, gv = np.linspace(lo_u, hi_u, 9), np.linspace(lo_v, hi_v, 9)
            grid = meshwarp.evaluate_grid(pts, us, vs, gu, gv)
            d = (grid[..., 0] - x) ** 2 + (grid[..., 1] - y) ** 2
            b, a = np.unravel_index(int(np.argmin(d)), d.shape)
            best = (float(gu[a]), float(gv[b]))
            su, sv = (hi_u - lo_u) / 8, (hi_v - lo_v) / 8
            lo_u, hi_u = max(0.0, best[0] - su), min(1.0, best[0] + su)
            lo_v, hi_v = max(0.0, best[1] - sv), min(1.0, best[1] + sv)
        return best

    def set_mesh_edit(self, mask_id: str | None) -> None:
        self.mesh_edit = mask_id
        self.update()

    def _px(self) -> float:
        """Сколько единиц кадра в одной точке экрана. Ручки, перекрестие трекера и линии — постоянного размера на
        экране: при сильном приближении они раньше росли вместе с картинкой и закрывали маленькую маску целиком."""
        scene = self.scene()
        views = scene.views() if scene is not None else []
        scale = abs(views[0].transform().m11()) if views else 0.0
        return 1.0 / scale if scale > 1e-6 else self.project.height / 1080.0 / 0.55

    def _knob(self, box: list) -> tuple[QPointF, QPointF]:
        """Кружок поворота маски: (сам кружок, середина верхнего края) — над верхним краем, как у текста."""
        quad = self._corners(box)
        cx, cy = sum(p.x() for p in quad) / 4, sum(p.y() for p in quad) / 4
        top = QPointF((quad[0].x() + quad[1].x()) / 2, (quad[0].y() + quad[1].y()) / 2)
        dx, dy = top.x() - cx, top.y() - cy
        length = math.hypot(dx, dy)
        if length < 1e-6:
            dx, dy, length = 0.0, -1.0, 1.0
        far = 26 * self._px()
        return QPointF(top.x() + dx / length * far, top.y() + dy / length * far), top

    quiet = False           # выделен какой-то объект на видео: у невыделенных масок при наведении нет рамки

    group: set = set()          # все выделенные маски (несколько выделено на таймлайне): рамки и ручки у всех

    def _chosen(self, mask: Mask) -> bool:
        return mask.id == self.selected or mask.id in self.group

    def selected_area(self) -> QPainterPath | None:
        """Место выделенной маски вместе с её ручками и кружком поворота (в координатах кадра) — или None."""
        g = self._grab()
        path, found = QPainterPath(), False
        path.setFillRule(Qt.FillRule.WindingFill)
        for mask, box in self.active:
            if not self._chosen(mask):
                continue
            found = True
            if mask.id == self.mesh_edit:
                for pin in self._mesh_pins(mask, box):
                    path.addRect(QRectF(pin.x() - g, pin.y() - g, 2 * g, 2 * g))
            path.addRect(self._rect(box).adjusted(-g, -g, g, g))
            knob = self._knob(box)[0]
            path.addRect(QRectF(knob.x() - g, knob.y() - g, 2 * g, 2 * g))
        return path.simplified() if found else None

    def _grab(self) -> float:
        return 10 * self._px()                              # ручку хватают в 10 точках экрана от неё

    def boundingRect(self) -> QRectF:
        w, h = self._size()
        return QRectF(-w, -h, w * 3, h * 3)                 # маска может частично уходить за кадр

    def shape(self) -> QPainterPath:
        path = QPainterPath()
        g = self._grab()
        path.setFillRule(Qt.FillRule.WindingFill)        # иначе место, где две маски лежат друг на друге, — «дыра» для мыши
        for mask, box in self.active:
            path.addRect(self._rect(box).adjusted(-g, -g, g, g))
            if mask.id == self.mesh_edit:
                for pin in self._mesh_pins(mask, box):
                    path.addRect(QRectF(pin.x() - g, pin.y() - g, 2 * g, 2 * g))
            elif self._chosen(mask):
                knob = self._knob(box)[0]
                path.addRect(QRectF(knob.x() - g, knob.y() - g, 2 * g, 2 * g))
        return path

    def set_state(self, active: list[tuple[Mask, list]], patches: list[tuple[QImage, list]], selected: str | None) -> None:
        self.prepareGeometryChange()
        self.active, self.patches, self.selected = active, patches, selected
        self._run_timer()
        self.update()

    def reveal(self, mask_id: str) -> None:
        """Контур этой маски обводится за 0,3 с, как будто его рисуют."""
        self._reveal = (mask_id, time.monotonic())
        self._timer.setInterval(16)
        self._run_timer()

    def _run_timer(self) -> None:
        shown = any(self._chosen(m) for m, _b in self.active)
        if shown or self._reveal:
            if not self._timer.isActive():
                self._timer.start()
        else:
            self._timer.stop()

    def _tick(self) -> None:
        self._ants = (self._ants + 0.6) % 1000.0             # пунктир медленно бежит
        if self._reveal and time.monotonic() - self._reveal[1] > 0.35:
            self._reveal = None
            self._timer.setInterval(60)
        self._run_timer()
        for mask, box in self.active:                       # перерисовываем только место выбранной маски
            if self._chosen(mask) or (self._reveal and mask.id == self._reveal[0]):
                g = self._grab() * 2
                self.update(self._rect(box).adjusted(-g, -g, g, g))

    def _hit(self, pos: QPointF):
        """Маска под мышью и что именно схвачено: 'move' или угол 'tl' / 'tr' / 'bl' / 'br'."""
        g = self._grab()
        order = sorted(self.active, key=lambda mb: not self._chosen(mb[0]))       # выделенные проверяются первыми
        for mask, box in order:
            if self.project.is_locked(mask.id):        # маску на заблокированной дорожке мышь не трогает
                continue
            rect = self._rect(box)
            if mask.id == self.selected and mask.id == self.mesh_edit:     # открыта сетка: тянут её точки
                for n, pin in enumerate(self._mesh_pins(mask, box)):
                    if abs(pos.x() - pin.x()) <= g and abs(pos.y() - pin.y()) <= g:
                        return mask, box, f"g{n}"      # g — точка сетки (не путать с "move")
                continue
            if self._chosen(mask):
                knob = self._knob(box)[0]
                if abs(pos.x() - knob.x()) <= g and abs(pos.y() - knob.y()) <= g:
                    return mask, box, "rot"             # кружок над маской — поворот
                # маленькая маска: середина — всегда перенос, а ручки углов ловятся только у самых углов —
                # иначе ручки перекрывали всю маску и схватить её за середину было нельзя
                side = min(rect.width(), rect.height())
                centre = QPointF(sum(p.x() for p in self._corners(box)) / 4, sum(p.y() for p in self._corners(box)) / 4)
                if abs(pos.x() - centre.x()) <= max(side * 0.25, g * 0.6) and abs(pos.y() - centre.y()) <= max(side * 0.25, g * 0.6) \
                        and side < 4 * g:
                    return mask, box, "move"
                g_corner = min(g, max(side * 0.3, 3 * self._px()))
                if len(box) >= 12:                      # у маски с перспективой ручки — сами углы, их тянут по одному
                    # (по длине рамки, а не по искажению: сразу после «Углы по отдельности» углы ещё стоят ровно,
                    # и раньше вместо угла хватался обычный размер — двигались все углы сразу)
                    corners = {f"c{i}": p for i, p in enumerate(self._corners(box))}
                else:
                    corners = {"tl": rect.topLeft(), "tr": rect.topRight(), "bl": rect.bottomLeft(), "br": rect.bottomRight()}
                for name, corner in corners.items():
                    if abs(pos.x() - corner.x()) <= g_corner and abs(pos.y() - corner.y()) <= g_corner:
                        return mask, box, name
                # стороны рамки: верх, право, низ, лево — тянут одну сторону, противоположная стоит
                quad = self._corners(box) if len(box) >= 12 else \
                    [rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft()]
                near = max(3 * self._px(), g_corner * 0.6)
                for side in range(4):
                    if _dist_to_segment(pos, quad[side], quad[(side + 1) % 4]) <= near:
                        return mask, box, f"e{side}"
        under = self._under(pos)
        for mask, box in under:                         # выделенная под мышью остаётся в руке, даже если на ней лежит другая
            if mask.id == self.selected:
                return mask, box, "move"
        return (*under[-1], "move") if under else None   # иначе — верхняя из тех, что под мышью

    def _under(self, pos: QPointF) -> list:
        """Все маски под мышью, снизу вверх (заблокированные не в счёт)."""
        g = self._grab()
        return [(mask, box) for mask, box in self.active if not self.project.is_locked(mask.id)
                and self._rect(box).adjusted(-g / 2, -g / 2, g / 2, g / 2).contains(pos)]

    # ---------- отрисовка ----------
    def paint(self, painter: QPainter, _option, _widget=None) -> None:
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        for image, box in self.patches:
            painter.drawImage(self._rect(box), image)
        unit = 0.6 * self._px()                             # толщины и размеры — в точках экрана (см. _px)
        for mask, box in self.active:
            rect = self._rect(box)
            chosen = self._chosen(mask)
            hovered = mask.id == self._hover_id and not self.quiet   # выделен другой объект — у остальных рамок нет
            if mask.is_tracker and (chosen or hovered or (self._drag and self._drag["id"] == mask.id)):
                # перекрестие трекера (в рендер не попадает) — только у выбранного и под мышью, с его именем
                self._paint_cross(painter, box, True, unit, mask)
            if not chosen and not hovered:                   # рамка видна только у выбранной маски и под мышью
                continue
            warp = warp_of(box)
            path = shape_path(mask, rect, warp, poly_of(box))
            painter.setBrush(Qt.BrushStyle.NoBrush)
            shadow = QPen(QColor(0, 0, 0, 150), 3 * unit)
            if self._reveal and self._reveal[0] == mask.id:
                k = 1 - (1 - min(1.0, (time.monotonic() - self._reveal[1]) / 0.3)) ** 2
                length = max(1.0, path.length() / max(1e-6, shadow.widthF()))
                shadow.setStyle(Qt.PenStyle.CustomDashLine)
                shadow.setDashPattern([max(0.01, length * k), length + 10])
            painter.setPen(shadow)
            painter.drawPath(path)
            pen = QPen(QColor("#ffb347" if chosen else "#ffffff"), 1.5 * unit, Qt.PenStyle.DashLine)
            if chosen:
                pen.setDashOffset(-self._ants)             # «бегущие муравьи»: выбранную видно на любом кадре
            if self._reveal and self._reveal[0] == mask.id:     # контур обводится, как будто его рисуют
                k = min(1.0, (time.monotonic() - self._reveal[1]) / 0.3)
                k = 1 - (1 - k) ** 2
                length = max(1.0, path.length() / max(1e-6, pen.widthF()))
                pen.setStyle(Qt.PenStyle.CustomDashLine)
                pen.setDashPattern([max(0.01, length * k), length + 10])
                pen.setDashOffset(0)
            painter.setPen(pen)
            painter.drawPath(path)
            if chosen and mask.id == self.mesh_edit:  # сетка деформации: линии между точками и сами точки
                pins = self._mesh_pins(mask, box)
                rows, cols = meshwarp.dims(mask.mesh)
                painter.setPen(QPen(QColor(255, 255, 255, 170), 1.2 * unit))
                painter.setBrush(Qt.BrushStyle.NoBrush)
                for i in range(rows):
                    painter.drawPolyline(QPolygonF(pins[cols * i:cols * i + cols]))
                for j in range(cols):
                    painter.drawPolyline(QPolygonF(pins[j::cols]))
                painter.setPen(QPen(QColor("#1b1b20"), 1.2 * unit))
                painter.setBrush(QColor("#ffb347"))
                for n, pin in enumerate(pins):
                    r, c = divmod(n, cols)
                    if r % 3 == 0 and c % 3 == 0:       # узлы (пересечения линий) — квадратами
                        painter.drawRect(QRectF(pin.x() - 6 * unit, pin.y() - 6 * unit, 12 * unit, 12 * unit))
                    else:
                        painter.drawEllipse(pin, 5 * unit, 5 * unit)
                continue
            if chosen:                                  # кружок поворота над верхним краем
                knob, top = self._knob(box)
                painter.setPen(QPen(QColor("#ffb347"), 1.5 * unit))
                painter.setBrush(Qt.BrushStyle.NoBrush)
                painter.drawLine(top, knob)
                painter.setBrush(QColor("#ffffff"))
                painter.drawEllipse(knob, 5 * unit, 5 * unit)
            if chosen:
                painter.setPen(QPen(QColor("#ffb347"), 1.5 * unit))
                # без заливки: после белого кружка поворота кисть оставалась белой, и рамка овала, контура или маски
                # в перспективе заливалась белым — маска на экране выглядела белым прямоугольником
                painter.setBrush(Qt.BrushStyle.NoBrush)
                size = min(5 * unit, max(2 * unit, min(rect.width(), rect.height()) * 0.18))   # маленькой маске — ручки поменьше
                if len(box) >= 12:                      # перспектива: четырёхугольник и круглые ручки на углах
                    quad = self._corners(box)
                    if mask.shape != "rect":
                        painter.drawPolygon(quad)
                    painter.setBrush(QColor("#ffffff"))
                    for corner in quad:
                        painter.drawEllipse(corner, size * 1.1, size * 1.1)
                    continue
                if mask.shape != "rect":
                    painter.drawRect(rect)
                painter.setBrush(QColor("#ffffff"))
                for corner in (rect.topLeft(), rect.topRight(), rect.bottomLeft(), rect.bottomRight()):
                    painter.drawRect(QRectF(corner.x() - size, corner.y() - size, size * 2, size * 2))

    def _paint_cross(self, painter: QPainter, box: list, bright: bool, unit: float, mask: Mask | None = None) -> None:
        quad = self._corners(box)
        cx = sum(p.x() for p in quad) / 4
        cy = sum(p.y() for p in quad) / 4
        top = QPointF((quad[0].x() + quad[1].x()) / 2, (quad[0].y() + quad[1].y()) / 2)
        r = 14 * unit
        colour = QColor("#5fd6de")
        if not bright:
            colour.setAlpha(170)
        for width, c in ((3.5 * unit, QColor(0, 0, 0, 140)), (1.6 * unit, colour)):
            painter.setPen(QPen(c, width))
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.drawEllipse(QPointF(cx, cy), r * 0.55, r * 0.55)
            painter.drawLine(QPointF(cx - r, cy), QPointF(cx + r, cy))
            painter.drawLine(QPointF(cx, cy - r), QPointF(cx, cy + r))
            painter.drawLine(QPointF(cx, cy), top)            # чёрточка к верху рамки показывает поворот
        if mask is not None:                                    # имя трекера — под перекрестием
            name = mask.name.replace("⌖", "").replace("◆", "").strip()
            font = painter.font()
            font.setPointSizeF(max(1.0, 15 * unit))
            font.setBold(True)
            painter.setFont(font)
            spot = QRectF(cx - 200 * unit, cy + r * 1.25, 400 * unit, 26 * unit)
            painter.setPen(QColor(0, 0, 0, 200))
            for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                painter.drawText(spot.translated(dx * unit, dy * unit), Qt.AlignmentFlag.AlignHCenter | Qt.AlignmentFlag.AlignTop, name)
            painter.setPen(colour)
            painter.drawText(spot, Qt.AlignmentFlag.AlignHCenter | Qt.AlignmentFlag.AlignTop, name)

    # ---------- мышь ----------
    def hoverLeaveEvent(self, _e) -> None:
        if self._hover_id is not None:
            self._hover_id = None
            self.update()

    def hoverMoveEvent(self, e) -> None:
        hit = self._hit(e.pos())
        hover = hit[0].id if hit else None
        if hover != self._hover_id:
            self._hover_id = hover
            self.update()
        cursors = {"c0": Qt.CursorShape.CrossCursor, "c1": Qt.CursorShape.CrossCursor,
                   "c2": Qt.CursorShape.CrossCursor, "c3": Qt.CursorShape.CrossCursor,
                   "tl": Qt.CursorShape.SizeFDiagCursor, "br": Qt.CursorShape.SizeFDiagCursor,
                   "tr": Qt.CursorShape.SizeBDiagCursor, "bl": Qt.CursorShape.SizeBDiagCursor}
        if hit and hit[2].startswith("g"):
            cursors[hit[2]] = Qt.CursorShape.CrossCursor
        if hit and hit[2].startswith("e"):                   # сторона: стрелка поперёк неё
            q = self._corners(hit[1]) if len(hit[1]) >= 12 else None
            side = int(hit[2][1])
            if q is not None:
                a, b = q[side], q[(side + 1) % 4]
                angle = (math.degrees(math.atan2(b.y() - a.y(), b.x() - a.x())) + 90) % 180
                cursors[hit[2]] = (Qt.CursorShape.SizeHorCursor, Qt.CursorShape.SizeFDiagCursor,
                                   Qt.CursorShape.SizeVerCursor, Qt.CursorShape.SizeBDiagCursor)[int((angle + 22.5) // 45) % 4]
            else:
                cursors[hit[2]] = Qt.CursorShape.SizeVerCursor if side in (0, 2) else Qt.CursorShape.SizeHorCursor
        cursors["rot"] = Qt.CursorShape.PointingHandCursor
        if hit and hit[2] in ("tl", "tr", "br", "bl") and e.modifiers() & Qt.KeyboardModifier.ControlModifier:
            cursors[hit[2]] = Qt.CursorShape.CrossCursor          # с Ctrl угол тянет перспективу
        self.setCursor(cursors.get(hit[2], Qt.CursorShape.SizeAllCursor) if hit else Qt.CursorShape.ArrowCursor)

    def mousePressEvent(self, e) -> None:
        hit = self._hit(e.pos())
        if not hit:
            e.ignore()
            return
        mask, box, mode = hit
        if mask.id == self.mesh_edit and e.modifiers() & Qt.KeyboardModifier.AltModifier and self.on_mesh_struct:
            # Alt+щелчок по маске с открытой сеткой — новые линии точек через это место (как «Разделить» в Photoshop)
            spot = self._sheet_uv(mask, box, e.pos())
            if spot is not None:
                u, v = spot
                self.on_mesh_struct(mask, lambda m, u=u, v=v: meshwarp.split(m, u, v))
            e.accept()
            return
        # маски лежат друг на друге: щелчок по уже выделенной (без перетаскивания) выбирает следующую под ней
        under = [m.id for m, _b in self._under(e.pos())]
        turn = None
        if mode == "move" and mask.id == self.selected and len(under) > 1:
            turn = under[under.index(mask.id) - 1]
        if self.on_select and mask.id != self.selected:
            self.on_select(mask.id)
        persp = False
        if mode in ("tl", "tr", "br", "bl") and e.modifiers() & Qt.KeyboardModifier.ControlModifier:
            # Ctrl + угол — перспектива, как у текста: угол тянется один, остальные стоят. Отдельные углы маске
            # включаются на всех ключах сразу, когда угол действительно сдвинут (просто щелчок ничего не меняет)
            mode, box, persp = f"c{('tl', 'tr', 'br', 'bl').index(mode)}", full_box(box), True
        self._drag = {"id": mask.id, "mode": mode, "pos": e.scenePos(), "box": list(box), "moved": False, "turn": turn,
                      "persp": persp}
        e.accept()

    def mouseMoveEvent(self, e) -> None:
        d = self._drag
        if not d or not self.on_edit:
            return
        w, h = self._size()
        dx, dy = (e.scenePos().x() - d["pos"].x()) / w, (e.scenePos().y() - d["pos"].y()) / h
        if d["mode"] == "move" and e.modifiers() & Qt.KeyboardModifier.ShiftModifier:   # Shift — только по одной оси
            dx, dy = (dx, 0.0) if abs(dx * w) >= abs(dy * h) else (0.0, dy)
        if not d["moved"]:
            if abs(dx) * w + abs(dy) * h < 2:
                return
            d["moved"] = True
            if self.on_press:
                self.on_press()
            if d.get("persp"):                              # Ctrl + угол: у маски появляются отдельные углы
                mask = next((m for m, _b in self.active if m.id == d["id"]), None)
                if mask is not None and len(mask.box) < 12:
                    mask.box = full_box(mask.box)
                    for key in mask.keys:
                        key["box"] = full_box(key["box"])
        if d["mode"] == "rot":                              # поворот вокруг середины маски
            quad = [QPointF(x * w, y * h) for x, y in corners_of(d["box"])]
            cx, cy = sum(p.x() for p in quad) / 4, sum(p.y() for p in quad) / 4
            a0 = math.atan2(d["pos"].y() - cy, d["pos"].x() - cx)
            a1 = math.atan2(e.scenePos().y() - cy, e.scenePos().x() - cx)
            turn = a1 - a0
            if e.modifiers() & Qt.KeyboardModifier.ShiftModifier:   # Shift — шагами по 15°: верхний край ровно по шагу
                base = math.atan2(quad[1].y() - quad[0].y(), quad[1].x() - quad[0].x())
                step = math.radians(15)
                turn = round((base + turn) / step) * step - base
            c, sn = math.cos(turn), math.sin(turn)
            corners = [((cx + (p.x() - cx) * c - (p.y() - cy) * sn) / w, (cy + (p.x() - cx) * sn + (p.y() - cy) * c) / h)
                       for p in quad]
            self.on_edit(d["id"], move_outline(d["box"], corners))   # контур от нейросети и сетка поворачиваются вместе
            return
        if d["mode"].startswith("g"):                       # точка сетки деформации: куда её поставить в долях рамки
            mask = next((m for m, _b in self.active if m.id == d["id"]), None)
            inverse, ok = self._warp_transform(d["box"]).inverted()
            if mask is None or not ok or not self.on_mesh:
                return
            spot = inverse.map(e.scenePos())
            rect = self._rect(d["box"])
            if rect.width() <= 0 or rect.height() <= 0:
                return
            u, v = (spot.x() - rect.left()) / rect.width(), (spot.y() - rect.top()) / rect.height()
            self.on_mesh(d["id"], limit_mesh(mask.mesh, int(d["mode"][1:]), u, v))
            return
        cx, cy, bw, bh = d["box"][:4]
        rest = d["box"][4:]                                  # углы перспективы — в долях рамки, при переносе не меняются
        if d["mode"] == "move":
            box = [cx + dx, cy + dy, bw, bh] + rest
        elif d["mode"].startswith("c"):                     # тянем один угол перспективы
            corners = corners_of(d["box"])
            n = int(d["mode"][1])
            corners[n] = (corners[n][0] + dx, corners[n][1] + dy)
            box = move_outline(d["box"], corners)           # контур от нейросети (если есть) наклоняется вместе с углами
            if box[2] < MIN_SIZE or box[3] < MIN_SIZE:
                return
        elif d["mode"].startswith("e"):                     # тянем сторону: противоположная остаётся на месте
            side = int(d["mode"][1])
            if len(d["box"]) >= 12:                         # углы по отдельности: оба угла этой стороны едут за мышью
                corners = corners_of(d["box"])
                for n in (side, (side + 1) % 4):
                    corners[n] = (corners[n][0] + dx, corners[n][1] + dy)
                box = move_outline(d["box"], corners)
                if box[2] < MIN_SIZE or box[3] < MIN_SIZE:
                    return
            else:
                left, right, top, bottom = cx - bw / 2, cx + bw / 2, cy - bh / 2, cy + bh / 2
                if side == 0:
                    top = min(top + dy, bottom - MIN_SIZE)
                elif side == 1:
                    right = max(right + dx, left + MIN_SIZE)
                elif side == 2:
                    bottom = max(bottom + dy, top + MIN_SIZE)
                else:
                    left = min(left + dx, right - MIN_SIZE)
                box = [(left + right) / 2, (top + bottom) / 2, right - left, bottom - top] + rest
        else:                                               # тянем угол: противоположный остаётся на месте
            left, right, top, bottom = cx - bw / 2, cx + bw / 2, cy - bh / 2, cy + bh / 2
            if "l" in d["mode"]:
                left = min(left + dx, right - MIN_SIZE)
            else:
                right = max(right + dx, left + MIN_SIZE)
            if "t" in d["mode"]:
                top = min(top + dy, bottom - MIN_SIZE)
            else:
                bottom = max(bottom + dy, top + MIN_SIZE)
            box = [(left + right) / 2, (top + bottom) / 2, right - left, bottom - top] + rest
        self.on_edit(d["id"], box)

    def mouseReleaseEvent(self, _e) -> None:
        d, self._drag = self._drag, None
        if d and d["moved"] and self.on_release:
            self.on_release()
        elif d and d.get("turn") and self.on_select:
            self.on_select(d["turn"])
