"""Горячие клавиши: список команд, их клавиши по умолчанию, распознавание нажатия и окно настройки.

Клавиша хранится текстом, как её пишет Qt («Ctrl+Shift+Z», «Space», «Del», «F11»). Буквы — всегда латиницей:
русская «М» и латинская «V» на одной клавише считаются одним и тем же, так что клавиши работают в любой раскладке.
У команды до двух клавиш. Пустой список — команда отключена.
"""
from __future__ import annotations

import sys

from PySide6.QtCore import QKeyCombination, Qt, Signal
from PySide6.QtGui import QKeySequence
from PySide6.QtWidgets import (
    QDialog, QDialogButtonBox, QGridLayout, QHBoxLayout, QLabel, QPushButton, QScrollArea, QToolButton, QVBoxLayout,
    QWidget,
)

PORTABLE = QKeySequence.SequenceFormat.PortableText

# (код, название, клавиши по умолчанию, раздел)
COMMANDS: list[tuple[str, str, list[str], str]] = [
    ("play", "Воспроизведение / стоп с возвратом к курсору", ["Space"], "Просмотр"),
    ("play_here", "Воспроизведение / пауза на месте", ["Return"], "Просмотр"),
    ("step_back", "Кадр назад (удержание — быстро)", ["Left"], "Просмотр"),
    ("step_fwd", "Кадр вперёд (удержание — быстро)", ["Right"], "Просмотр"),
    ("home", "В начало", ["Home"], "Просмотр"),
    ("end", "В конец", ["End"], "Просмотр"),
    ("full", "Видео на весь экран", ["F", "F11"], "Просмотр"),
    ("select", "Инструмент «Курсор»", ["V"], "Таймлайн"),
    ("razor", "Инструмент «Обрезка»", ["C"], "Таймлайн"),
    ("pen", "Инструмент «Карандаш»", ["P"], "Таймлайн"),
    ("split", "Разрезать по курсору", ["Ctrl+B"], "Таймлайн"),
    ("delete", "Удалить выбранное", ["Del", "Backspace"], "Таймлайн"),
    ("marker", "Маркер на месте курсора", ["M"], "Таймлайн"),
    ("range_in", "Начало отрезка для рендера", ["I"], "Таймлайн"),
    ("range_out", "Конец отрезка для рендера", ["O"], "Таймлайн"),
    ("range_clear", "Убрать отрезок для рендера", ["Ctrl+Shift+X"], "Таймлайн"),
    ("snap", "Магнит", ["S"], "Таймлайн"),
    ("record", "Запись ключей", ["R"], "Таймлайн"),
    ("key", "Ключ на этом кадре", [], "Таймлайн"),
    ("fit", "Показать весь таймлайн", ["Shift+Z"], "Таймлайн"),
    ("copy", "Копировать", ["Ctrl+C"], "Правка"),
    ("cut", "Вырезать", ["Ctrl+X"], "Правка"),
    ("paste", "Вставить", ["Ctrl+V"], "Правка"),
    ("select_all", "Выделить всё", ["Ctrl+A"], "Правка"),
    ("undo", "Отменить", ["Ctrl+Z"], "Правка"),
    ("redo", "Вернуть", ["Ctrl+Shift+Z", "Ctrl+Y"], "Правка"),
    ("import", "Импорт", ["Ctrl+I"], "Файл"),
    ("open", "Открыть проект", ["Ctrl+O"], "Файл"),
    ("save", "Сохранить", ["Ctrl+S"], "Файл"),
    ("save_as", "Сохранить как…", ["Ctrl+Shift+S"], "Файл"),
    ("render", "Рендер", ["Ctrl+M"], "Файл"),
    ("frame", "Сохранить кадр", ["Ctrl+Shift+E"], "Файл"),
    ("keys", "Список клавиш", ["F1"], "Файл"),
]
TITLES = {cid: title for cid, title, _d, _g in COMMANDS}
DEFAULTS = {cid: keys for cid, _t, keys, _g in COMMANDS}

# мышь и колесо — не клавиши, их не переназначить; показываем в списке для справки
MOUSE_HELP = ("Ctrl+колёсико — масштаб таймлайна или видео · Shift+колёсико — прокрутка таймлайна · "
              "Alt+колёсико — высота дорожек · Ctrl+перетаскивание клипа — копия клипа · "
              "Карандаш маски: правая кнопка — стереть, Shift+щелчок — ровная линия · Esc — выйти из полного экрана")

_RU = dict(zip("ФИСВУАПРШОЛДЬТЩЗЙКЫЕГМЦЧНЯ", "ABCDEFGHIJKLMNOPQRSTUVWXYZ"))
_NAMES = {"Space": "Пробел", "Left": "←", "Right": "→", "Up": "↑", "Down": "↓", "Del": "Delete", "Ins": "Insert",
          "PgUp": "Page Up", "PgDown": "Page Down", "Return": "Enter", "Esc": "Esc"}
_MODIFIERS = {Qt.Key.Key_Control, Qt.Key.Key_Shift, Qt.Key.Key_Alt, Qt.Key.Key_Meta, Qt.Key.Key_AltGr,
              Qt.Key.Key_CapsLock, Qt.Key.Key_NumLock, Qt.Key.Key_unknown}


def canon(text: str) -> str:
    """Клавиша в едином виде: «Delete» → «Del», «ctrl+b» → «Ctrl+B»."""
    return QKeySequence.fromString(text, PORTABLE).toString(PORTABLE)


def event_name(event) -> str | None:
    """Какая клавиша нажата — в том же виде, в каком хранится. Буквы — по самой клавише, а не по раскладке."""
    key = event.key()
    if key in _MODIFIERS or key == 0:
        return None
    mods = event.modifiers() & (Qt.KeyboardModifier.ControlModifier | Qt.KeyboardModifier.ShiftModifier
                                | Qt.KeyboardModifier.AltModifier | Qt.KeyboardModifier.MetaModifier)
    vk = event.nativeVirtualKey() if sys.platform == "win32" else 0
    if 0x41 <= vk <= 0x5A or 0x30 <= vk <= 0x39:       # буква или цифра: код клавиши не зависит от раскладки
        key = vk
    elif 0x0400 <= key <= 0x04FF:                       # русская буква → латинская на той же клавише
        key = ord(_RU.get(chr(key).upper(), "\0")) or key
    elif 0x61 <= key <= 0x7A:
        key -= 0x20
    if key == Qt.Key.Key_Backtab:
        key = Qt.Key.Key_Tab
    try:
        name = QKeySequence(QKeyCombination(mods, Qt.Key(key))).toString(PORTABLE)
    except (ValueError, TypeError):
        return None
    return name or None


def base(name: str) -> str:
    """Сама клавиша без Ctrl, Shift и Alt."""
    return name.rsplit("+", 1)[-1] if not name.endswith("++") else "+"


def display(name: str) -> str:
    """Как показать клавишу человеку: «Space» → «Пробел», «Ctrl+Left» → «Ctrl+←»."""
    if not name:
        return ""
    parts = name.split("+") if not name.endswith("++") else name[:-2].split("+") + ["+"]
    return "+".join(_NAMES.get(p, p) for p in parts if p)


def current(settings) -> dict[str, list[str]]:
    """Клавиши всех команд с учётом того, что человек поменял."""
    saved = getattr(settings, "hotkeys", None) or {}
    out = {}
    for cid, _t, keys, _g in COMMANDS:
        chosen = saved.get(cid, keys)
        out[cid] = [canon(k) for k in chosen if k][:2]
    return out


class KeyButton(QPushButton):
    """Кнопка-клавиша: щелчок — «нажмите клавишу», следующее нажатие записывается. Esc — передумал."""

    captured = Signal(str)

    def __init__(self) -> None:
        super().__init__()
        self.name = ""
        self.listening = False
        self.setMinimumWidth(118)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        self.clicked.connect(self.listen)
        self.show_name()

    def show_name(self) -> None:
        self.setText("Нажмите клавишу…" if self.listening else (display(self.name) or "—"))
        self.setToolTip("Щёлкните и нажмите новую клавишу (Esc — отмена)" if not self.listening else "Esc — отмена")

    def listen(self) -> None:
        self.listening = True
        self.show_name()
        self.setFocus()
        self.grabKeyboard()

    def stop(self) -> None:
        if self.listening:
            self.listening = False
            self.releaseKeyboard()
            self.show_name()

    def keyPressEvent(self, e) -> None:
        if not self.listening:
            super().keyPressEvent(e)
            return
        if e.key() == Qt.Key.Key_Escape:
            self.stop()
            return
        name = event_name(e)
        if name is None:                        # пока зажат только Ctrl или Shift — ждём саму клавишу
            return
        self.stop()
        self.captured.emit(name)

    def focusOutEvent(self, e) -> None:
        self.stop()
        super().focusOutEvent(e)


class HotkeysEditor(QWidget):
    """Таблица клавиш: у каждой команды две клавиши, их можно поменять, убрать или вернуть как было.
    changed — после каждой правки (в настройках клавиши сохраняются сразу)."""

    changed = Signal()

    def __init__(self, settings, parent=None, hint: bool = True) -> None:
        super().__init__(parent)
        self.settings = settings
        self.keys = current(settings)
        self.slots: dict[tuple[str, int], tuple[KeyButton, QToolButton]] = {}
        self.resets: dict[str, QToolButton] = {}
        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        if hint:
            text = QLabel("Щёлкните по клавише и нажмите новую. ✕ — убрать клавишу: без клавиш команда отключена. "
                          "↺ — вернуть как было. Русская и английская раскладка — одно и то же.")
            text.setWordWrap(True)
            text.setObjectName("progressDetail")
            root.addWidget(text)
        body = QWidget()
        grid = QGridLayout(body)
        grid.setHorizontalSpacing(6)
        grid.setVerticalSpacing(4)
        row, group = 0, None
        for cid, title, _d, section in COMMANDS:
            if section != group:
                group = section
                head = QLabel(section)
                head.setObjectName("sectionTitle")
                grid.addWidget(head, row, 0, 1, 6)
                row += 1
            grid.addWidget(QLabel(title), row, 0)
            for i in range(2):
                btn = KeyButton()
                btn.captured.connect(lambda name, c=cid, n=i: self._assign(c, n, name))
                clear = QToolButton()
                clear.setText("✕")
                clear.setObjectName("resetValue")
                clear.setToolTip("Убрать эту клавишу")
                clear.setFocusPolicy(Qt.FocusPolicy.NoFocus)
                clear.clicked.connect(lambda _=False, c=cid, n=i: self._assign(c, n, ""))
                policy = clear.sizePolicy()
                policy.setRetainSizeWhenHidden(True)
                clear.setSizePolicy(policy)
                grid.addWidget(btn, row, 1 + i * 2)
                grid.addWidget(clear, row, 2 + i * 2)
                self.slots[(cid, i)] = (btn, clear)
            reset = QToolButton()
            reset.setText("↺")
            reset.setObjectName("resetValue")
            reset.setToolTip("Вернуть как было: " + (", ".join(display(canon(k)) for k in DEFAULTS[cid]) or "без клавиши"))
            reset.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            reset.clicked.connect(lambda _=False, c=cid: self._reset(c))
            policy = reset.sizePolicy()
            policy.setRetainSizeWhenHidden(True)
            reset.setSizePolicy(policy)
            grid.addWidget(reset, row, 5)
            self.resets[cid] = reset
            row += 1
        grid.setColumnStretch(0, 1)
        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setWidget(body)
        scroll.setMinimumHeight(300)
        root.addWidget(scroll, 1)
        mouse = QLabel("Мышь (не меняется): " + MOUSE_HELP)
        mouse.setWordWrap(True)
        mouse.setObjectName("progressDetail")
        root.addWidget(mouse)
        self.note = QLabel("")
        self.note.setWordWrap(True)
        root.addWidget(self.note)
        bottom = QHBoxLayout()
        reset_all = QPushButton("Вернуть все как было")
        reset_all.clicked.connect(self._reset_all)
        bottom.addWidget(reset_all)
        bottom.addStretch(1)
        self.bottom = bottom
        root.addLayout(bottom)
        self._show()

    def reload(self) -> None:
        self.keys = current(self.settings)
        self.note.setText("")
        self._show()

    def _show(self) -> None:
        for (cid, i), (btn, clear) in self.slots.items():
            keys = self.keys[cid]
            btn.name = keys[i] if i < len(keys) else ""
            btn.show_name()
            clear.setVisible(bool(btn.name))
        for cid, reset in self.resets.items():
            reset.setVisible(self.keys[cid] != [canon(k) for k in DEFAULTS[cid]])

    def _assign(self, cid: str, slot: int, name: str) -> None:
        keys = list(self.keys[cid])
        note = ""
        if name:
            if name in keys:                     # та же клавиша уже стоит здесь — ничего не меняем
                self._show()
                return
            for other, their in self.keys.items():
                if other != cid and name in their:
                    self.keys[other] = [k for k in their if k != name]
                    note = f"«{display(name)}» была у команды «{TITLES[other]}» — там она убрана."
        while len(keys) <= slot:
            keys.append("")
        keys[slot] = name
        self.keys[cid] = [k for k in keys if k][:2]
        self.note.setText(note)
        self._show()
        self.changed.emit()

    def _reset(self, cid: str) -> None:
        defaults = [canon(k) for k in DEFAULTS[cid]]
        notes = []
        for name in defaults:                    # клавиши по умолчанию могли уйти другим командам — забираем обратно
            for other, their in self.keys.items():
                if other != cid and name in their:
                    self.keys[other] = [k for k in their if k != name]
                    notes.append(f"«{display(name)}» убрана у команды «{TITLES[other]}».")
        self.keys[cid] = defaults
        self.note.setText(" ".join(notes))
        self._show()
        self.changed.emit()

    def _reset_all(self) -> None:
        self.keys = {cid: [canon(k) for k in keys] for cid, keys in DEFAULTS.items()}
        self.note.setText("Все клавиши — как были.")
        self._show()
        self.changed.emit()

    def save(self) -> None:
        # храним только то, что отличается от исходного: новые команды в будущих версиях получат свои клавиши
        self.settings.hotkeys = {cid: keys for cid, keys in self.keys.items() if keys != [canon(k) for k in DEFAULTS[cid]]}
        self.settings.save()


class HotkeysDialog(QDialog):
    """Отдельное окно с той же таблицей (из окна F1): правки сохраняются кнопкой «Сохранить»."""

    def __init__(self, settings, parent=None) -> None:
        super().__init__(parent)
        self.setWindowTitle("Горячие клавиши")
        root = QVBoxLayout(self)
        self.editor = HotkeysEditor(settings, self)
        root.addWidget(self.editor, 1)
        box = QDialogButtonBox(QDialogButtonBox.StandardButton.Save | QDialogButtonBox.StandardButton.Cancel)
        box.button(QDialogButtonBox.StandardButton.Save).setText("Сохранить")
        box.button(QDialogButtonBox.StandardButton.Cancel).setText("Отмена")
        box.accepted.connect(self._save)
        box.rejected.connect(self.reject)
        self.editor.bottom.addWidget(box)
        self.resize(680, 640)

    def _save(self) -> None:
        self.editor.save()
        self.accept()
