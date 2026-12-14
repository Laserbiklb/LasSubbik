"""Окно «Перевод через ChatGPT»: скопировать текст → вставить ответ → применить."""
from __future__ import annotations

from PySide6.QtCore import Qt, QUrl, Signal
from PySide6.QtGui import QDesktopServices, QGuiApplication
from PySide6.QtWidgets import QDialog, QHBoxLayout, QLabel, QPlainTextEdit, QPushButton, QVBoxLayout

from .translate import build_prompt, make_parts, parse_answer

CHATGPT_URL = "https://chatgpt.com/"


class TranslateDialog(QDialog):
    translated = Signal(object)   # {номер реплики с нуля: перевод}

    def __init__(self, parent, texts: list[str], rules: str = "") -> None:
        super().__init__(parent)
        self.setWindowTitle("Перевод через ChatGPT")
        self.rules = rules                       # свой промт «как переводить» из настроек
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
        QGuiApplication.clipboard().setText(build_prompt(self.texts, self.part, self.index + 1, len(self.parts), self.rules))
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


class TranslateChooser(QDialog):
    """Чем переводить: ChatGPT вручную, DeepL (интернет) или нейросеть прямо на компьютере (без интернета)."""

    def __init__(self, parent, settings, count: int) -> None:
        from PySide6.QtWidgets import QButtonGroup, QComboBox, QLineEdit, QRadioButton
        from . import offline_mt
        from .models import fmt_size
        super().__init__(parent)
        self.settings = settings
        self.setWindowTitle("Перевод субтитров")
        self.setMinimumWidth(520)
        root = QVBoxLayout(self)
        root.setContentsMargins(16, 14, 16, 14)
        root.setSpacing(8)
        title = QLabel(f"Перевести {count} реплик с английского на русский")
        title.setObjectName("dialogTitle")
        root.addWidget(title)
        self.group = QButtonGroup(self)

        def option(key: str, text: str, hint: str) -> QRadioButton:
            radio = QRadioButton(text)
            radio.setProperty("key", key)
            self.group.addButton(radio)
            root.addWidget(radio)
            note = QLabel(hint)
            note.setObjectName("progressDetail")
            note.setWordWrap(True)
            note.setContentsMargins(24, 0, 0, 4)
            root.addWidget(note)
            return radio

        self.r_chatgpt = option("chatgpt", "ChatGPT — вручную",
                                "Лучше всех держит смысл диалога. Нужен интернет: копируете текст в чат и вставляете ответ.")
        self.r_deepl = option("deepl", "DeepL — сам, через интернет",
                              "Быстро и хорошо. Нужен бесплатный ключ DeepL API (500 000 знаков в месяц).")
        key_row = QHBoxLayout()
        key_row.setContentsMargins(24, 0, 0, 6)
        self.key = QLineEdit(settings.deepl_key)
        self.key.setPlaceholderText("Ключ DeepL API (например, xxxxxxxx-xxxx-…:fx)")
        self.key.setEchoMode(QLineEdit.EchoMode.Password)
        key_row.addWidget(self.key, 1)
        from .deepl import KEYS_URL
        where = self._button("Где взять ключ", lambda: QDesktopServices.openUrl(QUrl(KEYS_URL)))
        where.setToolTip("Откроется страница DeepL: выберите бесплатный тариф DeepL API Free")
        key_row.addWidget(where)
        root.addLayout(key_row)
        self.key_hint = key_hint = QLabel("На сайте DeepL выберите бесплатный тариф «DeepL API Free». При оформлении попросят адрес "
                          "проживания — подойдёт любой, можно придумать. Ключ потом будет в личном кабинете DeepL.")
        key_hint.setWordWrap(True)
        key_hint.setObjectName("progressDetail")
        key_hint.setContentsMargins(24, 0, 0, 6)
        root.addWidget(key_hint)
        self.r_offline = option("offline", "Без интернета — нейросеть на этом компьютере",
                                "Работает, даже когда интернета нет. Модель скачивается один раз.")
        model_row = QHBoxLayout()
        model_row.setContentsMargins(24, 0, 0, 6)
        self.model = QComboBox()
        best = offline_mt.recommended()
        for key, (spec, name, hint) in offline_mt.ENGINES.items():
            state = "скачана" if spec.ready else fmt_size(spec.files[0][1])
            mark = " ★ подходит этому компьютеру" if key == best else ""
            self.model.addItem(f"{name} · {state}{mark}", key)
            self.model.setItemData(self.model.count() - 1, hint, Qt.ItemDataRole.ToolTipRole)
        self.model.setCurrentIndex(max(0, self.model.findData(settings.translate_offline or best)))
        model_row.addWidget(self.model, 1)
        root.addLayout(model_row)
        if not offline_mt.supported():
            self.r_offline.setEnabled(False)
            self.model.setEnabled(False)
        chosen = {"chatgpt": self.r_chatgpt, "deepl": self.r_deepl, "offline": self.r_offline}.get(
            settings.translate_with, self.r_chatgpt)
        chosen.setChecked(True)
        self.group.buttonToggled.connect(lambda *_a: self._update())
        self.key.textChanged.connect(lambda *_a: self._update())
        row = QHBoxLayout()
        row.addStretch(1)
        self.btn_go = self._button("Перевести", self._go, "primaryButton")
        row.addWidget(self.btn_go)
        row.addWidget(self._button("Отмена", self.reject))
        root.addSpacing(6)
        root.addLayout(row)
        self._update()

    def _button(self, text: str, slot, name: str | None = None) -> QPushButton:
        btn = QPushButton(text)
        btn.setAutoDefault(False)
        btn.clicked.connect(lambda: slot())
        if name:
            btn.setObjectName(name)
        return btn

    @property
    def choice(self) -> str:
        button = self.group.checkedButton()
        return button.property("key") if button else "chatgpt"

    @property
    def engine(self) -> str:
        return self.model.currentData()

    def _update(self) -> None:
        self.key.setEnabled(self.choice == "deepl")
        self.key_hint.setVisible(self.choice == "deepl")      # подсказка про регистрацию — только когда выбран DeepL
        self.model.setEnabled(self.choice == "offline")
        self.btn_go.setEnabled(self.choice != "deepl" or bool(self.key.text().strip()))

    def _go(self) -> None:
        self.settings.translate_with = self.choice
        self.settings.deepl_key = self.key.text().strip()
        if self.choice == "offline":
            self.settings.translate_offline = self.engine
        self.settings.save()
        self.accept()
