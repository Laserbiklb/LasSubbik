"""Фоновый рендер: пока вы работаете, программа заранее рендерит куски ролика.

После каждой правки пересчитываются только те куски, которых она коснулась. Когда нажата кнопка «Рендер»,
готовые куски остаётся склеить — поэтому ролик с небольшой правкой собирается за секунды.
"""
from __future__ import annotations

import copy
import os
import threading
import time

from PySide6.QtCore import QObject, QTimer, Signal

from . import chunks, gpu_runtime, hardware
from .fast_render import find_ffmpeg
from .models import LAMA
from .render import output_size, saved_settings
from .tasks import Cancelled, Reporter


PREP = "prepare"                    # в списке работающих — фоновая подготовка полного рендера


class _Patient(Reporter):
    """Отчёт фонового куска: пока человек щёлкает, печатает или крутит колесо, фон ждёт и не отнимает у окна процессор."""

    def __init__(self, cancel_event, owner) -> None:
        super().__init__(lambda p, t="": None, cancel_event)
        self._owner = owner

    def check(self) -> None:
        super().check()
        waited = 0.0
        while time.monotonic() < self._owner.ui_until and waited < 5.0:     # не дольше пяти секунд подряд
            time.sleep(0.03)
            waited += 0.03
            super().check()


class BackgroundRender(QObject):
    changed = Signal()                  # состояние кусков изменилось — таймлайну пора перерисовать полоску
    _done = Signal(str, str)            # из рабочего потока: (отпечаток куска, текст ошибки или "")
    _planned = Signal(int, object)      # из потока планирования: (номер запроса, что посчитано)

    def __init__(self, window) -> None:
        super().__init__(window)
        self.window = window
        self.enabled = True
        self.plan: list[chunks.Chunk] = []
        self.failed: set[str] = set()
        self.missing = False            # исходное видео не найдено — фон стоит
        self._last_error = ""   # куски, которые не удалось отрендерить: в фоне их больше не трогаем
        self.running: dict = {}         # куски, которые рендерятся сейчас: отпечаток → событие отмены
        self._job = None                # (данные проекта, настройки, ширина, высота, частота кадров, ffmpeg)
        self._prepared = ""             # отпечаток проекта, для которого подготовка полного рендера уже сделана
        self.ui_until = 0.0             # до этого момента человек работает мышью или клавишами — фон ждёт
        self._hold = False              # идёт настоящий рендер или другая тяжёлая задача — фон молчит
        self._timer = QTimer(self)
        self._timer.setSingleShot(True)
        self._timer.timeout.connect(self._replan)
        self._done.connect(self._finished)
        self._planned.connect(self._plan_ready)
        self._job_print = ""                # отпечаток проекта для подготовки полного рендера (считается с планом)
        self._plan_gen = 0                  # номер последнего запроса на планирование: ответы на прежние не нужны

    # ---------- управление ----------
    def poke(self, delay: int = 1500) -> None:
        """Проект изменился: через пару секунд покоя пересчитаем, какие куски устарели."""
        self._timer.start(delay)

    def touched(self) -> None:
        """Нажатие мыши, клавиша или колесо: на полсекунды фон замирает, чтобы окно отвечало сразу."""
        self.ui_until = time.monotonic() + 0.5

    def edited(self) -> None:
        """Человек правит проект (тянет ползунок, двигает объект): фон уступает ему процессор сразу,
        а не дорисовывает устаревший кусок. Продолжит, когда правки затихнут."""
        self.stop()
        self.poke()

    def set_enabled(self, on: bool) -> None:
        self.enabled = on
        if on:
            self.poke(300)
        else:
            self.stop()
            self.plan = []
            self.changed.emit()

    def hold(self, on: bool) -> None:
        """Тяжёлая задача (рендер, распознавание речи) началась или кончилась."""
        self._hold = on
        if on:
            self.stop()
        else:
            self.poke(800)

    def stop(self) -> None:
        for cancel in list(self.running.values()):
            cancel.set()

    @property
    def _thread(self):                  # для проверок: работает ли фон прямо сейчас
        return self.running or None

    def ranges(self) -> list[tuple[int, int, str]]:
        """Для полоски над таймлайном: (начало, конец, "ready" | "now" | "wait")."""
        return [(c.start, c.end, "ready" if chunks.ready_lately(c) else "now" if c.key in self.running else "wait") for c in self.plan]

    def progress(self) -> tuple[int, int]:
        return sum(1 for c in self.plan if chunks.ready_lately(c)), len(self.plan)

    # ---------- работа ----------
    def _replan(self) -> None:
        win = self.window
        if not self.enabled:
            return
        if self._hold or win.tasks.busy:
            self.poke(2000)
            return
        project = win.project
        ffmpeg = find_ffmpeg()
        lost = [c for c in project.video_clips if not os.path.exists(c.path)]
        self._plan_gen += 1
        if project.is_empty or project.duration <= 0 or not ffmpeg or lost:
            # без исходного видео рендерить нечего: фон молчит, пока файл не найдётся
            self.plan, self._job = [], None
            self.missing = bool(lost)
            self.changed.emit()
            return
        self.missing = False
        settings = saved_settings(win.settings.render)
        width, height = output_size(project, settings.height)
        fps = settings.fps or project.fps or 30.0
        # Какие куски устарели, считается по всему проекту — с масками от нейросети это доли секунды и больше.
        # Раньше окно на это время замирало после каждой правки. Теперь окно только делает снимок проекта,
        # а разбор идёт в отдельном потоке; ответ приходит сигналом (см. _plan_ready).
        gen, snap, duration = self._plan_gen, project.snapshot(), project.duration

        def work() -> None:
            try:
                from .project import Project, quiet_gc
                with quiet_gc():
                    data = Project.from_snapshot(snap).to_dict()
                    plan = chunks.plan(data, settings, duration, fps) if chunks.usable(data) else None
                    for c in plan or []:               # что уже готово, узнаём здесь же, в фоне, а не в окне
                        chunks._seen_ready[c.key] = (time.monotonic(), c.ready)
                    from . import prep_cache
                    mark = prep_cache.fingerprint([data, settings.height, settings.fps, settings.burn_subs, width, height,
                                                   fps]) if plan is not None else ""
                self._planned.emit(gen, (data, plan, settings, width, height, fps, ffmpeg, mark))
            except Exception:  # noqa: BLE001 — фон не должен ронять программу; попробуем при следующей правке
                self._planned.emit(gen, None)

        threading.Thread(target=work, daemon=True, name="bg-plan").start()

    def _plan_ready(self, gen: int, result) -> None:
        if gen != self._plan_gen or not self.enabled:
            return                              # пока считали, проект снова поменяли — придёт свежий ответ
        if result is None or result[1] is None:
            self.plan, self._job = [], None
            self.changed.emit()
            return
        data, plan, settings, width, height, fps, ffmpeg, mark = result
        self.plan = plan
        self._job = (data, settings, width, height, fps, ffmpeg)
        self._job_print = mark
        self.changed.emit()
        self._start()

    def _smart_ok(self, data: dict, chunk: chunks.Chunk) -> bool:
        """Умную заливку в фоне считаем только на видеокарте: на процессоре она заняла бы компьютер на минуты."""
        for track in data["tracks"]:
            if track.get("kind") == "masks" and not track.get("hidden"):
                for clip in track["clips"]:
                    if clip.get("fill") == "smart" and clip["start"] < chunk.end and clip["start"] + clip["duration"] > chunk.start:
                        return LAMA.ready and gpu_runtime.ready()
        return True

    def _next(self) -> chunks.Chunk | None:
        if not self._job:
            return None
        data = self._job[0]
        waiting = [c for c in self.plan if not chunks.ready_lately(c) and c.key not in self.failed and c.key not in self.running
                   and self._smart_ok(data, c)]
        if not waiting:
            return None
        here = self.window.transport.shown_t              # сначала куски рядом с курсором времени: их скорее всего и смотрят
        return min(waiting, key=lambda c: abs((c.start + c.end) / 2 - here))

    def _start(self) -> None:
        if self._hold or not self.enabled or not self._job:
            return
        if self.window.transport.playing:                 # во время просмотра новые куски не начинаем — не мешаем плееру
            self.poke(1200)
            return
        data, settings, width, height, fps, ffmpeg = self._job
        limit = chunks.workers_for(data, settings)
        self._start_prepare()
        while len(self.running) < limit:
            chunk = self._next()
            if chunk is None:
                break
            cancel = threading.Event()
            self.running[chunk.key] = cancel

            def work(chunk=chunk, cancel=cancel) -> None:
                error = ""
                busy = len(self.running)              # сколько кусков шло одновременно с этим
                try:
                    chunks.render_chunk(_Patient(cancel, self), ffmpeg, data, settings, chunk, width, height, fps,
                                        background=True)
                    if busy >= limit and len(self.running) >= limit:      # замер честный, только если всё время шла полная загрузка
                        hardware.report(chunks.tuning_key(data, settings), limit, chunk.frames, chunks.seconds_of(chunk))
                except Cancelled:
                    error = "cancelled"
                except Exception as exc:  # noqa: BLE001 — фон не должен ничего ронять: кусок дорендерится при обычном рендере
                    error = str(exc) or type(exc).__name__
                self._done.emit(chunk.key, error)

            threading.Thread(target=work, name="lassubbik-bg-render", daemon=True).start()
        self.changed.emit()

    def _start_prepare(self) -> None:
        """Подготовка полного рендера (картинки надписей, маски, звук, умная заливка на видеокарте) — в первую очередь.
        Если готовых кусков к нажатию «Рендер» окажется мало, ролик соберётся целиком, но уже без этой подготовки."""
        from . import prep_cache
        data, settings, width, height, fps, _ffmpeg = self._job
        # отпечаток всего проекта — доли секунды на большом проекте; он считается один раз вместе с планом,
        # в фоне, а не здесь: сюда программа заходит после каждого готового куска
        print_ = self._job_print or prep_cache.fingerprint([data, settings.height, settings.fps, settings.burn_subs,
                                                            width, height, fps])
        if print_ == self._prepared or PREP in self.running:
            return
        cancel = threading.Event()
        self.running[PREP] = cancel
        piece = copy.copy(settings)
        piece.no_smart = not (LAMA.ready and gpu_runtime.ready())     # на процессоре умная заливка заняла бы компьютер

        def work() -> None:
            error = ""
            try:
                from .fast_render import prepare
                prepare(_Patient(cancel, self), data, piece, width, height, fps)
            except Cancelled:
                error = "cancelled"
            except Exception as exc:  # noqa: BLE001 — не вышло: подготовка пройдёт при обычном рендере
                error = str(exc) or type(exc).__name__
            if not error:
                self._prepared = print_
            self._done.emit(PREP, error)

        threading.Thread(target=work, name="lassubbik-bg-prepare", daemon=True).start()

    def _finished(self, key: str, error: str) -> None:
        if key == PREP:
            self.running.pop(key, None)
            if error and error != "cancelled":
                from .fast_render import _log
                _log(f"\n=== {time.strftime('%Y-%m-%d %H:%M:%S')} · фоновая подготовка рендера не удалась: {error[:600]}")
                self._prepared = "failed"
            if error != "cancelled":
                self._start()
            return
        self.running.pop(key, None)
        chunks.forget_ready(key)                          # кусок только что дорендерился — спросим диск заново
        if error and error != "cancelled":
            self.failed.add(key)
            from .fast_render import _log
            if error == self._last_error:                 # одна и та же причина у всех кусков — в журнал пишем один раз
                return self._after_failure()
            self._last_error = error
            _log(f"\n=== {time.strftime('%Y-%m-%d %H:%M:%S')} · фоновый рендер: кусок не получился и будет отрендерен при обычном рендере: {error[:600]}")
        self.changed.emit()
        if error != "cancelled":
            self._start()

    def _after_failure(self) -> None:
        self.changed.emit()
        self._start()

    def wait_idle(self, seconds: float = 10.0) -> None:
        """Перед настоящим рендером: дождаться, пока остановленный фоновый кусок отпустит файлы."""
        self.stop()
        limit = time.time() + seconds
        from PySide6.QtCore import QCoreApplication
        while self.running and time.time() < limit:        # сообщения о завершении приходят через очередь событий
            QCoreApplication.processEvents()
            time.sleep(0.02)
