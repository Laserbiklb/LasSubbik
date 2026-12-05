"""Поле правки текста реплики с оформлением части строки: выделили слово — Ctrl+I, Ctrl+B, Ctrl+U или кнопки над полем."""
from __future__ import annotations

from PySide6.QtCore import QEvent, Qt, Signal
from PySide6.QtGui import QAction, QColor, QFont, QKeySequence, QTextCharFormat
from PySide6.QtWidgets import QHBoxLayout, QMenu, QPushButton, QTextEdit, QWidget

from . import richtext


class RichEdit(QTextEdit):
    """Текст реплики. Вставка из буфера — только текстом (чужое оформление не переносится)."""

    formatChanged = Signal()

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setAcceptRichText(False)
        self.setTabChangesFocus(True)
        self.busy = False                     # открыто окошко цвета — уход фокуса не завершает правку
        self.cursorPositionChanged.connect(self.formatChanged)
        self.selectionChanged.connect(self.formatChanged)
        self.actions_by_key: dict[str, QAction] = {}
        for key, title, shortcut in (("b", "Жирный", "Ctrl+B"), ("i", "Курсив", "Ctrl+I"), ("u", "Подчёркнутый", "Ctrl+U"),
                                     ("s", "Зачёркнутый", "Ctrl+Shift+X")):
            act = QAction(title, self)
            act.setShortcut(QKeySequence(shortcut))
            act.setShortcutContext(Qt.ShortcutContext.WidgetShortcut)      # для подписи в меню; нажатия ловит keyPressEvent
            act.triggered.connect(lambda _=False, k=key: self.toggle(k))
            self.actions_by_key[key] = act

    KEYS = {Qt.Key.Key_B: "b", Qt.Key.Key_I: "i", Qt.Key.Key_U: "u"}

    def _format_key(self, e) -> str | None:
        mods = e.modifiers() & ~Qt.KeyboardModifier.KeypadModifier
        ctrl = Qt.KeyboardModifier.ControlModifier
        # по физической клавише: с русской раскладкой Ctrl+I — это Ctrl+Ш, но работать должно так же
        vk = {0x42: "b", 0x49: "i", 0x55: "u", 0x58: "x"}.get(e.nativeVirtualKey())
        letter = self.KEYS.get(e.key()) or ("x" if e.key() == Qt.Key.Key_X else None) or vk
        if mods == ctrl and letter in ("b", "i", "u"):
            return letter
        if mods == ctrl | Qt.KeyboardModifier.ShiftModifier and letter == "x":
            return "s"
        return None

    def event(self, e) -> bool:
        # сочетания оформления — полю, даже если у окна программы есть такие же горячие клавиши
        if e.type() == e.Type.ShortcutOverride and self._format_key(e):
            e.accept()
            return True
        return super().event(e)

    def keyPressEvent(self, e) -> None:
        key = self._format_key(e)
        if key:
            self.toggle(key)
            return
        super().keyPressEvent(e)

    # ---------- текст с разметкой ----------
    def set_markup(self, text: str) -> None:
        self.setHtml(richtext.to_html(text))
        cursor = self.textCursor()
        cursor.movePosition(cursor.MoveOperation.End)
        self.setTextCursor(cursor)

    def markup(self) -> str:
        return richtext.from_document(self.document())

    # ---------- оформление ----------
    def state(self, key: str) -> bool:
        f = self.currentCharFormat()
        return {"b": f.fontWeight() >= QFont.Weight.DemiBold, "i": f.fontItalic(), "u": f.fontUnderline(),
                "s": f.fontStrikeOut()}[key]

    def toggle(self, key: str) -> None:
        on = not self.state(key)
        fmt = QTextCharFormat()
        if key == "b":
            fmt.setFontWeight(QFont.Weight.Bold if on else QFont.Weight.Normal)
        elif key == "i":
            fmt.setFontItalic(on)
        elif key == "u":
            fmt.setFontUnderline(on)
        else:
            fmt.setFontStrikeOut(on)
        self._apply(fmt)

    def set_color(self, color: str | None) -> None:
        """Цвет выделенных слов; None — как у всей строки."""
        cursor = self.textCursor()
        if color:
            fmt = QTextCharFormat()
            fmt.setForeground(QColor(color[:7]))
            self._apply(fmt)
            return
        if cursor.hasSelection():                     # убрать свой цвет: снимаем свойство целиком
            start, end = cursor.selectionStart(), cursor.selectionEnd()
            for pos in range(start, end):
                c = self.textCursor()
                c.setPosition(pos)
                c.setPosition(pos + 1, c.MoveMode.KeepAnchor)
                f = c.charFormat()
                f.clearForeground()
                c.setCharFormat(f)
        self.formatChanged.emit()

    def clear_format(self) -> None:
        cursor = self.textCursor()
        if not cursor.hasSelection():
            cursor.select(cursor.SelectionType.Document)
        cursor.setCharFormat(QTextCharFormat())
        self.formatChanged.emit()

    def _apply(self, fmt: QTextCharFormat) -> None:
        cursor = self.textCursor()
        if not cursor.hasSelection():
            cursor.select(cursor.SelectionType.WordUnderCursor)     # без выделения — слово под курсором
        cursor.mergeCharFormat(fmt)
        self.mergeCurrentCharFormat(fmt)
        self.formatChanged.emit()

    def contextMenuEvent(self, e) -> None:
        menu: QMenu = self.createStandardContextMenu()
        menu.addSeparator()
        for act in self.actions_by_key.values():
            menu.addAction(act)
        menu.addAction("Убрать оформление", self.clear_format)
        self.busy = True
        try:
            menu.exec(e.globalPos())
        finally:
            self.busy = False
            self.setFocus()


class FormatBar(QWidget):
    """Кнопки над полем правки: Ж, К, Ч, З и цвет выделенных слов. Фокус не забирают — выделение в поле остаётся."""

    def __init__(self, edit: RichEdit, settings, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        from .color_picker import ColorButton
        self.edit = edit
        self.setObjectName("formatBar")
        self.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        row = QHBoxLayout(self)
        row.setContentsMargins(4, 4, 4, 4)
        row.setSpacing(3)
        self.buttons: dict[str, QPushButton] = {}
        for key, label, tip in (("b", "Ж", "Жирный (Ctrl+B)"), ("i", "К", "Курсив (Ctrl+I)"), ("u", "Ч", "Подчёркнутый (Ctrl+U)"),
                                ("s", "З", "Зачёркнутый (Ctrl+Shift+X)")):
            btn = QPushButton(label)
            btn.setObjectName("formatButton")
            btn.setCheckable(True)
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            btn.setToolTip(tip + " — для выделенных слов")
            btn.setFixedSize(28, 26)
            f = btn.font()
            f.setBold(key == "b")
            f.setItalic(key == "i")
            f.setUnderline(key == "u")
            f.setStrikeOut(key == "s")
            btn.setFont(f)
            btn.clicked.connect(lambda _=False, k=key: edit.toggle(k))
            row.addWidget(btn)
            self.buttons[key] = btn
        self.color = ColorButton("Цвет выделенных слов", settings)
        self.color.setFixedSize(28, 22)
        self.color.set_color("#ffffff")
        self.color.editStarted.connect(self._color_open)
        self.color.colorChanged.connect(lambda c: edit.set_color(c))
        row.addWidget(self.color)
        plain = QPushButton("✕")
        plain.setObjectName("formatButton")
        plain.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        plain.setToolTip("Убрать оформление у выделенных слов")
        plain.setFixedSize(28, 26)
        plain.clicked.connect(edit.clear_format)
        row.addWidget(plain)
        edit.formatChanged.connect(self.refresh)
        self.refresh()

    def _color_open(self) -> None:
        self.edit.busy = True                 # окошко цвета — всплывающее; правку текста это не завершает
        popup = self.color.popup
        if popup is not None and not getattr(popup, "_watched", False):
            popup._watched = True
            popup.installEventFilter(self)

    def eventFilter(self, obj, event) -> bool:
        if obj is self.color.popup and event.type() == QEvent.Type.Hide:
            self.edit.busy = False
            self.edit.setFocus()
        return False

    def refresh(self) -> None:
        for key, btn in self.buttons.items():
            btn.setChecked(self.edit.state(key))
        brush = self.edit.currentCharFormat().foreground()
        self.color.set_color(brush.color().name() if brush.style() != Qt.BrushStyle.NoBrush else "#ffffff")
