"""Рисунок: надписи от руки поверх видео — мышью или пером планшета с нажимом. Настройки пера — полоска под видео."""
from __future__ import annotations

import copy
import math

from PySide6.QtCore import QPointF, QRectF, QSize, Qt, Signal
from PySide6.QtGui import QColor, QPainter, QPainterPath, QPen
from PySide6.QtWidgets import QCheckBox, QGraphicsItem, QHBoxLayout, QLabel, QPushButton, QSpinBox, QWidget

from .icons import icon
from .widgets import JumpSlider, Segmented
from .color_picker import ColorButton
from .project import Drawing, Project
from .settings import Settings
from .subtitles import PaintCache


def stroke_bounds(strokes: list, width: float, height: float) -> QRectF:
    """Прямоугольник, который занимают штрихи, в пикселях кадра."""
    xs = [p[0] * width for s in strokes for p in s["points"]]
    ys = [p[1] * height for s in strokes for p in s["points"]]
    if not xs:
        return QRectF()
    pad = max(float(s.get("size", 8)) for s in strokes) * height / 1080.0 / 2 + 2
    return QRectF(min(xs) - pad, min(ys) - pad, max(xs) - min(xs) + 2 * pad, max(ys) - min(ys) + 2 * pad)


def erase(strokes: list, x: float, y: float, radius: float, aspect: float) -> list | None:
    """Стирает кусочки штрихов в круге (x, y — доли кадра, radius — доля высоты кадра). None, если ничего не задето."""
    out, touched = [], False
    for stroke in strokes:
        pts = stroke["points"]
        width = float(stroke.get("size", 8)) / 1080.0 / 2
        reach = radius + width

        def inside(p) -> bool:
            return ((p[0] - x) * aspect) ** 2 + (p[1] - y) ** 2 <= reach * reach

        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        if max(xs) < x - reach / aspect or min(xs) > x + reach / aspect or max(ys) < y - reach or min(ys) > y + reach:
            out.append(stroke)
            continue
        dense = [pts[0]]                       # длинные прямые отрезки дробим, иначе ластик снёс бы их целиком
        step = max(radius / 2, 0.002)
        for a, b in zip(pts, pts[1:]):
            n = int(math.hypot((b[0] - a[0]) * aspect, b[1] - a[1]) / step)
            dense += [[a[i] + (b[i] - a[i]) * k / (n + 1) for i in range(3)] for k in range(1, n + 1)]
            dense.append(b)
        if not any(inside(p) for p in dense):
            out.append(stroke)
            continue
        touched = True
        run: list = []
        for p in dense + [None]:
            if p is not None and not inside(p):
                run.append([round(p[0], 5), round(p[1], 5), round(p[2], 3)])
                continue
            if len(run) >= 2:
                piece = {**stroke, "points": run}
                piece.pop("fill", None)            # от разорванной фигуры остаётся контур, без заливки по хорде
                out.append(piece)
            run = []
    return out if touched else None


class DrawLayer(QGraphicsItem):
    """Слой в окне просмотра: показывает рисунки текущего момента, даёт двигать их и менять размер за углы."""

    def __init__(self, project: Project) -> None:
        super().__init__()
        self.project = project
        self.active: list[Drawing] = []
        self.selected: str | None = None
        self.cuts: dict = {}                     # id рисунка → область, где его закрывают маски и трекеры выше
        self.on_select = self.on_press = self.on_edit = self.on_release = None
        self._drag: dict | None = None
        self.setAcceptHoverEvents(True)
        self.setZValue(60)

    def _size(self) -> tuple[float, float]:
        return float(self.project.width), float(self.project.height)

    def boundingRect(self) -> QRectF:
        return QRectF(-200, -200, self.project.width + 400, self.project.height + 400)

    def shape(self) -> QPainterPath:
        path = QPainterPath()
        path.setFillRule(Qt.FillRule.WindingFill)        # два рисунка друг на друге — без «дыры» для мыши
        grab = self._grab()
        for drawing in self.active:
            path.addRect(stroke_bounds(drawing.strokes, *self._size()).adjusted(-grab, -grab, grab, grab))
        return path

    def _grab(self) -> float:
        return 12 * self.project.height / 1080.0

    def set_state(self, active: list[Drawing], selected: str | None) -> None:
        if active or self.active:
            self.prepareGeometryChange()
            self.active, self.selected = active, selected
            self.update()

    def _hit(self, pos: QPointF):
        grab = self._grab()
        ordered = sorted(self.active, key=lambda d: d.id != self.selected)      # выбранный рисунок проверяем первым
        for drawing in ordered:
            if self.project.is_locked(drawing.id):     # рисунок на заблокированной дорожке мышь не трогает
                continue
            rect = stroke_bounds(drawing.strokes, *self._size())
            if drawing.id == self.selected:
                corners = {"tl": rect.topLeft(), "tr": rect.topRight(), "bl": rect.bottomLeft(), "br": rect.bottomRight()}
                for name, corner in corners.items():
                    if abs(pos.x() - corner.x()) <= grab and abs(pos.y() - corner.y()) <= grab:
                        return drawing, rect, name
            if rect.adjusted(-grab / 2, -grab / 2, grab / 2, grab / 2).contains(pos):
                return drawing, rect, "move"
        return None

    def paint(self, painter: QPainter, _option, _widget=None) -> None:
        w, h = self._size()
        unit = h / 1080.0
        caches = self.__dict__.setdefault("_caches", {})
        for stale in set(caches) - {d.id for d in self.active}:
            del caches[stale]
        for drawing in self.active:
            # Готовый рисунок выводится сохранённой картинкой; заново штрихи чертятся, только когда он изменился.
            # Отпечаток: число штрихов и у каждого цвет, толщина, число точек, первая и последняя точка.
            mark = tuple((s.get("color"), s.get("size"), len(s["points"]), tuple(s["points"][0]), tuple(s["points"][-1]))
                         for s in drawing.strokes if s.get("points"))
            cache = caches.setdefault(drawing.id, PaintCache())
            cut = self.cuts.get(drawing.id)
            if cut is not None:                  # над рисунком стоит маска или трекер: в её области его не видно
                painter.save()
                seen = QPainterPath()
                seen.addRect(QRectF(-w, -h, w * 3, h * 3))
                painter.setClipPath(seen.subtracted(cut))
            cache.draw(painter, "", {"strokes": drawing.strokes}, w, h, extra=mark)
            if cut is not None:
                painter.restore()
            if drawing.id == self.selected and drawing.strokes:
                rect = stroke_bounds(drawing.strokes, w, h)
                painter.setBrush(Qt.BrushStyle.NoBrush)
                painter.setPen(QPen(QColor(0, 0, 0, 150), 3 * unit))
                painter.drawRect(rect)
                painter.setPen(QPen(QColor("#5fd6de"), 1.5 * unit, Qt.PenStyle.DashLine))
                painter.drawRect(rect)
                painter.setPen(QPen(QColor("#5fd6de"), 1.5 * unit))
                painter.setBrush(QColor("#ffffff"))
                size = 7 * unit
                for corner in (rect.topLeft(), rect.topRight(), rect.bottomLeft(), rect.bottomRight()):
                    painter.drawRect(QRectF(corner.x() - size, corner.y() - size, size * 2, size * 2))

    def hoverMoveEvent(self, e) -> None:
        hit = self._hit(e.pos())
        cursors = {"tl": Qt.CursorShape.SizeFDiagCursor, "br": Qt.CursorShape.SizeFDiagCursor,
                   "tr": Qt.CursorShape.SizeBDiagCursor, "bl": Qt.CursorShape.SizeBDiagCursor}
        self.setCursor(cursors.get(hit[2], Qt.CursorShape.SizeAllCursor) if hit else Qt.CursorShape.ArrowCursor)

    def mousePressEvent(self, e) -> None:
        hit = self._hit(e.pos())
        if not hit or e.button() != Qt.MouseButton.LeftButton:
            e.ignore()
            return
        drawing, rect, mode = hit
        if self.on_select and drawing.id != self.selected:
            self.on_select(drawing.id)
        self._drag = {"id": drawing.id, "mode": mode, "pos": e.scenePos(), "rect": QRectF(rect),
                      "strokes": copy.deepcopy(drawing.strokes), "moved": False}
        e.accept()

    def mouseMoveEvent(self, e) -> None:
        d = self._drag
        if not d or not self.on_edit:
            return
        w, h = self._size()
        dx, dy = e.scenePos().x() - d["pos"].x(), e.scenePos().y() - d["pos"].y()
        if not d["moved"]:
            if abs(dx) + abs(dy) < 2:
                return
            d["moved"] = True
            if self.on_press:
                self.on_press()
        rect = d["rect"]
        if d["mode"] == "move":
            if e.modifiers() & Qt.KeyboardModifier.ShiftModifier:          # Shift — только по одной оси
                dx, dy = (dx, 0.0) if abs(dx) >= abs(dy) else (0.0, dy)
            strokes = [{**s, "points": [[p[0] + dx / w, p[1] + dy / h, p[2]] for p in s["points"]]} for s in d["strokes"]]
        else:                                   # тянем угол: рисунок растёт целиком, противоположный угол стоит на месте
            anchor = {"tl": rect.bottomRight(), "tr": rect.bottomLeft(), "bl": rect.topRight(), "br": rect.topLeft()}[d["mode"]]
            corner = {"tl": rect.topLeft(), "tr": rect.topRight(), "bl": rect.bottomLeft(), "br": rect.bottomRight()}[d["mode"]]
            before = math.hypot(corner.x() - anchor.x(), corner.y() - anchor.y())
            after = math.hypot(corner.x() + dx - anchor.x(), corner.y() + dy - anchor.y())
            k = max(0.05, min(20.0, after / max(1.0, before)))
            ax, ay = anchor.x() / w, anchor.y() / h
            strokes = [{**s, "size": round(max(0.5, float(s.get("size", 8)) * k), 2),
                        "points": [[ax + (p[0] - ax) * k, ay + (p[1] - ay) * k, p[2]] for p in s["points"]]} for s in d["strokes"]]
        self.on_edit(d["id"], strokes)

    def mouseReleaseEvent(self, _e) -> None:
        d, self._drag = self._drag, None
        if d and d["moved"]:
            if self.on_edit:                    # после переноса округляем координаты, чтобы проект не раздувался
                shown = next((x for x in self.active if x.id == d["id"]), None)     # то, что видно (у прицепленного — копия)
                if shown:
                    self.on_edit(d["id"], [{**s, "points": [[round(p[0], 5), round(p[1], 5), p[2]] for p in s["points"]]}
                                           for s in shown.strokes])
            if self.on_release:
                self.on_release()


class DrawPanel(QWidget):
    aboutToChange = Signal()
    changed = Signal()
    penToggled = Signal(bool)
    eraserToggled = Signal(bool)
    penChanged = Signal()

    def __init__(self, project: Project, settings: Settings) -> None:
        super().__init__()
        self.project, self.settings = project, settings
        self.selected: str | None = None
        self.playhead = 0
        # панель — узкая полоска: встаёт в строку под видео, пока включён карандаш
        root = QHBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(8)
        self.count_label, self.hint, self.state = QLabel(self), QLabel(self), QLabel(self)   # тексты подсказок: их показывает окно
        self.pen = QPushButton(self)             # «карандаш включён» — сама кнопка стоит рядом с курсором и ножницами
        self.pen.setCheckable(True)
        self.pen.toggled.connect(self._pen_toggled)
        for hidden in (self.count_label, self.hint, self.state, self.pen):
            hidden.hide()
        line = QWidget()
        line.setObjectName("barSep")
        line.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        line.setFixedSize(1, 18)
        root.addWidget(line)
        # чем рисует перо: от руки или фигурой
        self.shape = Segmented()
        for kind, tip in (("free", "От руки"), ("rect", "Прямоугольник (Shift — квадрат)"), ("ellipse", "Овал (Shift — круг)"),
                          ("line", "Линия (Shift — ровно по горизонтали, вертикали или под 45°)"), ("arrow", "Стрелка (Shift — ровно)")):
            self.shape.addItem("", kind, icon(kind), tip)
        for btn in self.shape.findChildren(QPushButton):
            btn.setIconSize(QSize(15, 15))
            btn.setFixedSize(28, 22)
        self.shape.layout().setContentsMargins(2, 2, 2, 2)
        self.shape.setCurrentIndex(max(0, self.shape.findData(settings.pen_shape)))
        self.shape.activated.connect(self._shape_changed)
        self.shape.setFixedWidth(self.shape.sizeHint().width())
        root.addWidget(self.shape)
        self.color = ColorButton("Цвет пера", settings)
        self.color.set_color(settings.pen_color)
        self.color.colorChanged.connect(self._color_changed)
        self.color.setToolTip("Цвет пера")
        root.addWidget(self.color)
        self.size = QSpinBox()
        self.size.setRange(1, 200)
        self.size.setFixedWidth(46)
        self.size.setKeyboardTracking(False)
        self.size.setButtonSymbols(QSpinBox.ButtonSymbols.NoButtons)
        self.size.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
        self.size.setToolTip("Толщина пера. От неё же зависит размер ластика.")
        self.size_bar = JumpSlider(Qt.Orientation.Horizontal)
        self.size_bar.setRange(1, 60)
        self.size_bar.setFixedWidth(70)
        self.size_bar.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.size_bar.setToolTip(self.size.toolTip())
        self.size.setValue(settings.pen_size)
        self.size_bar.setValue(settings.pen_size)
        self.size_bar.valueChanged.connect(self.size.setValue)
        self.size.valueChanged.connect(self._size_changed)
        root.addWidget(self.size_bar)
        root.addWidget(self.size)
        self.fill = QCheckBox("Залить")
        self.fill.setToolTip("Прямоугольник и овал — сплошные, цветом пера. Удобно закрыть кусок кадра.")
        self.fill.setChecked(settings.pen_fill)
        self.fill.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.fill.toggled.connect(self._fill_changed)
        root.addWidget(self.fill)
        root.addStretch(1)
        self.eraser = QPushButton()
        self.eraser.setObjectName("toolToggle")
        self.eraser.setIcon(icon("clean", "#dcdce4", "#ffffff"))
        self.eraser.setIconSize(QSize(15, 15))
        self.eraser.setToolTip("Ластик: водите по рисунку с зажатой левой кнопкой. Размер зависит от толщины пера.\n"
                               "Нажмите ещё раз — вернётся перо.")
        self.eraser.setCheckable(True)
        self.eraser.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.eraser.toggled.connect(self._eraser_toggled)
        self.eraser.clicked.connect(lambda on: None if on else self.set_pen(True))   # выключили ластик — снова перо
        root.addWidget(self.eraser)
        self.undo_stroke = self._button("", self.remove_last)
        self.undo_stroke.hide()                  # последний штрих убирает обычная отмена (Ctrl+Z)
        self.clear = self._button("", self.clear_all)
        self.clear.setObjectName("barIcon")
        self.clear.setIcon(icon("trash", "#b9b9c4", "#b9b9c4"))
        self.clear.setIconSize(QSize(15, 15))
        self.clear.setFixedSize(26, 26)
        self.clear.setToolTip("Стереть рисунок, который сейчас на кадре")
        root.addWidget(self.clear)
        self.fill.setEnabled(settings.pen_shape in ("rect", "ellipse"))
        self._pen_toggled(False)
        self.reload()
        self._full_width = root.sizeHint().width()

    def minimumSizeHint(self) -> QSize:
        """Самое узкое: формы, цвет, ластик и «стереть» — меньше полоска не сжимается."""
        gone = self.size_bar.width() + self.fill.sizeHint().width() + self.size.width() + 24
        return QSize(self._full_width - gone, super().minimumSizeHint().height())

    def resizeEvent(self, event) -> None:
        """В узком окне по очереди уходят ползунок толщины, «Залить» и число — формы и цвет видны всегда."""
        super().resizeEvent(event)
        room = self.width()
        need = self._full_width
        self.size_bar.setVisible(room >= need)
        need -= self.size_bar.width() + 8
        self.fill.setVisible(room >= need)
        need -= self.fill.sizeHint().width() + 8
        self.size.setVisible(room >= need)

    def _button(self, text: str, slot) -> QPushButton:
        btn = QPushButton(text)
        btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        btn.clicked.connect(lambda: slot())
        return btn

    SHAPE_HINTS = {
        "rect": "Тяните мышью по видео от угла до угла — получится прямоугольник. С Shift — квадрат.",
        "ellipse": "Тяните мышью по видео — получится овал. С Shift — ровный круг.",
        "line": "Тяните мышью от начала до конца линии. С Shift — ровно по горизонтали, вертикали или под 45°.",
        "arrow": "Тяните мышью от хвоста к острию стрелки. С Shift — ровно по горизонтали, вертикали или под 45°.",
    }

    def _shape_changed(self, _index: int = 0) -> None:
        kind = self.shape.currentData() or "free"
        self.settings.pen_shape = kind
        self.settings.save()
        self.fill.setEnabled(kind in ("rect", "ellipse"))
        self.penChanged.emit()
        if self.pen.isChecked():
            self._pen_toggled(True)                # подсказка — под выбранную фигуру
        else:
            self.set_pen(True)                     # выбрали фигуру — сразу можно рисовать

    def _fill_changed(self, on: bool) -> None:
        self.settings.pen_fill = on
        self.settings.save()
        self.penChanged.emit()

    def _eraser_toggled(self, on: bool) -> None:
        if on:
            self.set_pen(False)
            self.hint.setText("Водите по рисунку с зажатой левой кнопкой — стирается то, что под кружком. Размер ластика "
                              "зависит от толщины пера. Esc или правая кнопка мыши — закончить.")
        elif not self.pen.isChecked():
            self._pen_toggled(False)
        self.eraserToggled.emit(on)

    def set_eraser(self, on: bool) -> None:
        if self.eraser.isChecked() != on:
            self.eraser.setChecked(on)

    def _pen_toggled(self, on: bool) -> None:
        if on:
            self.set_eraser(False)
        kind = self.settings.pen_shape
        self.hint.setText(
            (self.SHAPE_HINTS[kind] + " Esc или правая кнопка мыши — закончить.") if on and kind in self.SHAPE_HINTS else
            "Пишите прямо по видео, зажав левую кнопку мыши. С графическим планшетом толщина линии зависит от нажима пера. "
            "Ctrl+Z убирает последний штрих. Esc или правая кнопка мыши — закончить." if on else
            "")
        self.penToggled.emit(on)

    def set_pen(self, on: bool) -> None:
        if self.pen.isChecked() != on:
            self.pen.setChecked(on)

    def _color_changed(self, value: str) -> None:
        self.settings.pen_color = value
        self.settings.save()
        self.penChanged.emit()

    def _size_changed(self, value: int) -> None:
        self.size_bar.blockSignals(True)
        self.size_bar.setValue(value)
        self.size_bar.blockSignals(False)
        self.settings.pen_size = value
        self.settings.save()
        self.penChanged.emit()

    # ---------- рисунок под курсором ----------
    def current(self) -> Drawing | None:
        """Рисунок, с которым сейчас работаем: выбранный на таймлайне или тот, что виден под курсором времени."""
        found = self.project.find(self.selected)
        if found and isinstance(found[1], Drawing) and found[1].start <= self.playhead < found[1].end:
            return found[1]
        here = self.project.drawings_at(self.playhead)
        return here[-1] if here else None

    def remove_last(self) -> None:
        drawing = self.current()
        if drawing and drawing.strokes:
            self.aboutToChange.emit()
            group = drawing.strokes.pop().get("group")
            while group and drawing.strokes and drawing.strokes[-1].get("group") == group:
                drawing.strokes.pop()             # фигура из нескольких штрихов (стрелка) уходит целиком
            if not drawing.strokes:
                self.project.remove(drawing.id)
            self.changed.emit()

    def clear_all(self) -> None:
        drawing = self.current()
        if drawing:
            self.aboutToChange.emit()
            self.project.remove(drawing.id)
            self.changed.emit()

    def reload(self) -> None:
        drawing = self.current()
        self.undo_stroke.setEnabled(bool(drawing))
        self.clear.setEnabled(bool(drawing))
        self.count_label.setText(f"штрихов: {len(drawing.strokes)}" if drawing else "здесь рисунка нет")
        self.state.setText(f"В этом месте есть рисунок, штрихов: {len(drawing.strokes)}. Новые штрихи добавятся к нему." if drawing
                           else "В этом месте рисунка пока нет: первый штрих создаст новый.")
