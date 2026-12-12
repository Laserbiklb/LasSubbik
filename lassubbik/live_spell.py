"""Проверка ошибок на лету: реплики проверяются сами, ошибки подчёркиваются в списке и в поле правки.

Каждая реплика проверяется один раз (результат запоминается по её тексту) — правка одной реплики
отправляет на проверку только её. С интернетом — LanguageTool (орфография, грамматика, пунктуация),
без интернета — словарь на компьютере (только орфография); когда интернет появится, реплики,
проверенные словарём, перепроверятся полностью.
"""
from __future__ import annotations

import threading
import time

from PySide6.QtCore import QObject, QTimer, Signal

from . import spellcheck

RETRY_ONLINE_S = 300          # без интернета: раз в 5 минут пробуем снова


class LiveSpell(QObject):
    updated = Signal()             # появились новые результаты — список и поля перерисовываются
    _done = Signal(object, bool)   # из потока: (результаты по текстам, онлайн ли)

    def __init__(self, parent=None) -> None:
        super().__init__(parent)
        self.results: dict[str, list[dict]] = {}     # текст → ошибки в нём
        self.offline: set[str] = set()               # тексты, проверенные только словарём
        self.ignore: set[str] = set()
        self.version = 0                             # растёт с каждой порцией результатов
        self.enabled = True
        self._wanted: list[str] = []
        self._busy = False
        self._last_offline = 0.0
        self._timer = QTimer(self)
        self._timer.setSingleShot(True)
        self._timer.setInterval(1500)                # пока печатают — не дёргаем сервис на каждую букву
        self._timer.timeout.connect(self._start)
        self._done.connect(self._finished)

    # ---------- что проверять ----------
    def request(self, texts: list[str]) -> None:
        """Тексты, которые сейчас в проекте. Непроверенные уйдут на проверку через полторы секунды тишины."""
        self._wanted = [t for t in dict.fromkeys(texts) if t.strip()]
        if self._todo():
            self._timer.start()

    def _todo(self) -> list[str]:
        retry = time.time() - self._last_offline > RETRY_ONLINE_S
        return [t for t in self._wanted if t not in self.results or (retry and t in self.offline)]

    def _start(self) -> None:
        if self._busy or not self.enabled:
            return
        todo = self._todo()
        if not todo:
            return
        self._busy = True
        threading.Thread(target=self._work, args=(todo,), daemon=True).start()

    def _work(self, texts: list[str]) -> None:
        try:
            issues, online = spellcheck.check(texts)
        except Exception:  # noqa: BLE001 — проверка не должна ломать работу
            issues, online = [], False
        found: dict[str, list[dict]] = {t: [] for t in texts}
        for x in issues:
            found[texts[x["i"]]].append({k: v for k, v in x.items() if k != "i"})
        self._done.emit(found, online)

    def _finished(self, found: dict, online: bool) -> None:
        self._busy = False
        self.version += 1
        self.results.update(found)
        if online:
            self.offline.difference_update(found)
        else:
            self.offline.update(found)
            self._last_offline = time.time()
        if len(self.results) > 20000:
            keep = set(self._wanted)
            self.results = {t: v for t, v in self.results.items() if t in keep}
        self.updated.emit()
        if self._todo():                              # пока проверяли, появились новые реплики
            self._timer.start()

    # ---------- ответы ----------
    def issues(self, text: str) -> list[dict] | None:
        """Ошибки в тексте (без слов «не ошибка») или None — текст ещё не проверен."""
        found = self.results.get(text)
        if found is None:
            return None
        return [x for x in found
                if not (x["spelling"] and text[x["offset"]:x["offset"] + x["length"]].lower() in self.ignore)]

    def count(self, texts: list[str]) -> int:
        return sum(len(self.issues(t) or []) for t in texts)


LIVE: LiveSpell | None = None        # одна на программу: её создаёт главное окно
