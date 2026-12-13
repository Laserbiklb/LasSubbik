"""Журнал лагов: когда окно программы замирает и что она в этот момент делала.

Включается в «Настройки» → «Помощь». Пока включён, сторож в отдельном потоке следит за «пульсом» окна: окно
каждые несколько миллисекунд отмечается, что оно живо. Если отметки нет дольше порога — окно замерло. Сторож
смотрит, в какой функции программа стоит, и записывает это вместе с длительностью. Отдельно считается плавность
проигрывания: сколько кадров видео пришло, сколько опоздало и какой была самая длинная пауза между кадрами.

В файл попадают только названия функций, цифры и сведения об окне и видео (размеры, частота кадров).
Текста субтитров, имён файлов и кадров в нём нет.
"""
from __future__ import annotations

import collections
import os
import platform
import sys
import faulthandler
import linecache
import re
import tempfile
import threading
import time

from .paths import APP_DIR

LAG_PATH = os.path.join(APP_DIR, "lassubbik-lags.txt")
PREVIOUS_PATH = os.path.join(APP_DIR, "lassubbik-lags-prev.txt")
THRESHOLD = 0.050          # окно не отвечает дольше 50 мс — это уже заметная задержка
BEAT_MS = 8
KEEP = 4000                # столько последних задержек помним за сеанс
PACKAGE = os.path.dirname(os.path.abspath(__file__))


_FRAME = re.compile(r'^\s+File "(.*)", line (\d+) in (.+?)\s*$')
_THREAD = re.compile(r"^(?:Current thread|Thread) 0x([0-9a-fA-F]+)")


def _stacks(text: str) -> dict[int, list[tuple[str, int, str]]]:
    """Из распечатки faulthandler — стеки всех потоков: {поток: [(файл, строка, функция), …]} от внешней к внутренней."""
    out: dict[int, list] = {}
    current = None
    for line in text.splitlines():
        head = _THREAD.match(line)
        if head:
            current = out.setdefault(int(head.group(1), 16), [])
            continue
        found = _FRAME.match(line) if current is not None else None
        if found:
            current.append((found.group(1), int(found.group(2)), found.group(3)))
    for stack in out.values():
        stack.reverse()                          # faulthandler пишет от внутренней функции к внешней
    return out


def _stack_of(text: str, ident: int) -> list[tuple[str, int, str]]:
    return _stacks(text).get(ident, [])


def _own(path: str) -> bool:
    return os.path.normcase(os.path.abspath(path)).startswith(os.path.normcase(PACKAGE))


QT_IDLE = "Qt: перерисовка окна или обработка событий"


def _where(stack: list[tuple[str, int, str]]) -> tuple[str, list[str]]:
    """Место, где стоит программа: самая глубокая функция из её собственного кода (со строкой) и путь к ней."""
    if not stack:
        return QT_IDLE, []
    # запуск программы (__main__) есть в любом стеке и ничего не говорит о том, где стоим
    mine = [(path, line, name) for path, line, name in stack if _own(path) and os.path.basename(path) != "__main__.py"]
    steps = [f"{os.path.basename(path)[:-3]}.{name}" for path, _line, name in mine]
    inner = ""
    if mine:
        path, line, name = mine[-1]
        inner = f"{os.path.basename(path)[:-3]}.{name}:{line}"      # строка — чтобы было видно, что именно в функции
    last_path, last_line, last_name = stack[-1]
    if not _own(last_path):                      # стоим внутри Qt или библиотеки — назовём и её
        outside = f"{os.path.basename(last_path)}:{last_name}"
        if not inner:                            # своего кода в стеке нет вовсе: окно занято внутри Qt
            return f"{QT_IDLE} ({outside})", []
        inner = f"{inner} → {outside}"
    return inner or QT_IDLE, steps[-6:]


# чем заняты потоки, когда они просто ждут: такие в журнал не пишем
_IDLE_FUNCS = {"wait", "sleep", "_wait_for_tstate_lock", "select", "_poll", "accept", "readinto", "recv", "recv_into",
               "get", "_worker", "run", "join", "acquire", "poll", "read", "readline", "communicate", "_communicate",
               "_readerthread", "_wait", "wait_for", "_recv_bytes", "_loop"}


_IDLE_CALLS = ("sleep(", ".wait(", ".join(", ".get(", ".acquire(", ".read(", ".recv(", ".select(", "urlopen(", ".readline(")


def _busy(stacks: dict, main: int, names: dict) -> str:
    """Другие потоки программы, которые в этот момент что-то считают (а не ждут): кто из них мог отнять время у окна."""
    out = []
    for ident, stack in stacks.items():
        if ident == main or not stack:
            continue
        path, line, name = stack[-1]
        if name in _IDLE_FUNCS or os.path.basename(path) in ("threading.py", "selectors.py", "queue.py", "lagwatch.py"):
            continue
        code = linecache.getline(path, line)
        if any(word in code for word in _IDLE_CALLS):    # стоит в sleep/wait/чтении: поток ждёт, а не считает
            continue
        mine = [(p, ln, n) for p, ln, n in stack if _own(p)]
        where = f"{os.path.basename(mine[-1][0])[:-3]}.{mine[-1][2]}:{mine[-1][1]}" if mine else f"{os.path.basename(path)}:{name}"
        if mine and not _own(path):
            where += f" → {os.path.basename(path)}:{name}"
        out.append(f"{names.get(ident, 'поток')} ({where})")
    return "; ".join(sorted(out)[:4])


class LagWatch:
    """Сторож. start() и stop() зовёт главное окно; сведения об окне и видео оно отдаёт через context()."""

    def __init__(self, context) -> None:
        self.context = context               # функция: словарь «что сейчас за окно и видео» (зовётся из окна программы)
        self.on = False
        self._beat = time.perf_counter()
        self._timer = None
        self._thread: threading.Thread | None = None
        self._stop = threading.Event()
        self._lock = threading.Lock()
        self._main = threading.main_thread().ident
        self._dump = None                        # временный файл, куда faulthandler пишет стеки
        self.events: collections.deque = collections.deque(maxlen=KEEP)     # (когда, мс, где, путь)
        self.plays: list[dict] = []
        self._play: dict | None = None
        self._started = 0.0
        self._dirty = False
        self._head: list[str] = []
        self._saved = 0.0

    # ---------- включение ----------
    def start(self) -> None:
        if self.on:
            return
        from PySide6.QtCore import QTimer
        self.on = True
        self._started = time.time()
        self._head = self._header()
        try:                                     # прошлый сеанс не теряем: он остаётся в соседнем файле
            if os.path.exists(LAG_PATH):
                os.replace(LAG_PATH, PREVIOUS_PATH)
        except OSError:
            pass
        self._beat = time.perf_counter()
        self._timer = QTimer()
        self._timer.setInterval(BEAT_MS)
        self._timer.timeout.connect(self._tick)
        self._timer.start()
        self._stop.clear()
        self._thread = threading.Thread(target=self._loop, daemon=True, name="lag-watch")
        self._thread.start()
        self._dirty = True
        self.save()

    def stop(self) -> None:
        if not self.on:
            return
        self.on = False
        self._stop.set()
        if self._timer is not None:
            self._timer.stop()
            self._timer = None
        self.play_end()
        self.save(force=True)

    def _main_stack(self) -> list[tuple[str, int, str]]:
        return self._all_stacks().get(self._main, [])

    def _all_stacks(self) -> dict:
        """Где сейчас стоит поток окна.

        Раньше это место читалось через sys._current_frames(): оно создаёт объекты кадров чужого, работающего
        потока, и на части компьютеров это роняло программу целиком (Python 3.12). faulthandler для такого и сделан:
        он только читает стек и пишет его текстом, ничего не создавая и не трогая."""
        if self._dump is None:
            self._dump = tempfile.TemporaryFile()
        self._dump.seek(0)
        self._dump.truncate()
        faulthandler.dump_traceback(self._dump, all_threads=True)
        self._dump.seek(0)
        return _stacks(self._dump.read().decode("utf-8", "replace"))

    # ---------- пульс окна ----------
    def _tick(self) -> None:
        self._beat = time.perf_counter()
        if self._dirty and time.time() - self._saved > 5:
            self.save()

    def _loop(self) -> None:
        """Отдельный поток: ждёт, пока пульс пропадёт, и смотрит, где в этот момент стоит окно программы."""
        while not self._stop.wait(0.010):
            gap = time.perf_counter() - self._beat
            if gap < THRESHOLD:
                continue
            began = self._beat
            seen: collections.Counter = collections.Counter()
            paths: dict[str, list[str]] = {}
            others: collections.Counter = collections.Counter()
            while not self._stop.is_set():
                try:
                    stacks = self._all_stacks()
                    inner, steps = _where(stacks.get(self._main, []))
                    seen[inner] += 1
                    paths.setdefault(inner, steps)
                    names = {t.ident: t.name for t in threading.enumerate()}
                    busy = _busy(stacks, self._main, names)
                    if busy:
                        others[busy] += 1
                except Exception:                # не получилось посмотреть — задержку всё равно посчитаем
                    seen.setdefault("не удалось определить место", 1)
                if self._beat != began:          # окно снова отвечает
                    break
                time.sleep(0.008)
            ms = (time.perf_counter() - began) * 1000.0
            if seen:
                where = seen.most_common(1)[0][0]
                busy = others.most_common(1)[0][0] if others else ""
                with self._lock:
                    self.events.append((time.time(), ms, where, paths.get(where, []), busy))
                    self._dirty = True

    # ---------- плавность проигрывания ----------
    def play_begin(self, fps: float) -> None:
        if self.on:
            self._play = {"at": time.time(), "fps": max(1.0, float(fps or 30.0)), "frames": 0, "late": 0,
                          "worst": 0.0, "last": None, "first": None}

    def frame(self) -> None:
        """Пришёл новый кадр видео (зовётся только во время проигрывания)."""
        play = self._play
        if play is None:
            return
        now = time.perf_counter()
        if play["last"] is not None:
            gap = (now - play["last"]) * 1000.0
            play["worst"] = max(play["worst"], gap)
            if gap > 1700.0 / play["fps"]:       # пауза почти в два кадра — кадр пропущен или опоздал
                play["late"] += 1
        else:
            play["first"] = now
        play["last"] = now
        play["frames"] += 1

    def play_end(self) -> None:
        play, self._play = self._play, None
        if play is None or play["frames"] < 5 or play["first"] is None:
            return
        seconds = max(0.001, play["last"] - play["first"])
        with self._lock:
            self.plays.append({"at": play["at"], "seconds": seconds, "frames": play["frames"], "fps": play["fps"],
                               "shown": (play["frames"] - 1) / seconds, "late": play["late"], "worst": play["worst"]})
            del self.plays[:-200]
            self._dirty = True

    # ---------- файл ----------
    def _header(self) -> list[str]:
        from . import __version__, shown
        lines = [f"LasSubbik {shown(__version__)} — журнал лагов", f"Начат: {time.strftime('%Y-%m-%d %H:%M:%S')}",
                 f"Система: {platform.platform()}", f"Процессор: {platform.processor() or platform.machine()}, потоков {os.cpu_count()}"]
        try:
            import PySide6
            lines.append(f"Python {sys.version.split()[0]}, Qt {PySide6.__version__}")
        except Exception:
            pass
        return lines

    def text(self) -> str:
        with self._lock:
            events, plays = list(self.events), list(self.plays)
        try:
            ctx = self.context() or {}
        except Exception:
            ctx = {}
        out = list(self._head)
        out += ["", "Окно и видео сейчас:"] + [f"  {k}: {v}" for k, v in ctx.items()]
        minutes = max(0.01, (time.time() - self._started) / 60.0)
        out += ["", f"Наблюдение: {minutes:.1f} мин. Задержек окна дольше {int(THRESHOLD * 1000)} мс: {len(events)}"]
        if events:
            total = sum(e[1] for e in events)
            longest = max(e[1] for e in events)
            out.append(f"Всего окно простояло {total / 1000:.1f} с, самая долгая задержка {longest:.0f} мс")
            groups: dict[str, list] = {}
            for _at, ms, where, steps, *rest in events:
                groups.setdefault(where, [0, 0.0, 0.0, steps, collections.Counter()])
                g = groups[where]
                g[0] += 1
                g[1] += ms
                g[2] = max(g[2], ms)
                if rest and rest[0]:
                    g[4][rest[0]] += 1
            out += ["", "ГДЕ ТОРМОЗИТ — по сумме времени (раз · всего · в среднем · худший):"]
            for where, (count, sum_ms, worst, steps, busy) in sorted(groups.items(), key=lambda kv: -kv[1][1])[:25]:
                out.append(f"  {count:5d} раз · {sum_ms / 1000:6.1f} с · {sum_ms / count:5.0f} мс · {worst:5.0f} мс   {where}")
                if steps:
                    out.append("            путь: " + " > ".join(steps))
                for text, times in busy.most_common(2):     # кто ещё в программе в это время работал
                    out.append(f"            в это время работали ({times} из {count}): {text}")
        out += ["", "ПРОИГРЫВАНИЕ (нужно кадров/с · показано · опоздавших кадров · самая долгая пауза между кадрами):"]
        if plays:
            for p in plays[-40:]:
                share = 100.0 * p["late"] / max(1, p["frames"])
                out.append(f"  {time.strftime('%H:%M:%S', time.localtime(p['at']))}  {p['seconds']:6.1f} с · нужно {p['fps']:.0f} · "
                           f"показано {p['shown']:.1f} · опоздало {p['late']} ({share:.0f} %) · пауза до {p['worst']:.0f} мс")
        else:
            out.append("  пока не проигрывали")
        out += ["", "ВСЕ ЗАДЕРЖКИ ПО ПОРЯДКУ (последние):"]
        for at, ms, where, _steps, *rest in events[-600:]:
            busy = f"   [работали: {rest[0]}]" if rest and rest[0] else ""
            out.append(f"  {time.strftime('%H:%M:%S', time.localtime(at))}  {ms:6.0f} мс   {where}{busy}")
        return "\n".join(out) + "\n"

    def save(self, force: bool = False) -> None:
        if not (self._dirty or force):
            return
        self._dirty = False
        self._saved = time.time()
        try:
            with open(LAG_PATH + ".tmp", "w", encoding="utf-8") as f:
                f.write(self.text())
            os.replace(LAG_PATH + ".tmp", LAG_PATH)
        except OSError:
            pass
