"""Поле правки текста реплики с оформлением части строки: выделили слово — Ctrl+I, Ctrl+B, Ctrl+U или кнопки над полем."""
from __future__ import annotations

from PySide6.QtCore import QEvent, Qt, QTimer, Signal
from PySide6.QtGui import QAction, QColor, QFont, QKeySequence, QSyntaxHighlighter, QTextCharFormat, QTextCursor, QTextFormat
from PySide6.QtWidgets import QHBoxLayout, QMenu, QPushButton, QTextEdit, QWidget

from . import live_spell as _live_spell
from . import richtext


SPELL_IGNORE: set[str] = set()          # слова «не ошибка» из настроек (обновляет главное окно)
ON_IGNORE = None                        # «Это не ошибка — запомнить слово»: функция главного окна (слово)
FONT_PICKER = None                      # «Все шрифты…» для выделенных слов: функция главного окна (окно) → шрифт или None
FONT_RECENT = None                      # недавние и избранные шрифты: функция главного окна () → список названий
SPELLING, OTHER = QColor("#ff5b5b"), QColor("#ffb347")    # орфография — красным, грамматика и запятые — оранжевым


def live_issues(full: str) -> list[dict] | None:
    """Ошибки, которые уже нашла проверка на лету для этого текста (None — ещё не проверен)."""
    live = _live_spell.LIVE
    return live.issues(full) if live is not None else None


def _wave(highlighter, start: int, length: int, colour: QColor) -> None:
    for pos in range(start, start + length):
        fmt = QTextCharFormat(highlighter.format(pos))
        fmt.setUnderlineStyle(QTextCharFormat.UnderlineStyle.SpellCheckUnderline)
        fmt.setUnderlineColor(colour)
        highlighter.setFormat(pos, 1, fmt)


def _spell_underline(highlighter, text: str, live: bool = False) -> None:
    """Волнистая черта под ошибками. Если реплика уже проверена на лету — её ошибки (орфография, грамматика,
    запятые); иначе — словарь на компьютере (мгновенно, без интернета)."""
    if live:
        block = highlighter.currentBlock()
        found = live_issues(highlighter.document().toPlainText())
        if found is not None:
            a, b = block.position(), block.position() + len(text)
            for x in found:
                s, e = max(a, x["offset"]), min(b, x["offset"] + x["length"])
                if e > s:
                    _wave(highlighter, s - a, e - s, SPELLING if x["spelling"] else OTHER)
            return
    try:
        from .spellcheck import offline_words
        bad = offline_words(text, SPELL_IGNORE)
    except Exception:  # noqa: BLE001
        return
    for off, length in bad:
        _wave(highlighter, off, length, SPELLING)


class SpellHighlighter(QSyntaxHighlighter):
    def highlightBlock(self, text: str) -> None:
        _spell_underline(self, text, live=True)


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
        self.spell = SpellHighlighter(self.document())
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
        # кусками, а не через html: так у каждого куска остаются все его свойства (шрифт, размер, маркер)
        self.clear()
        self.setCurrentCharFormat(QTextCharFormat())
        base_pt = self.document().defaultFont().pointSizeF()
        if base_pt <= 0:
            base_pt = 10.0
        cursor = QTextCursor(self.document())
        for chunk, fmt in richtext.runs(text):
            cursor.insertText(chunk, richtext.char_format(fmt, base_pt))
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

    def _clear(self, *props) -> None:
        """Снять у выделенных букв свои свойства — они станут как у всей строки."""
        cursor = self.textCursor()
        if not cursor.hasSelection():
            cursor.select(cursor.SelectionType.WordUnderCursor)
        start, end = cursor.selectionStart(), cursor.selectionEnd()
        for pos in range(start, end):
            c = self.textCursor()
            c.setPosition(pos)
            c.setPosition(pos + 1, c.MoveMode.KeepAnchor)
            f = c.charFormat()
            for prop in props:
                f.clearProperty(prop)
            c.setCharFormat(f)
        current = self.currentCharFormat()
        for prop in props:
            current.clearProperty(prop)
        self.setCurrentCharFormat(current)
        self.formatChanged.emit()

    def set_face(self, family: str | None) -> None:
        """Свой шрифт выделенных слов; None — как у всей строки."""
        if family:
            fmt = QTextCharFormat()
            fmt.setFontFamilies([family])
            self._apply(fmt)
        else:
            self._clear(QTextFormat.Property.FontFamilies, QTextFormat.Property.FontFamily)

    def set_size(self, percent: int | None) -> None:
        """Размер выделенных слов в процентах от размера строки; None или 100 — как у всей строки."""
        if percent and percent != 100:
            base_pt = self.document().defaultFont().pointSizeF()
            fmt = QTextCharFormat()
            fmt.setProperty(richtext.SIZE_PROP, int(percent))
            fmt.setFontPointSize(max(4.0, (base_pt if base_pt > 0 else 10.0) * percent / 100.0))
            self._apply(fmt)
        else:
            self._clear(richtext.SIZE_PROP, QTextFormat.Property.FontPointSize)

    def set_marker(self, color: str | None) -> None:
        """Маркер за выделенными словами; None — убрать."""
        if color:
            fmt = QTextCharFormat()
            fmt.setBackground(QColor(color[:7]))
            self._apply(fmt)
        else:
            self._clear(QTextFormat.Property.BackgroundBrush)

    def face(self) -> str | None:
        f = self.currentCharFormat()
        families = f.fontFamilies() if f.hasProperty(QTextFormat.Property.FontFamilies) else None
        if families and str(families[0]).casefold() != self.document().defaultFont().family().casefold():
            return str(families[0])
        return None

    def size_percent(self) -> int:
        value = self.currentCharFormat().property(richtext.SIZE_PROP)
        return int(value) if value else 100

    def marker(self) -> str | None:
        f = self.currentCharFormat()
        if f.hasProperty(QTextFormat.Property.BackgroundBrush) and f.background().style() != Qt.BrushStyle.NoBrush:
            return f.background().color().name()
        return None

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
        first = menu.actions()[0] if menu.actions() else None
        pos = self.cursorForPosition(e.pos()).position()
        full = self.document().toPlainText()
        issue = next((x for x in (live_issues(full) or []) if x["offset"] <= pos <= x["offset"] + x["length"]), None)
        if issue is not None:                 # правый щелчок по ошибке: варианты исправления — сверху
            note = QAction(issue["message"][:90] or issue["kind"], menu)
            note.setEnabled(False)
            menu.insertAction(first, note)
            for value in issue["replacements"][:5]:
                act = QAction(f"→ {value}", menu)
                act.triggered.connect(lambda _=False, x=issue, v=value: self._fix(x, v))
                menu.insertAction(first, act)
            if issue["spelling"] and ON_IGNORE is not None:
                word = full[issue["offset"]:issue["offset"] + issue["length"]]
                act = QAction("Это не ошибка — запомнить слово", menu)
                act.triggered.connect(lambda _=False, w=word: ON_IGNORE(w))
                menu.insertAction(first, act)
            menu.insertSeparator(first)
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


    def _fix(self, issue: dict, value: str) -> None:
        cursor = self.textCursor()
        cursor.setPosition(issue["offset"])
        cursor.setPosition(issue["offset"] + issue["length"], cursor.MoveMode.KeepAnchor)
        cursor.insertText(value)              # оформление слова остаётся то же, что было у него
        self.setTextCursor(cursor)


MARKERS = (("#ffe14d", "Жёлтый"), ("#7dff8a", "Зелёный"), ("#ff8fd1", "Розовый"), ("#7fc8ff", "Голубой"),
           ("#ffb347", "Оранжевый"), ("#ffffff", "Белый"), ("#000000", "Чёрный"))
SIZES = (50, 75, 100, 125, 150, 200, 250)


def _swatch(color: str, size: int = 14):
    from PySide6.QtGui import QIcon, QPainter, QPixmap
    pix = QPixmap(size, size)
    pix.fill(Qt.GlobalColor.transparent)
    p = QPainter(pix)
    p.setRenderHint(QPainter.RenderHint.Antialiasing)
    p.setPen(QColor(255, 255, 255, 90))
    p.setBrush(QColor(color))
    p.drawRoundedRect(1, 1, size - 2, size - 2, 3, 3)
    p.end()
    return QIcon(pix)


class FormatBar(QWidget):
    """Кнопки над полем правки: Ж, К, Ч, З, цвет, шрифт, размер и маркер выделенных слов.
    Фокус не забирают — выделение в поле остаётся."""

    def __init__(self, edit: RichEdit, settings, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        from .color_picker import ColorButton
        self.edit = edit
        self.settings = settings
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
        self.color.setToolTip("Цвет выделенных слов")
        self.color.editStarted.connect(self._color_open)
        self.color.colorChanged.connect(lambda c: edit.set_color(c))
        row.addWidget(self.color)
        self.face_btn = self.size_btn = self.mark_btn = None
        if isinstance(edit, RichEdit):          # в режиме ASS у строки свои теги — там только Ж К Ч З и цвет
            self.face_btn = self._menu_button("Аа", "Шрифт выделенных слов", self._face_menu, 0)
            self.face_btn.setMinimumWidth(40)          # узкое поле в списке: название шрифта сокращается
            self.face_btn.setMaximumWidth(130)
            row.addWidget(self.face_btn)
            self.size_btn = self._menu_button("100%", "Размер выделенных слов — от размера всей строки", self._size_menu, 46)
            row.addWidget(self.size_btn)
            self.mark_btn = self._menu_button("", "Маркер: цветная плашка за выделенными словами", self._marker_menu, 28)
            self.mark_btn.setIcon(_marker_icon(None))
            row.addWidget(self.mark_btn)
        plain = QPushButton("✕")
        plain.setObjectName("formatButton")
        plain.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        plain.setToolTip("Убрать оформление у выделенных слов")
        plain.setFixedSize(28, 26)
        plain.clicked.connect(edit.clear_format)
        row.addWidget(plain)
        edit.formatChanged.connect(self.refresh)
        self.refresh()

    def resizeEvent(self, e) -> None:
        super().resizeEvent(e)
        self.refresh()                           # название шрифта сокращается по новой ширине кнопки

    def _menu_button(self, text: str, tip: str, build, width: int) -> QPushButton:
        btn = QPushButton(text)
        btn.setObjectName("formatButton")
        btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        btn.setToolTip(tip)
        btn.setFixedHeight(26)
        if width:
            btn.setFixedWidth(width)
        btn.clicked.connect(lambda: self._popup(btn, build))
        return btn

    def _popup(self, btn: QPushButton, build) -> None:
        """Меню под кнопкой. Пока оно открыто, поле правки не закрывается и выделение остаётся."""
        menu = QMenu(self)
        build(menu)
        self.edit.busy = True
        try:
            menu.exec(btn.mapToGlobal(btn.rect().bottomLeft()))
        finally:
            self.edit.busy = False
            try:
                self.edit.setFocus()
            except RuntimeError:
                pass

    def _face_menu(self, menu: QMenu) -> None:
        current = self.edit.face()
        same = menu.addAction("Как у всей строки")
        same.setCheckable(True)
        same.setChecked(current is None)
        same.triggered.connect(lambda: self.edit.set_face(None))
        names = list(FONT_RECENT() if FONT_RECENT is not None else [])
        if names:
            menu.addSeparator()
        for family in names[:10]:
            act = menu.addAction(family)
            font = QFont(family)
            font.setPixelSize(16)
            act.setFont(font)
            act.setCheckable(True)
            act.setChecked(current is not None and family.casefold() == current.casefold())
            act.triggered.connect(lambda _=False, fam=family: self.edit.set_face(fam))
        if FONT_PICKER is not None:
            menu.addSeparator()
            # окно шрифтов — уже после того, как меню закроется
            menu.addAction("Все шрифты…").triggered.connect(lambda: QTimer.singleShot(0, self._all_fonts))

    def _all_fonts(self) -> None:
        self.edit.busy = True
        try:
            family = FONT_PICKER(self.window())
        finally:
            self.edit.busy = False
        try:
            self.edit.setFocus()
            if family:
                self.edit.set_face(family)
        except RuntimeError:
            pass

    def _size_menu(self, menu: QMenu) -> None:
        current = self.edit.size_percent()
        for pct in SIZES:
            act = menu.addAction(f"{pct}%" + ("  — как у всей строки" if pct == 100 else ""))
            act.setCheckable(True)
            act.setChecked(pct == current)
            act.triggered.connect(lambda _=False, v=pct: self.edit.set_size(v))

    def _marker_menu(self, menu: QMenu) -> None:
        current = (self.edit.marker() or "").lower()
        for color, name in MARKERS:
            act = menu.addAction(_swatch(color), name)
            act.setCheckable(True)
            act.setChecked(current == color)
            act.triggered.connect(lambda _=False, c=color: self.edit.set_marker(c))
        menu.addAction("Свой цвет…").triggered.connect(self._marker_custom)
        menu.addSeparator()
        menu.addAction("Убрать маркер").triggered.connect(lambda: self.edit.set_marker(None))

    def _marker_custom(self) -> None:
        from PySide6.QtWidgets import QColorDialog
        self.edit.busy = True
        try:
            color = QColorDialog.getColor(QColor(self.edit.marker() or "#ffe14d"), self.window(), "Цвет маркера")
        finally:
            self.edit.busy = False
        try:
            self.edit.setFocus()
            if color.isValid():
                self.edit.set_marker(color.name())
        except RuntimeError:
            pass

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
        if self.face_btn is not None:
            face = self.edit.face()
            # своего шрифта нет — значок «Аа»; есть — его название (если не влезает, с многоточием)
            room = max(20, min(116, self.face_btn.width() - 14)) if self.face_btn.width() >= 40 else 116
            self.face_btn.setText(self.face_btn.fontMetrics().elidedText(face, Qt.TextElideMode.ElideRight, room) if face else "Аа")
            self.face_btn.setToolTip(f"Шрифт выделенных слов: {face}" if face else "Шрифт выделенных слов")
            self.size_btn.setText(f"{self.edit.size_percent()}%")
            self.mark_btn.setIcon(_marker_icon(self.edit.marker()))


def _marker_icon(color: str | None):
    """Значок маркера: буква на цветной плашке (без маркера — плашка пустая, пунктиром)."""
    from PySide6.QtGui import QIcon, QPainter, QPen, QPixmap
    pix = QPixmap(18, 18)
    pix.fill(Qt.GlobalColor.transparent)
    p = QPainter(pix)
    p.setRenderHint(QPainter.RenderHint.Antialiasing)
    if color:
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(QColor(color))
    else:
        p.setPen(QPen(QColor(200, 200, 210), 1, Qt.PenStyle.DashLine))
        p.setBrush(Qt.BrushStyle.NoBrush)
    p.drawRoundedRect(1, 3, 16, 12, 2, 2)
    font = QFont()
    font.setPixelSize(11)
    font.setBold(True)
    p.setFont(font)
    p.setPen(QColor("#111111") if color and QColor(color).lightness() > 128 else QColor("#ffffff"))
    p.drawText(pix.rect(), Qt.AlignmentFlag.AlignCenter, "А")
    p.end()
    return QIcon(pix)


# ---------- режим ASS: текст строки с тегами ----------
import re as _re

from PySide6.QtGui import QSyntaxHighlighter  # noqa: F811
from PySide6.QtWidgets import QCheckBox, QPlainTextEdit

_BLOCK = _re.compile(r"\{[^}]*\}")
_FMT = _re.compile(r"\\(1c|c|b|i|u|s|r)(?![a-z])(&H[0-9A-Fa-f]+&?|[^\\}]*)")


class AssHighlighter(QSyntaxHighlighter):
    """Теги {…} — серым (или почти невидимыми, если «Показывать теги» выключено); курсив, жирный, подчёркивание,
    зачёркивание и цвет из тегов видны прямо в тексте."""

    def __init__(self, doc, show_tags: bool = True) -> None:
        super().__init__(doc)
        self.show_tags = show_tags

    def highlightBlock(self, text: str) -> None:
        state = max(0, self.previousBlockState())
        flags = {"b": bool(state & 1), "i": bool(state & 2), "u": bool(state & 4), "s": bool(state & 8)}
        color: str | None = None
        pos = 0
        for m in list(_BLOCK.finditer(text)) + [None]:
            end = m.start() if m else len(text)
            if end > pos:
                fmt = QTextCharFormat()
                if flags["b"]:
                    fmt.setFontWeight(QFont.Weight.Bold)
                fmt.setFontItalic(flags["i"])
                fmt.setFontUnderline(flags["u"])
                fmt.setFontStrikeOut(flags["s"])
                if color:
                    fmt.setForeground(QColor(color))
                self.setFormat(pos, end - pos, fmt)
            if m is None:
                break
            tag_fmt = QTextCharFormat()
            if self.show_tags:
                tag_fmt.setForeground(QColor("#7f8fb0"))
            else:                                   # спрятаны: остаётся тонкая метка, текст тега не мешает читать
                tag_fmt.setForeground(QColor(0, 0, 0, 0))
                tag_fmt.setFontPointSize(1)
                tag_fmt.setFontLetterSpacingType(QFont.SpacingType.AbsoluteSpacing)
                tag_fmt.setFontLetterSpacing(-1)
            self.setFormat(m.start(), m.end() - m.start(), tag_fmt)
            for name, value in _FMT.findall(m.group(0)):
                v = value.strip()
                if name == "r":
                    flags = dict.fromkeys(flags, False)
                    color = None
                elif name in ("c", "1c"):
                    color = richtext.ass_color(v) if v else None
                elif name in flags:
                    flags[name] = v not in ("", "0") if name != "b" else (v == "1" or (v.isdigit() and int(v) >= 600))
            pos = m.end()
        self.setCurrentBlockState(int(flags["b"]) | int(flags["i"]) << 1 | int(flags["u"]) << 2 | int(flags["s"]) << 3)
        _spell_underline(self, _BLOCK.sub(lambda m: " " * len(m.group()), text).replace("\\N", "  ").replace("\\h", "  "))


class AssEdit(QPlainTextEdit):
    """Текст строки .ass. Ж/К/Ч/З и цвет оборачивают выделенное тегами {\\i1}…{\\i0} и т. п."""

    formatChanged = Signal()
    KEYS = RichEdit.KEYS

    def __init__(self, parent: QWidget | None = None, show_tags: bool = True) -> None:
        super().__init__(parent)
        self.busy = False
        self.highlighter = AssHighlighter(self.document(), show_tags)
        self.cursorPositionChanged.connect(self.formatChanged)

    def set_show_tags(self, on: bool) -> None:
        self.highlighter.show_tags = on
        self.highlighter.rehighlight()

    def set_markup(self, text: str) -> None:
        self.setPlainText(text.replace("\\N", "\n"))
        self.moveCursor(QTextCursor.MoveOperation.End)

    def markup(self) -> str:
        return self.toPlainText()

    def state(self, key: str) -> bool:
        cursor = self.textCursor()
        before = self.toPlainText()[:cursor.selectionStart()]
        on = False
        for name, value in _FMT.findall("".join(_BLOCK.findall(before))):
            if name == "r":
                on = False
            elif name == key:
                on = value.strip() not in ("", "0")
        return on

    def _wrap(self, open_tag: str, close_tag: str) -> None:
        cursor = self.textCursor()
        if not cursor.hasSelection():
            cursor.select(QTextCursor.SelectionType.WordUnderCursor)
        text = cursor.selectedText()
        cursor.insertText("{" + open_tag + "}" + text + "{" + close_tag + "}")
        self.setTextCursor(cursor)
        self.formatChanged.emit()

    def toggle(self, key: str) -> None:
        on = not self.state(key)
        self._wrap(f"\\{key}{1 if on else 0}", f"\\{key}{0 if on else 1}")

    def set_color(self, color: str | None) -> None:
        if color:
            c = color.lstrip("#")[:6]
            self._wrap(f"\\1c&H{c[4:6]}{c[2:4]}{c[0:2]}&".upper().replace("\\1C", "\\1c"), "\\1c")

    def clear_format(self) -> None:
        cursor = self.textCursor()
        if not cursor.hasSelection():
            cursor.select(QTextCursor.SelectionType.Document)
        cursor.insertText(_BLOCK.sub("", cursor.selectedText()))
        self.formatChanged.emit()

    def keyPressEvent(self, e) -> None:
        key = RichEdit._format_key(self, e)
        if key:
            self.toggle(key)
            return
        super().keyPressEvent(e)

    def event(self, e) -> bool:
        if e.type() == e.Type.ShortcutOverride and RichEdit._format_key(self, e):
            e.accept()
            return True
        return super().event(e)


def tags_checkbox(edit: AssEdit, settings) -> QCheckBox:
    box = QCheckBox("Теги")
    box.setToolTip("Показывать теги ASS ({\\i1}, {\\pos(…)} …) в тексте. Выключено — видно только оформление.")
    box.setFocusPolicy(Qt.FocusPolicy.NoFocus)
    box.setChecked(getattr(settings, "show_ass_tags", True))

    def changed(on: bool) -> None:
        settings.show_ass_tags = on
        settings.save()
        edit.set_show_tags(on)
    box.toggled.connect(changed)
    return box
