"""Таймлайн: линейка, дорожки, клипы, курсор воспроизведения.

Alt + колёсико — прокрутка, Ctrl + колёсико — масштаб,
V — курсор (выделение, перенос, подрезка краёв), C — обрезка (разрез клипа).
"""
from __future__ import annotations

import copy
import math
import time
from operator import itemgetter

from . import widgets as _widgets
from dataclasses import replace

import numpy as np
from PySide6.QtCore import QEvent, QPointF, QRectF, Qt, QTimer, Signal
from PySide6.QtGui import QColor, QFont, QFontMetrics, QPixmap, QPainter, QPainterPath, QPen, QPolygonF
from PySide6.QtWidgets import QGridLayout, QMenu, QScrollBar, QWidget

from .audio import PEAK_MS, AudioCache
from .thumbs import Thumbs
from .project import MIN_CLIP_MS, MIN_CUT_MS, Project, _new_id, fmt_time

HEADER_W = 140
RULER_H = 26
TRACK_H = 54              # обычная высота дорожки
MIN_TRACK_H = 22          # ниже дорожки сами не ужимаются — дальше таймлайн прокручивается
KEY_STRIP = 11            # полоска под ромбики ключей внизу клипа — подпись клипа над ней, не налезает
MANUAL_MIN, MANUAL_MAX = 16, 240     # пределы, в которых дорожку можно растянуть мышью
EDGE_GRAB = 4             # за сколько пикселей от нижнего края названия дорожки ловится растягивание
EDGE_PX = 7
SNAP_PX = 12
MIN_PPS, MAX_PPS = 1.0, 8000.0      # при самом крупном масштабе на экране видны отдельные сотые доли секунды
RULER_STEPS = (0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600)

C_BG = QColor("#16161a")
C_TRACK_A = QColor("#18181c")
C_TRACK_B = QColor("#1a1a1f")
C_HEADER = QColor("#1c1c21")
C_LINE = QColor("#2a2a31")
C_TEXT = QColor("#d6d6de")
C_DIM = QColor("#6f6f7a")
C_CLIP = QColor("#3b5b8f")
C_CLIP_SEL = QColor("#5b8be0")
C_AUDIO = QColor("#256f5c")
C_AUDIO_SEL = QColor("#35a386")
C_WAVE = QColor("#a9f0dc")
from .masks_panel import FILL_COLORS  # noqa: E402
C_MASK = QColor("#9a5a1e")
C_MASK_SEL = QColor("#d98a35")
C_DRAW = QColor("#1f7f86")
C_DRAW_SEL = QColor("#35b5be")
C_IMG = QColor("#a03b63")        # картинки — розовые: не путаются с фиолетовыми субтитрами
C_IMG_SEL = QColor("#d4537e")
C_SUB = QColor("#6a4c93")
C_SUB_SEL = QColor("#9b6fd6")
C_PLAYHEAD = QColor("#ff4d5e")
C_MARKER = QColor("#ffd166")
C_RANGE = QColor("#6ea8fe")      # отрезок для рендера (I и O)
MARKER_PX = 7


class _At:
    """Положение мыши для повторного вызова обработчика движения (таймлайн прокрутился под неподвижной мышью)."""

    def __init__(self, x: float, y: float) -> None:
        self._p = QPointF(x, y)

    def position(self) -> QPointF:
        return self._p


_KEY_T = itemgetter("t")


class Timeline(QWidget):
    fit_tip = "Показать весь таймлайн (Shift+Z)"      # главное окно подставляет текущую клавишу
    seekRequested = Signal(int)
    seekExact = Signal(int)              # перейти точно на это время (магнит зацепился за край, маркер, ключ)
    keysMoved = Signal(str)          # ромбик ключа тянут мышью — видео и панели показывают новое положение
    aboutToChange = Signal()     # перед правкой — чтобы сохранить шаг для отмены
    changed = Signal()           # после правки
    viewChanged = Signal()       # масштаб или прокрутка
    selectionChanged = Signal(object)   # id выделенного клипа или субтитра
    activated = Signal(str)             # двойной щелчок
    message = Signal(str)               # короткая подсказка в строку состояния
    addTrackRequested = Signal()        # «+ Дорожка» в углу над названиями дорожек
    hoverTime = Signal(object)          # время под мышью (или None) — для просмотра без сдвига курсора
    removeVoiceRequested = Signal(str)  # «Убрать голос» по звуковому клипу (id звукового клипа)

    def __init__(self, project: Project, cache: AudioCache | None = None) -> None:
        super().__init__()
        self.project = project
        self.cache = cache
        self.pps = 60.0          # пикселей на секунду
        self.scroll = 0.0        # прокрутка, пиксели
        self.playhead = 0
        self.tool = "select"
        self._corner: str | None = None        # кнопка в углу под мышью
        self.cache_ranges: list[tuple[int, int, str]] = []     # фоновый рендер: какие куски ролика уже готовы
        self.selected: str | None = None      # основной выделенный клип (его видит панель субтитров)
        self.multi: set[str] = set()          # все выделенные клипы, если их несколько
        self._band: QRectF | None = None      # рамка выделения мышью
        self._snap_line: int | None = None    # время, к которому сейчас прицепился перетаскиваемый край
        self.thumbs = Thumbs()                # кадры для видеоклипов считаются в фоне
        self.thumbs.ready.connect(self.update)
        self.vscroll = 0.0                    # прокрутка дорожек по вертикали, пиксели
        self._seek_x = 0.0                    # где мышь, пока тянут курсор времени
        self._drag_at = None                  # где мышь, пока тянут клип или его край
        self._edge_timer = QTimer(self)       # курсор утащили за край окна — таймлайн едет следом
        self._edge_timer.setInterval(30)
        self._edge_timer.timeout.connect(self._edge_tick)
        self.snap_on = True                   # «магнит»: края клипов и курсор цепляются за соседей
        self.selected_marker: int | None = None
        self.selected_key: tuple[str, int] | None = None     # (id клипа, время ключа в клипе) — выбранный ромбик
        self.clipboard: tuple | None = None   # (вид дорожки, копия клипа, номер исходной дорожки)
        self._drag: dict | None = None
        self._hover_x: int | None = None
        self._ghost_x: float | None = None    # «призрачный» курсор, который ходит за мышью
        # ---------- анимации ----------
        self.ripple_gap = True                # после удаления куска видео закрывать дырку (настройка)
        self.ripple_start = True              # …и подтягивать ролик к началу, если перед ним стало пусто (настройка)
        self.touchpad = False                 # настройка «Тачпад»: свайп вверх-вниз — дорожки, вбок — время
        self._fx: list[dict] = []             # вспышки, появление/исчезание клипов, вспышка магнита
        self._known: dict[str, tuple] = {}    # клипы прошлого кадра: id → (прямоугольник, цвет) — заметить новые и удалённые
        self._progress: dict | None = None    # идёт слежение: {"id", "from", "to", "frac"} — ромбики по ходу
        self._zoom_goal: dict | None = None   # плавное приближение колёсиком
        self._scroll_goal: float | None = None  # плавная прокрутка
        self._fx_timer = QTimer(self)
        self._fx_timer.setInterval(16)
        self._fx_timer.timeout.connect(self._fx_tick)
        self.setMouseTracking(True)
        self.setFocusPolicy(Qt.FocusPolicy.ClickFocus)
        self.sync_height()

    # ---------- геометрия ----------
    VISIBLE_TRACKS = 4       # больше дорожек — таймлайн не растёт, а прокручивается колёсиком

    def sync_height(self) -> None:
        self.setMinimumHeight(RULER_H + TRACK_H * min(self.VISIBLE_TRACKS, max(2, len(self.project.tracks))) + 4)
        self.set_vscroll(self.vscroll)
        self.refresh()

    def refresh(self) -> None:
        """Перерисовать таймлайн, только если на нём что-то изменилось. Его зовут после каждой правки проекта —
        а правка стиля или текста таймлайн не меняет, и перекрашивать миллионы точек на широком мониторе незачем."""
        if self._fx or self._progress or self._drag or getattr(self, "_base", None) is None:
            self.update()
            return
        key = self._static_key(self.width(), self.height(), self.devicePixelRatioF())
        if key != getattr(self, "_base_for", None) or (tuple(self.group()), self.selected_key) != getattr(self, "_static_for", None):
            self.update()

    def heights(self) -> list[int]:
        frame = self._frame_geom                 # пока идёт отрисовка, высоты дорожек не меняются — берём готовые
        if frame is not None:
            return frame[0]
        key = (self.height(), tuple((t.height or 0) for t in self.project.tracks))
        cached = getattr(self, "_heights", None)
        if cached and cached[0] == key:
            return cached[1]
        out = self._compute_heights()
        self._heights = (key, out)
        return out

    def _compute_heights(self) -> list[int]:
        """Высота каждой дорожки. Растянутые мышью держат свою; остальные делят оставшееся место поровну —
        не выше обычной и не ниже MIN_TRACK_H (если и так не влезают — таймлайн прокручивается)."""
        tracks = self.project.tracks
        room = max(0, self.height() - RULER_H - 4)
        manual = sum(t.height for t in tracks if t.height)
        auto = [t for t in tracks if not t.height]
        each = TRACK_H
        if auto:
            each = int(max(MIN_TRACK_H, min(TRACK_H, (room - manual) // len(auto))))
        return [t.height or each for t in tracks]

    def track_h(self, ti: int) -> int:
        return self.heights()[ti]

    def max_vscroll(self) -> float:
        return max(0.0, sum(self.heights()) + 4 - (self.height() - RULER_H))

    def set_vscroll(self, value: float) -> None:
        value = max(0.0, min(float(value), self.max_vscroll()))
        if value != self.vscroll:
            self.vscroll = value
            self.update()
        self.viewChanged.emit()

    _frame_geom = None

    def _ty(self, ti: int) -> float:
        """Верх дорожки на экране (с учётом прокрутки по вертикали)."""
        frame = self._frame_geom
        if frame is not None and ti < len(frame[1]):
            return frame[1][ti] - self.vscroll
        return RULER_H + sum(self.heights()[:ti]) - self.vscroll

    def resizeEvent(self, e) -> None:
        super().resizeEvent(e)
        self.set_vscroll(self.vscroll)

    def x_of(self, t: float) -> float:
        return HEADER_W + t / 1000.0 * self.pps - self.scroll

    def t_of(self, x: float) -> int:
        return max(0, int(round((x - HEADER_W + self.scroll) / self.pps * 1000.0)))

    def track_at(self, y: float) -> int | None:
        if y < RULER_H:
            return None
        pos = y - RULER_H + self.vscroll
        for i, h in enumerate(self.heights()):
            if pos < h:
                return i
            pos -= h
        return None

    def _track_edges(self) -> list[float]:
        """Высоты границ между дорожками на экране: верх первой, границы, низ последней."""
        y = float(RULER_H - self.vscroll)
        out = [y]
        for h in self.heights():
            y += h
            out.append(y)
        return out

    def track_edge(self, x: float, y: float) -> int | None:
        """Нижний край названия дорожки под мышью — за него дорожку растягивают."""
        if x >= HEADER_W or y < RULER_H:
            return None
        bottom = RULER_H - self.vscroll
        for i, h in enumerate(self.heights()):
            bottom += h
            if abs(y - bottom) <= EDGE_GRAB:
                return i
        return None

    def clip_rect(self, ti: int, clip) -> QRectF:
        x0, x1 = self.x_of(clip.start), self.x_of(clip.end)
        h = self.track_h(ti)
        pad = 5 if h >= 40 else max(2, h // 8)         # в узкой дорожке клип почти во всю высоту
        return QRectF(x0, self._ty(ti) + pad, max(2.0, x1 - x0), h - pad * 2)

    def clip_at(self, x: float, y: float):
        ti = self.track_at(y)
        if ti is None or x < HEADER_W:
            return None
        if self.project.tracks[ti].locked:      # заблокированную дорожку мышь не трогает
            return None
        for clip in self.project.tracks[ti].clips:
            if clip.id in self.project.frozen:  # с клипом работает фоновая задача — мышь его не трогает
                continue
            if self.clip_rect(ti, clip).contains(x, y):
                return ti, clip
        return None

    def key_ms(self, clip, key, grid=None) -> int:
        """Где ключ стоит на таймлайне: на ближайшем кадре. Сам ключ может лежать между кадрами (клип подвинули,
        слежение считало по кадрам исходника), но курсор времени ходит только по кадрам — ромбик рисуется там же,
        куда встаёт курсор, чтобы они совпадали."""
        if grid is None:
            from .project import FrameGrid
            grid = FrameGrid(self.project.fps)
        return grid.nearest(clip.start + key["t"])

    def key_at(self, x: float, y: float):
        """Ромбик ключа маски или текста под мышью: (дорожка, клип, ключ) или None."""
        hit = self.clip_at(x, y)
        if not hit or self.project.tracks[hit[0]].kind not in ("masks", "subs", "images"):
            return None
        ti, clip = hit
        rect = self.clip_rect(ti, clip)
        if abs(y - (rect.bottom() - KEY_STRIP / 2)) > 7 or not clip.keys:
            return None
        from .project import FrameGrid
        grid = FrameGrid(self.project.fps)
        key = min(clip.keys, key=lambda k: abs(self.x_of(self.key_ms(clip, k, grid)) - x))
        return (ti, clip, key) if abs(self.x_of(self.key_ms(clip, key, grid)) - x) <= 6 else None

    def header_button(self, x: float, y: float) -> tuple[int, str] | None:
        """Кнопка в названии дорожки под мышью: (номер дорожки, "hidden" | "locked")."""
        ti = self.track_at(y)
        if ti is None or x >= HEADER_W:
            return None
        if HEADER_W - 44 <= x < HEADER_W - 24:
            return ti, "hidden"
        if HEADER_W - 24 <= x < HEADER_W - 4:
            return ti, "locked"
        return None

    def content_width(self) -> float:
        return self.project.duration / 1000.0 * self.pps

    def max_scroll(self) -> float:
        visible = max(50, self.width() - HEADER_W)
        return max(0.0, self.content_width() - visible * 0.5)

    # ---------- внешнее управление ----------
    def set_tool(self, tool: str) -> None:
        self.tool = tool
        self._hover_x = None
        self.setCursor(Qt.CursorShape.SplitHCursor if tool == "razor" else Qt.CursorShape.ArrowCursor)
        self.update()

    def _update_line(self, x: float | None) -> None:
        """Перерисовать только полоску вокруг вертикальной линии (курсор времени, линия под мышью), а не весь таймлайн."""
        if x is not None:                       # с запасом: при дробном масштабе экрана края полоски округляются
            self.update(int(math.floor(x)) - 11, 0, 23, self.height())

    anchor: int | None = None       # красный курсор во время просмотра; сам просмотр идёт светлой линией

    def set_anchor(self, t: int | None) -> None:
        if t != self.anchor:
            self.anchor = t
            self.update()

    def set_playhead(self, t: int, follow: bool = False) -> None:
        was, scroll = self.x_of(self.playhead), self.scroll
        self.playhead = t
        if follow and self._drag is None:       # пока курсор тянут мышью, таймлайн двигает прокрутка у края окна
            x = self.x_of(t)
            visible = self.width() - HEADER_W
            if x > self.width() - 30:           # ушёл за правый край — листаем вперёд, курсор оказывается слева
                self.scroll_smooth(t / 1000.0 * self.pps - visible * 0.1)
            elif x < HEADER_W:                  # ушёл за левый край — листаем назад, курсор оказывается справа
                self.scroll_smooth(t / 1000.0 * self.pps - visible * 0.9)
        if scroll != self.scroll or self._fx or self._progress:
            self.update()
            return
        # курсор времени сдвинулся: перерисовываем две узкие полоски — где он был и где стал. На широком мониторе
        # это тысячи точек вместо миллионов на каждый кадр проигрывания
        self._update_line(was)
        self._update_line(self.x_of(t))
        if min(was, self.x_of(t)) < HEADER_W + 12:
            self.update(0, 0, HEADER_W + 12, RULER_H + 2)        # у левого края линия делит место с углом кнопок

    def set_scroll(self, value: float) -> None:
        value = max(0.0, min(value, self.max_scroll()))
        if value != self.scroll:
            self.scroll = value
            self.viewChanged.emit()
            self.update()

    def zoom(self, factor: float, anchor_x: float) -> None:
        t = (anchor_x - HEADER_W + self.scroll) / self.pps
        self.pps = max(MIN_PPS, min(MAX_PPS, self.pps * factor))
        self.scroll = max(0.0, min(t * self.pps - (anchor_x - HEADER_W), self.max_scroll()))
        self.viewChanged.emit()
        self.update()

    # ---------- плавность ----------
    def scroll_smooth(self, value: float) -> None:
        """Прокрутка не рывком, а за ~0,15 с."""
        self._scroll_goal = max(0.0, min(value, self.max_scroll()))
        self._fx_timer.start()

    def zoom_smooth(self, factor: float, anchor_x: float) -> None:
        """Приближение колёсиком — плавно; время под мышью остаётся под мышью."""
        goal = self._zoom_goal["pps"] if self._zoom_goal else self.pps
        self._scroll_goal = None
        self._zoom_goal = {"pps": max(MIN_PPS, min(MAX_PPS, goal * factor)),
                           "t": (anchor_x - HEADER_W + self.scroll) / self.pps, "x": anchor_x}
        self._fx_timer.start()

    def stop_smooth(self) -> None:
        self._scroll_goal = self._zoom_goal = None

    def flash(self, ids) -> None:
        """Короткая вспышка клипов (после отмены — видно, что именно вернулось)."""
        now = time.monotonic()
        for cid in ids:
            self._fx.append({"kind": "flash", "id": cid, "t0": now, "dur": 0.7})
        if ids:
            self._fx_timer.start()

    def set_progress(self, clip_id: str | None, t_from: int = 0, t_to: int = 0, frac: float = 0.0) -> None:
        """Идёт слежение за маской: ромбики встают на клипе по мере обработки кадров (t_from → t_to)."""
        self._progress = None if clip_id is None else {"id": clip_id, "from": t_from, "to": t_to, "frac": max(0.0, min(1.0, frac))}
        self.update()

    def _fx_tick(self) -> None:
        now = time.monotonic()
        self._fx = [f for f in self._fx if now - f["t0"] < f["dur"]]
        if self._zoom_goal:
            g = self._zoom_goal
            pps = self.pps + (g["pps"] - self.pps) * (0.35 if _widgets.ANIMATE else 1.0)
            if abs(pps - g["pps"]) <= g["pps"] * 0.004:
                pps, self._zoom_goal = g["pps"], None
            self.pps = pps
            self.scroll = max(0.0, min(g["t"] * pps - (g["x"] - HEADER_W), self.max_scroll()))
            self.viewChanged.emit()
        elif self._scroll_goal is not None:
            goal = max(0.0, min(self._scroll_goal, self.max_scroll()))
            step = self.scroll + (goal - self.scroll) * (0.35 if _widgets.ANIMATE else 1.0)
            if abs(goal - step) < 0.8:
                step, self._scroll_goal = goal, None
            self.set_scroll(step)
        if not self._fx and self._zoom_goal is None and self._scroll_goal is None:
            self._fx_timer.stop()
        self.update()

    def _notice_clips(self) -> None:
        """Сравнивает клипы с прошлым кадром: новые плавно вырастают, удалённые сжимаются и исчезают."""
        now_clips: dict[str, tuple] = {}
        for ti, track in enumerate(self.project.tracks):
            for c in track.clips:
                colour = {"subs": C_SUB, "audio": C_AUDIO, "masks": C_MASK, "draw": C_DRAW, "images": C_IMG}.get(track.kind, C_CLIP)
                now_clips[c.id] = (self.clip_rect(ti, c), colour, ti)
        old = self._known
        self._known = now_clips
        if not old or not (old.keys() & now_clips.keys()):
            return                               # открыли проект или он был пуст — ничего не анимируем
        added = [cid for cid in now_clips if cid not in old]
        removed = [cid for cid in old if cid not in now_clips]
        if not added and not removed or len(added) + len(removed) > 400 or not _widgets.ANIMATE:
            return
        t0 = time.monotonic()
        for cid in added:
            self._fx.append({"kind": "grow", "id": cid, "t0": t0, "dur": 0.16})
        for cid in removed:
            rect, colour, ti = old[cid]
            self._fx.append({"kind": "shrink", "rect": rect, "colour": colour, "t0": t0, "dur": 0.16})
        self._fx_timer.start()

    def _paint_fx(self, p: QPainter, h: int) -> None:
        now = time.monotonic()
        rects = {cid: v for cid, v in self._known.items()}
        for f in self._fx:
            k = min(1.0, (now - f["t0"]) / f["dur"])
            if f["kind"] == "flash" and f["id"] in rects:
                rect = rects[f["id"]][0]
                a = (1 - k) ** 2
                p.setPen(QPen(QColor(255, 255, 255, int(230 * a)), 2))
                p.setBrush(QColor(255, 255, 255, int(110 * a)))
                grow = 3 * k
                p.drawRoundedRect(rect.adjusted(-grow, -grow, grow, grow), 6, 6)
            elif f["kind"] == "grow" and f["id"] in rects:
                rect, colour, ti = rects[f["id"]]
                e = 1 - (1 - k) ** 3
                p.setPen(Qt.PenStyle.NoPen)
                p.setBrush(C_TRACK_A if ti % 2 == 0 else C_TRACK_B)       # клип ещё «не вырос» — закрываем его фоном дорожки
                p.drawRect(rect.adjusted(-2, -2, 2, 2))
                c = QColor(colour)
                c.setAlpha(int(255 * (0.4 + 0.6 * e)))
                p.setBrush(c)
                w, hh = rect.width() * (0.15 + 0.85 * e), rect.height() * (0.55 + 0.45 * e)
                p.drawRoundedRect(QRectF(rect.center().x() - w / 2, rect.center().y() - hh / 2, w, hh), 5, 5)
            elif f["kind"] == "shrink":
                rect, colour = f["rect"], QColor(f["colour"])
                e = k ** 2
                colour.setAlpha(int(230 * (1 - e)))
                p.setPen(Qt.PenStyle.NoPen)
                p.setBrush(colour)
                w, hh = rect.width() * (1 - 0.85 * e), rect.height() * (1 - 0.45 * e)
                p.drawRoundedRect(QRectF(rect.center().x() - w / 2, rect.center().y() - hh / 2, w, hh), 5, 5)
            elif f["kind"] == "snap":
                x = self.x_of(f["at"])
                a = (1 - k) ** 1.5
                p.setPen(QPen(QColor(255, 216, 77, int(255 * a)), 1.5 + 3 * (1 - k)))
                p.drawLine(QPointF(x, RULER_H), QPointF(x, h))
        if self._progress:                       # слежение идёт: ромбики до того места, докуда дошло
            pr = self._progress
            found = self.project.find(pr["id"])
            if found:
                ti, clip = found
                if ti is not None:
                    rect = self.clip_rect(ti, clip)
                    a, b = pr["from"], pr["from"] + (pr["to"] - pr["from"]) * pr["frac"]
                    x0, x1 = sorted((self.x_of(a), self.x_of(b)))
                    ky = rect.bottom() - KEY_STRIP / 2
                    p.setPen(Qt.PenStyle.NoPen)
                    p.setBrush(QColor(255, 255, 255, 60))
                    p.drawRect(QRectF(x0, rect.bottom() - 3, max(1.0, x1 - x0), 2))
                    p.setBrush(QColor("#ffffff"))
                    step = max(8.0, 1000.0 / max(1.0, self.project.fps) / 1000.0 * self.pps)
                    x = self.x_of(a)
                    direction = 1 if b >= a else -1
                    end = self.x_of(b)
                    n = 0
                    while (x - end) * direction <= 0 and n < 2000:
                        if rect.left() - 4 <= x <= rect.right() + 4:
                            p.drawPolygon(QPolygonF([QPointF(x, ky - 4), QPointF(x + 4, ky), QPointF(x, ky + 4), QPointF(x - 4, ky)]))
                        x += step * direction
                        n += 1
                    p.setBrush(QColor("#ffd24a"))         # «голова» — докуда дошло слежение
                    p.drawPolygon(QPolygonF([QPointF(end, ky - 6), QPointF(end + 6, ky), QPointF(end, ky + 6), QPointF(end - 6, ky)]))

    def zoom_to_fit(self) -> None:
        if self.project.duration > 0:
            self.pps = max(MIN_PPS, min(MAX_PPS, (self.width() - HEADER_W - 40) / (self.project.duration / 1000.0)))
            self.scroll = 0.0
            self.viewChanged.emit()
            self.update()

    # ---------- маркеры ----------
    def marker_at(self, x: float, y: float) -> int | None:
        if y > RULER_H or x < HEADER_W:
            return None
        near = [m for m in self.project.markers if abs(self.x_of(m) - x) <= MARKER_PX]
        return min(near, key=lambda m: abs(self.x_of(m) - x)) if near else None

    def add_marker(self, t: int | None = None) -> None:
        t = self.playhead if t is None else t
        if t not in self.project.markers:
            self.aboutToChange.emit()
            self.project.add_marker(t)
            self.selected_marker = t
            self.changed.emit()
            self.update()

    # ---------- отрезок для рендера (I и O) ----------
    def set_range_in(self, t: int | None = None) -> None:
        """Начало отрезка — на месте курсора. Если конец оказался раньше начала, он снимается."""
        t = self.playhead if t is None else t
        rng = self.project.range
        self.aboutToChange.emit()
        rng["in"] = int(t)
        if rng.get("out") is not None and rng["out"] <= t:
            rng["out"] = None
        self.changed.emit()
        self.update()

    def set_range_out(self, t: int | None = None) -> None:
        t = self.playhead if t is None else t
        rng = self.project.range
        self.aboutToChange.emit()
        rng["out"] = int(t)
        if rng.get("in") is not None and rng["in"] >= t:
            rng["in"] = None
        self.changed.emit()
        self.update()

    def clear_range(self) -> None:
        if self.project.range.get("in") is None and self.project.range.get("out") is None:
            return
        self.aboutToChange.emit()
        self.project.range = {"in": None, "out": None}
        self.changed.emit()
        self.update()

    def delete_marker(self, t: int) -> None:
        if t in self.project.markers:
            self.aboutToChange.emit()
            self.project.markers.remove(t)
            self.selected_marker = None
            self.changed.emit()
            self.update()

    # ---------- копирование ----------
    # ---------- выделение нескольких клипов ----------
    def group(self) -> dict:
        """Все выделенные клипы вместе со сцепленными с ними: {id: (номер дорожки, клип)}."""
        out: dict = {}
        for cid in set(self.multi) | ({self.selected} if self.selected else set()):
            found = self.project.find(cid)
            if found:
                out[cid] = found
                other = self.project.partner(found[1])
                if other:
                    out[other[1].id] = other
        return out

    def select_all(self) -> None:
        ids = [c.id for t in self.project.tracks for c in t.clips]
        self.multi = set(ids)
        self.select(ids[0] if ids else None, keep_multi=True)
        self.update()

    def _group_fits(self, group: dict, starts: dict) -> bool:
        """Можно ли поставить все клипы группы на новые места, не наехав на чужие клипы."""
        for cid, (ti, clip) in group.items():
            start = starts[cid]
            if start < 0:
                return False
            end = start + clip.duration
            if any(c.id not in group and start < c.end and end > c.start for c in self.project.tracks[ti].clips):
                return False
        return True

    def copy_selected(self) -> bool:
        group = self.group()
        if not group:
            return False
        items = [(self.project.tracks[ti].kind, replace(clip), ti) for ti, clip in group.values()]
        items.sort(key=lambda it: (it[1].start, it[2]))
        self.clipboard = (min(it[1].start for it in items), items)
        count = len(items)
        self.message.emit(f"Скопировано клипов: {count}. Ctrl+V вставит на место курсора воспроизведения.")
        return True

    def cut_selected(self) -> None:
        if self.copy_selected():
            self.delete_selected()

    def paste(self, t: int | None = None) -> None:
        if not self.clipboard:
            return
        base, items = self.clipboard
        at = self.playhead if t is None else t
        tracks = self.project.tracks
        self.aboutToChange.emit()
        links: dict[str, str] = {}              # сцепленные пары остаются сцепленными, но уже между собой
        groups: dict[str, str] = {}
        new_ids = []
        for kind, data, origin in items:
            start = max(0, at + (data.start - base))
            # если место занято на всех дорожках этого вида — появится новая (так субтитр ложится поверх другого)
            prefer = origin if 0 <= origin < len(tracks) and tracks[origin].kind == kind else None
            ti = self.project.track_for(kind, start, data.duration, prefer)
            clip = replace(copy.deepcopy(data), id=_new_id(), start=start)      # копия не должна делить с оригиналом ключи и штрихи
            if hasattr(clip, "num"):
                clip.num = None                 # вставленная копия получит свой номер к имени
            if getattr(clip, "link", ""):
                clip.link = links.setdefault(clip.link, _new_id())
            if getattr(clip, "group", ""):      # соединённые копии соединены между собой, а не с оригиналами
                clip.group = groups.setdefault(clip.group, _new_id())
            self.project.add_clip(ti, clip)
            new_ids.append(clip.id)
        for link in links.values():             # если пара скопирована наполовину, сцепка не нужна
            members = [c for tr in tracks for c in tr.clips if getattr(c, "link", "") == link]
            if len(members) < 2:
                for c in members:
                    c.link = ""
        for tag in groups.values():
            members = [c for tr in tracks for c in tr.clips if getattr(c, "group", "") == tag]
            if len(members) < 2:
                for c in members:
                    c.group = ""
        self.multi = set(new_ids)
        self.select(new_ids[0], keep_multi=True)
        self.sync_height()
        self.changed.emit()

    def join_selected(self) -> None:
        """«Соединить»: выделенные клипы (любые — видео, звук, субтитры, маски, рисунки, картинки) становятся одним
        целым: щелчок по одному выделяет все, и они двигаются, подрезаются и копируются вместе."""
        ids = set(self.multi) | ({self.selected} if self.selected else set())
        clips = [found[1] for found in (self.project.find(cid) for cid in ids) if found]
        if len(clips) < 2:
            return
        self.aboutToChange.emit()
        tag = _new_id()
        old = {getattr(c, "group", "") for c in clips} - {""}
        for track in self.project.tracks:       # уже соединённые с выделенными тоже входят в новую группу
            for c in track.clips:
                if c in clips or (old and getattr(c, "group", "") in old):
                    c.group = tag
        self.multi = {c.id for t in self.project.tracks for c in t.clips if getattr(c, "group", "") == tag}
        self.changed.emit()
        self.update()
        self.message.emit(f"Соединено клипов: {len(self.multi)} — теперь двигаются вместе. Разъединить — правой кнопкой.")

    def split_link_selected(self) -> None:
        """«Разъединить»: выделенные клипы больше не соединены — ни между собой, ни видео со своим звуком."""
        ids = set(self.multi) | ({self.selected} if self.selected else set())
        clips = [found[1] for found in (self.project.find(cid) for cid in ids) if found]
        if not clips:
            return
        self.aboutToChange.emit()
        for c in clips:
            if getattr(c, "group", ""):
                tag = c.group
                rest = [o for t in self.project.tracks for o in t.clips if getattr(o, "group", "") == tag and o not in clips]
                c.group = ""
                if len(rest) == 1:              # в группе остался один клип — ему метка не нужна
                    rest[0].group = ""
            if self.project.partner(c):
                self.project.unlink(c.id)
        self.select(self.selected, keep_multi=True)
        self.changed.emit()
        self.update()

    def unlink_selected(self) -> None:
        found = self.project.find(self.selected)
        if found and self.project.partner(found[1]):
            self.aboutToChange.emit()
            self.project.unlink(self.selected)
            self.changed.emit()
            self.update()

    def add_track(self, kind: str) -> None:
        self.aboutToChange.emit()
        self.project.add_track(kind)
        self.sync_height()
        self.changed.emit()

    def remove_track(self, ti: int) -> None:
        if self.project.can_remove_track(ti):
            self.aboutToChange.emit()
            self.project.remove_track(ti)
            self.select(None)
            self.sync_height()
            self.changed.emit()

    def contextMenuEvent(self, e) -> None:
        x, y = e.pos().x(), e.pos().y()
        menu = QMenu(self)
        marker = self.marker_at(x, y)
        ti = self.track_at(y)
        hit = self.clip_at(x, y)
        t = self.t_of(x)
        if marker is not None:
            menu.addAction("Удалить маркер", lambda: self.delete_marker(marker))
        elif y <= RULER_H and x >= HEADER_W:
            menu.addAction("Поставить маркер здесь", lambda: self.add_marker(t))
        elif x < HEADER_W and ti is not None:
            act = menu.addAction("Удалить дорожку", lambda: self.remove_track(ti))
            act.setEnabled(self.project.can_remove_track(ti))
            menu.addSeparator()
            add = menu.addMenu("Добавить дорожку")             # один пункт, вид дорожки — в списке рядом
            for kind, title in (("video", "Видео"), ("audio", "Звук"), ("subs", "Субтитры"), ("masks", "Маски"),
                                ("draw", "Рисунок"), ("images", "Картинки")):
                add.addAction(title, lambda k=kind: self.add_track(k))
        elif hit:
            self.select(hit[1].id)
            menu.addAction("Копировать", self.copy_selected)
            menu.addAction("Вырезать", self.cut_selected)
            menu.addAction("Разрезать здесь", lambda: self._split(hit[1], t) and self.seekExact.emit(t))
            chosen = set(self.multi) | {hit[1].id}
            if len(chosen) > 1:
                menu.addAction("Соединить", self.join_selected)
            if any(getattr(c, "group", "") or self.project.partner(c)
                   for c in (self.project.find(cid)[1] for cid in chosen if self.project.find(cid))):
                menu.addAction("Разъединить", self.split_link_selected)
            self._attach_menu(menu, hit[1])
            if self._voice_clip(hit[1]) is not None:
                menu.addSeparator()
                menu.addAction("Убрать голос (оставить музыку и звуки)",
                               lambda c=hit[1]: self.removeVoiceRequested.emit(self._voice_clip(c).id))
                menu.addSeparator()
            menu.addAction("Удалить", self.delete_selected)
        elif ti is not None:
            act = menu.addAction("Вставить", lambda: self.paste(t))
            act.setEnabled(self.clipboard is not None)
            menu.addAction("Поставить маркер здесь", lambda: self.add_marker(t))
        if self.project.range.get("in") is not None or self.project.range.get("out") is not None:
            menu.addAction("Убрать отрезок для рендера", self.clear_range)
        if not menu.isEmpty():
            menu.exec(e.globalPos())

    def _voice_clip(self, clip):
        """Звуковой клип, из которого можно убрать голос: сам звук или звук этого видео."""
        from .project import Clip
        if not isinstance(clip, Clip):
            return None
        found = self.project.find(clip.id)
        if found and self.project.tracks[found[0]].kind == "audio":
            return clip
        pair = self.project.partner(clip)
        if pair and self.project.tracks[pair[0]].kind == "audio":
            return pair[1]
        return None

    def _attach_menu(self, menu: QMenu, clip) -> None:
        """Текст, маску или рисунок можно прицепить к трекеру — тогда они повторяют его движение."""
        from .project import Drawing, Mask, Sub
        ids = set(self.multi) | {clip.id}
        items = [f[1] for f in (self.project.find(i) for i in ids) if f]
        items = [c for c in items if isinstance(c, (Sub, Mask, Drawing)) and not (isinstance(c, Mask) and c.fill == "tracker")]
        if not items:
            return
        trackers = [tr for tr in self.project.trackers if tr.id not in ids]     # к самой себе маску не прицепить
        sub_menu = menu.addMenu("Прицепить к трекеру")
        if not trackers:
            act = sub_menu.addAction("Трекеров нет — создайте маску и выберите «Трекер» (или поставьте галочку «Трекер»)")
            act.setEnabled(False)
        for tr in trackers:
            name = f"⌖ {fmt_time(tr.start)} – {fmt_time(tr.end)}" + (f" · {tr.base_name}" if tr.fill != "tracker" else "")
            act = sub_menu.addAction(name, lambda tid=tr.id: self._attach(items, tid))
            act.setCheckable(True)
            act.setChecked(all((c.attach or {}).get("to") == tr.id for c in items))
        attached = [c for c in items if c.attach]
        if attached:
            # что повторять за трекером и насколько сглаживать его дрожание — у каждого прицепленного своё
            from .project import ATTACH_ALL, ATTACH_NAMES
            sub_menu.addSeparator()
            title = sub_menu.addAction("Повторять за трекером:")
            title.setEnabled(False)
            for key, name in ATTACH_NAMES.items():
                on = all({**ATTACH_ALL, **(c.attach.get("use") or {})}[key] for c in attached)
                act = sub_menu.addAction("   " + name, lambda k=key, v=not on: self._attach_option(attached, "use", k, v))
                act.setCheckable(True)
                act.setChecked(on)
            smooth = sub_menu.addMenu("Сглаживание дрожания")
            current = {int(c.attach.get("smooth", 0) or 0) for c in attached}
            for value, name in ((0, "Нет"), (25, "Слабое"), (50, "Среднее"), (100, "Сильное")):
                act = smooth.addAction(name, lambda v=value: self._attach_option(attached, "smooth", None, v))
                act.setCheckable(True)
                act.setChecked(current == {value})
            sub_menu.addSeparator()
            sub_menu.addAction("Отцепить", lambda: self._attach(items, None))
            menu.addAction("Отцепить от трекера", lambda: self._attach(items, None))

    def _attach_option(self, items: list, field: str, key, value) -> None:
        self.aboutToChange.emit()
        for c in items:
            if not c.attach:
                continue
            if field == "use":
                use = {**(c.attach.get("use") or {}), key: bool(value)}
                c.attach["use"] = {k: v for k, v in use.items() if not v} or None     # храним только выключенное
                if c.attach["use"] is None:
                    c.attach.pop("use")
            else:
                if value:
                    c.attach["smooth"] = int(value)
                else:
                    c.attach.pop("smooth", None)
        self.changed.emit()
        self.message.emit("Готово: прицепленный объект повторяет за трекером только выбранное.")

    def _attach(self, items: list, tracker_id: str | None) -> None:
        self.aboutToChange.emit()
        for c in items:
            if tracker_id is None:
                c.attach = None
            else:
                self.project.attach_to(c, tracker_id, self.playhead)
        self.changed.emit()
        self.message.emit("Отцеплено от трекера." if tracker_id is None else
                          "Прицеплено: теперь объект повторяет движение, поворот и размер трекера.")

    def delete_selected(self) -> None:
        if self.selected_key is not None:       # выбран ромбик — удаляется только этот ключ, а не весь клип
            cid, t = self.selected_key
            self.selected_key = None
            found = self.project.find(cid)
            key = next((k for k in found[1].keys if k["t"] == t), None) if found else None
            if key is not None:
                self.aboutToChange.emit()
                found[1].keys.remove(key)
                self.changed.emit()
            self.update()
            return
        if self.selected_marker is not None:
            self.delete_marker(self.selected_marker)
            return
        group = {cid: v for cid, v in self.group().items() if cid not in self.project.frozen}   # занятое слежением не удаляем
        if group:
            self.aboutToChange.emit()
            kinds = {c.id: t.kind for t in self.project.tracks for c in t.clips}
            cut = sorted((c.start, c.end) for cid, (_ti, c) in group.items() if kinds.get(cid) == "video")
            for cid in group:
                self.project.remove(cid)
            self.select(None)
            moved = self._close_after_delete(cut)
            self.changed.emit()
            self.update()
            if moved:
                self.message.emit(f"Вырезано {moved / 1000:.1f} с — всё, что правее, сдвинуто влево. "
                                  "Ctrl+Z вернёт. Выключить: «Настройки» → «Общее».".replace(".", ",", 1))

    def _close_after_delete(self, cut: list) -> int:
        """Удалили куски видео: закрываем дырки («Настройки» → «Общее»). Возвращает, на сколько мс всё сдвинулось.

        ripple_gap — закрывать любую дырку от удалённого видео; ripple_start — подтягивать ролик к нулю, когда перед
        ним ничего не осталось. Сдвигается всё сразу, на всех дорожках, — иначе маски и субтитры разошлись бы с видео."""
        project = self.project
        if not cut or project.frozen or not (self.ripple_gap or self.ripple_start):
            return 0
        videos = lambda: [c for t in project.tracks if t.kind == "video" for c in t.clips]  # noqa: E731
        playhead, total = self.playhead, 0

        def close(g0: int, g1: int) -> None:
            nonlocal playhead, total
            length = project.close_gap(g0, g1)
            total += length
            if length:
                playhead = playhead - length if playhead >= g1 else min(playhead, g0)
        if self.ripple_gap:
            for g0, g1 in reversed(cut):         # справа налево: сдвиг не трогает ещё не закрытые дырки левее
                if not any(c.start < g1 and c.end > g0 for c in videos()):       # другое видео это место не занимает
                    close(g0, g1)
        if self.ripple_start and videos():
            first = min(c.start for c in videos())
            if first > 0 and cut[0][0] < first:  # удалили то, что стояло перед роликом, — перед ним теперь пусто
                close(0, first)
        if total and playhead != self.playhead:
            self.seekExact.emit(max(0, playhead))
        return total

    def split_at_playhead(self) -> None:
        """Режет выделенный клип (или видимый под курсором воспроизведения) по курсору."""
        found = self.project.find(self.selected)
        clip = found[1] if found else self.project.top_clip_at(self.playhead)
        if clip and clip.start < self.playhead < clip.end:
            self._split(clip, self.playhead)

    def _split(self, clip, t: int) -> bool:
        if t - clip.start < MIN_CUT_MS or clip.end - t < MIN_CUT_MS:
            self.message.emit("Здесь не разрезать: слишком близко к краю клипа.")
            return False
        self.aboutToChange.emit()
        self.project.split_group(clip.id, t)
        self.changed.emit()
        self.update()
        return True

    # ---------- колёсико ----------
    def wheelEvent(self, e) -> None:
        delta = e.angleDelta().y() or e.angleDelta().x()  # с зажатым Alt Windows отдаёт дельту по оси X
        if not delta:
            return
        mods = e.modifiers()
        if self.touchpad and not mods & (Qt.KeyboardModifier.ControlModifier | Qt.KeyboardModifier.AltModifier
                                         | Qt.KeyboardModifier.ShiftModifier):
            # настройка «Тачпад»: вверх-вниз — дорожки, влево-вправо — время; ровно за пальцами, без доезда
            dx, dy = e.angleDelta().x(), e.angleDelta().y()
            self.stop_smooth()
            if abs(dx) > abs(dy):
                self.set_scroll(self.scroll - dx / 120.0 * 90.0)
            elif self.max_vscroll() > 0:
                self.set_vscroll(self.vscroll - dy / 120.0 * TRACK_H)
            e.accept()
            return
        if mods & Qt.KeyboardModifier.ControlModifier:
            self.zoom_smooth(1.2 ** (delta / 120.0), e.position().x())
        elif mods & Qt.KeyboardModifier.AltModifier:     # Alt+колёсико — все дорожки выше или ниже
            self._zoom_heights(1.12 ** (delta / 120.0))
        elif not mods & Qt.KeyboardModifier.ShiftModifier and self.max_vscroll() > 0:
            self.set_vscroll(self.vscroll - delta / 120.0 * TRACK_H)       # дорожек больше, чем помещается: листаем их
        else:
            base = self._scroll_goal if self._scroll_goal is not None else self.scroll
            self.scroll_smooth(base - delta / 120.0 * 90.0)
        e.accept()

    def _zoom_heights(self, factor: float) -> None:
        """Масштаб по вертикали: высота всех дорожек сразу. Сохраняется в проекте; серия прокруток — один шаг отмены."""
        if not self.project.tracks:
            return
        if not getattr(self, "_vzoom_busy", False):
            self._vzoom_busy = True
            self.aboutToChange.emit()
        heights = self.heights()
        for track, h in zip(self.project.tracks, heights):
            track.height = int(round(max(MANUAL_MIN, min(MANUAL_MAX, h * factor))))
        self.set_vscroll(self.vscroll)
        self.sync_height()
        if not hasattr(self, "_vzoom_timer"):
            self._vzoom_timer = QTimer(self)
            self._vzoom_timer.setSingleShot(True)
            self._vzoom_timer.setInterval(500)
            self._vzoom_timer.timeout.connect(self._vzoom_done)
        self._vzoom_timer.start()

    def _vzoom_done(self) -> None:
        self._vzoom_busy = False
        self.changed.emit()

    # ---------- мышь ----------
    def _snap_group(self, group: dict, starts: dict, delta: int) -> int:
        """Несколько клипов едут вместе: к курсору, маркеру или соседу цепляется любой их край, а не только
        начало клипа, за который тянут, — какой ближе."""
        best_delta, best_gap, line = delta, None, None
        for cid, (_ti, c) in group.items():
            if cid not in starts:
                continue
            for edge in (starts[cid] + delta, starts[cid] + c.duration + delta):
                got = self._snap(edge, group)
                if self._snap_line is not None and (best_gap is None or abs(got - edge) < best_gap):
                    best_gap, best_delta, line = abs(got - edge), delta + got - edge, self._snap_line
        self._snap_line = line
        return best_delta

    def _snap(self, t: int, ignore) -> int:
        """Притягивает время к краям других клипов, курсору воспроизведения и нулю."""
        if not self.snap_on:
            self._snap_line = None
            return t
        skip = set(ignore) if isinstance(ignore, (set, dict)) else {ignore}
        for cid in list(skip):                  # сцепленный клип (звук этого видео) двигается вместе с ним —
            found = self.project.find(cid)      # цепляться за него нельзя, иначе край «залипает» сам на себя
            partner = self.project.partner(found[1]) if found else None
            if partner:
                skip.add(partner[1].id)
        d = self._drag
        # при подрезке курсор едет за краем — цепляемся за то место, где он стоял до подрезки, а не за самого себя
        playhead = d["playhead0"] if d and "playhead0" in d else self.playhead
        points = [0, playhead, *self.project.markers]
        for track in self.project.tracks:
            for c in track.clips:
                if c.id not in skip:
                    points += (c.start, c.end)
        best = min(points, key=lambda p: abs(p - t))
        caught = abs(best - t) / 1000.0 * self.pps <= SNAP_PX
        self._snap_line = best if caught else None      # жёлтая линия показывает, к чему край прицепился
        return best if caught else t

    def _on_frame(self, t: int) -> int:
        """Край клипа, который не зацепился магнитом, встаёт на границу кадра: клипы режутся и двигаются
        покадрово, как в Premiere. При сильном приближении кадр занимает сотни точек — там край идёт ровно за
        мышью, иначе внутри кадра его нельзя было бы поставить (так же устроен разрез ножницами)."""
        from .project import FrameGrid
        grid = FrameGrid(self.project.fps)
        if grid.step / 1000.0 * self.pps > SNAP_PX:
            return t
        return max(0, grid.nearest(t))

    def _seek_snap(self, t: int) -> tuple[int, int | None]:
        """Куда притянется курсор времени из точки t: (время, точка притяжения или None).
        Цепляется за края клипов, маркеры и ключи анимации (за себя самого — нет)."""
        if not self.snap_on:
            return t, None
        points = [0, *self.project.markers]
        from .project import FrameGrid
        grid = FrameGrid(self.project.fps)
        keys: set[int] = set()
        for track in self.project.tracks:
            for c in track.clips:
                points += (c.start, c.end)
                for key in getattr(c, "keys", None) or ():       # ключи текста, картинок и масок — ромбики на клипе
                    keys.add(self.key_ms(c, key, grid))          # там, где ромбик нарисован: на ближайшем кадре
        points += keys
        best = min(points, key=lambda p: abs(p - t))
        if abs(best - t) / 1000.0 * self.pps > SNAP_PX:
            return t, None
        # Курсор встаёт ровно на то, за что зацепился, — даже если край клипа стоит посреди кадра. Раньше он
        # вставал на ближайший кадр, и при сильном приближении это было далеко от края: магнит выглядел сломанным.
        return best, best

    def _cut_at(self, x: float) -> int:
        """Где пройдёт разрез ножницами, если щёлкнуть в точке x.

        С магнитом разрез цепляется за курсор времени, края других клипов, маркеры и ключи."""
        from .project import FrameGrid
        grid = FrameGrid(self.project.fps)
        t = self.t_of(x)
        if self.snap_on:
            points = [self.playhead, *self.project.markers]
            for track in self.project.tracks:
                for c in track.clips:
                    points += (c.start, c.end)
                    points += [self.key_ms(c, key, grid) for key in getattr(c, "keys", None) or ()]
            best = min(points, key=lambda p: abs(p - t))
            if abs(best - t) / 1000.0 * self.pps <= SNAP_PX:
                return best
        # На обычном масштабе кадр уже точки-другой экрана — разрез встаёт на границу кадра. При сильном
        # приближении кадр занимает сотни точек, и человек целится в конкретное место внутри него: режем
        # ровно под мышью, иначе внутри кадра нельзя было бы разрезать вовсе.
        if grid.step / 1000.0 * self.pps > SNAP_PX:
            return t
        return grid.nearest(t)

    def _snap_seek(self, t: int) -> None:
        """Перейти ко времени t с магнитом. Зацепился — курсор встаёт точно на край (seekExact), иначе на кадр."""
        t, self._snap_line = self._seek_snap(t)
        if self._snap_line is not None:
            self.seekExact.emit(t)
        else:
            self.seekRequested.emit(t)

    _EDGE_MODES = ("move", "move_group", "trim_l", "trim_r")

    def _edge_tick(self) -> None:
        """Курсор времени или клип тянут у самого края: прокручиваем таймлайн в ту же сторону."""
        d = self._drag
        if d and d.get("mode") in self._EDGE_MODES and d.get("dirty") and self._drag_at is not None:
            x, y = self._drag_at                 # клип (или его край) у края окна — таймлайн едет следом за ним
            edge = 48
            over = x - (self.width() - edge) if x > self.width() - edge else \
                x - (HEADER_W + edge) if x < HEADER_W + edge else 0.0
            if not over:
                return
            before = self.scroll
            self.set_scroll(self.scroll + max(-60.0, min(60.0, over * 0.6)))
            moved = self.scroll - before
            if moved:
                d["x"] -= moved                  # точка, за которую взяли, уехала вместе с содержимым
                self._mouse_move(_At(x, y))      # клип остаётся под мышью
            return
        if not self._drag or self._drag.get("mode") != "seek":
            self._edge_timer.stop()
            return
        edge = 36
        over = self._seek_x - (self.width() - edge) if self._seek_x > self.width() - edge else \
            self._seek_x - (HEADER_W + edge) if self._seek_x < HEADER_W + edge else 0.0
        if not over:
            return
        before = self.scroll
        self.set_scroll(self.scroll + max(-60.0, min(60.0, over * 0.6)))
        if self.scroll != before:
            self.seekRequested.emit(self.t_of(max(HEADER_W, min(self._seek_x, self.width()))))

    def _set_ghost(self, x: float | None) -> None:
        if x is not None and self.snap_on:        # магнит включён — линия под мышью встаёт туда же, куда встал бы курсор
            t, caught = self._seek_snap(self.t_of(x))
            if caught is not None:
                x = self.x_of(t)
        if x != self._ghost_x:
            was, self._ghost_x = self._ghost_x, x
            self.hoverTime.emit(None if x is None else self.t_of(x))
            if self.tool == "razor" or self._drag or self._band is not None:
                self.update()
            else:                                # только линия под мышью: две полоски, а не весь таймлайн
                self._update_line(was)
                self._update_line(x)
                if (was is not None and was < HEADER_W + 12) or (x is not None and x < HEADER_W + 12):
                    self.update(0, 0, HEADER_W + 12, RULER_H + 2)

    def mousePressEvent(self, e) -> None:
        self._set_ghost(None)
        if e.button() != Qt.MouseButton.LeftButton:
            return
        x, y = e.position().x(), e.position().y()
        corner = self.corner_button(x, y)
        if corner == "add":
            self.addTrackRequested.emit()
            return
        if corner == "fit":
            self.zoom_to_fit()
            return
        edge = self.track_edge(x, y)
        if edge is not None:                    # тянем нижний край названия дорожки — меняем её высоту
            self._drag = {"mode": "height", "ti": edge, "y": y, "h": self.track_h(edge), "dirty": False}
            return
        if x < HEADER_W:
            hit = self.header_button(x, y)
            if hit:                             # глаз/динамик и замок в названии дорожки
                track = self.project.tracks[hit[0]]
                self.aboutToChange.emit()
                setattr(track, hit[1], not getattr(track, hit[1]))   # только эта дорожка: звук выключается без видео
                if track.locked and self.selected in {c.id for c in track.clips}:
                    self.select(None)
                self.changed.emit()
                self.update()
                return
            ti = self.track_at(y)
            if ti is not None:                  # взяли дорожку за название — её можно перетащить выше или ниже
                self._drag = {"mode": "track", "ti": ti, "y": y, "dirty": False, "slot": ti}
            return
        marker = self.marker_at(x, y)
        if marker is not None:                  # щелчок по маркеру переносит курсор точно на него
            self.select(None)
            self.selected_marker = marker
            self.seekRequested.emit(marker)
            self.update()
            return
        self.selected_marker = None
        if y < RULER_H:
            self._drag = {"mode": "seek"}
            self._seek_x = x
            self._edge_timer.start()
            self._snap_seek(self.t_of(x))
            self.update()
            return
        self.selected_key = None
        key_hit = self.key_at(x, y) if self.tool != "razor" and not e.modifiers() else None
        if key_hit:                             # щелчок по ромбику: выбрать этот ключ (Delete уберёт только его)
            _ti, clip, key = key_hit
            self.select(clip.id)
            self.selected_key = (clip.id, key["t"])
            self.seekRequested.emit(self.key_ms(clip, key))
            self.message.emit("Выбран ключ — тяните, чтобы сдвинуть; Delete уберёт только его.")
            locked = self.project.tracks[_ti].locked
            if not locked:                      # ромбик можно тянуть мышью: ключ переезжает на другой кадр
                self._drag = {"mode": "key", "id": clip.id, "key": key, "t0": key["t"], "x": x, "dirty": False}
            self.update()
            return
        hit = self.clip_at(x, y)
        if self.tool == "razor":
            if hit:
                at = self._cut_at(x)
                if self._split(hit[1], at):
                    self.seekExact.emit(at)     # курсор времени перебегает на место разреза
            return
        ctrl = bool(e.modifiers() & Qt.KeyboardModifier.ControlModifier)
        if not hit:                             # пустое место: щелчок ставит курсор, протяжка рисует рамку выделения
            keep = self.group() if ctrl else {}
            if not ctrl:
                self.select(None)
            self._drag = {"mode": "band", "x": x, "y": y, "dirty": False, "base": set(keep)}
            self.update()
            return
        ti, clip = hit
        if ctrl:
            # Ctrl: щелчок на месте — клип добавляется к выделению или убирается из него; если же потянуть —
            # тащится копия (оригинал остаётся на месте). Что из двух, станет ясно, когда мышь сдвинется
            self._drag = {"mode": "ctrl_pick", "id": clip.id, "ti": ti, "x": x, "y": y}
            return
        self._start_clip_drag(ti, clip, x, y)

    def _ctrl_toggle(self, clip_id: str) -> None:
        """Ctrl+щелчок: клип добавляется к выделению или убирается из него."""
        current = set(self.multi) | ({self.selected} if self.selected else set())
        current ^= {clip_id}
        self.multi = current
        self.select(clip_id if clip_id in current else next(iter(current), None), keep_multi=True)
        self.update()

    def _start_clip_drag(self, ti: int, clip, x: float, y: float, copy: bool = False) -> None:
        """Начало переноса клипа (или края клипа). copy — Ctrl + перетаскивание: в конце на новом месте окажется
        копия, а оригинал вернётся туда, где был."""
        if getattr(clip, "group", "") and clip.id not in self.multi:
            self.select(clip.id)                # соединённый клип: берём всю его группу
        group = self.group()
        in_group = clip.id in group and len(group) > 1 and len(self.multi) > 1
        self.select(clip.id, keep_multi=in_group)
        rect = self.clip_rect(ti, clip)
        mode = "move"
        if not copy and rect.width() > EDGE_PX * 3:
            if x - rect.left() <= EDGE_PX:
                mode = "trim_l"
            elif rect.right() - x <= EDGE_PX:
                mode = "trim_r"
        if in_group and mode == "move":         # несколько выделенных клипов двигаются вместе
            self._drag = {"mode": "move_group", "id": clip.id, "x": x, "y": y, "dirty": False, "start": clip.start,
                          "starts": {cid: c.start for cid, (_ti, c) in group.items()}}
            if copy:
                self._mark_copy(self._drag, list(group))
            self.update()
            return
        self._drag = {
            "mode": mode, "id": clip.id, "x": x, "y": y, "ti": ti, "dirty": False,
            "had_clips": [t for t in self.project.tracks if t.clips],   # какие дорожки были не пустые — опустевшие уберём
            "start": clip.start, "src_in": getattr(clip, "src_in", None), "duration": clip.duration,
            "bounds": self.project.neighbours(ti, clip),
            "keys": [dict(k) for k in getattr(clip, "keys", [])],
            "partner": None,
        }
        if mode in ("trim_l", "trim_r"):
            self._drag["playhead0"] = self.playhead
        other = self.project.partner(clip)
        if other:
            oti, oclip = other
            self._drag["partner"] = {
                "clip": oclip, "start": oclip.start, "src_in": oclip.src_in, "duration": oclip.duration,
                "offset": oclip.start - clip.start, "bounds": self.project.neighbours(oti, oclip),
            }
        if in_group and mode in ("trim_l", "trim_r"):
            # несколько выделенных клипов: край тянется у всех сразу, на столько же, насколько у этого
            skip = {clip.id} | ({other[1].id} if other else set())
            others = []
            for cid, (oti, oc) in group.items():
                if cid in skip:
                    continue
                mate = self.project.partner(oc)
                if mate:
                    skip.add(mate[1].id)
                skip.add(cid)
                others.append(self._trim_info(oti, oc))
            self._drag["others"] = others
        if copy:
            self._mark_copy(self._drag, [clip.id])
        self.update()

    def _trim_info(self, ti: int, clip) -> dict:
        """Где был клип и его сцепленная пара до подрезки — чтобы подрезать его вместе с тем, за который тянут."""
        info = {"clip": clip, "start": clip.start, "src_in": getattr(clip, "src_in", None), "duration": clip.duration,
                "bounds": self.project.neighbours(ti, clip), "keys": [dict(k) for k in getattr(clip, "keys", [])],
                "partner": None}
        other = self.project.partner(clip)
        if other:
            oti, oclip = other
            info["partner"] = {"clip": oclip, "start": oclip.start, "src_in": oclip.src_in, "duration": oclip.duration,
                               "bounds": self.project.neighbours(oti, oclip)}
        return info

    @staticmethod
    def _trim_by(info: dict, mode: str, delta: int) -> None:
        """Подрезать клип (и его пару) на delta мс тем же краем; не дальше соседей, начала и конца исходника."""
        clip, start, dur, src_in = info["clip"], info["start"], info["duration"], info["src_in"]
        pr = info["partner"]
        end = start + dur
        if mode == "trim_l":
            lo = info["bounds"][0]
            if src_in is not None:
                lo = max(lo, start - src_in)
            if pr:
                lo = max(lo, pr["bounds"][0] + (start - pr["start"]), start - pr["src_in"])
            new = max(lo, min(start + delta, end - min(MIN_CLIP_MS, dur)))
            shift = new - start
            if src_in is not None:
                clip.src_in = src_in + shift
            clip.start, clip.duration = new, end - new
            if info["keys"]:                    # ключи маски остаются на своих местах таймлайна
                for key, orig in zip(clip.keys, info["keys"]):
                    key["t"] = orig["t"] - shift
            if pr:
                pr["clip"].start = pr["start"] + shift
                pr["clip"].src_in = pr["src_in"] + shift
                pr["clip"].duration = pr["duration"] - shift
        else:
            hi = None if src_in is None else start + (clip.src_duration - src_in)
            if info["bounds"][1] is not None:
                hi = info["bounds"][1] if hi is None else min(hi, info["bounds"][1])
            if pr:
                room = pr["clip"].src_duration - pr["src_in"] - pr["duration"]
                hi = end + room if hi is None else min(hi, end + room)
                if pr["bounds"][1] is not None:
                    hi = min(hi, end + pr["bounds"][1] - (pr["start"] + pr["duration"]))
            new_end = end + delta
            if hi is not None:
                new_end = min(new_end, hi)
            new_end = max(start + min(MIN_CLIP_MS, dur), new_end)
            clip.duration = new_end - start
            if pr:
                pr["clip"].duration = pr["duration"] + (new_end - end)

    def _mark_copy(self, d: dict, ids: list[str]) -> None:
        """Перенос становится копированием: запоминаем, где стояли клипы (и их сцепленный звук или видео)."""
        origin = {}
        for cid in ids:
            found = self.project.find(cid)
            if not found:
                continue
            ti, clip = found
            origin[cid] = (self.project.tracks[ti], clip.start)
            other = self.project.partner(clip)
            if other:
                origin[other[1].id] = (self.project.tracks[other[0]], other[1].start)
        d["copy"], d["origin"] = True, origin
        self.setCursor(Qt.CursorShape.DragCopyCursor)

    def _make_copies(self, d: dict) -> dict[str, str]:
        """Конец Ctrl + перетаскивания: на новом месте остаются копии, оригиналы возвращаются туда, где были.
        Копия, которая легла поверх своего же оригинала на той же дорожке, уходит на свободную дорожку.
        Возвращает {id оригинала: id копии}."""
        import copy as _copy
        import uuid
        from .project import _new_id
        mapping, links = {}, {}
        for cid, (track0, start0) in d.get("origin", {}).items():
            found = self.project.find(cid)
            if not found or track0 not in self.project.tracks:
                continue
            ti, clip = found
            here = self.project.tracks[ti]
            twin = _copy.deepcopy(clip)
            twin.id = _new_id()
            if hasattr(twin, "num"):
                twin.num = None                  # у копии — свой номер к имени
            if getattr(clip, "link", ""):         # копия видео и копия его звука сцеплены между собой
                twin.link = links.setdefault(clip.link, uuid.uuid4().hex[:8])
            if getattr(clip, "group", ""):        # копии соединённых — соединены между собой, не с оригиналами
                twin.group = links.setdefault("g" + clip.group, uuid.uuid4().hex[:8])
            here.clips.remove(clip)
            here.clips.append(twin)
            clip.start = start0
            track0.clips.append(clip)
            here.sort()
            track0.sort()
            mapping[cid] = twin.id
        for twin_id in mapping.values():
            found = self.project.find(twin_id)
            if not found:
                continue
            ti, twin = found
            track = self.project.tracks[ti]
            if any(c is not twin and c.start < twin.end and twin.start < c.end for c in track.clips):
                track.clips.remove(twin)
                other = self.project.track_for(track.kind, twin.start, twin.duration)
                self.project.tracks[other].clips.append(twin)
                self.project.tracks[other].sort()
        return mapping

    def event(self, e) -> bool:
        if e.type() == QEvent.Type.ToolTip:      # подсказка с названием клипа (на низкой дорожке подписи не видно)
            from PySide6.QtWidgets import QToolTip
            pos = e.pos()
            hit = self.clip_at(pos.x(), pos.y()) if pos.x() > HEADER_W else None
            if hit:
                clip = hit[1]
                name = ("⌖ " if getattr(clip, "attach", None) else "") + clip.name
                keys = len(getattr(clip, "keys", []) or [])
                QToolTip.showText(e.globalPos(), name + (f" · ключей: {keys}" if keys else ""), self)
            else:
                QToolTip.hideText()
                e.ignore()
            return True
        return super().event(e)

    def mouseMoveEvent(self, e) -> None:
        before = self._snap_line
        self._mouse_move(e)
        if self._drag and self._snap_line is not None and self._snap_line != before:
            # магнит сработал — в месте прилипания на мгновение вспыхивает линия
            self._fx.append({"kind": "snap", "at": self._snap_line, "t0": time.monotonic(), "dur": 0.35})
            self._fx_timer.start()

    def _mouse_move(self, e) -> None:
        x, y = e.position().x(), e.position().y()
        d = self._drag
        if d is None:
            self._hover(x, y)
            return
        if d["mode"] == "ctrl_pick":             # Ctrl + клип: мышь сдвинулась — значит, тащим копию
            if abs(x - d["x"]) + abs(y - d["y"]) < 5:
                return
            found = self.project.find(d["id"])
            if not found:
                self._drag = None
                return
            self._start_clip_drag(found[0], found[1], d["x"], d["y"], copy=True)
            self._mouse_move(e)
            return
        if d["mode"] == "track":
            if not d["dirty"] and abs(y - d["y"]) < 6:
                return
            if not d["dirty"]:
                d["dirty"] = True
                self.setCursor(Qt.CursorShape.ClosedHandCursor)
            edges = self._track_edges()
            d["slot"] = min(range(len(edges)), key=lambda k: abs(edges[k] - y))
            self.update()
            return
        if d["mode"] == "height":
            if not d["dirty"]:
                d["dirty"] = True
                self.aboutToChange.emit()
            track = self.project.tracks[d["ti"]]
            track.height = int(max(MANUAL_MIN, min(MANUAL_MAX, d["h"] + (y - d["y"]))))
            self.set_vscroll(self.vscroll)
            self.update()
            return
        if d["mode"] == "seek":
            self._seek_x = x
            self._snap_seek(self.t_of(max(HEADER_W, min(x, self.width()))))
            self.update()
            return
        if d["mode"] == "key":
            self._drag_key(d, x)
            return
        if d["mode"] == "band":
            if not d["dirty"] and abs(x - d["x"]) + abs(y - d["y"]) < 5:
                return
            d["dirty"] = True
            self._band = QRectF(QPointF(d["x"], d["y"]), QPointF(max(HEADER_W, x), max(RULER_H, y))).normalized()
            hits = [c.id for ti, track in enumerate(self.project.tracks) if not track.locked for c in track.clips
                    if self.clip_rect(ti, c).intersects(self._band)]
            self.multi = set(d["base"]) | set(hits)
            primary = hits[0] if hits else next(iter(self.multi), None)
            if primary != self.selected:
                self.select(primary, keep_multi=True)
            self.update()
            return
        if d["mode"] in self._EDGE_MODES:
            self._drag_at = (x, y)
            if not self._edge_timer.isActive():
                self._edge_timer.start()
        if d["mode"] in ("move", "move_group"):
            # клип утащили выше всех дорожек — отпустишь, и под него появится новая дорожка (синяя линия-вставка)
            new_track = y < RULER_H
            slot = None
            if d["mode"] == "move":
                # Один клип тянут вверх или вниз на дорожку другого вида (или выше всех): отпустишь — и для него
                # появится своя дорожка ровно в этом месте. Так маску поднимают над текстом, не трогая остальные.
                new_track = False
                found = self.project.find(d["id"])
                over = self.track_at(y)
                if y < RULER_H:
                    slot = 0
                elif found and over is not None and self.project.tracks[over].kind != self.project.tracks[found[0]].kind:
                    edges = self._track_edges()
                    slot = over if y < (edges[over] + edges[over + 1]) / 2 else over + 1
            if slot != d.get("slot"):
                d["slot"] = slot
                self.update()
            if new_track != d.get("new_track", False):
                d["new_track"] = new_track
                self.update()
        if d["mode"] == "move_group":
            if not d["dirty"]:
                if abs(x - d["x"]) < 3 and abs(y - d.get("y", y)) < 6:
                    return
                d["dirty"] = True
                self.aboutToChange.emit()
            group = self.group()
            dt = int(round((x - d["x"]) / self.pps * 1000.0))
            lowest = min(d["starts"].values())
            wanted = max(-lowest, dt)
            snapped = self._snap_group(group, d["starts"], wanted)
            if self._snap_line is None:         # ни один край не зацепился — клип, за который тянут, встаёт на кадр
                own = d["starts"].get(d["id"], lowest)
                snapped = max(-lowest, self._on_frame(own + wanted) - own)
                wanted = snapped
            for delta in (max(-lowest, snapped), wanted):
                starts = {cid: d["starts"][cid] + delta for cid in group if cid in d["starts"]}
                if len(starts) == len(group) and self._group_fits(group, starts):
                    for cid, (_ti, c) in group.items():
                        c.start = starts[cid]
                    for track in self.project.tracks:
                        track.sort()
                    break
            self.update()
            return
        found = self.project.find(d["id"])
        if not found:
            return
        ti, clip = found
        dt = int(round((x - d["x"]) / self.pps * 1000.0))
        if not d["dirty"]:
            if abs(x - d["x"]) < 3 and abs(y - d.get("y", y)) < 6:
                return
            d["dirty"] = True
            self.aboutToChange.emit()
        if d["mode"] == "move":
            start = max(0, d["start"] + dt)
            snapped = self._snap(start, clip.id)
            if self._snap_line is None:  # левый край не притянулся — пробуем правый
                end = self._snap(start + clip.duration, clip.id)
                snapped = max(0, end - clip.duration) if self._snap_line is not None else self._on_frame(start)
            start = self._on_frame(start)
            target = self.track_at(y)
            if target is None or self.project.tracks[target].kind != self.project.tracks[ti].kind:
                target = ti
            for cand_ti, cand_start in ((target, snapped), (target, start), (ti, snapped), (ti, start)):
                if self.project.move_group(clip.id, cand_ti, cand_start):
                    break
        elif d["mode"] == "trim_l":
            end = d["start"] + d["duration"]
            lo = d["bounds"][0] if d["src_in"] is None else max(d["bounds"][0], d["start"] - d["src_in"])
            pr = d["partner"]
            if pr:                              # сцепленный клип подрезается так же и ограничивает подрезку
                lo = max(lo, pr["bounds"][0] - pr["offset"], d["start"] - pr["src_in"])
            got = self._snap(d["start"] + dt, clip.id)
            if self._snap_line is None:
                got = self._on_frame(got)
            start = max(lo, min(got, end - min(MIN_CLIP_MS, d["duration"])))
            if d["src_in"] is not None:
                clip.src_in = d["src_in"] + (start - d["start"])
            clip.start = start
            clip.duration = end - start
            if d["keys"]:                       # ключевые кадры маски остаются на своих местах таймлайна
                for key, orig in zip(clip.keys, d["keys"]):
                    key["t"] = orig["t"] - (start - d["start"])
            if pr:
                delta = start - d["start"]
                pr["clip"].start = pr["start"] + delta
                pr["clip"].src_in = pr["src_in"] + delta
                pr["clip"].duration = pr["duration"] - delta
        else:  # trim_r
            hi = None if d["src_in"] is None else d["start"] + (clip.src_duration - d["src_in"])
            if d["bounds"][1] is not None:
                hi = d["bounds"][1] if hi is None else min(hi, d["bounds"][1])
            if hi is None:
                hi = d["start"] + d["duration"] + max(0, dt) + int(SNAP_PX / self.pps * 1000) + 1   # запас, чтобы край мог прицепиться чуть дальше мыши
            pr = d["partner"]
            if pr:
                hi = min(hi, d["start"] + d["duration"] + (pr["clip"].src_duration - pr["src_in"] - pr["duration"]))
                if pr["bounds"][1] is not None:
                    hi = min(hi, pr["bounds"][1] - pr["offset"] + (d["duration"] - pr["duration"]))
            got = self._snap(d["start"] + d["duration"] + dt, clip.id)
            if self._snap_line is None:
                got = self._on_frame(got)
            end = max(d["start"] + min(MIN_CLIP_MS, d["duration"]), min(got, hi))
            clip.duration = end - d["start"]
            if pr:
                pr["clip"].duration = pr["duration"] + (end - d["start"] - d["duration"])
        if d["mode"] in ("trim_l", "trim_r") and d.get("others"):     # остальные выделенные — на столько же
            moved = clip.start - d["start"] if d["mode"] == "trim_l" else clip.end - (d["start"] + d["duration"])
            for info in d["others"]:
                self._trim_by(info, d["mode"], moved)
        if d["mode"] in ("trim_l", "trim_r"):
            self._trim_seek(clip, d)
        self.update()

    def _trim_seek(self, clip, d: dict) -> None:
        """Курсор времени едет за подрезаемым краем, видео показывает кадр на месте разреза: у левого края —
        первый кадр клипа, у правого — последний, который ещё в клипе (на самом конце клип уже не виден)."""
        if d["mode"] == "trim_l":
            t = clip.start
        else:
            from .project import FrameGrid
            grid = FrameGrid(self.project.fps)
            t = max(clip.start, grid.time(grid.frame(clip.end) - 1))
        if d.get("seek_at") != t:
            d["seek_at"] = t
            self.seekExact.emit(t)

    def select(self, clip_id: str | None, notify: bool = True, keep_multi: bool = False) -> None:
        if self.selected_key and self.selected_key[0] != clip_id:
            self.selected_key = None
        if not keep_multi:
            self.multi = {clip_id} if clip_id else set()
            found = self.project.find(clip_id) if clip_id else None
            if found and getattr(found[1], "group", ""):     # соединённые клипы выделяются все вместе
                self.multi = set(self.project.group_members(found[1]))
                if notify and clip_id == self.selected:
                    self.selectionChanged.emit(clip_id)
        if clip_id is not None:
            self.selected_marker = None
        if clip_id != self.selected:
            self.selected = clip_id
            if notify:
                self.selectionChanged.emit(clip_id)
            self.update()
        elif keep_multi and notify:              # главный тот же, а набор выделенных поменялся (Ctrl+щелчок, рамка)
            self.selectionChanged.emit(clip_id)
            self.update()

    def mouseDoubleClickEvent(self, e) -> None:
        edge = self.track_edge(e.position().x(), e.position().y())
        if edge is not None and self.project.tracks[edge].height:     # двойной щелчок по краю — высота снова сама
            self.aboutToChange.emit()
            self.project.tracks[edge].height = None
            self.changed.emit()
            self.update()
            return
        hit = self.clip_at(e.position().x(), e.position().y())
        if hit and self.tool == "select":
            self.activated.emit(hit[1].id)

    def _drag_key(self, d: dict, x: float) -> None:
        """Ромбик тянут: ключ встаёт на ближайший кадр, не дальше краёв клипа и не поверх другого ключа."""
        from .project import FrameGrid
        found = self.project.find(d["id"])
        if not found:
            return
        clip = found[1]
        if not d["dirty"]:
            if abs(x - d["x"]) < 3:
                return
            d["dirty"] = True
            self.aboutToChange.emit()
        wanted = clip.start + d["t0"] + (x - d["x"]) / self.pps * 1000.0
        at = FrameGrid(self.project.fps).snap(int(round(wanted))) - clip.start
        at = int(max(0, min(clip.duration, at)))
        key = d["key"]
        if at != key["t"] and not any(k is not key and abs(k["t"] - at) < 2 for k in clip.keys):
            key["t"] = at
            clip.keys.sort(key=lambda k: k["t"])
            self.selected_key = (clip.id, at)
            self.seekRequested.emit(clip.start + at)      # видео показывает кадр, куда ключ переехал
            self.keysMoved.emit(clip.id)
        self.update()

    def mouseReleaseEvent(self, e) -> None:
        d, self._drag = self._drag, None
        self._edge_timer.stop()
        self._snap_line = None
        if d and d["mode"] == "ctrl_pick":       # Ctrl+щелчок без перетаскивания — выделение
            self._ctrl_toggle(d["id"])
            return
        if d and d["mode"] == "track":
            if d["dirty"]:
                self.setCursor(Qt.CursorShape.ArrowCursor)
                src, slot = d["ti"], d["slot"]
                dst = slot if slot <= src else slot - 1       # место в списке после того, как дорожку вынули
                if dst != src and 0 <= src < len(self.project.tracks):
                    self.aboutToChange.emit()
                    name = self.project.tracks[src].name
                    self.project.move_track(src, dst)
                    self.changed.emit()
                    self.message.emit(f"«{name}» переставлена. Верхняя дорожка — верхний слой: что выше, то и закрывает.")
            self.update()
            return
        if d and d["mode"] == "key":
            if d["dirty"]:
                self.changed.emit()
            self.update()
            return
        if d and d["mode"] == "band":
            self._band = None
            if not d["dirty"]:                  # это был простой щелчок по пустому месту
                self._snap_seek(self.t_of(d["x"]))
                self._snap_line = None
            else:                               # рамкой выделили несколько — окно и панели узнают весь набор
                self.selectionChanged.emit(self.selected)
            self.update()
            return
        if d and d.get("copy"):
            self.setCursor(Qt.CursorShape.ArrowCursor)
            if d.get("dirty"):
                mapping = self._make_copies(d)
                d["id"] = mapping.get(d["id"], d["id"])
                if "starts" in d:
                    d["starts"] = {mapping.get(k, k): v for k, v in d["starts"].items()}
                copies = list(d["starts"]) if "starts" in d else [d["id"]]
                self.multi = set(copies) if len(copies) > 1 else set()
                self.select(d["id"], keep_multi=len(copies) > 1)
                d["had_clips"] = []                 # оригиналы на месте — их дорожки не пустеют
                n = len(mapping)
                self.message.emit("Копия клипа создана." if n == 1 else f"Скопировано клипов: {n}.")
        if d and d.get("dirty") and d.get("new_track") and d["mode"] in ("move", "move_group"):
            self._to_new_tracks(list(d["starts"]) if d["mode"] == "move_group" else [d["id"]])
        elif d and d.get("dirty") and d["mode"] == "move" and d.get("slot") is not None:
            self._to_track_at(d["id"], d["slot"])
            self._drop_emptied(d.get("had_clips", []))
        elif d and d.get("dirty") and d["mode"] == "move":
            self._drop_emptied(d.get("had_clips", []))
        if d and d.get("dirty"):
            self.changed.emit()
        self.update()

    BASE_TRACKS = ("Видео 1", "Аудио 1", "Субтитры", "Маски")     # основные дорожки не удаляются, даже пустые

    def _to_track_at(self, clip_id: str, slot: int) -> None:
        """Клип брошен между дорожками (или на дорожку другого вида): для него появляется своя дорожка на этом
        месте — на этой высоте он и лежит как слой. Старая дорожка, если опустела, убирается (кроме основных)."""
        found = self.project.find(clip_id)
        if not found:
            return
        ti, clip = found
        source = self.project.tracks[ti]
        if len(source.clips) == 1 and slot in (ti, ti + 1):
            return                               # дорожка из одного этого клипа уже стоит на этом месте
        before = self.project.tracks[slot] if slot < len(self.project.tracks) else None
        new = self.project.add_track(source.kind)        # имя и вид — как у обычной новой дорожки
        self.project.tracks.remove(new)
        at = self.project.tracks.index(before) if before is not None else len(self.project.tracks)
        self.project.tracks.insert(at, new)
        source.clips.remove(clip)
        new.clips.append(clip)
        self._drop_emptied([source])
        self.message.emit(f"«{clip.name}» — на своей дорожке «{new.name}». Что выше, то и закрывает то, что ниже.")

    def _to_new_tracks(self, ids: list[str]) -> None:
        """Клипы брошены выше всех дорожек: каждый вид — на свою новую дорожку (вверху своей группы).
        Дорожки, которые после этого опустели, убираются (кроме основных)."""
        moved: dict[str, list] = {}
        sources = []
        for cid in ids:
            found = self.project.find(cid)
            if not found:
                continue
            ti, clip = found
            track = self.project.tracks[ti]
            moved.setdefault(track.kind, []).append((track, clip))
        for kind, items in moved.items():
            new = self.project.add_track(kind)
            if kind == "audio":                 # звук обычно добавляется вниз — а тут его тянули вверх
                self.project.tracks.remove(new)
                at = next((i for i, t in enumerate(self.project.tracks) if t.kind == "audio"), len(self.project.tracks))
                self.project.tracks.insert(at, new)
            for track, clip in items:
                track.clips.remove(clip)
                new.clips.append(clip)
                sources.append(track)
            new.sort()
        self._drop_emptied(sources)

    def _drop_emptied(self, tracks) -> None:
        """Дорожки, которые опустели после переноса клипа, убираются (кроме основных)."""
        removed = False
        for track in tracks:
            if not track.clips and track.name not in self.BASE_TRACKS and track in self.project.tracks:
                self.project.tracks.remove(track)
                removed = True
        if removed:
            self.sync_height()

    def leaveEvent(self, e) -> None:
        self._set_ghost(None)
        self._corner = None
        self._hover_x = None
        self.update()

    def corner_button(self, x: float, y: float) -> str | None:
        """Кнопки в углу над названиями дорожек: «+ Дорожка» и «показать весь таймлайн»."""
        if not 0 <= y < RULER_H or x >= HEADER_W:
            return None
        if x >= HEADER_W - 30:
            return "fit"
        return "add" if x < 92 else None

    def _hover(self, x: float, y: float) -> None:
        corner = self.corner_button(x, y)
        if corner != self._corner:
            self._corner = corner
            self.setToolTip({"add": "Добавить дорожку", "fit": self.fit_tip}.get(corner, ""))
            self.update(0, 0, HEADER_W, RULER_H)
        if corner:
            self._set_ghost(None)
            self.setCursor(Qt.CursorShape.PointingHandCursor)
            return
        self._set_ghost(x if x >= HEADER_W else None)
        if self.track_edge(x, y) is not None:
            self.setCursor(Qt.CursorShape.SizeVerCursor)
            if not getattr(self, "_edge_tip", False):
                self._edge_tip = True
                self.setToolTip("Потяните, чтобы сделать дорожку выше или ниже. Двойной щелчок — высота снова сама")
            return
        if getattr(self, "_edge_tip", False):
            self._edge_tip = False
            self.setToolTip("")
        hit = self.clip_at(x, y)
        if self.tool == "razor":
            self._hover_x = int(round(self.x_of(self._cut_at(x)))) if hit else None    # линия — там, где пройдёт разрез
            self.update()
            return
        cursor = Qt.CursorShape.ArrowCursor
        if hit:
            rect = self.clip_rect(*hit)
            if rect.width() > EDGE_PX * 3 and (x - rect.left() <= EDGE_PX or rect.right() - x <= EDGE_PX):
                cursor = Qt.CursorShape.SizeHorCursor
        self.setCursor(cursor)

    # ---------- отрисовка ----------
    def _draw_track_buttons(self, p: QPainter, track, y: int, track_h: int = TRACK_H) -> None:
        """Две кнопки в названии дорожки: видно/слышно и замок."""
        k = 0.7                                 # значки мелкие, чтобы не спорили с названием дорожки
        ex, lx, cy = (HEADER_W - 33) / k, (HEADER_W - 14) / k, (y + track_h / 2) / k
        on, off = QColor("#c9c9d2"), QColor("#5c5c66")
        p.save()
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.scale(k, k)
        colour = off if track.hidden else on
        p.setPen(QPen(colour, 1.5))
        p.setBrush(Qt.BrushStyle.NoBrush)
        if track.kind == "audio":               # динамик
            p.setBrush(colour)
            p.drawPolygon(QPolygonF([QPointF(ex - 7, cy - 3), QPointF(ex - 3, cy - 3), QPointF(ex + 2, cy - 7),
                                     QPointF(ex + 2, cy + 7), QPointF(ex - 3, cy + 3), QPointF(ex - 7, cy + 3)]))
            p.setBrush(Qt.BrushStyle.NoBrush)
            if not track.hidden:
                p.drawArc(QRectF(ex + 1, cy - 5, 7, 10), -60 * 16, 120 * 16)
        else:                                   # глаз
            eye = QPainterPath()
            eye.moveTo(ex - 8, cy)
            eye.quadTo(ex, cy - 9, ex + 8, cy)
            eye.quadTo(ex, cy + 9, ex - 8, cy)
            p.drawPath(eye)
            p.setBrush(colour)
            p.drawEllipse(QPointF(ex, cy), 2.4, 2.4)
            p.setBrush(Qt.BrushStyle.NoBrush)
        if track.hidden:                        # выключено — перечёркнуто
            p.drawLine(QPointF(ex - 8, cy + 7), QPointF(ex + 8, cy - 7))
        colour = QColor("#ffb347") if track.locked else off
        p.setPen(QPen(colour, 1.5))
        p.setBrush(colour if track.locked else Qt.BrushStyle.NoBrush)
        p.drawRoundedRect(QRectF(lx - 6, cy - 1, 12, 9), 2, 2)
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawArc(QRectF(lx - 4, cy - 8, 8, 12), 0, 180 * 16)
        p.restore()

    def _draw_thumbs(self, p: QPainter, clip, rect: QRectF, width: int, tint: QColor) -> None:
        """Кадры видео вдоль клипа, чтобы ориентироваться по картинке."""
        entry = self.thumbs.get(clip.path)
        if not entry or rect.width() < 40:
            return
        images, step, tw = entry["images"], entry["step"], entry.get("width", 78)
        scale = rect.height() / 44.0
        tile = tw * scale
        p.save()
        shape = QPainterPath()
        shape.addRoundedRect(rect, 5, 5)
        p.setClipPath(shape, Qt.ClipOperation.IntersectClip)
        first = max(0, int((HEADER_W - rect.left()) // tile))
        x = rect.left() + first * tile
        while x < min(rect.right(), width):
            t_src = clip.src_in + (self.t_of(x + tile / 2) - clip.start)
            index = int(max(0, min(len(images) - 1, t_src // max(1.0, step))))
            image = images[index]
            if image is not None:
                p.drawImage(QRectF(x, rect.top(), tile, rect.height()), image)
            x += tile
        shade = QColor(tint)
        shade.setAlpha(95)                      # лёгкая тонировка цветом клипа: название читается, выделение видно
        p.fillRect(rect, shade)
        p.restore()

    def _draw_wave(self, p: QPainter, clip, rect: QRectF, width: int) -> None:
        """Форма волны звукового клипа: по столбику на каждый пиксель.

        Волна всего клипа рисуется картинкой один раз на масштаб и высоту дорожки; при прокрутке и проигрывании
        (таймлайн едет за курсором) из неё просто вырезается видимый кусок. Раньше волна видимой части рисовалась
        заново на каждый сдвиг прокрутки — до 150–250 мс на перерисовку."""
        peaks = self.cache.peaks(clip.path) if self.cache else None
        x0, x1 = int(max(rect.left(), HEADER_W)), int(min(rect.right(), width))
        if peaks is None or not len(peaks) or x1 - x0 < 2:
            return
        ratio = p.device().devicePixelRatioF() if p.device() is not None else 1.0
        full = int(math.ceil(rect.width()))                 # ширина всего клипа в точках экрана
        height = max(1, int(math.ceil(rect.height())))
        whole = full * ratio <= 30000                       # очень широкий клип (сильное приближение) — только видимое
        start = 0 if whole else x0 - int(math.floor(rect.left()))
        span = full if whole else x1 - x0 + 1
        key = (clip.path, clip.src_in, clip.duration, round(self.pps, 6), height, len(peaks), ratio,
               None if whole else (start, span))
        cache = self.__dict__.setdefault("_waves", {})
        image = cache.pop(key, None)
        if image is None:
            from PySide6.QtGui import QImage, QPixmap
            cols = max(1, int(span * ratio))
            rows = max(1, int(height * ratio))
            xs = np.arange(cols + 1) / ratio + start
            times = clip.src_in + xs / self.pps * 1000.0
            idx = np.clip((times / PEAK_MS).astype(np.int64), 0, len(peaks) - 1)
            starts = idx[:-1]
            if len(starts) > 1 and starts[-1] > starts[0]:
                values = np.maximum.reduceat(peaks[starts[0]: idx[-1] + 1], starts - starts[0])
            else:
                values = peaks[starts]
            half = (rect.height() / 2 - 3) * ratio
            heights = np.maximum(0.6 * ratio, (values.astype(np.float32) / 255.0) ** 0.6 * half)   # тихие места тоже видны
            mid = rect.height() / 2 * ratio
            ys = np.abs(np.arange(rows, dtype=np.float32) + 0.5 - mid)[:, None]
            cover = np.clip(heights[None, :] + 0.5 - ys, 0.0, 1.0)              # край столбика — с полутоном
            c = QColor(C_WAVE)
            rgba = np.empty((rows, cols, 4), dtype=np.uint8)
            a = cover * c.alphaF()
            rgba[..., 0], rgba[..., 1], rgba[..., 2] = (a * c.red()).astype(np.uint8), (a * c.green()).astype(np.uint8), (a * c.blue()).astype(np.uint8)
            rgba[..., 3] = (a * 255).astype(np.uint8)
            picture = QImage(rgba.data, cols, rows, cols * 4, QImage.Format.Format_RGBA8888_Premultiplied).copy()
            image = QPixmap.fromImage(picture)
            image.setDevicePixelRatio(ratio)
        cache[key] = image
        while len(cache) > 12:                   # помним волны последних клипов и масштабов
            cache.pop(next(iter(cache)))
        if whole:
            left = x0 - rect.left()                          # видимый кусок всей волны
            p.drawPixmap(QRectF(x0, rect.top(), x1 - x0, height),
                         image, QRectF(left * ratio, 0, (x1 - x0) * ratio, height * ratio))
        else:
            p.drawPixmap(QPointF(x0, rect.top()), image)

    def _static_key(self, w: int, h: int, ratio: float) -> tuple:
        """Всё, от чего зависит неподвижная часть таймлайна: клипы, дорожки, масштаб, прокрутка, выделение, кадры и волны."""
        tracks = []
        for track in self.project.tracks:
            clips = []
            for c in track.clips:
                extra = None
                if track.kind == "video":
                    entry = self.thumbs.get(c.path)
                    extra = (c.src_in, id(entry), sum(1 for im in entry["images"] if im is not None)) if entry else c.src_in
                elif track.kind == "audio":
                    peaks = self.cache.peaks(c.path) if self.cache else None
                    extra = (c.src_in, 0 if peaks is None else len(peaks))
                elif track.kind in ("masks", "subs", "images"):
                    extra = tuple(map(_KEY_T, c.keys)) if c.keys else None    # без Python-цикла: ключей бывают тысячи
                clips.append((c.id, c.start, c.duration, c.name, extra, getattr(c, "off", False), getattr(c, "group", "")))
            tracks.append((track.name, track.kind, track.hidden, track.locked, track.height, tuple(clips)))
        # выделение сюда не входит: выбранные клипы дорисовываются поверх готовой картинки (см. _paint)
        return (w, h, ratio, self.pps, self.scroll, self.vscroll, self.selected_marker,
                tuple(self.project.markers), self._corner, tuple(self.cache_ranges), tuple(tracks),
                self.project.range.get("in"), self.project.range.get("out"))

    def showEvent(self, e) -> None:
        super().showEvent(e)
        # Таймлайн закрашивает себя целиком. Без этой отметки Qt перед каждой его перерисовкой заново закрашивал
        # под ним всё окно, слой за слоем, — на большом мониторе это и было главным тормозом.
        self.setAttribute(Qt.WidgetAttribute.WA_OpaquePaintEvent, True)

    def paintEvent(self, e) -> None:
        # На время отрисовки запоминаем высоты и верх каждой дорожки: их спрашивают тысячи раз (по разу на клип).
        self._frame_geom = None
        heights = self.heights()
        tops, y = [], RULER_H
        for h in heights:
            tops.append(y)
            y += h
        tops.append(y)
        self._frame_geom = (heights, tops)
        try:
            self._paint(e)
        finally:
            self._frame_geom = None

    def _paint(self, event) -> None:
        # Неподвижная часть (клипы, кадры, волны, линейка, названия) рисуется в картинку и переиспользуется.
        # Курсор времени при проигрывании и мышь над таймлайном перерисовывают только лёгкие линии поверх неё.
        w, h = self.width(), self.height()
        ratio = self.devicePixelRatioF()
        key = self._static_key(w, h, ratio)
        fresh = key != getattr(self, "_base_for", None) or getattr(self, "_base", None) is None
        if fresh:
            self._notice_clips()
            # размер — с округлением вверх: при масштабе Windows 125 % или 150 % int() отрезал последнюю строку
            # и столбец точек, картинка не накрывала край таймлайна, и там оставались следы линии курсора
            pixmap = QPixmap(max(1, math.ceil(w * ratio)), max(1, math.ceil(h * ratio)))
            pixmap.setDevicePixelRatio(ratio)
            painter = QPainter(pixmap)
            painter.setFont(self.font())
            self._paint_static(painter, w, h)
            painter.end()
            self._base, self._base_for = pixmap, key
        # Выделение — отдельным слоем: щелчок по клипу не перерисовывает весь таймлайн, а копирует готовую картинку
        # и дорисовывает на ней только выбранные клипы. На широком мониторе это в разы быстрее.
        chosen = (tuple(self.group()), self.selected_key)
        if fresh or chosen != getattr(self, "_static_for", None) or getattr(self, "_static", None) is None:
            if not chosen[0] and not chosen[1]:
                self._static = self._base
            else:
                pixmap = self._base.copy()
                pixmap.setDevicePixelRatio(ratio)
                painter = QPainter(pixmap)
                painter.setFont(self.font())
                self._paint_selected(painter, w, h)
                painter.end()
                self._static = pixmap
            self._static_for = chosen
            fresh = True
        if fresh and event is not None and event.rect() != self.rect():
            self.update()                        # картинка обновилась, а просили перерисовать полоску — покажем всю
        p = QPainter(self)
        p.fillRect(event.rect() if event is not None else self.rect(), C_BG)     # под картинкой — фон: ничего старого не остаётся
        p.drawPixmap(0, 0, self._static)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setClipRect(HEADER_W, 0, w - HEADER_W, h)
        if self._fx or self._progress:
            self._paint_fx(p, h)
        self._paint_overlay(p, w, h)
        p.setClipping(False)
        if self.x_of(self.playhead) < HEADER_W + 8 or (self._ghost_x is not None and self._ghost_x < HEADER_W + 2):
            self._draw_corner(p)                # линия у самого края не должна залезать на угол с кнопками

    _KINDS = None

    def _draw_clip(self, p: QPainter, ti: int, track, clip, selected: bool, w: int, h: int, fm, key_grid) -> None:
        """Один клип на таймлайне: плашка, кадры или волна, ромбики ключей и подпись."""
        if Timeline._KINDS is None:
            Timeline._KINDS = {"subs": (C_SUB, C_SUB_SEL), "audio": (C_AUDIO, C_AUDIO_SEL), "masks": (C_MASK, C_MASK_SEL),
                               "draw": (C_DRAW, C_DRAW_SEL), "images": (C_IMG, C_IMG_SEL)}
        kinds = Timeline._KINDS
        sel_pen = QPen(QColor("#dfe9ff"), 1.5)
        text_pen = QColor("#f1f4fb")
        rect = self.clip_rect(ti, clip)
        normal, bright = kinds.get(track.kind, (C_CLIP, C_CLIP_SEL))
        # выключенная дорожка и маска, скрытая галочкой, нарисованы бледно
        p.setOpacity(0.35 if track.hidden or getattr(clip, "off", False) else 1.0)
        p.setPen(sel_pen if selected else Qt.PenStyle.NoPen)
        p.setBrush(bright if selected else normal)
        p.drawRoundedRect(rect, 5, 5)
        if getattr(clip, "group", "") and rect.width() > 22:   # соединённые клипы — значок цепочки в углу
            cx, cy = max(rect.left(), float(HEADER_W)) + 9, rect.top() + 7
            p.save()
            p.setPen(QPen(QColor(255, 255, 255, 220), 1.3))
            p.setBrush(Qt.BrushStyle.NoBrush)
            p.drawRoundedRect(QRectF(cx - 5, cy - 2.5, 6, 5), 2.5, 2.5)
            p.drawRoundedRect(QRectF(cx - 1, cy - 2.5, 6, 5), 2.5, 2.5)
            p.restore()
            p.setPen(sel_pen if selected else Qt.PenStyle.NoPen)
            p.setBrush(bright if selected else normal)
        if track.kind == "masks" and rect.width() > 14:
            # все маски одного цвета (как их дорожка); чем закрывает — цветная полоска слева, как точка в списке масок
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor(FILL_COLORS.get(getattr(clip, "fill", ""), "#888888")).lighter(125))
            p.drawRoundedRect(QRectF(rect.left() + 3, rect.top() + 3, 4, rect.height() - 6), 2, 2)
        if track.kind == "video":
            self._draw_thumbs(p, clip, rect, w, bright if selected else normal)
        if track.kind == "audio":
            self._draw_wave(p, clip, rect, w)
            return
        keyed = track.kind in ("masks", "subs", "images") and bool(clip.keys)
        if keyed:                            # ключевые кадры — ромбики на своей полоске внизу клипа
            p.save()
            p.setClipRect(rect.adjusted(0, 0, 0, 0).intersected(QRectF(HEADER_W, 0, w - HEADER_W, h)))
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor(0, 0, 0, 70))
            p.drawRoundedRect(QRectF(rect.left(), rect.bottom() - KEY_STRIP, rect.width(), KEY_STRIP), 5, 5)
            p.drawRect(QRectF(rect.left(), rect.bottom() - KEY_STRIP, rect.width(), KEY_STRIP / 2))
            p.restore()
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor("#ffffff"))
            drawn = -1e9
            chosen = self.selected_key[1] if self.selected_key and self.selected_key[0] == clip.id else None
            ky = rect.bottom() - KEY_STRIP / 2
            left, right = max(rect.left(), float(HEADER_W)) - 6, min(rect.right(), float(w)) + 6
            for key in clip.keys:
                # грубое место ключа — сразу; за краем окна и вплотную к уже нарисованному ключ не считаем точно
                # (у маски после слежения ключ на каждом кадре — тысячи ромбиков сливаются в полосу)
                rough = self.x_of(clip.start + key["t"])
                if key["t"] != chosen and (rough < left or rough - drawn < 5):
                    continue
                if rough > right and key["t"] != chosen:
                    if chosen is None or chosen < key["t"]:
                        break
                    continue
                kx = self.x_of(self.key_ms(clip, key, key_grid))
                if key["t"] == chosen:          # выбранный ключ — крупнее и с обводкой, рисуется всегда
                    p.setBrush(QColor("#ffd24a"))
                    p.setPen(QPen(QColor("#1b1b20"), 1.2))
                    p.drawPolygon(QPolygonF([QPointF(kx, ky - 5), QPointF(kx + 5, ky), QPointF(kx, ky + 5), QPointF(kx - 5, ky)]))
                    p.setPen(Qt.PenStyle.NoPen)
                    p.setBrush(QColor("#ffffff"))
                    continue
                if kx - drawn < 6:              # ключи на каждом кадре (форма от нейросети) сливаются в полосу
                    continue
                drawn = kx
                if rect.left() - 3 <= kx <= rect.right() + 3:
                    p.drawPolygon(QPolygonF([QPointF(kx, ky - 3.5), QPointF(kx + 3.5, ky), QPointF(kx, ky + 3.5), QPointF(kx - 3.5, ky)]))
        text_room = rect.height() - (KEY_STRIP if keyed else 0)
        if rect.width() > 30 and text_room >= fm.height() - 3:   # низкая дорожка: ромбики важнее, подпись — в подсказке
            p.setPen(text_pen)
            text_rect = rect.adjusted(12 if track.kind == "masks" else 8, 0, -6, -(KEY_STRIP if keyed else 0))
            left_visible = max(text_rect.left(), HEADER_W + 6.0)
            text_rect.setLeft(min(left_visible, text_rect.right()))
            name = ("⌖ " if getattr(clip, "attach", None) else "") + clip.name   # прицеплен к трекеру
            p.drawText(text_rect, Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft,
                       fm.elidedText(name, Qt.TextElideMode.ElideRight, int(text_rect.width())))

    def _paint_selected(self, p: QPainter, w: int, h: int) -> None:
        """Выбранные клипы (и клип с выбранным ключом) — поверх готовой картинки таймлайна."""
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setClipRect(HEADER_W, RULER_H + 1, w - HEADER_W, h - RULER_H - 1)      # линейку и названия дорожек не задеваем
        fm = QFontMetrics(p.font())
        from .project import FrameGrid
        key_grid = FrameGrid(self.project.fps)
        ids = set(self.group())
        keyed = self.selected_key[0] if self.selected_key else None
        rects = []
        for ti, track in enumerate(self.project.tracks):
            for clip in track.clips:
                if clip.id not in ids and clip.id != keyed:
                    continue
                if self.x_of(clip.end) < HEADER_W or self.x_of(clip.start) > w:
                    continue
                self._draw_clip(p, ti, track, clip, clip.id in ids, w, h, fm, key_grid)
                rects.append(self.clip_rect(ti, clip))
        p.setOpacity(1.0)
        line = QColor(C_MARKER)
        line.setAlpha(70)
        p.setPen(QPen(line, 1))
        for m in self.project.markers:               # линии меток идут поверх клипов — возвращаем их на перерисованные
            mx = self.x_of(m)
            for rect in rects:
                if rect.left() - 1 <= mx <= rect.right() + 1:
                    p.drawLine(QPointF(mx, rect.top() - 1), QPointF(mx, rect.bottom() + 1))

    def _paint_static(self, p: QPainter, w: int, h: int) -> None:
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.fillRect(QRectF(0, 0, w, h), C_BG)

        for i, (track, th) in enumerate(zip(self.project.tracks, self.heights())):
            y = int(self._ty(i))
            p.fillRect(HEADER_W, y, w - HEADER_W, th, C_TRACK_A if i % 2 == 0 else C_TRACK_B)

        p.setClipRect(HEADER_W, 0, w - HEADER_W, h)
        fm = QFontMetrics(p.font())
        from .project import FrameGrid
        key_grid = FrameGrid(self.project.fps)
        for ti, track in enumerate(self.project.tracks):
            for clip in track.clips:
                if self.x_of(clip.end) < HEADER_W or self.x_of(clip.start) > w:
                    continue                         # клип за краем окна — не считаем и не рисуем
                self._draw_clip(p, ti, track, clip, False, w, h, fm, key_grid)

        p.setOpacity(1.0)
        # линейка
        p.fillRect(HEADER_W, 0, w - HEADER_W, RULER_H, C_HEADER)
        step = next((s for s in RULER_STEPS if s * self.pps >= 96), RULER_STEPS[-1])
        first = int(self.scroll / self.pps / step)
        p.setPen(C_DIM)
        k = first
        while True:
            sec = k * step
            x = self.x_of(sec * 1000.0)
            if x > w:
                break
            if x >= HEADER_W - 1:
                p.drawLine(QPointF(x, RULER_H - 7), QPointF(x, RULER_H))
                p.drawText(QPointF(x + 4, RULER_H - 9), fmt_time(int(round(sec * 1000)), tenths=False, millis=step < 1))
            k += 1
        p.setPen(C_LINE)
        p.drawLine(HEADER_W, RULER_H, w, RULER_H)

        # отрезок для рендера (I и O): светлая полоса на линейке и лёгкая подсветка дорожек, скобки по краям
        rng = self.project.range
        if rng.get("in") is not None or rng.get("out") is not None:
            a = rng["in"] if rng.get("in") is not None else 0
            b = rng["out"] if rng.get("out") is not None else max(self.project.duration, a)
            xa, xb = self.x_of(a), self.x_of(b)
            if xb > HEADER_W and xa < w:
                band = QColor(C_RANGE)
                band.setAlpha(60)
                p.fillRect(QRectF(xa, 0, xb - xa, RULER_H), band)
                band.setAlpha(14)
                p.fillRect(QRectF(xa, RULER_H, xb - xa, h - RULER_H), band)
                p.setPen(QPen(C_RANGE, 2))
                for x, sgn, given in ((xa, 1, rng.get("in") is not None), (xb, -1, rng.get("out") is not None)):
                    if given:
                        p.drawLine(QPointF(x, 2), QPointF(x, RULER_H))
                        p.drawLine(QPointF(x, 2), QPointF(x + 5 * sgn, 2))
                        p.drawLine(QPointF(x, RULER_H), QPointF(x + 5 * sgn, RULER_H))
                        line = QColor(C_RANGE)
                        line.setAlpha(90)
                        p.setPen(QPen(line, 1))
                        p.drawLine(QPointF(x, RULER_H), QPointF(x, h))
                        p.setPen(QPen(C_RANGE, 2))

        # маркеры
        for m in self.project.markers:
            mx = self.x_of(m)
            if HEADER_W - MARKER_PX <= mx <= w + MARKER_PX:
                line = QColor(C_MARKER)
                line.setAlpha(70)
                p.setPen(QPen(line, 1))
                p.drawLine(QPointF(mx, RULER_H), QPointF(mx, h))
                p.setPen(QPen(QColor("#ffffff"), 1.5) if m == self.selected_marker else Qt.PenStyle.NoPen)
                p.setBrush(C_MARKER)
                p.drawPolygon(QPolygonF([QPointF(mx - 5, RULER_H - 14), QPointF(mx + 5, RULER_H - 14),
                                         QPointF(mx + 5, RULER_H - 6), QPointF(mx, RULER_H), QPointF(mx - 5, RULER_H - 6)]))

        p.setClipping(False)
        self._paint_headers(p, w, h, fm)

    def _paint_overlay(self, p: QPainter, w: int, h: int) -> None:
        """То, что меняется постоянно: курсор времени, линии под мышью, рамка выделения."""
        if self._drag and self._drag.get("copy") and self._drag.get("dirty"):
            # Ctrl + перетаскивание: на прежнем месте пунктиром — там останется оригинал
            p.save()
            p.setPen(QPen(QColor(255, 255, 255, 170), 1.2, Qt.PenStyle.DashLine))
            p.setBrush(QColor(255, 255, 255, 25))
            for cid, (track0, start0) in self._drag.get("origin", {}).items():
                found = self.project.find(cid)
                if not found or track0 not in self.project.tracks:
                    continue
                ti0 = self.project.tracks.index(track0)
                th = self.track_h(ti0)
                pad = 5 if th >= 40 else max(2, th // 8)
                x0 = self.x_of(start0)
                p.drawRoundedRect(QRectF(x0, self._ty(ti0) + pad, max(2.0, found[1].duration / 1000.0 * self.pps), th - pad * 2), 5, 5)
            p.restore()
        if self._drag and self._drag.get("mode") == "move" and self._drag.get("slot") is not None and self._drag.get("dirty"):
            edges = self._track_edges()                   # клип тянут на дорожку другого вида: тут встанет его дорожка
            ly = max(RULER_H, edges[min(self._drag["slot"], len(edges) - 1)])
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor("#4a8cff"))
            p.drawRoundedRect(QRectF(HEADER_W, ly - 2, w - HEADER_W, 4), 2, 2)
        if self._drag and self._drag.get("new_track"):     # синяя линия там, где появится новая дорожка
            ids = list(self._drag["starts"]) if self._drag["mode"] == "move_group" else [self._drag["id"]]
            kinds = set()
            for cid in ids:
                found = self.project.find(cid)
                if found:
                    kinds.add(self.project.tracks[found[0]].kind)
            heights = self.heights()
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor("#4a8cff"))
            for kind in kinds:
                tracks = self.project.tracks
                at = {"subs": 0,
                      "images": next((i for i, t in enumerate(tracks) if t.kind != "subs"), len(tracks)),
                      "draw": next((i for i, t in enumerate(tracks) if t.kind not in ("subs", "images")), len(tracks)),
                      "masks": next((i for i, t in enumerate(tracks) if t.kind not in ("subs", "images", "draw")), len(tracks)),
                      "audio": next((i for i, t in enumerate(tracks) if t.kind == "audio"), len(tracks))}.get(
                    kind, next((i for i, t in enumerate(tracks) if t.kind == "video"), len(tracks)))
                ly = max(RULER_H, RULER_H - self.vscroll + sum(heights[:at]))
                p.drawRoundedRect(QRectF(HEADER_W, ly - 2, w - HEADER_W, 4), 2, 2)
        # линия разреза под мышью
        if self.tool == "razor" and self._hover_x is not None:
            p.setPen(QPen(QColor("#ffd166"), 1, Qt.PenStyle.DashLine))
            p.drawLine(self._hover_x, RULER_H, self._hover_x, h)

        # дорожку тащат за название: линия показывает, куда она встанет
        if self._drag and self._drag.get("mode") == "track" and self._drag.get("dirty"):
            edges = self._track_edges()
            ly = max(RULER_H, edges[self._drag["slot"]])
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor(91, 139, 224, 60))
            src = self._drag["ti"]
            p.drawRect(QRectF(0, max(RULER_H, edges[src]), w, edges[src + 1] - max(RULER_H, edges[src])))
            p.setBrush(QColor("#5b8be0"))
            p.drawRoundedRect(QRectF(0, ly - 2, w, 4), 2, 2)

        # рамка выделения
        if self._band is not None:
            p.setPen(QPen(QColor("#8fb4ff"), 1))
            p.setBrush(QColor(91, 139, 224, 45))
            p.drawRect(self._band)

        # призрачный курсор под мышью
        if self._ghost_x is not None:
            p.setPen(QPen(QColor(255, 255, 255, 110), 1))
            p.drawLine(QPointF(self._ghost_x, 0), QPointF(self._ghost_x, h))

        if self._snap_line is not None and self._drag:
            sx = self.x_of(self._snap_line)
            p.setPen(QPen(QColor("#ffd84d"), 1.5))
            p.drawLine(QPointF(sx, RULER_H), QPointF(sx, h))
        # курсор воспроизведения; во время просмотра красный стоит, откуда начали, а бежит светлая линия
        if self.anchor is not None:
            lx = self.x_of(self.playhead)
            if lx >= HEADER_W - 1:
                p.setPen(QPen(QColor(255, 255, 255, 220), 1.5))
                p.drawLine(QPointF(lx, 0), QPointF(lx, h))
        px = self.x_of(self.playhead if self.anchor is None else self.anchor)
        if px >= HEADER_W - 1:
            p.setPen(QPen(C_PLAYHEAD, 1.5))
            p.drawLine(QPointF(px, 0), QPointF(px, h))
            p.setBrush(C_PLAYHEAD)
            p.setPen(Qt.PenStyle.NoPen)
            p.drawPolygon(QPolygonF([QPointF(px - 6, 0), QPointF(px + 6, 0), QPointF(px, 10)]))

    def _paint_headers(self, p: QPainter, w: int, h: int, fm: QFontMetrics) -> None:
        # названия дорожек
        p.fillRect(0, 0, HEADER_W, h, C_HEADER)
        p.setClipRect(0, RULER_H, w, h - RULER_H)          # при прокрутке названия не залезают на линейку
        for i, (track, th) in enumerate(zip(self.project.tracks, self.heights())):
            y = int(self._ty(i))
            dot = {"subs": C_SUB_SEL, "audio": C_AUDIO_SEL, "masks": C_MASK_SEL, "draw": C_DRAW_SEL,
                   "images": C_IMG_SEL}.get(track.kind, C_CLIP_SEL)
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(C_DIM if track.hidden else dot)        # метка цвета: чьи клипы лежат на дорожке
            p.drawRoundedRect(QRectF(11, y + th / 2 - 3.5, 7, 7), 2, 2)
            p.setPen(C_DIM if track.hidden else C_TEXT)
            p.drawText(QRectF(26, y, HEADER_W - 74, th), Qt.AlignmentFlag.AlignVCenter,
                       fm.elidedText(track.name, Qt.TextElideMode.ElideRight, HEADER_W - 74))
            if th >= 18:
                self._draw_track_buttons(p, track, y, th)
            p.setPen(C_LINE)
            p.drawLine(0, y + th, w, y + th)
            if track.height:                     # растянута вручную: маленькая метка у края (двойной щелчок — сбросить)
                p.setPen(QPen(QColor("#5c5c66"), 1))
                p.drawLine(QPointF(HEADER_W / 2 - 6, y + th - 2.5), QPointF(HEADER_W / 2 + 6, y + th - 2.5))
        p.setClipping(False)
        p.setPen(C_LINE)
        p.drawLine(HEADER_W, 0, HEADER_W, h)
        self._draw_corner(p)
        # полоска фонового рендера по верхнему краю линейки: зелёное — кусок готов, жёлтое — рендерится сейчас
        colours = {"ready": QColor("#3fae6a"), "now": QColor("#e8c547")}
        p.setClipRect(HEADER_W, 0, w - HEADER_W, 3)
        for a, b, state in self.cache_ranges:
            if state in colours:
                x0, x1 = self.x_of(a), self.x_of(b)
                if x1 > HEADER_W and x0 < w:
                    p.fillRect(QRectF(x0, 0, max(1.0, x1 - x0 - 1), 2), colours[state])
        p.setClipping(False)

    def set_cache_ranges(self, ranges: list[tuple[int, int, str]]) -> None:
        if ranges != self.cache_ranges:
            self.cache_ranges = ranges
            self.update()

    def _draw_corner(self, p: QPainter) -> None:
        """Угол над названиями дорожек: управление самим таймлайном."""
        cy = RULER_H / 2
        for key, rect in (("add", QRectF(4, 3, 86, RULER_H - 6)), ("fit", QRectF(HEADER_W - 28, 3, 24, RULER_H - 6))):
            if self._corner == key:
                p.setPen(Qt.PenStyle.NoPen)
                p.setBrush(QColor("#2a2a31"))
                p.drawRoundedRect(rect, 5, 5)
        hot = QColor("#ffffff")
        colour = hot if self._corner == "add" else QColor("#9fb4dd")
        p.setPen(QPen(colour, 1.5, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(15, cy - 4.5), QPointF(15, cy + 4.5))
        p.drawLine(QPointF(10.5, cy), QPointF(19.5, cy))
        font = QFont(p.font())
        small = QFont(font)
        small.setPointSizeF(max(7.0, font.pointSizeF() - 1))
        p.setFont(small)
        p.setPen(hot if self._corner == "add" else QColor("#a6a6b2"))
        p.drawText(QRectF(26, 0, 64, RULER_H), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft, "Дорожка")
        p.setFont(font)
        x = HEADER_W - 16
        p.setPen(QPen(hot if self._corner == "fit" else QColor("#a6a6b2"), 1.4, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
        p.drawLine(QPointF(x - 7, cy - 5), QPointF(x - 7, cy + 5))
        p.drawLine(QPointF(x + 7, cy - 5), QPointF(x + 7, cy + 5))
        p.drawLine(QPointF(x - 4, cy), QPointF(x + 4, cy))
        p.drawPolyline(QPolygonF([QPointF(x - 2, cy - 2.5), QPointF(x - 4.5, cy), QPointF(x - 2, cy + 2.5)]))
        p.drawPolyline(QPolygonF([QPointF(x + 2, cy - 2.5), QPointF(x + 4.5, cy), QPointF(x + 2, cy + 2.5)]))


class TimelinePanel(QWidget):
    """Таймлайн с полосой прокрутки."""

    def __init__(self, project: Project, cache: AudioCache | None = None) -> None:
        super().__init__()
        self.timeline = Timeline(project, cache)
        self.bar = QScrollBar(Qt.Orientation.Horizontal)
        self.vbar = QScrollBar(Qt.Orientation.Vertical)        # появляется, когда дорожек больше, чем помещается
        lay = QGridLayout(self)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.setSpacing(0)
        lay.addWidget(self.timeline, 0, 0)
        lay.addWidget(self.vbar, 0, 1)
        lay.addWidget(self.bar, 1, 0)
        lay.setRowStretch(0, 1)
        lay.setColumnStretch(0, 1)
        self.vbar.valueChanged.connect(lambda v: self.timeline.set_vscroll(float(v)))
        self.bar.valueChanged.connect(lambda v: (self.timeline.stop_smooth(), self.timeline.set_scroll(float(v))))
        self.timeline.viewChanged.connect(self.sync_bar)
        self.timeline.changed.connect(self.sync_bar)

    def sync_bar(self) -> None:
        tl = self.timeline
        self.bar.blockSignals(True)
        self.bar.setRange(0, int(tl.max_scroll()))
        self.bar.setPageStep(max(10, tl.width() - HEADER_W))
        self.bar.setValue(int(tl.scroll))
        self.bar.blockSignals(False)
        self.vbar.blockSignals(True)
        self.vbar.setRange(0, int(tl.max_vscroll()))
        self.vbar.setPageStep(max(10, tl.height() - RULER_H))
        self.vbar.setSingleStep(TRACK_H)
        self.vbar.setValue(int(tl.vscroll))
        self.vbar.blockSignals(False)
        self.vbar.setVisible(tl.max_vscroll() > 0)

    def resizeEvent(self, e) -> None:
        super().resizeEvent(e)
        self.sync_bar()
