"""Фоновые задачи с плашкой прогресса посреди окна.

Любая долгая операция запускается через TaskRunner.run(): окно не зависает,
а пользователь видит название операции и проценты.
"""
from __future__ import annotations

import threading
import time
import traceback
from collections import deque
from typing import Callable

from PySide6.QtCore import QObject, Qt, QThread, Signal
from PySide6.QtGui import QColor, QPainter
from PySide6.QtWidgets import QFrame, QLabel, QProgressBar, QPushButton, QVBoxLayout, QWidget


class ProgressOverlay(QWidget):
    """Полупрозрачная заслонка на всё окно с карточкой прогресса по центру."""

    cancelRequested = Signal()

    def __init__(self, parent: QWidget) -> None:
        super().__init__(parent)
        self.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, False)
        self.card = QFrame(self)
        self.card.setObjectName("progressCard")
        self.card.setFixedWidth(380)
        lay = QVBoxLayout(self.card)
        lay.setContentsMargins(22, 18, 22, 20)
        lay.setSpacing(10)
        self.title = QLabel()
        self.title.setObjectName("progressTitle")
        self.detail = QLabel()
        self.detail.setObjectName("progressDetail")
        self.detail.setWordWrap(True)              # длинная строка («… осталось 2 мин») переносится, а не обрезается
        lines = self.detail.fontMetrics().lineSpacing()
        self.detail.setFixedHeight(lines * 2 + 4)  # место под две строки сразу: карточка не прыгает при смене текста
        self.bar = QProgressBar()
        self.bar.setRange(0, 100)
        self.bar.setTextVisible(False)
        self.bar.setFixedHeight(8)
        self.percent = QLabel("0%")
        self.percent.setObjectName("progressPercent")
        self.percent.setAlignment(Qt.AlignmentFlag.AlignRight)
        self.cancel = QPushButton("Отмена")
        self.cancel.setObjectName("cancelButton")
        self.cancel.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.cancel.clicked.connect(self._cancel_clicked)
        for w in (self.title, self.detail, self.bar, self.percent):
            lay.addWidget(w)
        lay.addWidget(self.cancel, 0, Qt.AlignmentFlag.AlignRight)
        self.hide()

    def _cancel_clicked(self) -> None:
        self.cancel.setEnabled(False)
        self.detail.setText("Останавливаю…")
        self.cancelRequested.emit()

    def begin(self, title: str) -> None:
        self.title.setText(title)
        self.cancel.setEnabled(True)
        self.set_progress(0, "")
        self.setGeometry(self.parentWidget().rect())
        self.raise_()
        if not self.isVisible():                 # затемнение проявляется за 0,15 с, а не выскакивает
            from .widgets import fade_in
            self.show()
            fade_in(self, 150)
        else:
            self.show()

    def set_progress(self, percent: int, detail: str) -> None:
        percent = max(0, min(100, int(percent)))
        self.bar.setValue(percent)
        self.percent.setText(f"{percent}%")
        self.detail.setText(detail)

    def resizeEvent(self, e) -> None:
        self.card.adjustSize()
        self.card.move((self.width() - self.card.width()) // 2, (self.height() - self.card.height()) // 2)

    def paintEvent(self, e) -> None:
        QPainter(self).fillRect(self.rect(), QColor(0, 0, 0, 150))

    # заслонка перехватывает мышь, чтобы во время операции нельзя было менять проект
    def mousePressEvent(self, e) -> None:
        e.accept()

    def wheelEvent(self, e) -> None:
        e.accept()


class Cancelled(Exception):
    """Пользователь нажал «Отмена»."""


class Reporter:
    """Передаётся в задачу первым аргументом: report(проценты, текст), report.check() — точка отмены."""

    def __init__(self, emit: Callable[[int, str], None], cancel_event: threading.Event | None) -> None:
        self._emit, self._cancel = emit, cancel_event

    def check(self) -> None:
        if self._cancel is not None and self._cancel.is_set():
            raise Cancelled

    def __call__(self, percent: int, text: str = "") -> None:
        self.check()
        self._emit(int(percent), text)


class _TaskThread(QThread):
    progress = Signal(int, str)
    result = Signal(object)
    error = Signal(str)

    def __init__(self, fn: Callable, args: tuple) -> None:
        super().__init__()
        self.fn, self.args = fn, args
        self.cancel_event = threading.Event()

    def run(self) -> None:
        try:
            self.result.emit(self.fn(Reporter(self.progress.emit, self.cancel_event), *self.args))
        except Cancelled:
            pass
        except Exception as exc:  # noqa: BLE001 — любую ошибку показываем пользователю
            traceback.print_exc()
            self.error.emit(str(exc) or exc.__class__.__name__)


class TaskRunner(QObject):
    """Выполняет задачи по одной. fn(report, *args), где report(percent, text)."""

    busyChanged = Signal(bool)
    progress = Signal(int)                       # проценты текущей задачи (для анимаций по ходу)
    done = Signal(str, float)                    # задача закончилась без ошибки: заголовок, сколько секунд шла

    def __init__(self, overlay: ProgressOverlay, on_error: Callable[[str, str], None]) -> None:
        super().__init__(overlay)
        self.overlay = overlay
        self.on_error = on_error
        self.queue: deque = deque()
        self.thread: _TaskThread | None = None
        overlay.cancelRequested.connect(self.cancel)

    def cancel(self) -> None:
        self.queue.clear()
        if self.thread:
            self.thread.cancel_event.set()

    @property
    def busy(self) -> bool:
        return self.thread is not None

    def run(self, title: str, fn: Callable, *args, on_done: Callable | None = None) -> None:
        self.queue.append((title, fn, args, on_done))
        if not self.busy:
            self._next()

    def _next(self) -> None:
        if not self.queue:
            self.overlay.hide()
            self.busyChanged.emit(False)
            return
        title, fn, args, on_done = self.queue.popleft()
        self.overlay.begin(title)
        self.busyChanged.emit(True)
        th = _TaskThread(fn, args)
        self.thread = th
        th.progress.connect(self.overlay.set_progress)
        th.progress.connect(lambda p, _t: self.progress.emit(p))
        began = time.monotonic()
        th.result.connect(lambda _r, t=title: self.done.emit(t, time.monotonic() - began))
        if on_done:
            th.result.connect(on_done)
        th.error.connect(lambda msg, t=title: self.on_error(t, msg))
        th.finished.connect(self._finished)
        th.start()

    def _finished(self) -> None:
        th, self.thread = self.thread, None
        if th:
            th.deleteLater()
        self._next()


class Downloads(QObject):
    """Загрузки в фоне: окно не закрывается заслонкой, программой можно пользоваться.

    Качают по одной, по очереди. Прогресс — в строке состояния (сигнал changed).
    then — (подпись, действие): что предложить сделать, когда скачалось (например, «Запустить слежение»).
    """

    changed = Signal()
    ready = Signal(str, str, object)          # заголовок, подпись действия, действие — скачалось, можно продолжать
    done = Signal(str)                        # загрузка закончилась без ошибки

    def __init__(self, parent: QObject, on_error: Callable[[str, str], None]) -> None:
        super().__init__(parent)
        self.on_error = on_error
        self.queue: deque = deque()
        self.thread: _TaskThread | None = None
        self.title = ""
        self.percent = 0
        self.detail = ""
        self.cancelling = False

    @property
    def busy(self) -> bool:
        return self.thread is not None

    def titles(self) -> list[str]:
        return ([self.title] if self.busy else []) + [item[0] for item in self.queue]

    def run(self, title: str, fn: Callable, *args, on_done: Callable | None = None, then=None) -> None:
        self.queue.append((title, fn, args, on_done, then))
        if not self.busy:
            self._next()
        else:
            self.changed.emit()

    def cancel(self) -> None:
        self.queue.clear()
        if self.thread:
            self.cancelling = True
            self.thread.cancel_event.set()
        self.changed.emit()

    def wait(self, ms: int) -> None:
        if self.thread:
            self.thread.wait(ms)

    def _progress(self, percent: int, detail: str) -> None:
        self.percent, self.detail = max(0, min(100, int(percent))), detail
        self.changed.emit()

    def _next(self) -> None:
        self.cancelling = False
        if not self.queue:
            self.title, self.percent, self.detail = "", 0, ""
            self.changed.emit()
            return
        title, fn, args, on_done, then = self.queue.popleft()
        self.title, self.percent, self.detail = title, 0, ""
        th = _TaskThread(fn, args)
        self.thread = th
        th.progress.connect(self._progress)

        def finished_ok(result, on_done=on_done, then=then, title=title) -> None:
            self.done.emit(title)
            if on_done:
                on_done(result)
            if then:
                self.ready.emit(title, then[0], then[1])

        th.result.connect(finished_ok)
        th.error.connect(lambda msg, t=title: self.on_error(t, msg))
        th.finished.connect(self._finished)
        th.start()
        self.changed.emit()

    def _finished(self) -> None:
        th, self.thread = self.thread, None
        if th:
            th.deleteLater()
        self._next()
