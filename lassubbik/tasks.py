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
    minimizeRequested = Signal()             # «Свернуть»: задача идёт дальше в фоне, окно свободно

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
        self.minimize = QPushButton("Свернуть")
        self.minimize.setObjectName("cancelButton")
        self.minimize.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.minimize.setToolTip("Задача продолжит работать в фоне, а программой можно пользоваться.\n"
                                 "Прогресс — на плашке внизу окна; щелчок по ней вернёт это окно.")
        self.minimize.clicked.connect(self.minimizeRequested.emit)
        for w in (self.title, self.detail, self.bar, self.percent):
            lay.addWidget(w)
        from PySide6.QtWidgets import QHBoxLayout
        buttons = QHBoxLayout()
        buttons.addStretch(1)
        buttons.addWidget(self.minimize)
        buttons.addWidget(self.cancel)
        lay.addLayout(buttons)
        self.hide()

    def _cancel_clicked(self) -> None:
        self.cancel.setEnabled(False)
        self.detail.setText("Останавливаю…")
        self.cancelRequested.emit()

    def begin(self, title: str, can_minimize: bool = False, shown: bool = True) -> None:
        self.title.setText(title)
        self.cancel.setEnabled(True)
        self.minimize.setVisible(can_minimize)
        self.set_progress(0, "")
        if not shown:                            # задача стартует свёрнутой (очередь за свёрнутой)
            self.hide()
            return
        self.reveal()

    def reveal(self) -> None:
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


def _left_text(seconds: float) -> str:
    if seconds < 60:
        return f"осталось ~{max(5, int(round(seconds / 5.0)) * 5)} с"
    if seconds < 3600:
        return f"осталось ~{int(round(seconds / 60.0))} мин"
    return f"осталось ~{seconds / 3600:.1f} ч".replace(".", ",")


class TaskRunner(QObject):
    """Выполняет задачи по одной. fn(report, *args), где report(percent, text)."""

    busyChanged = Signal(bool)
    stateChanged = Signal()                      # для плашки свёрнутой задачи: проценты, текст, свёрнута ли
    queued = Signal(str, str)                    # задача встала в очередь за свёрнутой: её название, название текущей
    progress = Signal(int)                       # проценты текущей задачи (для анимаций по ходу)
    done = Signal(str, float)                    # задача закончилась без ошибки: заголовок, сколько секунд шла

    def __init__(self, overlay: ProgressOverlay, on_error: Callable[[str, str], None]) -> None:
        super().__init__(overlay)
        self.overlay = overlay
        self.on_error = on_error
        self.queue: deque = deque()
        self.thread: _TaskThread | None = None
        self.history: dict = {}                  # прошлые запуски задач: {заголовок: {"warm", "rate", "total"}}
        self.save_history: Callable[[], None] | None = None
        self._eta = None                         # текущая задача: {"title", "began", "warm", "p0", "shown", "text"}
        overlay.cancelRequested.connect(self.cancel)
        overlay.minimizeRequested.connect(self.minimize)
        self.minimized = False                   # текущая задача свёрнута в фон — окно не закрыто заслонкой
        self.title = ""
        self.percent = 0
        self.detail = ""
        self.cancelling = False
        self._can_min = False

    @property
    def blocking(self) -> bool:
        """Задача идёт и окно закрыто заслонкой (не свёрнута)."""
        return self.busy and not self.minimized

    def minimize(self) -> None:
        if self.busy and self._can_min:
            self.minimized = True
            self.overlay.hide()
            self.stateChanged.emit()

    def restore(self) -> None:
        if self.busy and self.minimized:
            self.minimized = False
            self.overlay.reveal()
            self.stateChanged.emit()

    def waiting(self) -> list[str]:
        return [item[0] for item in self.queue]

    # ---------- «осталось примерно» ----------
    def _progress(self, percent: int, text: str) -> None:
        """Проценты задачи — в окно; если задача сама не пишет, сколько осталось, — дописываем оценку.
        Оценка — по скорости этого запуска, а в начале, пока скорость неизвестна, — по прошлым разам."""
        eta, now = self._eta, time.monotonic()
        self.percent = max(0, min(100, int(percent)))
        if eta is None or "осталось" in text:
            self.detail = text
            self.overlay.set_progress(percent, text)
            self.stateChanged.emit()
            return
        spent = now - eta["began"]
        past = self.history.get(eta["title"], {})
        if eta["warm"] is None and percent >= 1:  # подготовка (загрузка модели и т. п.) закончилась
            eta["warm"], eta["p0"] = spent, percent
        left = None
        if eta["warm"] is not None and percent - eta["p0"] >= 3 and spent - eta["warm"] > 1.5:
            rate = (spent - eta["warm"]) / (percent - eta["p0"])          # секунд на процент — в этот раз
            if past.get("rate") and percent < 15:                          # пока мало данных — подмешиваем прошлые разы
                k = (percent - eta["p0"]) / 15.0
                rate = rate * k + past["rate"] * (1 - k)
            left = rate * (100 - percent)
        elif eta["warm"] is not None and past.get("rate"):   # своей скорости ещё нет — как в прошлый раз
            left = past["rate"] * (100 - percent)
        elif past.get("total") and spent > 0.5:              # ещё готовится — сколько шла вся задача в прошлый раз
            left = past["total"] - spent if past["total"] > spent else None
        if left is not None and (now - eta["shown"] > 1.0 or not eta["text"]):
            eta["shown"] = now
            eta["text"] = _left_text(left)
        full = text + (f" · {eta['text']}" if eta["text"] and left is not None else "")
        self.detail = full
        self.overlay.set_progress(percent, full)
        self.stateChanged.emit()

    def _learn(self, title: str, total: float) -> None:
        """Запоминает, сколько шла задача: в следующий раз оценка «осталось» точнее с самого начала."""
        eta = self._eta
        if eta is None or eta["title"] != title or total < 3:
            return
        old = self.history.get(title, {})
        new = {"total": total}
        if eta["warm"] is not None and 100 - eta["p0"] > 5:
            new["warm"] = eta["warm"]
            new["rate"] = (total - eta["warm"]) / (100 - eta["p0"])
        mixed = {k: (old[k] * 0.4 + v * 0.6 if k in old else v) for k, v in new.items()}
        self.history[title] = {k: round(v, 3) for k, v in mixed.items()}
        if self.save_history:
            try:
                self.save_history()
            except OSError:
                pass

    def cancel(self) -> None:
        self.queue.clear()
        if self.thread:
            self.cancelling = True
            self.thread.cancel_event.set()
            self.stateChanged.emit()

    @property
    def busy(self) -> bool:
        return self.thread is not None

    def run(self, title: str, fn: Callable, *args, on_done: Callable | None = None, background: bool = False) -> None:
        """background=True — у задачи есть кнопка «Свернуть»: она может идти в фоне, пока человек работает."""
        self.queue.append((title, fn, args, on_done, background))
        if not self.busy:
            self._next()
        elif self.minimized:                     # окно свободно, а задача занята — новая подождёт своей очереди
            self.queued.emit(title, self.title)
            self.stateChanged.emit()

    def _next(self) -> None:
        if not self.queue:
            self.minimized = False
            self.title = ""
            self.overlay.hide()
            self.busyChanged.emit(False)
            self.stateChanged.emit()
            return
        title, fn, args, on_done, can_min = self.queue.popleft()
        # следующая из очереди остаётся свёрнутой, если её можно сворачивать; иначе окно закрывается заслонкой
        self.minimized = self.minimized and can_min
        self._can_min = can_min
        self.title, self.percent, self.detail, self.cancelling = title, 0, "", False
        self.overlay.begin(title, can_min, shown=not self.minimized)
        self.busyChanged.emit(True)
        self.stateChanged.emit()
        th = _TaskThread(fn, args)
        self.thread = th
        began = time.monotonic()
        self._eta = {"title": title, "began": began, "warm": None, "p0": 0, "shown": 0.0, "text": ""}
        th.progress.connect(self._progress)
        th.progress.connect(lambda p, _t: self.progress.emit(p))
        th.result.connect(lambda _r, t=title: (self._learn(t, time.monotonic() - began),
                                               self.done.emit(t, time.monotonic() - began)))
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
        self.side: list = []                  # маленькие загрузки мимо очереди (см. run_now)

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

    def run_now(self, title: str, fn: Callable, *args, on_done: Callable | None = None,
                on_fail: Callable | None = None) -> None:
        """Маленькая загрузка (шрифт) — сразу, в своём потоке, не дожидаясь очереди: раньше шрифт ждал, пока
        докачается, например, нейросеть на сотни мегабайт, и казалось, что он не применяется."""
        th = _TaskThread(fn, args)
        self.side.append(th)

        def ok(result) -> None:
            self.done.emit(title)
            if on_done:
                on_done(result)

        def failed(msg: str) -> None:
            if on_fail:
                on_fail(msg)
            self.on_error(title, msg)

        def finished() -> None:
            if th in self.side:
                self.side.remove(th)
            th.deleteLater()

        th.result.connect(ok)
        th.error.connect(failed)
        th.finished.connect(finished)
        th.start()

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
