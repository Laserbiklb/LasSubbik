"""Окно просмотра и воспроизведение таймлайна."""
from __future__ import annotations

import math
from PySide6.QtCore import QElapsedTimer, QEvent, QObject, QPointF, QRectF, QSizeF, Qt, QTimer, QUrl, Signal
from PySide6.QtGui import QColor, QPainter, QPen, QPolygonF
from PySide6.QtMultimedia import QMediaPlayer
from PySide6.QtMultimediaWidgets import QGraphicsVideoItem
from PySide6.QtWidgets import QFrame, QGraphicsScene, QGraphicsView

from .audio import AudioCache, AudioEngine
from .project import Clip, Project
from .proxy import view_path
from .subtitles import draw_strokes


class PlayerView(QGraphicsView):
    """Видео лежит на графической сцене, поверх него — маски, субтитры и водяной знак."""

    maskDrawn = Signal(str, list, list)     # форма, рамка [cx, cy, w, h] в долях кадра, точки контура в долях рамки
    drawCancelled = Signal()
    strokeDrawn = Signal(list)              # штрих пера: точки [x, y, нажим] в долях кадра
    eraseBegin = Signal()                   # ластик (draw_tool == "eraser"): нажали, провели по точке, отпустили
    erasePoint = Signal(float, float)
    eraseEnd = Signal()
    contextRequested = Signal(object, object)   # правая кнопка мыши: место на экране и на кадре
    zoomChanged = Signal(float)             # приближение картинки (1 — весь кадр)
    emptyClicked = Signal()                 # щелчок по пустому месту кадра: не по субтитру, маске или рисунку

    def __init__(self) -> None:
        super().__init__()
        self.draw_tool: str | None = None    # "rect", "ellipse" или "poly", пока рисуется новая маска
        self._draw_from: QPointF | None = None
        self._draw_to: QPointF | None = None
        self._poly: list[QPointF] = []
        self.pen_color, self.pen_size = "#101010", 10.0      # перо рисунка от руки (draw_tool == "pen")
        self._stroke: list[list[float]] = []
        self._stroking = False
        self.zoom_level = 1.0
        self.guides: list[tuple[str, float]] = []     # линии-подсказки при перетаскивании: ("v", x) или ("h", y) в пикселях кадра
        self._pan: QPointF | None = None
        self.eraser_size = 20.0              # радиус ластика в единицах кадра 1080
        self._erasing = False
        self._hover: QPointF | None = None
        self.setMouseTracking(True)
        self.setScene(QGraphicsScene(self))
        self.setBackgroundBrush(QColor("#0d0d10"))
        self.setFrameShape(QFrame.Shape.NoFrame)
        self.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.setVerticalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        self.setMinimumHeight(200)
        self.video_item = QGraphicsVideoItem()
        self.scene().addItem(self.video_item)
        self.hint = ""
        self.set_frame_size(1920, 1080)

    def set_frame_size(self, w: int, h: int) -> None:
        self.video_item.setSize(QSizeF(w, h))
        self.scene().setSceneRect(QRectF(0, 0, w, h))
        self._fit()

    def set_hint(self, text: str) -> None:
        self.hint = text
        self.viewport().update()

    def _fit(self) -> None:
        self.fitInView(self.scene().sceneRect(), Qt.AspectRatioMode.KeepAspectRatio)
        if self.zoom_level > 1.0:
            self.scale(self.zoom_level, self.zoom_level)

    def wheelEvent(self, e) -> None:
        """Ctrl + колёсико приближает картинку к месту под мышью. В приближенном виде колёсико двигает её
        вверх-вниз, с Shift — влево-вправо; ещё картинку можно таскать средней кнопкой мыши."""
        delta = e.angleDelta().y() or e.angleDelta().x()
        if not delta:
            return
        bars = self.horizontalScrollBar(), self.verticalScrollBar()
        if e.modifiers() & Qt.KeyboardModifier.ControlModifier:
            level = max(1.0, min(12.0, self.zoom_level * 1.2 ** (delta / 120.0)))
            if level < 1.05:
                level = 1.0
            if level != self.zoom_level:
                pos = e.position().toPoint()
                anchor = self.mapToScene(pos)
                self.zoom_level = level
                self._fit()
                shift = self.mapFromScene(anchor) - pos           # точка под мышью остаётся под мышью
                bars[0].setValue(bars[0].value() + shift.x())
                bars[1].setValue(bars[1].value() + shift.y())
                self.zoomChanged.emit(level)
        elif self.zoom_level > 1.0:
            bar = bars[0] if e.modifiers() & Qt.KeyboardModifier.ShiftModifier else bars[1]
            bar.setValue(bar.value() - int(delta / 120.0 * 80))
        e.accept()

    def resizeEvent(self, e) -> None:
        super().resizeEvent(e)
        self._fit()

    # ---------- рисунок от руки ----------
    def _pen_point(self, view_pos: QPointF, pressure: float) -> None:
        x, y = self._norm(self.mapToScene(view_pos.toPoint()))
        if not self._stroke or abs(self._stroke[-1][0] - x) + abs(self._stroke[-1][1] - y) > 0.0008:
            self._stroke.append([round(x, 5), round(y, 5), round(max(0.0, min(1.0, pressure)), 3)])
            self.viewport().update()

    def _pen_begin(self, view_pos: QPointF, pressure: float) -> None:
        self._stroke, self._stroking = [], True
        self._pen_point(view_pos, pressure)

    def _pen_end(self) -> None:
        stroke, self._stroke, self._stroking = self._stroke, [], False
        self.viewport().update()
        if stroke:
            self.strokeDrawn.emit(stroke)

    def tabletEvent(self, e) -> None:
        """Графический планшет: то же перо, но с настоящим нажимом."""
        if self.draw_tool != "pen":
            e.ignore()                        # пусть планшет работает как обычная мышь
            return
        kind = e.type()
        if kind == QEvent.Type.TabletPress:
            self._pen_begin(e.position(), e.pressure())
        elif kind == QEvent.Type.TabletMove and self._stroking:
            self._pen_point(e.position(), e.pressure())
        elif kind == QEvent.Type.TabletRelease and self._stroking:
            self._pen_end()
        e.accept()

    def set_guides(self, guides: list[tuple[str, float]]) -> None:
        if guides != self.guides:
            self.guides = guides
            self.viewport().update()

    def contextMenuEvent(self, e) -> None:
        if not self.draw_tool:
            self.contextRequested.emit(e.globalPos(), self.mapToScene(e.pos()))

    def drawForeground(self, painter: QPainter, rect) -> None:
        if self.guides:                          # объект встал по центру кадра — показываем линию
            scene = self.scene().sceneRect()
            painter.setPen(QPen(QColor("#ff5fa2"), 0))
            for kind, value in self.guides:
                if kind == "v":
                    painter.drawLine(QPointF(value, scene.top()), QPointF(value, scene.bottom()))
                else:
                    painter.drawLine(QPointF(scene.left(), value), QPointF(scene.right(), value))
        if self.draw_tool == "eraser" and self._hover is not None:      # кружок показывает, что сотрёт ластик
            radius = self.eraser_size * self.scene().sceneRect().height() / 1080.0
            painter.setRenderHint(QPainter.RenderHint.Antialiasing)
            painter.setBrush(QColor(255, 255, 255, 60))
            painter.setPen(QPen(QColor(0, 0, 0, 200), 0))
            painter.drawEllipse(self._hover, radius, radius)
        if self._stroke:
            scene = self.scene().sceneRect()
            draw_strokes(painter, [{"color": self.pen_color, "size": self.pen_size, "points": self._stroke}], scene.width(), scene.height())
        if self.draw_tool and (self._draw_from is not None or self._poly):
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing)
            width = self.sceneRect().height() / 400.0
            painter.setPen(QPen(QColor("#ffb347"), width, Qt.PenStyle.DashLine))
            painter.setBrush(QColor(255, 179, 71, 40))
            if self.draw_tool == "poly":
                points = self._poly + ([self._draw_to] if self._draw_to is not None else [])
                painter.drawPolyline(QPolygonF(points))
                painter.setBrush(QColor("#ffffff"))
                for pt in self._poly:
                    painter.drawEllipse(pt, width * 2.5, width * 2.5)
            else:
                shape = QRectF(self._draw_from, self._draw_to).normalized()
                painter.drawEllipse(shape) if self.draw_tool == "ellipse" else painter.drawRect(shape)
            painter.restore()
        if not self.hint:
            return
        painter.resetTransform()
        painter.setPen(QColor("#7d7d86"))
        font = painter.font()
        font.setPointSize(12)
        painter.setFont(font)
        painter.drawText(self.viewport().rect(), Qt.AlignmentFlag.AlignCenter, self.hint)

    def start_drawing(self, tool: str | None) -> None:
        self.draw_tool = tool
        self._erasing, self._hover = False, None
        self._draw_from = self._draw_to = None
        self._poly = []
        self.viewport().setCursor(Qt.CursorShape.CrossCursor if tool else Qt.CursorShape.ArrowCursor)
        if tool:
            self.setFocus()
        self.viewport().update()

    def _norm(self, p: QPointF) -> tuple[float, float]:
        rect = self.scene().sceneRect()
        return p.x() / rect.width(), p.y() / rect.height()

    def _finish_poly(self) -> None:
        pts = [self._norm(p) for p in self._poly]
        self.start_drawing(None)
        if len(pts) < 3:
            self.drawCancelled.emit()
            return
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        w, h = max(0.005, max(xs) - min(xs)), max(0.005, max(ys) - min(ys))
        box = [min(xs) + w / 2, min(ys) + h / 2, w, h]
        self.maskDrawn.emit("poly", box, [[(x - min(xs)) / w, (y - min(ys)) / h] for x, y in pts])

    def mousePressEvent(self, e) -> None:
        if e.button() == Qt.MouseButton.MiddleButton and self.zoom_level > 1.0:
            self._pan = e.position()
            self.viewport().setCursor(Qt.CursorShape.ClosedHandCursor)
            return
        if self.draw_tool == "eraser" and e.button() == Qt.MouseButton.LeftButton:
            self._erasing = True
            self.eraseBegin.emit()
            self.erasePoint.emit(*self._norm(self.mapToScene(e.position().toPoint())))
            return
        if self.draw_tool == "pen" and e.button() == Qt.MouseButton.LeftButton:
            self._pen_begin(e.position(), 1.0)          # у мыши нажима нет — линия полной толщины
            return
        if not self.draw_tool or e.button() != Qt.MouseButton.LeftButton:
            if self.draw_tool and e.button() == Qt.MouseButton.RightButton:
                self.start_drawing(None)
                self.drawCancelled.emit()
                return
            hit = self.itemAt(e.position().toPoint())
            if not self.draw_tool and e.button() == Qt.MouseButton.LeftButton and (hit is None or hit is self.video_item):
                self.setFocus()
                self.emptyClicked.emit()
            super().mousePressEvent(e)
            return
        pos = self.mapToScene(e.position().toPoint())
        if self.draw_tool == "poly":
            close = self.sceneRect().height() * 0.02
            if len(self._poly) >= 3 and (pos - self._poly[0]).manhattanLength() <= close * 2:
                self._finish_poly()                 # щелчок по первой точке замыкает контур
            else:
                self._poly.append(pos)
                self._draw_to = pos
                self.viewport().update()
        else:
            self._draw_from = self._draw_to = pos

    def mouseMoveEvent(self, e) -> None:
        if self._pan is not None:
            move = e.position() - self._pan
            self._pan = e.position()
            self.horizontalScrollBar().setValue(self.horizontalScrollBar().value() - int(move.x()))
            self.verticalScrollBar().setValue(self.verticalScrollBar().value() - int(move.y()))
            return
        if self.draw_tool == "eraser":
            self._hover = self.mapToScene(e.position().toPoint())
            if self._erasing:
                self.erasePoint.emit(*self._norm(self._hover))
            self.viewport().update()
            return
        if self.draw_tool == "pen":
            if self._stroking:
                self._pen_point(e.position(), 1.0)
            return
        if not self.draw_tool:
            super().mouseMoveEvent(e)
            return
        if self._draw_from is not None or self._poly:
            self._draw_to = self.mapToScene(e.position().toPoint())
            self.viewport().update()

    def mouseReleaseEvent(self, e) -> None:
        if self._pan is not None and e.button() == Qt.MouseButton.MiddleButton:
            self._pan = None
            self.viewport().setCursor(Qt.CursorShape.CrossCursor if self.draw_tool else Qt.CursorShape.ArrowCursor)
            return
        if self.draw_tool == "eraser":
            if self._erasing and e.button() == Qt.MouseButton.LeftButton:
                self._erasing = False
                self.eraseEnd.emit()
            return
        if self.draw_tool == "pen":
            if self._stroking and e.button() == Qt.MouseButton.LeftButton:
                self._pen_end()
            return
        if not self.draw_tool or self.draw_tool == "poly":
            super().mouseReleaseEvent(e)
            return
        if self._draw_from is None or e.button() != Qt.MouseButton.LeftButton:
            return
        a, b = self._norm(self._draw_from), self._norm(self.mapToScene(e.position().toPoint()))
        tool = self.draw_tool
        self.start_drawing(None)
        w, h = abs(a[0] - b[0]), abs(a[1] - b[1])
        if w < 0.01 or h < 0.01:                    # случайный щелчок без протяжки
            self.drawCancelled.emit()
            return
        self.maskDrawn.emit(tool, [(a[0] + b[0]) / 2, (a[1] + b[1]) / 2, w, h], [])

    def mouseDoubleClickEvent(self, e) -> None:
        if self.draw_tool == "poly":
            self._finish_poly()
        else:
            super().mouseDoubleClickEvent(e)

    def keyPressEvent(self, e) -> None:
        if self.draw_tool and e.key() == Qt.Key.Key_Escape:
            self.start_drawing(None)
            self.drawCancelled.emit()
        elif self.draw_tool == "poly" and e.key() in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
            self._finish_poly()
        else:
            super().keyPressEvent(e)


class Transport(QObject):
    """Ведёт время таймлайна: переключает клипы, проходит пустые промежутки, стыкует дорожки."""

    timeChanged = Signal(int)
    frameTimeChanged = Signal(int)      # какое время сейчас показано в окне просмотра (с учётом просмотра под мышью)
    playingChanged = Signal(bool)
    error = Signal(str)

    def __init__(self, project: Project, view: PlayerView, cache: AudioCache) -> None:
        super().__init__(view)
        self.project = project
        # звук играет свой движок из звуковых дорожек; встроенный плеер показывает только картинку
        self.engine = AudioEngine(project, cache, lambda: self.t, self)
        self.view = view
        self.t = 0
        self.hover_t: int | None = None    # просмотр под мышью: кадр показываем, курсор не двигаем
        self.playing = False
        self._clip: Clip | None = None
        self._src: str | None = None
        self._pending: int | None = None   # куда перемотать, когда файл загрузится

        self.player = QMediaPlayer(self)
        self.player.setVideoOutput(view.video_item)
        self.player.positionChanged.connect(self._on_position)
        self.player.mediaStatusChanged.connect(self._on_status)
        self.player.errorOccurred.connect(lambda _e, text: self.error.emit(text))

        self._seek_dirty = False
        self._awaiting = False              # перемотка отправлена, кадр ещё не пришёл
        self._await_clock = QElapsedTimer()
        self._seek_timer = QTimer(self)
        self._seek_timer.setInterval(30)
        self._seek_timer.timeout.connect(self._seek_tick)
        view.video_item.videoSink().videoFrameChanged.connect(self._on_frame)

        self._gap_clock = QElapsedTimer()
        self._gap_base = 0
        self._gap_timer = QTimer(self)
        self._gap_timer.setInterval(16)
        self._gap_timer.timeout.connect(self._gap_tick)

    # ---------- управление ----------
    def toggle(self) -> None:
        self.pause() if self.playing else self.play()

    @property
    def shown_t(self) -> int:
        return self.t if self.playing or self.hover_t is None else self.hover_t

    def preview(self, t: int | None) -> None:
        """Показывает кадр под мышью без звука и без сдвига курсора. None возвращает кадр курсора."""
        if self.playing:
            self.hover_t = None
            return
        t = None if t is None else max(0, min(int(t), self.project.duration))
        if t == self.hover_t:
            return
        self.hover_t = t
        self._request_frame()
        self.frameTimeChanged.emit(self.shown_t)

    def play(self) -> None:
        if self.project.is_empty:
            return
        self.hover_t = None
        if self.t >= self.project.duration:
            self.t = 0
        self._set_playing(True)
        self._sync()
        self.engine.start(self.t)
        self.timeChanged.emit(self.t)

    def pause(self) -> None:
        self._set_playing(False)
        self._gap_timer.stop()
        self.player.pause()
        self.engine.stop()

    def frame_time(self, index: int) -> int:
        """Время кадра с номером index в мс — так, чтобы оно гарантированно попадало внутрь этого кадра."""
        return int(math.ceil(max(0, index) * 1000.0 / max(1.0, self.project.fps) - 1e-6))

    def frame_index(self, t: float) -> int:
        return int(math.floor(t * max(1.0, self.project.fps) / 1000.0 + 1e-6))

    def seek(self, t: int, sound: bool = True) -> None:
        t = max(0, min(int(t), self.project.duration))
        if not self.playing:
            # на паузе курсор всегда стоит ровно на кадре: ключи масок и текста, разрезы и маркеры попадают
            # на границы кадров, и движение получается ровным
            t = min(self.frame_time(self.frame_index(t)), self.project.duration)
        self.t = t
        self.hover_t = None
        if self.playing:
            self._sync()
            self.engine.start(self.t)
        else:
            self._request_frame()
        if sound and not self.playing:
            self.engine.scrub(self.t)       # при перемотке слышен короткий отрывок звука
        self.timeChanged.emit(self.t)

    # Перемотка на паузе. Плееру нужно время, чтобы найти и показать кадр (на 4K — заметное).
    # Если слать ему новые перемотки, пока он занят, они копятся в очередь и картинка «зависает».
    # Поэтому в работе всегда одна перемотка, а следующая уходит, когда пришёл кадр, — сразу на свежую позицию.
    WAIT_FRAME_MS = 450         # дольше не ждём: кадр мог не прийти (например, позиция не изменилась)

    def _request_frame(self) -> None:
        self._seek_dirty = True
        if not self._seek_timer.isActive():
            self._seek_timer.start()
        self._seek_tick()

    def _seek_tick(self) -> None:
        if self.playing:
            self._seek_dirty = self._awaiting = False
            self._seek_timer.stop()
            return
        if self._awaiting and self._await_clock.elapsed() < self.WAIT_FRAME_MS:
            return
        self._awaiting = False
        if not self._seek_dirty:
            self._seek_timer.stop()
            return
        self._seek_dirty = False
        self._sync()
        if self._clip is not None:
            self._awaiting = True
            self._await_clock.restart()

    def _on_frame(self, _frame) -> None:
        if self._awaiting:
            self._awaiting = False
            if self._seek_dirty and not self.playing:
                self._seek_tick()

    def set_volume(self, percent: int) -> None:
        """Громкость прослушивания в программе. На экспорт не влияет."""
        self.engine.set_volume(percent)

    def refresh(self) -> None:
        """Вызывается после любой правки таймлайна."""
        self.t = max(0, min(self.t, self.project.duration))
        self._sync()
        self.timeChanged.emit(self.t)

    # ---------- внутреннее ----------
    def _set_playing(self, value: bool) -> None:
        if self.playing != value:
            self.playing = value
            self.playingChanged.emit(value)

    def _sync(self) -> None:
        """Приводит плеер в соответствие с текущим временем таймлайна."""
        now = self.shown_t
        clip = self.project.top_clip_at(now)
        self._clip = clip
        if clip is None:
            self.player.pause()
            self.view.video_item.setVisible(False)
            if self.playing:
                self._gap_base = self.t
                self._gap_clock.restart()
                self._gap_timer.start()
            return
        self._gap_timer.stop()
        self.view.video_item.setVisible(True)
        src_pos = clip.src_in + (now - clip.start)
        shown = view_path(clip.path)             # для 4K показываем лёгкую копию, если она готова
        if self._src != shown:
            self._src = shown
            self._pending = src_pos
            self.player.setSource(QUrl.fromLocalFile(shown))
        elif self._pending is not None:
            self._pending = src_pos
        else:
            self.player.setPosition(src_pos)
        self.player.play() if self.playing else self.player.pause()

    def _on_status(self, status) -> None:
        S = QMediaPlayer.MediaStatus
        if status in (S.LoadedMedia, S.BufferedMedia) and self._pending is not None:
            pos, self._pending = self._pending, None
            self.player.setPosition(pos)
            self.player.play() if self.playing else self.player.pause()
        elif status == S.EndOfMedia and self.playing and self._clip is not None:
            self.t = self._clip.end
            self._after_boundary()
        elif status == S.InvalidMedia:
            self._pending = None

    def _on_position(self, pos: int) -> None:
        clip = self._clip
        if not self.playing or clip is None or self._pending is not None:
            return
        t = clip.start + (pos - clip.src_in)
        if t >= clip.end:
            self.t = clip.end
            self._after_boundary()
            return
        if t < self.t - 500:  # запоздавшее событие от прошлой перемотки
            return
        self.t = max(self.t, t)
        top = self.project.top_clip_at(self.t)
        if top is None or top.id != clip.id:
            self._sync()
        self.timeChanged.emit(self.t)

    def _after_boundary(self) -> None:
        if self.t >= self.project.duration:
            self.pause()
        else:
            self._sync()
        self.timeChanged.emit(self.t)

    def _gap_tick(self) -> None:
        self.t = self._gap_base + self._gap_clock.elapsed()
        if self.t >= self.project.duration:
            self.t = self.project.duration
            self.pause()
        elif self.project.top_clip_at(self.t) is not None:
            self._sync()
        self.timeChanged.emit(self.t)
