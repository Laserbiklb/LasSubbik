"""Общие мелкие элементы интерфейса."""
from __future__ import annotations

from PySide6.QtCore import QEasingCurve, QEvent, QObject, QSize, QPoint, QPropertyAnimation, QRect, QRectF, Qt, QTimer, QVariantAnimation, Signal
from PySide6.QtGui import QColor, QPainter
from PySide6.QtWidgets import QButtonGroup, QGraphicsOpacityEffect, QGridLayout, QHBoxLayout, QLabel, QPushButton, QScrollArea, QSlider, QStyle, QStyleOptionSlider, QVBoxLayout, QWidget


class JumpSlider(QSlider):
    """Ползунок, у которого щелчок по полосе сразу ставит бегунок в это место (и его можно тут же тянуть дальше)."""

    def mousePressEvent(self, e) -> None:
        if e.button() == Qt.MouseButton.LeftButton and self.orientation() == Qt.Orientation.Horizontal:
            option = QStyleOptionSlider()
            self.initStyleOption(option)
            style = self.style()
            handle = style.subControlRect(QStyle.ComplexControl.CC_Slider, option, QStyle.SubControl.SC_SliderHandle, self)
            if not handle.contains(e.position().toPoint()):
                groove = style.subControlRect(QStyle.ComplexControl.CC_Slider, option, QStyle.SubControl.SC_SliderGroove, self)
                span = max(1, groove.width() - handle.width())
                x = int(e.position().x() - groove.x() - handle.width() / 2)
                value = QStyle.sliderValueFromPosition(self.minimum(), self.maximum(), max(0, min(span, x)), span)
                changed = value != self.value()
                self.blockSignals(True)            # сначала тихо ставим бегунок под мышь…
                self.setValue(value)
                self.blockSignals(False)
                super().mousePressEvent(e)         # …затем обычное нажатие: бегунок «схвачен», можно тянуть
                if changed:
                    self.valueChanged.emit(self.value())
                return
        super().mousePressEvent(e)


BIG = 16777215          # «без ограничения» для высоты виджета


class FitScroll(QScrollArea):
    """Прокрутка только по вертикали, но не уже своего содержимого.
    Минимальная ширина считается заново при каждом изменении содержимого (открыли раздел, поменялся
    шрифт или масштаб Windows) — поэтому кнопки и поля справа никогда не уезжают за край панели."""

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setWidgetResizable(True)
        self.setFrameShape(QScrollArea.Shape.NoFrame)
        self.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)

    def setWidget(self, widget: QWidget) -> None:
        super().setWidget(widget)
        widget.installEventFilter(self)

    def eventFilter(self, obj, event) -> bool:
        if obj is self.widget() and event.type() == QEvent.Type.LayoutRequest:
            self.updateGeometry()
        return super().eventFilter(obj, event)

    def minimumSizeHint(self) -> QSize:
        hint = super().minimumSizeHint()
        body = self.widget()
        if body is None:
            return hint
        bar = self.verticalScrollBar().sizeHint().width()          # место под полосу прокрутки — всегда
        width = max(body.minimumSizeHint().width(), body.minimumWidth()) + bar + 2 * self.frameWidth()
        return QSize(max(hint.width(), width), hint.height())


class Squeeze(QObject):
    """Когда полосе не хватает ширины (маленький экран, крупный масштаб Windows), по очереди
    упрощает второстепенное — прячет подписи, номер кадра, громкость — вместо того чтобы
    кнопки уезжали за край окна. Шаги — функции step(compact: bool), первые убираются первыми."""

    def __init__(self, host: QWidget, steps, lower_minimum: bool = False, need=None) -> None:
        super().__init__(host)
        self.host = host
        self.need = need                         # своя мерка ширины (например, когда середина должна стоять по центру)
        self.steps = list(steps)
        self.lower_minimum = lower_minimum       # и окну разрешить быть уже: минимум — как в самом сжатом виде
        self._busy = False
        host.installEventFilter(self)

    def eventFilter(self, obj, event) -> bool:
        if obj is self.host and event.type() in (QEvent.Type.Resize, QEvent.Type.Show, QEvent.Type.Polish):
            self.apply()
        return False

    def _need(self) -> int:
        if self.need is not None:
            return self.need()
        layout = self.host.layout()
        if layout is not None:
            layout.invalidate()
            return layout.sizeHint().width()
        return self.host.sizeHint().width()

    def apply(self) -> None:
        if self._busy:
            return
        self._busy = True
        try:
            if self.lower_minimum and self.host.minimumWidth() == 0:
                for step in self.steps:
                    step(True)
                layout = self.host.layout()
                layout.invalidate()
                self.host.setMinimumWidth(layout.minimumSize().width())
            for step in reversed(self.steps):
                step(False)
            for step in self.steps:
                if self._need() <= self.host.width():
                    break
                step(True)
        finally:
            self._busy = False


ANIMATE = True          # «Анимация интерфейса» в настройках: выключена — всё меняется сразу


def fade_in(widget: QWidget, ms: int = 150) -> None:
    """Плавное появление: виджет проявляется за ms. После показа эффект снимается, чтобы не тормозить отрисовку.
    Годится для небольших деталей (кнопка, полоска): большую панель так проявлять дорого и текст в ней мутнеет."""
    old = getattr(widget, "_fade", None)
    if old is not None:
        old.stop()
    if not ANIMATE:
        if widget.graphicsEffect() is not None:
            widget.setGraphicsEffect(None)
        widget._fade = None
        return
    effect = QGraphicsOpacityEffect(widget)
    effect.setOpacity(0.0)
    widget.setGraphicsEffect(effect)
    anim = QPropertyAnimation(effect, b"opacity", widget)
    anim.setDuration(ms)
    anim.setStartValue(0.0)
    anim.setEndValue(1.0)
    anim.setEasingCurve(QEasingCurve.Type.OutCubic)

    def done() -> None:
        if widget.graphicsEffect() is effect:
            widget.setGraphicsEffect(None)
        widget._fade = None
    anim.finished.connect(done)
    widget._fade = anim
    anim.start()


def tween_height(widget: QWidget, old: int, ms: int = 160) -> None:
    """Блок изменил содержимое и стал выше или ниже: высота доезжает плавно, всё под ним не прыгает.
    old — высота до изменения. Вызывать сразу после того, как содержимое показано или спрятано.

    На время движения раскладка внутри блока замирает в готовом виде: содержимое не сплющивается, а открывается
    из-под края, как из-под шторки."""
    prev = getattr(widget, "_tween", None)
    if prev is not None:
        prev.stop()
        _tween_end(widget)
    layout = widget.layout()
    if layout is None:
        return
    if not ANIMATE or not widget.isVisible() or old <= 0:
        return
    from PySide6.QtWidgets import QLayout
    inner = widget.findChildren(QLayout)            # только что спрятанное и показанное ещё не учтено в размерах —
    for lay in inner:                               # пересчитываем сразу, не дожидаясь очереди событий
        lay.invalidate()
    for lay in reversed(inner):                     # снизу вверх: вложенный блок сообщает свой новый размер внешнему
        lay.activate()
    layout.invalidate()
    layout.activate()
    new = widget.sizeHint().height()
    if layout.hasHeightForWidth():                  # внутри есть текст с переносами: высота зависит от ширины блока
        new = layout.totalHeightForWidth(widget.width())
    if abs(new - old) < 3:
        return
    grow = new > old                    # растём — открываем по максимальной высоте, сжимаемся — держим минимальную
    layout.setGeometry(QRect(0, 0, widget.width(), new))     # содержимое сразу встаёт так, как будет в конце…
    layout.setEnabled(False)                                 # …и не двигается, пока блок доезжает
    anim = QPropertyAnimation(widget, b"maximumHeight" if grow else b"minimumHeight", widget)
    anim.setDuration(ms)
    anim.setStartValue(old)
    anim.setEndValue(new)
    anim.setEasingCurve(QEasingCurve.Type.OutCubic)
    anim.finished.connect(lambda: _tween_end(widget))
    area = widget.parentWidget()
    while area is not None and not isinstance(area, QScrollArea):
        area = area.parentWidget()
    if area is not None and area.widget() is not None and area.widget().layout() is not None:
        from PySide6.QtCore import QCoreApplication

        def follow(_value=None) -> None:        # прокручиваемая панель растёт вместе с блоком, а не кадром позже
            area.widget().layout().activate()
            QCoreApplication.sendEvent(area, QEvent(QEvent.Type.LayoutRequest))
        anim.valueChanged.connect(follow)
        anim.finished.connect(follow)
    widget._tween = anim
    if grow:
        widget.setMaximumHeight(old)
    else:
        widget.setMinimumHeight(old)
    anim.start()


def _tween_end(widget: QWidget) -> None:
    widget._tween = None
    widget.setMinimumHeight(0)
    widget.setMaximumHeight(16777215)
    layout = widget.layout()
    if layout is not None and not layout.isEnabled():
        layout.setEnabled(True)
        layout.invalidate()
        layout.activate()


def nudge_in(widget: QWidget, dy: int = 7, ms: int = 110) -> None:
    """Новое содержимое встаёт на место коротким движением снизу. Текст всё время чёткий, в отличие от проявления."""
    prev = getattr(widget, "_nudge", None)
    if prev is not None:
        prev.stop()
    if not ANIMATE or not widget.isVisible():
        return
    parent = widget.parentWidget()
    if parent is not None and parent.layout() is not None:
        parent.layout().activate()              # сначала пусть всё встанет по местам — от него и считаем
    home = widget.pos()
    anim = QPropertyAnimation(widget, b"pos", widget)
    anim.setDuration(ms)
    anim.setStartValue(home + QPoint(0, dy))
    anim.setEndValue(home)
    anim.setEasingCurve(QEasingCurve.Type.OutCubic)

    def done() -> None:
        widget._nudge = None
        if parent is not None and parent.layout() is not None:
            parent.layout().invalidate()        # если за это время всё переложили — встаём туда, куда положено
            parent.layout().activate()
    anim.finished.connect(done)
    widget._nudge = anim
    anim.start()


def smooth_scroll(bar, target: int, ms: int = 150) -> None:
    """Полоса прокрутки доезжает до места, а не перескакивает: видно, в какую сторону ушёл список."""
    prev = getattr(bar, "_glide", None)
    if prev is not None:
        prev.stop()
    if not ANIMATE or not bar.isVisible() and not bar.parentWidget().isVisible() or bar.value() == target:
        bar.setValue(target)
        return
    anim = QPropertyAnimation(bar, b"value", bar)
    anim.setDuration(ms)
    anim.setStartValue(bar.value())
    anim.setEndValue(target)
    anim.setEasingCurve(QEasingCurve.Type.OutCubic)
    bar._glide = anim
    anim.start()


class SlidePill(QWidget):
    """Плашка-переключатель, в которой подсветка выбранной кнопки не перескакивает, а переезжает.

    Передний край подсветки уходит быстрее заднего, поэтому на ходу она слегка растягивается, как резинка."""

    def __init__(self, colour: str = "#3d62a8", ground: str = "#101013") -> None:
        super().__init__()
        self.colour, self.ground = QColor(colour), QColor(ground)
        self._target: QWidget | None = None
        self._from = QRectF()
        self._shown = QRectF()
        self._anim = QVariantAnimation(self)
        self._anim.setDuration(180)
        self._anim.setStartValue(0.0)
        self._anim.setEndValue(1.0)
        self._anim.valueChanged.connect(self._step)
        self._fast = QEasingCurve(QEasingCurve.Type.OutCubic)
        self._slow = QEasingCurve(QEasingCurve.Type.InOutCubic)

    def select(self, button: QWidget) -> None:
        """Подсветка переезжает к этой кнопке. Пока окно не показано — встаёт сразу."""
        first = self._target is None or not self.isVisible() or self._shown.isEmpty() or not ANIMATE
        self._target = button
        if first:
            self._anim.stop()
            self._shown = QRectF(button.geometry())
            self.update()
            return
        self._from = QRectF(self._shown)
        self._anim.stop()
        self._anim.start()

    def _step(self, k: float) -> None:
        if self._target is None:
            return
        goal, start = QRectF(self._target.geometry()), self._from
        right = goal.center().x() >= start.center().x()
        lead = self._fast.valueForProgress(k)
        tail = 0.6 * lead + 0.4 * self._slow.valueForProgress(k)     # задний край чуть отстаёт: лёгкое растяжение, не резинка на пол-экрана
        left = start.left() + (goal.left() - start.left()) * (tail if right else lead)
        edge = start.right() + (goal.right() - start.right()) * (lead if right else tail)
        self._shown = QRectF(left, goal.top(), max(8.0, edge - left), goal.height())
        self.update()

    def resizeEvent(self, e) -> None:
        super().resizeEvent(e)
        if self._target is not None and self._anim.state() != QVariantAnimation.State.Running:
            self._shown = QRectF(self._target.geometry())

    def paintEvent(self, _e) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(self.ground)
        p.drawRoundedRect(QRectF(self.rect()), 9, 9)
        if self._target is not None:
            if self._anim.state() != QVariantAnimation.State.Running:
                self._shown = QRectF(self._target.geometry())      # кнопки могли сдвинуться — подсветка всегда под своей
            p.setBrush(self.colour)
            p.drawRoundedRect(self._shown, 6, 6)


class SlideGroup(QObject):
    """Подсветка выбранной кнопки в группе переезжает к новой, а не перескакивает.

    kind="pill" — плашка под кнопкой (переключатели «Курсор / Обрезка», «Объект / Плоскость / Форма»),
    kind="line" — полоска под вкладкой («Шрифт · Обводка · …»). Рисуется самим контейнером под кнопками;
    у самих кнопок выбранный фон или полоска становятся прозрачными (свойство slid в теме)."""

    def __init__(self, container: QWidget, buttons, kind: str = "pill", colour: str = "") -> None:
        super().__init__(container)
        self.container, self.kind = container, kind
        self.colour = QColor(colour or ("#3d62a8" if kind == "pill" else "#4a74c4"))
        self.buttons = list(buttons)
        self._from = QRectF()
        self._shown = QRectF()
        self._target: QWidget | None = None
        self._anim = QVariantAnimation(self)
        self._anim.setDuration(200)
        self._anim.setStartValue(0.0)
        self._anim.setEndValue(1.0)
        self._anim.setEasingCurve(QEasingCurve.Type.OutCubic)
        self._anim.valueChanged.connect(self._step)
        for btn in self.buttons:
            btn.setProperty("slid", True)
            btn.style().unpolish(btn)
            btn.style().polish(btn)
            btn.toggled.connect(lambda on, b=btn: on and self.select(b))
            btn.installEventFilter(self)
            if btn.isChecked():
                self._target = btn
        container.installEventFilter(self)

    def _goal(self, btn: QWidget) -> QRectF:
        g = QRectF(btn.geometry())
        if self.kind == "line":
            return QRectF(g.left(), self.container.height() - 2.0, g.width(), 2.0)
        return g

    def select(self, btn: QWidget) -> None:
        first = self._target is None or not self.container.isVisible() or self._shown.isEmpty() or not ANIMATE
        self._target = btn
        if first:
            self._anim.stop()
            self._shown = self._goal(btn)
            self.container.update()
            return
        self._from = QRectF(self._shown)
        self._anim.stop()
        self._anim.start()

    def _step(self, k) -> None:
        if self._target is None:
            return
        goal, start = self._goal(self._target), self._from
        k = float(k)
        self._shown = QRectF(start.left() + (goal.left() - start.left()) * k, start.top() + (goal.top() - start.top()) * k,
                             start.width() + (goal.width() - start.width()) * k, start.height() + (goal.height() - start.height()) * k)
        self.container.update()

    def eventFilter(self, obj, e) -> bool:
        if obj is not self.container:
            if e.type() in (QEvent.Type.Move, QEvent.Type.Resize, QEvent.Type.Show, QEvent.Type.Hide):
                self.container.update()          # кнопка сдвинулась или спряталась — подсветка за ней
            return False
        if e.type() != QEvent.Type.Paint:
            return False
        from PySide6.QtWidgets import QStyle, QStyleOption
        p = QPainter(self.container)
        opt = QStyleOption()
        opt.initFrom(self.container)
        self.container.style().drawPrimitive(QStyle.PrimitiveElement.PE_Widget, opt, p, self.container)   # фон и рамка из темы
        btn = self._target
        if btn is not None and btn.isChecked() and btn.isVisible():
            if self._anim.state() != QVariantAnimation.State.Running:
                self._shown = self._goal(btn)
            p.setRenderHint(QPainter.RenderHint.Antialiasing)
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(self.colour)
            if self.kind == "line":
                p.drawRect(self._shown)
            else:
                p.drawRoundedRect(self._shown, 5, 5)
        p.end()
        return True


class Segmented(QWidget):
    """Переключатель из двух-трёх вариантов: все видны сразу, выбор — один щелчок.

    Работает как выпадающий список (addItem, currentData, setCurrentIndex, findData, activated),
    поэтому ставится на его место без переделки остального кода."""

    activated = Signal(int)

    def __init__(self) -> None:
        super().__init__()
        self.setObjectName("seg")
        self.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        self._row = QHBoxLayout(self)
        self._row.setContentsMargins(3, 3, 3, 3)
        self._row.setSpacing(2)
        self._group = QButtonGroup(self)
        self._group.setExclusive(True)
        self._data: list = []
        self._group.idClicked.connect(self.activated.emit)

    def addItem(self, text: str, data=None, icon=None, tip: str = "") -> None:
        btn = QPushButton(text)
        if icon is not None:                     # вариант значком: подпись — во всплывающей подсказке
            btn.setIcon(icon)
            btn.setIconSize(QSize(18, 18))
        if tip:
            btn.setToolTip(tip)
        btn.setObjectName("segButton")
        btn.setCheckable(True)
        btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        btn.setCursor(Qt.CursorShape.PointingHandCursor)
        self._group.addButton(btn, len(self._data))
        self._data.append(data)
        self._row.addWidget(btn, 1)
        if len(self._data) == 1:
            btn.setChecked(True)
        if getattr(self, "_slide", None) is None:
            self._slide = SlideGroup(self, [])
        self._slide.buttons.append(btn)          # выбор переезжает плашкой
        btn.setProperty("slid", True)
        btn.toggled.connect(lambda on, b=btn: on and self._slide.select(b))
        btn.installEventFilter(self._slide)
        if btn.isChecked():
            self._slide.select(btn)

    def count(self) -> int:
        return len(self._data)

    def itemData(self, index: int):
        return self._data[index] if 0 <= index < len(self._data) else None

    def findData(self, data) -> int:
        return self._data.index(data) if data in self._data else -1

    def currentIndex(self) -> int:
        return self._group.checkedId()

    def currentData(self):
        return self.itemData(self._group.checkedId())

    def setCurrentIndex(self, index: int) -> None:
        btn = self._group.button(index)
        if btn is not None:
            btn.setChecked(True)


def seg_box(*buttons: QPushButton) -> QWidget:
    """Несколько независимых кнопок-переключателей в одной плашке (например, «Жирный» и «Курсив»)."""
    box = QWidget()
    box.setObjectName("seg")
    box.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
    row = QHBoxLayout(box)
    row.setContentsMargins(3, 3, 3, 3)
    row.setSpacing(2)
    for btn in buttons:
        btn.setObjectName("segButton")
        btn.setCheckable(True)
        btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        btn.setCursor(Qt.CursorShape.PointingHandCursor)
        row.addWidget(btn, 1)
    return box


def panel_header(title: str) -> tuple[QHBoxLayout, QLabel]:
    """Заголовок панели режима: название и справа от него короткая сводка («42 реплики»)."""
    row = QHBoxLayout()
    row.setSpacing(8)
    name = QLabel(title)
    name.setObjectName("panelTitle")
    count = QLabel()
    count.setObjectName("panelCount")
    row.addWidget(name)
    row.addWidget(count)
    row.addStretch(1)
    return row, count


def plural(n: int, one: str, few: str, many: str) -> str:
    """1 реплика, 2 реплики, 5 реплик."""
    if n % 10 == 1 and n % 100 != 11:
        return f"{n} {one}"
    if n % 10 in (2, 3, 4) and n % 100 not in (12, 13, 14):
        return f"{n} {few}"
    return f"{n} {many}"


class Section(QWidget):
    """Раздел панели, который сворачивается по щелчку на заголовок. В свёрнутом виде справа видна краткая сводка."""

    toggled = Signal(bool)

    def __init__(self, title: str, opened: bool = False) -> None:
        super().__init__()
        self.title = title
        col = QVBoxLayout(self)
        col.setContentsMargins(0, 0, 0, 0)
        col.setSpacing(0)
        self.header = QPushButton()
        self.header.setObjectName("sectionHeader")
        self.header.setCheckable(True)
        self.header.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.header.setCursor(Qt.CursorShape.PointingHandCursor)
        row = QHBoxLayout(self.header)
        row.setContentsMargins(2, 0, 4, 0)
        self.caption = QLabel()
        self.caption.setObjectName("sectionCaption")
        self.summary = QLabel()
        self.summary.setObjectName("sectionSummary")
        for label in (self.caption, self.summary):
            label.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents, True)
        row.addWidget(self.caption)
        row.addStretch(1)
        row.addWidget(self.summary)
        self.header.setFixedHeight(38)
        self.body = QWidget()
        self.grid = QGridLayout(self.body)
        self.grid.setContentsMargins(2, 4, 0, 12)
        self.grid.setHorizontalSpacing(8)
        self.grid.setVerticalSpacing(6)
        self.grid.setColumnMinimumWidth(0, 112)        # у всех разделов подписи одной ширины — ползунки стоят в линию
        self.grid.setColumnStretch(1, 1)
        col.addWidget(self.header)
        col.addWidget(self.body)
        self._slide = QPropertyAnimation(self.body, b"maximumHeight", self)
        self._slide.setDuration(170)
        self._slide.setEasingCurve(QEasingCurve.Type.OutCubic)
        self._slide.finished.connect(self._slide_done)
        self.header.toggled.connect(self._apply)
        self.header.setChecked(opened)
        self._apply(opened)

    TITLE = 44               # высота подписи раздела, когда на панели открыто несколько разделов сразу

    def as_tab(self, shown: bool, titled: bool = False, first: bool = False) -> None:
        """Раздел как вкладка: виден целиком или не виден вовсе. titled — с подписью сверху: так он выглядит,
        когда на высокой панели открыто несколько разделов друг под другом. Каждый раздел ниже первого отделён
        линией и отступом — чтобы «Обводка и тень» не казалась частью «Шрифта»."""
        self.tabbed = True
        self.header.setVisible(titled)
        if titled:
            self.header.setFixedHeight(self.TITLE)
            self.header.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents, True)
            self.header.layout().setContentsMargins(2, 14, 4, 2)
            self.header.setProperty("stacked", "first" if first else "next")
            self.header.style().unpolish(self.header)
            self.header.style().polish(self.header)
            self.caption.setText(self.title.upper())
            self.caption.setProperty("stacked", True)
            self.caption.style().unpolish(self.caption)
            self.caption.style().polish(self.caption)
            self.summary.hide()
        self._slide.stop()
        self.body.setMaximumHeight(BIG)
        self.body.setVisible(True)
        self.setVisible(shown)

    def _apply(self, opened: bool) -> None:
        if getattr(self, "tabbed", False):
            return
        self.caption.setText(("▾   " if opened else "▸   ") + self.title)
        self.summary.setVisible(not opened)
        self._slide.stop()
        if not self.isVisible():                 # при сборке окна и в скрытой панели — сразу, без движения
            self.body.setMaximumHeight(BIG)
            self.body.setVisible(opened)
        else:                                    # раздел плавно раскрывается и сворачивается
            start = self.body.height() if self.body.isVisible() else 0
            self.body.setMaximumHeight(start)
            self.body.setVisible(True)
            self._slide.setStartValue(start)
            self._slide.setEndValue(self.body.sizeHint().height() if opened else 0)
            self._slide.start()
        self.toggled.emit(opened)

    def _slide_done(self) -> None:
        self.body.setVisible(self.header.isChecked())
        self.body.setMaximumHeight(BIG)

    def set_open(self, opened: bool) -> None:
        self.header.setChecked(opened)

    def is_open(self) -> bool:
        return self.header.isChecked()

    def set_summary(self, text: str) -> None:
        self.summary.setText(text)

    def finish(self) -> None:
        """Вызывается после заполнения: строкам задаётся одинаковая высота."""
        for r in range(self.grid.rowCount()):
            self.grid.setRowMinimumHeight(r, 28)


class Toast(QLabel):
    """Короткое сообщение в углу окна: появляется на несколько секунд и исчезает само (или по щелчку)."""

    def __init__(self, parent: QWidget) -> None:
        super().__init__(parent)
        self.setObjectName("toast")
        self.setWordWrap(True)
        self.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        self.setMaximumWidth(460)
        self.timer = QTimer(self)
        self.timer.setSingleShot(True)
        self.timer.timeout.connect(self.fade_out)
        self._effect = QGraphicsOpacityEffect(self)
        self.setGraphicsEffect(self._effect)
        self._fade = QPropertyAnimation(self._effect, b"opacity", self)
        self._fade.setEasingCurve(QEasingCurve.Type.OutCubic)
        self._fade.finished.connect(self._fade_done)
        self._rise = QPropertyAnimation(self, b"pos", self)
        self._rise.setDuration(220)
        self._rise.setEasingCurve(QEasingCurve.Type.OutCubic)
        self._action = None                      # (подпись ссылки, что сделать) — например «Отменить»
        self._left = 0
        self._tick = QTimer(self)
        self._tick.setInterval(1000)
        self._tick.timeout.connect(self._count)
        self.linkActivated.connect(self._act)
        self.hide()

    def show_action(self, text: str, label: str, callback, seconds: int = 5) -> None:
        """Сообщение со ссылкой-действием и обратным отсчётом: «… Отменить (5)»."""
        self._action = (text, label, callback)
        self._left = seconds
        self.setTextInteractionFlags(Qt.TextInteractionFlag.LinksAccessibleByMouse)
        wide = self.fontMetrics().horizontalAdvance(f"{text}    {label} (00)") + 40   # в одну строку, если влезает
        self.setMinimumWidth(min(self.maximumWidth(), wide))
        self.show_text(self._action_html())
        self.timer.start(seconds * 1000)
        self._tick.start()

    def _action_html(self) -> str:
        text, label, _cb = self._action
        return (f"{text}&nbsp;&nbsp;<a href='act' style='color:#9cc0ff;font-weight:600;text-decoration:none'>"
                f"{label} ({self._left})</a>")

    def _count(self) -> None:
        if self._action is None:
            self._tick.stop()
            return
        self._left = max(0, self._left - 1)
        if self._left:
            self.setText(self._action_html())

    def _act(self, _link: str) -> None:
        action, self._action = self._action, None
        self._tick.stop()
        self.fade_out()
        if action is not None:
            action[2]()

    def show_text(self, text: str) -> None:
        if not text.endswith("</a>"):            # обычное сообщение сменило сообщение с действием
            self._action = None
            self._tick.stop()
            self.setTextInteractionFlags(Qt.TextInteractionFlag.NoTextInteraction)
            self.setMinimumWidth(0)
        self.setText(text)
        self.adjustSize()
        self._fade.stop()
        self._rise.stop()
        self.place()
        fresh = not self.isVisible()
        self.show()
        self.raise_()
        if fresh:                                # всплывает снизу и проявляется
            self._rise.setStartValue(self.pos() + QPoint(0, 14 if ANIMATE else 0))
            self._rise.setEndValue(self.pos())
            self._rise.start()
        self._fade.setDuration(200)
        self._fade.setStartValue(self._effect.opacity() if not fresh else 0.0)
        self._fade.setEndValue(1.0)
        self._fade.start()
        self.timer.start(int(min(11000, 3200 + len(text) * 45)))      # длинный текст висит дольше

    def fade_out(self) -> None:
        self.timer.stop()
        self._fade.stop()
        self._fade.setDuration(260)
        self._fade.setStartValue(self._effect.opacity())
        self._fade.setEndValue(0.0)
        self._fade.start()

    def _fade_done(self) -> None:
        if self._effect.opacity() <= 0.01:
            self._action = None
            self._tick.stop()
            self.hide()

    corner = "br"        # где показывать: br, bl, tr, tl — углы, c — посередине окна

    def place(self) -> None:
        parent = self.parentWidget()
        if parent is None:
            return
        pw, ph, w, h = parent.width(), parent.height(), self.width(), self.height()
        x = {"l": 18, "r": pw - w - 18}.get(self.corner[1:2], (pw - w) // 2)
        y = {"t": 74, "b": ph - h - 44}.get(self.corner[:1], (ph - h) // 2)    # сверху — под верхней полосой окна
        self.move(x, y)

    def mousePressEvent(self, e) -> None:
        if self._action is not None:             # щелчок по ссылке обработает QLabel
            super().mousePressEvent(e)
            return
        self.fade_out()
