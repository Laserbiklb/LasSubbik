"""Выбор цвета: квадрат оттенков, полоса тона, HEX, «Мои цвета» и пипетка, берущая цвет с любого места экрана."""
from __future__ import annotations

from PySide6.QtCore import QPoint, QPointF, QRect, QRectF, QSize, Qt, QTimer, Signal
from PySide6.QtGui import (
    QColor, QCursor, QGuiApplication, QIcon, QImage, QLinearGradient, QPainter, QPainterPath, QPen, QPixmap, QPolygonF,
    QRegularExpressionValidator,
)
from PySide6.QtWidgets import (
    QFrame, QGridLayout, QHBoxLayout, QLabel, QLineEdit, QPushButton, QSlider, QSpinBox, QVBoxLayout, QWidget,
)

from .colors import css, qcolor, to_text
from .settings import Settings

DEFAULT_COLORS = (
    "#ff00ff", "#ffffff", "#b0b0b0", "#7a7a7a", "#3d3d3d", "#000000", "#f5c518", "#ff8a00", "#ff2d55", "#e0109a",
    "#c026d3", "#1e90ff", "#22b14c", "#ffd6ea", "#ff9ecb", "#ff5fa2", "#e0457b", "#c2185b", "#9c1458", "#7a0f45",
    "#ffb3b3", "#ff8080", "#ff4d4d", "#e62020", "#c21807", "#99000d", "#ffc7a6", "#ff9e6b", "#ff7a33", "#e85d04",
    "#ffe5a3", "#ffd15c", "#ffbf1f", "#e0a100", "#fff3a6", "#f5e050", "#d4c000", "#c8f7b0", "#7ee081", "#2ecc71",
)
COLUMNS = 10
MAX_USER_COLORS = 30


class SVSquare(QWidget):
    """Квадрат: по горизонтали насыщенность, по вертикали яркость."""

    changed = Signal()

    def __init__(self) -> None:
        super().__init__()
        self.setFixedHeight(122)
        self.hue, self.sat, self.val = 0.0, 0.0, 1.0
        self.setCursor(Qt.CursorShape.CrossCursor)

    def paintEvent(self, _e) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        rect = QRectF(self.rect())
        clip = QPainterPath()
        clip.addRoundedRect(rect, 5, 5)
        p.setClipPath(clip)
        p.fillRect(rect, QColor.fromHsvF(self.hue, 1.0, 1.0))
        white = QLinearGradient(rect.topLeft(), rect.topRight())
        white.setColorAt(0, QColor(255, 255, 255, 255))
        white.setColorAt(1, QColor(255, 255, 255, 0))
        p.fillRect(rect, white)
        black = QLinearGradient(rect.topLeft(), rect.bottomLeft())
        black.setColorAt(0, QColor(0, 0, 0, 0))
        black.setColorAt(1, QColor(0, 0, 0, 255))
        p.fillRect(rect, black)
        p.setClipping(False)
        center = QPointF(self.sat * rect.width(), (1 - self.val) * rect.height())
        p.setPen(QPen(QColor("#000000"), 1))
        p.setBrush(QColor.fromHsvF(self.hue, self.sat, self.val))
        p.drawEllipse(center, 7, 7)
        p.setPen(QPen(QColor("#ffffff"), 2))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawEllipse(center, 6, 6)

    def _pick(self, e) -> None:
        self.sat = max(0.0, min(1.0, e.position().x() / max(1, self.width())))
        self.val = 1.0 - max(0.0, min(1.0, e.position().y() / max(1, self.height())))
        self.update()
        self.changed.emit()

    mousePressEvent = _pick
    mouseMoveEvent = _pick


class HueBar(QWidget):
    changed = Signal()

    def __init__(self) -> None:
        super().__init__()
        self.setFixedHeight(18)
        self.hue = 0.0
        self.setCursor(Qt.CursorShape.PointingHandCursor)

    def paintEvent(self, _e) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        bar = QRectF(8, 3, self.width() - 16, self.height() - 6)
        grad = QLinearGradient(bar.topLeft(), bar.topRight())
        for i in range(7):
            grad.setColorAt(i / 6, QColor.fromHsvF(min(i / 6, 0.999), 1.0, 1.0))
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(grad)
        p.drawRoundedRect(bar, bar.height() / 2, bar.height() / 2)
        x = bar.left() + self.hue * bar.width()
        p.setPen(QPen(QColor("#ffffff"), 2))
        p.setBrush(QColor.fromHsvF(min(self.hue, 0.999), 1.0, 1.0))
        p.drawEllipse(QPointF(x, self.height() / 2), 7, 7)

    def _pick(self, e) -> None:
        self.hue = max(0.0, min(0.999, (e.position().x() - 8) / max(1, self.width() - 16)))
        self.update()
        self.changed.emit()

    mousePressEvent = _pick
    mouseMoveEvent = _pick


class Swatch(QPushButton):
    removeRequested = Signal(str)

    def __init__(self, color: str, removable: bool) -> None:
        super().__init__()
        self.color, self.removable = color, removable
        self.setFixedSize(21, 21)
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setStyleSheet(f"QPushButton {{ background: {css(color)}; border: 1px solid #3a3a44; border-radius: 4px; padding: 0; }}"
                           "QPushButton:hover { border: 2px solid #ffffff; }")
        self.setToolTip(color.upper() + ("\nПравая кнопка — убрать" if removable else ""))

    def contextMenuEvent(self, _e) -> None:
        if self.removable:
            self.removeRequested.emit(self.color)


def dropper_icon() -> QIcon:
    """Значок пипетки, нарисованный в программе (в системных шрифтах такого символа может не быть)."""
    size = 72
    image = QImage(size, size, QImage.Format.Format_ARGB32_Premultiplied)
    image.fill(Qt.GlobalColor.transparent)
    p = QPainter(image)
    p.setRenderHint(QPainter.RenderHint.Antialiasing)
    p.translate(size / 2, size / 2)
    p.rotate(45)                               # пипетка лежит наискосок, носиком вниз-влево
    white = QColor("#f1f4fb")
    p.setPen(Qt.PenStyle.NoPen)
    p.setBrush(white)
    p.drawRoundedRect(QRectF(-11, -34, 22, 24), 9, 9)        # резиновая груша
    p.drawRoundedRect(QRectF(-15, -12, 30, 8), 3, 3)         # ободок
    p.setBrush(Qt.BrushStyle.NoBrush)
    p.setPen(QPen(white, 5, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
    p.drawPolygon(QPolygonF([QPointF(-8, -4), QPointF(8, -4), QPointF(8, 14), QPointF(0, 30), QPointF(-8, 14)]))   # стеклянная трубка
    p.end()
    return QIcon(QPixmap.fromImage(image))


class ScreenPicker(QWidget):
    """Пипетка: показывает снимок экрана поверх всего и лупу под курсором. Щелчок берёт цвет, Esc отменяет."""

    picked = Signal(str)
    ZOOM, RADIUS = 9, 46

    def __init__(self, pixmap: QPixmap | None = None, geometry: QRect | None = None) -> None:
        super().__init__(None, Qt.WindowType.FramelessWindowHint | Qt.WindowType.WindowStaysOnTopHint | Qt.WindowType.Tool)
        self.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        screen = QGuiApplication.screenAt(QCursor.pos()) or QGuiApplication.primaryScreen()
        self.shot = pixmap if pixmap is not None else screen.grabWindow(0)
        self.image = self.shot.toImage()
        self.setGeometry(geometry or screen.geometry())
        self.setMouseTracking(True)
        self.setCursor(Qt.CursorShape.BlankCursor)
        self.pos_ = self.mapFromGlobal(QCursor.pos())

    def start(self) -> None:
        self.show()
        self.raise_()
        self.activateWindow()
        self.setFocus()

    def color_at(self, pos: QPoint) -> QColor:
        ratio = self.image.width() / max(1, self.width())
        x = max(0, min(self.image.width() - 1, int(pos.x() * ratio)))
        y = max(0, min(self.image.height() - 1, int(pos.y() * ratio)))
        return QColor(self.image.pixel(x, y))

    def paintEvent(self, _e) -> None:
        p = QPainter(self)
        p.drawPixmap(self.rect(), self.shot)
        c, r, z = QPointF(self.pos_), self.RADIUS, self.ZOOM
        ratio = self.image.width() / max(1, self.width())
        side = 2 * r / z
        source = QRectF((c.x() - side / 2) * ratio, (c.y() - side / 2) * ratio, side * ratio, side * ratio)
        lens = QPainterPath()
        lens.addEllipse(c, r, r)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.save()
        p.setClipPath(lens)
        p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, False)
        p.drawPixmap(QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r), self.shot, source)
        p.restore()
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.setPen(QPen(QColor(0, 0, 0, 90), 1))
        p.drawEllipse(c, r + 5, r + 5)
        p.setPen(QPen(QColor("#ffffff"), 3))
        p.drawEllipse(c, r, r)
        p.setPen(QPen(QColor("#ffffff"), 1.5))
        p.drawEllipse(c, r + 4, r + 4)
        p.setRenderHint(QPainter.RenderHint.Antialiasing, False)
        cell = QRectF(c.x() - z / 2, c.y() - z / 2, z, z)       # точка, с которой берётся цвет
        p.setPen(QPen(QColor("#ffffff"), 1))
        p.drawRect(cell.adjusted(-1, -1, 1, 1))
        p.setPen(QPen(QColor("#000000"), 1))
        p.drawRect(cell)

    def mouseMoveEvent(self, e) -> None:
        self.pos_ = e.position().toPoint()
        self.update()

    def mousePressEvent(self, e) -> None:
        if e.button() == Qt.MouseButton.LeftButton:
            self.picked.emit(self.color_at(e.position().toPoint()).name())
        self.close()

    def keyPressEvent(self, e) -> None:
        if e.key() == Qt.Key.Key_Escape:
            self.close()


class ColorPopup(QFrame):
    colorChanged = Signal(str)

    def __init__(self, settings: Settings, parent: QWidget | None = None) -> None:
        super().__init__(parent, Qt.WindowType.Popup | Qt.WindowType.FramelessWindowHint)
        self.setObjectName("colorPopup")
        self.settings = settings
        self._updating = False
        self._picker: ScreenPicker | None = None
        self.setFixedWidth(262)

        root = QVBoxLayout(self)
        root.setContentsMargins(10, 10, 10, 10)
        root.setSpacing(8)
        self.square = SVSquare()
        self.square.changed.connect(self._from_widgets)
        root.addWidget(self.square)

        row = QHBoxLayout()
        row.setSpacing(6)
        self.dropper = QPushButton()
        self.dropper.setIcon(dropper_icon())
        self.dropper.setIconSize(QSize(18, 18))
        self.dropper.setObjectName("dropperButton")
        self.dropper.setFixedSize(28, 26)
        self.dropper.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.dropper.setToolTip("Пипетка: взять цвет с любого места экрана")
        self.dropper.clicked.connect(self.pick_from_screen)
        self.hue = HueBar()
        self.hue.changed.connect(self._from_widgets)
        row.addWidget(self.dropper)
        row.addWidget(self.hue, 1)
        root.addLayout(row)

        # непрозрачность: 100 % — сплошной цвет, 0 % — невидимый
        row = QHBoxLayout()
        label = QLabel("Непрозр.")
        label.setObjectName("progressDetail")
        label.setToolTip("Непрозрачность цвета: 100 % — сплошной, 0 % — совсем прозрачный")
        self.alpha_bar = QSlider(Qt.Orientation.Horizontal)
        self.alpha_bar.setRange(0, 100)
        self.alpha_bar.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.alpha_spin = QSpinBox()
        self.alpha_spin.setRange(0, 100)
        self.alpha_spin.setSuffix(" %")
        self.alpha_spin.setFixedWidth(62)
        self.alpha_bar.valueChanged.connect(self.alpha_spin.setValue)
        self.alpha_spin.valueChanged.connect(self._from_alpha)
        row.addWidget(label)
        row.addWidget(self.alpha_bar, 1)
        row.addWidget(self.alpha_spin)
        root.addLayout(row)
        self.alpha = 255

        row = QHBoxLayout()
        label = QLabel("Hex")
        label.setObjectName("progressDetail")
        self.hex = QLineEdit()
        self.hex.setMaxLength(9)
        self.hex.setToolTip("RRGGBB или RRGGBBAA — последние две цифры задают прозрачность (FF — сплошной, 00 — невидимый)")
        self.hex.setValidator(QRegularExpressionValidator(r"#?[0-9a-fA-F]{0,8}"))
        self.hex.textEdited.connect(self._from_hex)
        row.addWidget(label)
        row.addWidget(self.hex, 1)
        root.addLayout(row)

        title = QLabel("Мои цвета")
        title.setObjectName("sectionTitle")
        root.addWidget(title)
        self.grid = QGridLayout()
        self.grid.setSpacing(3)
        root.addLayout(self.grid)
        self._build_swatches()

    # ---------- цвет ----------
    def color(self) -> str:
        c = QColor.fromHsvF(self.square.hue, self.square.sat, self.square.val)
        c.setAlpha(self.alpha)
        return to_text(c)

    def _show_alpha(self) -> None:
        for widget in (self.alpha_bar, self.alpha_spin):
            widget.blockSignals(True)
        self.alpha_spin.setValue(round(self.alpha * 100 / 255))
        self.alpha_bar.setValue(round(self.alpha * 100 / 255))
        for widget in (self.alpha_bar, self.alpha_spin):
            widget.blockSignals(False)

    def _from_alpha(self, value: int) -> None:
        self.alpha_bar.blockSignals(True)
        self.alpha_bar.setValue(value)
        self.alpha_bar.blockSignals(False)
        if self._updating:
            return
        self.alpha = round(value * 255 / 100)
        if not self.hex.hasFocus():
            self.hex.setText(self.color().upper().lstrip("#"))
        self.colorChanged.emit(self.color())

    def set_color(self, color: str, emit: bool = False, keep_alpha: bool = False) -> None:
        c = qcolor(color)
        if not c.isValid():
            return
        if keep_alpha:                        # пипетка берёт только сам цвет, прозрачность остаётся прежней
            c.setAlpha(self.alpha)
        self.alpha = c.alpha()
        self._show_alpha()
        h, s, v, _a = c.getHsvF()
        self._updating = True
        if h >= 0 and s > 0:                 # у серых цветов тона нет — оставляем прежний
            self.hue.hue = self.square.hue = min(h, 0.999)
        self.square.sat, self.square.val = s, v
        self.hue.update()
        self.square.update()
        if not self.hex.hasFocus():
            self.hex.setText(to_text(c).upper().lstrip("#"))
        self._updating = False
        if emit:
            self.colorChanged.emit(to_text(c))

    def _from_widgets(self) -> None:
        if self._updating:
            return
        self.square.hue = self.hue.hue
        self.square.update()
        self.hex.setText(self.color().upper().lstrip("#"))
        self.colorChanged.emit(self.color())

    def _from_hex(self, text: str) -> None:
        text = text.lstrip("#")
        if len(text) == 6:                    # без прозрачности — сплошной
            self.set_color("#" + text, emit=True)
        elif len(text) == 8:
            self.set_color("#" + text, emit=True)

    # ---------- мои цвета ----------
    def _build_swatches(self) -> None:
        while self.grid.count():
            item = self.grid.takeAt(0)
            if item.widget():
                item.widget().deleteLater()
        add = QPushButton("+")
        add.setObjectName("addColorButton")
        add.setFixedSize(21, 21)
        add.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        add.setToolTip("Запомнить текущий цвет")
        add.clicked.connect(self._add_current)
        self.grid.addWidget(add, 0, 0)
        user = list(self.settings.colors)
        cells = [(c, True) for c in user] + [(c, False) for c in DEFAULT_COLORS if c not in user]
        for i, (color, removable) in enumerate(cells, 1):
            swatch = Swatch(color, removable)
            swatch.clicked.connect(lambda _=False, c=color: self.set_color(c, emit=True))
            swatch.removeRequested.connect(self._remove)
            self.grid.addWidget(swatch, i // COLUMNS, i % COLUMNS)

    def _add_current(self) -> None:
        color = self.color()
        self.settings.colors = ([color] + [c for c in self.settings.colors if c != color])[:MAX_USER_COLORS]
        self.settings.save()
        self._build_swatches()

    def _remove(self, color: str) -> None:
        self.settings.colors = [c for c in self.settings.colors if c != color]
        self.settings.save()
        self._build_swatches()

    # ---------- пипетка ----------
    def pick_from_screen(self) -> None:
        self.hide()                           # чтобы само окошко не попало на снимок экрана
        QTimer.singleShot(150, self._start_picker)

    def _start_picker(self) -> None:
        self._picker = ScreenPicker()
        self._picker.picked.connect(lambda c: self.set_color(c, emit=True, keep_alpha=True))
        self._picker.start()

    def show_under(self, widget: QWidget) -> None:
        self.adjustSize()
        pos = widget.mapToGlobal(QPoint(0, widget.height() + 4))
        screen = (widget.screen() or QGuiApplication.primaryScreen()).availableGeometry()
        x = max(screen.left() + 4, min(pos.x(), screen.right() - self.width() - 4))
        y = pos.y() if pos.y() + self.height() <= screen.bottom() else widget.mapToGlobal(QPoint(0, 0)).y() - self.height() - 4
        self.move(x, max(screen.top() + 4, y))
        self.show()


class ColorButton(QPushButton):
    """Кнопка-образец цвета. По щелчку открывает окошко выбора."""

    colorChanged = Signal(str)
    editStarted = Signal()        # окошко открыли — следующая серия изменений считается одним шагом отмены

    def __init__(self, title: str, settings: Settings) -> None:
        super().__init__()
        self.setToolTip(title)
        self.setObjectName("colorButton")
        self.settings = settings
        self.color = "#ffffff"
        self.popup: ColorPopup | None = None
        self.setFixedSize(34, 24)
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.clicked.connect(self.open_popup)

    def set_color(self, color: str) -> None:
        if color == getattr(self, "_shown_color", None):      # тот же цвет — стиль не трогаем: его смена дорогая
            self.color = color
            return
        self.color = self._shown_color = color
        # селектор по имени — чтобы цвет кнопки не «протёк» в её окошко выбора
        self.setStyleSheet(f"#colorButton {{ background: {css(color)}; border: 1px solid #55555f; border-radius: 5px; }}"
                           "#colorButton:disabled { background: #26262c; border-color: #33333c; }")

    def open_popup(self) -> None:
        if self.popup is None:
            self.popup = ColorPopup(self.settings, self)
            self.popup.colorChanged.connect(self._changed)
        self.popup._build_swatches()
        self.popup.set_color(self.color)
        self.editStarted.emit()
        self.popup.show_under(self)

    def _changed(self, color: str) -> None:
        self.set_color(color)
        self.colorChanged.emit(color)
