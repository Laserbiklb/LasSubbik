"""Окно «Проверка текста»: список ошибок во всех репликах, варианты исправления одной кнопкой."""
from __future__ import annotations

import html

from PySide6.QtCore import Qt, Signal
from PySide6.QtWidgets import (
    QDialog, QHBoxLayout, QLabel, QListWidget, QListWidgetItem, QPushButton, QVBoxLayout, QWidget,
)

from . import spellcheck


class SpellDialog(QDialog):
    """Не модальное: можно щёлкать по ошибкам и одновременно смотреть видео."""

    aboutToChange = Signal()
    changed = Signal()
    jump = Signal(str)                 # id реплики — показать её

    def __init__(self, parent, project, settings, tasks) -> None:
        super().__init__(parent)
        self.setWindowTitle("Проверка текста")
        self.setModal(False)
        self.resize(560, 520)
        self.project, self.settings, self.tasks = project, settings, tasks
        self.subs: list = []
        self.issues: list[dict] = []
        root = QVBoxLayout(self)
        self.status = QLabel("Проверяю…")
        self.status.setWordWrap(True)
        root.addWidget(self.status)
        self.list = QListWidget()
        self.list.currentRowChanged.connect(self._show)
        root.addWidget(self.list, 1)
        self.context = QLabel()
        self.context.setWordWrap(True)
        self.context.setTextFormat(Qt.TextFormat.RichText)
        root.addWidget(self.context)
        self.message = QLabel()
        self.message.setObjectName("progressDetail")
        self.message.setWordWrap(True)
        root.addWidget(self.message)
        self.fixes = QHBoxLayout()
        self.fixes.setSpacing(6)
        fixes_box = QWidget()
        fixes_box.setLayout(self.fixes)
        root.addWidget(fixes_box)
        row = QHBoxLayout()
        self.skip = QPushButton("Пропустить")
        self.skip.clicked.connect(self._skip)
        self.learn = QPushButton("Это не ошибка — запомнить слово")
        self.learn.setToolTip("Слово больше не будет считаться ошибкой ни в одном проекте (имена, сленг)")
        self.learn.clicked.connect(self._learn)
        again = QPushButton("Проверить снова")
        again.clicked.connect(self.run)
        row.addWidget(self.skip)
        row.addWidget(self.learn)
        row.addStretch(1)
        row.addWidget(again)
        root.addLayout(row)

    # ---------- проверка ----------
    def _ass(self) -> bool:
        return self.project.subs_mode == "ass"

    def run(self) -> None:
        self.subs = sorted(self.project.subs, key=lambda s: s.start)
        texts = [spellcheck.visible(s.text, self._ass()) for s in self.subs]
        self.status.setText("Проверяю…")
        self.list.clear()
        ignore = set(getattr(self.settings, "spell_ignore", []))
        self.tasks.run("Проверка текста", lambda report: spellcheck.check(texts, ignore, report, report.check),
                       on_done=self._done)

    def _done(self, result) -> None:
        issues, online = result
        self.issues = issues
        self.status.setText(
            ("Проверено LanguageTool: орфография, грамматика, пунктуация. " if online else
             "Нет связи с LanguageTool — проверена только орфография словарём на компьютере. ") +
            (f"Найдено: {len(issues)}." if issues else "Ошибок не найдено."))
        self._fill()

    def _fill(self) -> None:
        self.list.blockSignals(True)
        self.list.clear()
        for issue in self.issues:
            sub = self.subs[issue["i"]]
            text = spellcheck.visible(sub.text, self._ass())
            bad = text[issue["offset"]:issue["offset"] + issue["length"]]
            n = self.subs.index(sub) + 1
            item = QListWidgetItem(f"#{n} · {issue['kind']}: «{bad}»")
            item.setToolTip(issue["message"])
            self.list.addItem(item)
        self.list.blockSignals(False)
        if self.issues:
            self.list.setCurrentRow(0)
        else:
            self._show(-1)

    def _show(self, row: int) -> None:
        while self.fixes.count():
            w = self.fixes.takeAt(0).widget()
            if w is not None:
                w.deleteLater()
        has = 0 <= row < len(self.issues)
        self.skip.setEnabled(has)
        self.learn.setEnabled(has and self.issues[row]["spelling"])
        if not has:
            self.context.setText("")
            self.message.setText("")
            return
        issue = self.issues[row]
        sub = self.subs[issue["i"]]
        text = spellcheck.visible(sub.text, self._ass())
        a, b = issue["offset"], issue["offset"] + issue["length"]
        self.context.setText(html.escape(text[:a]).replace("\n", "<br>") +
                             f'<span style="color:#ff6b6b; text-decoration: underline;">{html.escape(text[a:b]) or "␣"}</span>' +
                             html.escape(text[b:]).replace("\n", "<br>"))
        self.message.setText(issue["message"])
        for value in issue["replacements"] or []:
            btn = QPushButton(value if value.strip() else "␣")
            btn.setToolTip("Заменить на «" + value + "»")
            btn.clicked.connect(lambda _=False, v=value: self._apply(v))
            self.fixes.addWidget(btn)
        if not issue["replacements"]:
            note = QLabel("Вариантов нет — исправьте в тексте реплики.")
            note.setObjectName("progressDetail")
            self.fixes.addWidget(note)
        self.jump.emit(sub.id)

    # ---------- исправления ----------
    def _apply(self, value: str) -> None:
        row = self.list.currentRow()
        if not 0 <= row < len(self.issues):
            return
        issue = self.issues[row]
        sub = self.subs[issue["i"]]
        a, b = issue["offset"], issue["offset"] + issue["length"]
        self.aboutToChange.emit()
        sub.text = spellcheck.replace(sub.text, a, b, value, self._ass())
        delta = len(value) - issue["length"]
        for other in self.issues:                      # ошибки дальше в этой же реплике сдвигаются
            if other is not issue and other["i"] == issue["i"] and other["offset"] >= b:
                other["offset"] += delta
        self.changed.emit()
        self._drop(row)

    def _skip(self) -> None:
        self._drop(self.list.currentRow())

    def _learn(self) -> None:
        row = self.list.currentRow()
        if not 0 <= row < len(self.issues):
            return
        issue = self.issues[row]
        text = spellcheck.visible(self.subs[issue["i"]].text, self._ass())
        word = text[issue["offset"]:issue["offset"] + issue["length"]].lower()
        words = set(getattr(self.settings, "spell_ignore", []))
        words.add(word)
        self.settings.spell_ignore = sorted(words)
        self.settings.save()
        for k in range(len(self.issues) - 1, -1, -1):  # это же слово в других репликах — тоже не ошибка
            other = self.issues[k]
            t = spellcheck.visible(self.subs[other["i"]].text, self._ass())
            if other["spelling"] and t[other["offset"]:other["offset"] + other["length"]].lower() == word:
                del self.issues[k]
        self._fill()

    def _drop(self, row: int) -> None:
        if 0 <= row < len(self.issues):
            del self.issues[row]
        self._fill()
        if self.issues:
            self.list.setCurrentRow(min(row, len(self.issues) - 1))
        self.status.setText(self.status.text().split(" Найдено:")[0] + (f" Осталось: {len(self.issues)}." if self.issues else " Всё исправлено."))
