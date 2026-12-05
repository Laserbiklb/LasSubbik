"""Окно «Перевод через ChatGPT»: скопировать текст → вставить ответ → применить."""
from __future__ import annotations

from PySide6.QtCore import QUrl, Signal
from PySide6.QtGui import QDesktopServices, QGuiApplication
from PySide6.QtWidgets import QDialog, QHBoxLayout, QLabel, QPlainTextEdit, QPushButton, QVBoxLayout

from .translate import build_prompt, make_parts, parse_answer

CHATGPT_URL = "https://chatgpt.com/"


class TranslateDialog(QDialog):
    translated = Signal(object)   # {номер реплики с нуля: перевод}

    def __init__(self, parent, texts: list[str]) -> None:
        super().__init__(parent)
        self.setWindowTitle("Перевод через ChatGPT")
        self.resize(640, 560)
        self.texts = texts
        self.parts = make_parts(texts)
        self.index = 0
        self.finished_parts: set[int] = set()

        root = QVBoxLayout(self)
        root.setContentsMargins(16, 14, 16, 14)
        root.setSpacing(10)

        self.part_label = QLabel()
        self.part_label.setObjectName("dialogTitle")
        root.addWidget(self.part_label)

        row = QHBoxLayout()
        self.btn_prev = self._button("◀", lambda: self._go(-1))
        self.btn_next = self._button("▶", lambda: self._go(1))
        self.btn_copy = self._button("1. Скопировать текст для ChatGPT", self.copy_prompt, "primaryButton")
        row.addWidget(self.btn_prev)
        row.addWidget(self.btn_next)
        row.addWidget(self.btn_copy, 1)
        row.addWidget(self._button("Открыть ChatGPT", lambda: QDesktopServices.openUrl(QUrl(CHATGPT_URL))))
        root.addLayout(row)

        hint = QLabel("2. Вставьте скопированное в чат ChatGPT и отправьте.\n"
                      "3. Скопируйте его ответ и вставьте сюда:")
        hint.setObjectName("progressDetail")
        root.addWidget(hint)

        self.answer = QPlainTextEdit()
        self.answer.setPlaceholderText("[1] Перевод первой реплики\n[2] Перевод второй реплики\n…")
        self.answer.textChanged.connect(self._check)
        root.addWidget(self.answer, 1)

        self.status = QLabel()
        self.status.setWordWrap(True)
        self.status.setMinimumHeight(40)
        root.addWidget(self.status)

        row = QHBoxLayout()
        row.addWidget(self._button("Вставить из буфера", self.paste))
        row.addStretch(1)
        self.btn_apply = self._button("Применить", self.apply, "primaryButton")
        row.addWidget(self.btn_apply)
        row.addWidget(self._button("Закрыть", self.accept))
        root.addLayout(row)

        self._show_part()

    def _button(self, text: str, slot, name: str | None = None) -> QPushButton:
        btn = QPushButton(text)
        btn.setAutoDefault(False)
        btn.clicked.connect(lambda: slot())
        if name:
            btn.setObjectName(name)
        return btn

    @property
    def part(self) -> list[int]:
        return self.parts[self.index]

    def _show_part(self) -> None:
        part, many = self.part, len(self.parts) > 1
        title = f"Реплики {part[0] + 1}–{part[-1] + 1}"
        if many:
            title = f"Часть {self.index + 1} из {len(self.parts)} · " + title
        if self.index in self.finished_parts:
            title += " · переведено"
        self.part_label.setText(title)
        self.btn_prev.setVisible(many)
        self.btn_next.setVisible(many)
        self.btn_prev.setEnabled(self.index > 0)
        self.btn_next.setEnabled(self.index < len(self.parts) - 1)
        self.btn_copy.setText("1. Скопировать текст для ChatGPT")
        self.answer.clear()
        self._check()

    def _go(self, step: int) -> None:
        self.index = max(0, min(len(self.parts) - 1, self.index + step))
        self._show_part()

    def copy_prompt(self) -> None:
        QGuiApplication.clipboard().setText(build_prompt(self.texts, self.part, self.index + 1, len(self.parts)))
        self.btn_copy.setText("Скопировано ✓ — вставьте в ChatGPT")

    def paste(self) -> None:
        self.answer.setPlainText(QGuiApplication.clipboard().text())

    def _check(self) -> None:
        text = self.answer.toPlainText()
        if not text.strip():
            self.status.setText("")
            self.btn_apply.setEnabled(False)
            return
        found, missing = parse_answer(text, self.part)
        self.btn_apply.setEnabled(bool(found))
        if not found:
            self.status.setText("Не вижу строк вида «[номер] перевод». Возможно, вставлен не тот ответ или не та часть.")
        elif missing:
            shown = ", ".join(map(str, missing[:15])) + ("…" if len(missing) > 15 else "")
            self.status.setText(f"Распознано {len(found)} из {len(self.part)}. Нет реплик: {shown}. "
                                "Пропущенные останутся на английском.")
        else:
            self.status.setText(f"Распознаны все {len(found)} реплик.")

    def apply(self) -> None:
        found, _missing = parse_answer(self.answer.toPlainText(), self.part)
        if not found:
            return
        self.translated.emit(found)
        self.finished_parts.add(self.index)
        todo = [i for i in range(len(self.parts)) if i not in self.finished_parts]
        if not todo:
            self.accept()
            return
        self.index = next((i for i in todo if i > self.index), todo[0])
        self._show_part()
