"""Запись проекта на диск в фоне.

Сохранение большого проекта (маски от нейросети — это сотни тысяч чисел) раньше на заметное время останавливало
окно. Теперь окно только делает снимок проекта — это миллисекунды, — а превращение его в текст и запись идут
в отдельном потоке. Записи выполняются строго по очереди; если для того же файла уже ждёт более старая версия,
пишется только свежая. Перед закрытием программы и перед открытием другого проекта вызывается flush():
он дожидается, пока всё допишется.
"""
from __future__ import annotations

import os
import threading
import time

from PySide6.QtCore import QObject, Signal


class Saver(QObject):
    failed = Signal(str, str)           # (файл, текст ошибки) — запись не удалась
    saved = Signal(str)                 # файл записан

    def __init__(self, parent=None) -> None:
        super().__init__(parent)
        self._cond = threading.Condition()
        self._jobs: dict[str, tuple] = {}          # файл → (снимок, как собрать текст); порядок словаря — очередь
        self._busy = False
        self._writing = ""                          # файл, который пишется прямо сейчас
        self._errors: list[tuple[str, str]] = []
        threading.Thread(target=self._loop, daemon=True, name="project-saver").start()

    def write(self, path: str, snapshot, make) -> None:
        """Поставить запись в очередь. make(проект) → текст файла; зовётся в рабочем потоке на копии проекта."""
        with self._cond:
            self._jobs.pop(path, None)              # прежняя, ещё не записанная версия этого файла уже не нужна
            self._jobs[path] = (snapshot, make)
            self._cond.notify_all()

    def cancel(self, path: str) -> None:
        """Эта запись больше не нужна (например, автосохранение после обычного сохранения). Если файл пишется
        прямо сейчас — дожидаемся, чтобы тот, кто зовёт, мог спокойно его удалить."""
        with self._cond:
            self._jobs.pop(path, None)
            end = time.monotonic() + 30
            while self._writing == path and time.monotonic() < end:
                self._cond.wait(0.05)

    def claim(self, path: str) -> bool:
        """Сообщение об ошибке для этого файла ещё никто не показал? (Показывает либо обработчик сигнала failed,
        либо тот, кто вызвал flush(), — но не оба.)"""
        with self._cond:
            mine = [e for e in self._errors if e[0] == path]
            self._errors = [e for e in self._errors if e[0] != path]
            return bool(mine)

    @property
    def busy(self) -> bool:
        with self._cond:
            return self._busy or bool(self._jobs)

    def flush(self, timeout: float = 120.0) -> list[tuple[str, str]]:
        """Дождаться конца всех записей. Возвращает ошибки, случившиеся с прошлого вызова (пусто — всё записано)."""
        end = time.monotonic() + timeout
        with self._cond:
            while (self._busy or self._jobs) and time.monotonic() < end:
                self._cond.wait(0.05)
            late = self._busy or bool(self._jobs)
            errors, self._errors = self._errors, []
        if late:
            errors.append(("", "запись на диск не успела закончиться"))
        return errors

    def _loop(self) -> None:
        from .project import Project, quiet_gc
        while True:
            with self._cond:
                while not self._jobs:
                    self._cond.wait()
                path = next(iter(self._jobs))
                snapshot, make = self._jobs.pop(path)
                self._busy, self._writing = True, path
            error = ""
            try:
                with quiet_gc():
                    text = make(Project.from_snapshot(snapshot))
                folder = os.path.dirname(path)
                if folder:
                    os.makedirs(folder, exist_ok=True)
                tmp = path + ".tmp"
                with open(tmp, "w", encoding="utf-8") as f:
                    f.write(text)
                os.replace(tmp, path)
            except Exception as exc:  # noqa: BLE001 — любую беду с диском показываем человеку, а не роняем поток
                error = str(exc) or type(exc).__name__
            with self._cond:
                self._busy, self._writing = False, ""
                if error:
                    self._errors.append((path, error))
                self._cond.notify_all()
            if error:
                self.failed.emit(path, error)
            else:
                self.saved.emit(path)
