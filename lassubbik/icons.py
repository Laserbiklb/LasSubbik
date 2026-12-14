"""Значки интерфейса, нарисованные в программе (не зависят от шрифтов системы)."""
from __future__ import annotations

from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QIcon, QPainter, QPainterPath, QPen, QPixmap, QPolygonF

SIZE = 72            # рисуем крупно, Qt уменьшает до нужного размера


def _pen(colour: QColor, width: float = 5.5) -> QPen:
    return QPen(colour, width, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)


def _cursor(p: QPainter, c: QColor) -> None:
    p.setBrush(c)
    p.drawPolygon(QPolygonF([QPointF(20, 10), QPointF(20, 56), QPointF(32, 45), QPointF(41, 63), QPointF(49, 59),
                             QPointF(40, 42), QPointF(55, 41)]))


def _razor(p: QPainter, c: QColor) -> None:
    p.drawEllipse(QPointF(20, 54), 8, 8)
    p.drawEllipse(QPointF(52, 54), 8, 8)
    p.drawLine(QPointF(25, 47), QPointF(50, 10))
    p.drawLine(QPointF(47, 47), QPointF(22, 10))


def _marker(p: QPainter, c: QColor) -> None:
    p.setBrush(c)
    p.drawPolygon(QPolygonF([QPointF(20, 10), QPointF(52, 10), QPointF(52, 44), QPointF(36, 60), QPointF(20, 44)]))


def _magnet(p: QPainter, c: QColor) -> None:
    path = QPainterPath()
    path.moveTo(16, 12)
    path.lineTo(16, 38)
    path.cubicTo(16, 66, 56, 66, 56, 38)
    path.lineTo(56, 12)
    p.setPen(_pen(c, 11))
    p.drawPath(path)


def _key(p: QPainter, c: QColor) -> None:
    p.setBrush(c)
    p.drawPolygon(QPolygonF([QPointF(36, 10), QPointF(60, 36), QPointF(36, 62), QPointF(12, 36)]))


def _record(p: QPainter, c: QColor) -> None:
    p.drawEllipse(QPointF(36, 36), 24, 24)
    p.setBrush(QColor("#ff5a5a") if c.lightness() > 200 else c)
    p.drawEllipse(QPointF(36, 36), 12, 12)


def _tracker(p: QPainter, c: QColor) -> None:
    p.drawEllipse(QPointF(36, 36), 16, 16)
    for a, b in (((36, 6), (36, 24)), ((36, 48), (36, 66)), ((6, 36), (24, 36)), ((48, 36), (66, 36))):
        p.drawLine(QPointF(*a), QPointF(*b))


def _montage(p: QPainter, c: QColor) -> None:
    p.drawRoundedRect(QRectF(10, 16, 52, 40), 5, 5)
    for x in (24, 48):
        p.drawLine(QPointF(x, 16), QPointF(x, 56))
    p.drawLine(QPointF(10, 36), QPointF(24, 36))
    p.drawLine(QPointF(48, 36), QPointF(62, 36))


def _subs(p: QPainter, c: QColor) -> None:
    p.drawRoundedRect(QRectF(8, 14, 56, 44), 7, 7)
    p.drawLine(QPointF(20, 34), QPointF(52, 34))
    p.drawLine(QPointF(26, 46), QPointF(46, 46))


def _clean(p: QPainter, c: QColor) -> None:          # ластик
    p.save()
    p.translate(36, 36)
    p.rotate(-40)
    p.drawRoundedRect(QRectF(-26, -13, 52, 26), 6, 6)
    p.drawLine(QPointF(-6, -13), QPointF(-6, 13))
    p.restore()
    p.drawLine(QPointF(30, 62), QPointF(62, 62))


def _draw(p: QPainter, c: QColor) -> None:           # карандаш
    p.drawPolygon(QPolygonF([QPointF(14, 58), QPointF(18, 42), QPointF(46, 14), QPointF(58, 26), QPointF(30, 54)]))
    p.drawLine(QPointF(40, 20), QPointF(52, 32))


def _mark(p: QPainter, c: QColor) -> None:           # картинка в рамке
    p.drawRoundedRect(QRectF(10, 14, 52, 44), 5, 5)
    p.drawPolyline(QPolygonF([QPointF(14, 50), QPointF(28, 34), QPointF(38, 44), QPointF(46, 36), QPointF(58, 50)]))
    p.drawEllipse(QPointF(46, 26), 4, 4)


def _play(p: QPainter, c: QColor) -> None:
    p.setBrush(c)
    p.drawPolygon(QPolygonF([QPointF(25, 16), QPointF(55, 36), QPointF(25, 56)]))


def _pause(p: QPainter, c: QColor) -> None:
    p.setBrush(c)
    p.drawRoundedRect(QRectF(20, 17, 10, 38), 2, 2)
    p.drawRoundedRect(QRectF(42, 17, 10, 38), 2, 2)


def _prev(p: QPainter, c: QColor) -> None:           # на кадр назад
    p.setBrush(c)
    p.drawPolygon(QPolygonF([QPointF(52, 18), QPointF(27, 36), QPointF(52, 54)]))
    p.drawLine(QPointF(18, 18), QPointF(18, 54))


def _next(p: QPainter, c: QColor) -> None:           # на кадр вперёд
    p.setBrush(c)
    p.drawPolygon(QPolygonF([QPointF(20, 18), QPointF(45, 36), QPointF(20, 54)]))
    p.drawLine(QPointF(54, 18), QPointF(54, 54))


def _volume(p: QPainter, c: QColor) -> None:
    p.setBrush(c)
    p.drawPolygon(QPolygonF([QPointF(10, 27), QPointF(22, 27), QPointF(38, 13), QPointF(38, 59), QPointF(22, 45), QPointF(10, 45)]))
    p.setBrush(Qt.BrushStyle.NoBrush)
    p.drawArc(QRectF(36, 22, 20, 28), -60 * 16, 120 * 16)


def _mute(p: QPainter, c: QColor) -> None:           # динамик с крестиком — звук выключен
    p.setBrush(c)
    p.drawPolygon(QPolygonF([QPointF(10, 27), QPointF(22, 27), QPointF(38, 13), QPointF(38, 59), QPointF(22, 45), QPointF(10, 45)]))
    p.setBrush(Qt.BrushStyle.NoBrush)
    p.drawLine(QPointF(45, 28), QPointF(61, 44))
    p.drawLine(QPointF(61, 28), QPointF(45, 44))


def _full(p: QPainter, c: QColor) -> None:           # четыре уголка — на весь экран
    for sx, sy in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
        p.drawPolyline(QPolygonF([QPointF(36 + 24 * sx, 36 + 9 * sy), QPointF(36 + 24 * sx, 36 + 24 * sy), QPointF(36 + 9 * sx, 36 + 24 * sy)]))


def _zoom(p: QPainter, c: QColor) -> None:           # лупа — приближение картинки
    p.drawEllipse(QPointF(31, 31), 17, 17)
    p.drawLine(QPointF(44, 44), QPointF(59, 59))


def _zoom_in(p: QPainter, c: QColor) -> None:
    _zoom(p, c)
    p.drawLine(QPointF(23, 31), QPointF(39, 31))
    p.drawLine(QPointF(31, 23), QPointF(31, 39))


def _zoom_out(p: QPainter, c: QColor) -> None:
    _zoom(p, c)
    p.drawLine(QPointF(23, 31), QPointF(39, 31))


def _undo(p: QPainter, c: QColor) -> None:
    p.drawPolyline(QPolygonF([QPointF(25, 13), QPointF(11, 27), QPointF(25, 41)]))
    path = QPainterPath()
    path.moveTo(11, 27)
    path.lineTo(43, 27)
    path.arcTo(QRectF(27, 27, 32, 32), 90, -180)
    path.lineTo(27, 59)
    p.drawPath(path)


def _redo(p: QPainter, c: QColor) -> None:
    p.drawPolyline(QPolygonF([QPointF(47, 13), QPointF(61, 27), QPointF(47, 41)]))
    path = QPainterPath()
    path.moveTo(61, 27)
    path.lineTo(29, 27)
    path.arcTo(QRectF(13, 27, 32, 32), 90, 180)
    path.lineTo(45, 59)
    p.drawPath(path)


def _free(p: QPainter, c: QColor) -> None:           # линия от руки
    path = QPainterPath()
    path.moveTo(12, 50)
    path.cubicTo(20, 18, 32, 18, 36, 36)
    path.cubicTo(40, 54, 52, 54, 60, 22)
    p.drawPath(path)


def _rect(p: QPainter, c: QColor) -> None:
    p.drawRoundedRect(QRectF(12, 18, 48, 36), 2, 2)


def _ellipse(p: QPainter, c: QColor) -> None:
    p.drawEllipse(QRectF(11, 16, 50, 40))


def _poly(p: QPainter, c: QColor) -> None:           # контур по точкам
    pts = [QPointF(14, 22), QPointF(40, 12), QPointF(60, 34), QPointF(44, 60), QPointF(16, 50)]
    p.drawPolygon(QPolygonF(pts))
    p.setBrush(c)
    for q in pts:
        p.drawEllipse(q, 4.5, 4.5)


def _object(p: QPainter, c: QColor) -> None:         # рамка, а в ней — найденная форма предмета
    dash = _pen(c, 4)
    dash.setStyle(Qt.PenStyle.DashLine)
    p.setPen(dash)
    p.drawRect(QRectF(8, 10, 56, 52))
    p.setPen(Qt.PenStyle.NoPen)
    p.setBrush(c)
    blob = QPainterPath()
    blob.moveTo(36, 20)
    blob.cubicTo(52, 20, 56, 36, 50, 46)
    blob.cubicTo(44, 56, 24, 56, 20, 44)
    blob.cubicTo(16, 32, 22, 20, 36, 20)
    p.drawPath(blob)


def _line(p: QPainter, c: QColor) -> None:
    p.drawLine(QPointF(14, 58), QPointF(58, 14))


def _arrow(p: QPainter, c: QColor) -> None:
    p.drawLine(QPointF(14, 58), QPointF(56, 16))
    p.drawPolyline(QPolygonF([QPointF(32, 16), QPointF(56, 16), QPointF(56, 40)]))


def _trash(p: QPainter, c: QColor) -> None:          # корзина
    p.drawLine(QPointF(12, 20), QPointF(60, 20))
    p.drawLine(QPointF(28, 20), QPointF(30, 11))
    p.drawLine(QPointF(30, 11), QPointF(42, 11))
    p.drawLine(QPointF(42, 11), QPointF(44, 20))
    p.drawPolyline(QPolygonF([QPointF(18, 20), QPointF(22, 61), QPointF(50, 61), QPointF(54, 20)]))
    p.drawLine(QPointF(30, 31), QPointF(31, 50))
    p.drawLine(QPointF(42, 31), QPointF(41, 50))


_SHAPES = {"trash": _trash, "free": _free, "rect": _rect, "ellipse": _ellipse, "line": _line, "arrow": _arrow, "undo": _undo, "redo": _redo, "play": _play, "pause": _pause, "prev": _prev, "next": _next, "volume": _volume, "mute": _mute, "full": _full, "zoom": _zoom, "zoom_in": _zoom_in, "zoom_out": _zoom_out, "cursor": _cursor, "razor": _razor, "marker": _marker, "magnet": _magnet, "key": _key, "record": _record, "tracker": _tracker, "montage": _montage,
           "subs": _subs, "clean": _clean, "draw": _draw, "mark": _mark, "poly": _poly, "object": _object}


def icon(name: str, colour: str = "#a6a6b2", active: str = "#ffffff") -> QIcon:
    """Значок по имени: обычный цвет и цвет для нажатой (включённой) кнопки."""
    result = QIcon()
    for value, state in ((colour, QIcon.State.Off), (active, QIcon.State.On)):
        pixmap = QPixmap(SIZE, SIZE)
        pixmap.fill(Qt.GlobalColor.transparent)
        p = QPainter(pixmap)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        c = QColor(value)
        p.setPen(_pen(c))
        p.setBrush(Qt.BrushStyle.NoBrush)
        _SHAPES[name](p, c)
        p.end()
        result.addPixmap(pixmap, QIcon.Mode.Normal, state)
        result.addPixmap(pixmap, QIcon.Mode.Active, state)
    return result


_rotate_cursor = None


def rotate_cursor():
    """Курсор поворота: дуга со стрелкой на конце. Белая с тёмной каймой — видна и на светлом, и на тёмном кадре."""
    global _rotate_cursor
    if _rotate_cursor is None:
        import math
        from PySide6.QtGui import QCursor
        side = 32
        pm = QPixmap(side, side)
        pm.fill(Qt.GlobalColor.transparent)
        p = QPainter(pm)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        c, r = side / 2, 9.0
        p.translate(c, c)
        p.scale(0.72, 0.72)                             # рисунок собран под 32 пикселя, а на видео нужен поменьше
        p.translate(-c, -c)
        box = QRectF(c - r, c - r, r * 2, r * 2)
        start, span = 80.0, 250.0                       # дуга идёт против часовой, стрелка — на её конце, справа
        arc = QPainterPath()
        arc.arcMoveTo(box, start)
        arc.arcTo(box, start, span)

        def head(angle: float, forward: int) -> QPolygonF:
            a = math.radians(angle)
            tip = QPointF(c + r * math.cos(a), c - r * math.sin(a))
            tx, ty = -math.sin(a) * forward, -math.cos(a) * forward       # касательная: куда смотрит стрелка
            nx, ny = math.cos(a), -math.sin(a)
            back = QPointF(tip.x() - tx * 2.0, tip.y() - ty * 2.0)
            return QPolygonF([QPointF(tip.x() + tx * 6.0, tip.y() + ty * 6.0),
                              QPointF(back.x() + nx * 4.6, back.y() + ny * 4.6),
                              QPointF(back.x() - nx * 4.6, back.y() - ny * 4.6)])

        heads = [head(start + span, 1)]
        for colour, width, edge in ((QColor(20, 20, 24), 5.0, 2.4), (QColor("#ffffff"), 2.2, 0.0)):
            pen = QPen(colour, width)
            pen.setCapStyle(Qt.PenCapStyle.FlatCap)
            p.setPen(pen)
            p.setBrush(Qt.BrushStyle.NoBrush)
            p.drawPath(arc)
            edge_pen = QPen(colour, edge) if edge else QPen(Qt.PenStyle.NoPen)
            edge_pen.setJoinStyle(Qt.PenJoinStyle.RoundJoin)
            p.setPen(edge_pen)
            p.setBrush(colour)
            for poly in heads:
                p.drawPolygon(poly)
        p.end()
        _rotate_cursor = QCursor(pm, side // 2, side // 2)
    return _rotate_cursor
