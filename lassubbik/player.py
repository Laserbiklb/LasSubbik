"""Окно просмотра и воспроизведение таймлайна."""
from __future__ import annotations

import math
import time

from PySide6.QtCore import QElapsedTimer, QEvent, QObject, QPointF, QRectF, QSizeF, Qt, QTimer, QUrl, Signal
from PySide6.QtGui import QColor, QImage, QPainter, QPainterPath, QPen, QPolygonF
from PySide6.QtMultimedia import QMediaPlayer
from PySide6.QtMultimediaWidgets import QGraphicsVideoItem
from PySide6.QtWidgets import QFrame, QGraphicsScene, QGraphicsView, QWidget

from .audio import AudioCache, AudioEngine
from .project import Clip, Project
from .proxy import view_path
from .subtitles import draw_strokes, shape_strokes


_FRAME_IMAGE: list = []          # [(кадр видео, его картинка)] — последний переведённый в картинку кадр


def frame_image(frame) -> QImage:
    """Кадр видео картинкой. Один кадр нужен в нескольких местах сразу: окну просмотра, размытию масок, карте
    кадра. Раньше каждое место переводило его само — на ноутбуке с двумя видеокартами кадр каждый раз
    скачивается из памяти видеокарты, и это до 90 мс на каждое место. Теперь кадр переводится один раз."""
    for was, image in _FRAME_IMAGE:
        try:
            if was == frame:
                return image
        except Exception:  # noqa: BLE001
            break
    image = frame.toImage()
    _FRAME_IMAGE[:] = [(frame, image)]
    return image


class VideoItem(QGraphicsVideoItem):
    """Кадр видео на сцене. Обычный QGraphicsVideoItem при каждой перерисовке заново переводит кадр в картинку и
    растягивает её под окно — на большом мониторе с 4K-видео это десятки миллисекунд на любое движение мыши.
    Здесь кадр уменьшается под размер окна один раз и дальше просто копируется, пока не придёт следующий."""

    LIMIT = 20_000_000                  # картинка крупнее (сильное приближение) — рисуем по-старому, без копии

    def __init__(self) -> None:
        super().__init__()
        self._frame = None
        self._shot = None               # кадр в размере окна
        self._shot_key = None
        self.videoSink().videoFrameChanged.connect(self._frame_changed)

    def _frame_changed(self, frame) -> None:
        try:
            same = self._frame is not None and frame == self._frame     # тот же кадр прислали ещё раз (после правки)
        except Exception:
            same = False
        self._frame = frame
        if not same:
            self._shot = None

    def _scaled(self, image: QImage, w: int, h: int) -> QImage:
        if image.width() == w and image.height() == h:
            return image
        try:
            import cv2
            import numpy as np
            if image.format() not in (QImage.Format.Format_RGBX8888, QImage.Format.Format_RGBA8888,
                                      QImage.Format.Format_RGB32, QImage.Format.Format_ARGB32,
                                      QImage.Format.Format_ARGB32_Premultiplied):
                image = image.convertToFormat(QImage.Format.Format_RGB32)
            src = np.frombuffer(image.constBits(), dtype=np.uint8).reshape(image.height(), image.bytesPerLine())
            src = src[:, : image.width() * 4].reshape(image.height(), image.width(), 4)
            # линейное уменьшение — в десять раз быстрее «честного» (INTER_AREA). Чтобы при сильном уменьшении
            # не появлялась рябь, сначала уменьшаем до двойного размера, потом до нужного
            if image.width() > w * 2.2:
                src = cv2.resize(src, (w * 2, h * 2), interpolation=cv2.INTER_LINEAR)
            out = cv2.resize(src, (w, h), interpolation=cv2.INTER_LINEAR)
            out = np.ascontiguousarray(out)
            return QImage(out.data, w, h, w * 4, image.format()).copy()
        except Exception:               # нет OpenCV или необычный кадр — уменьшаем средствами Qt
            return image.scaled(w, h, Qt.AspectRatioMode.IgnoreAspectRatio, Qt.TransformationMode.SmoothTransformation)

    def paint(self, painter: QPainter, option, widget=None) -> None:
        frame = self._frame
        t = painter.transform()
        device = painter.device()
        if frame is None or not frame.isValid() or device is None or t.m12() or t.m21() or t.m11() <= 0 or t.m22() <= 0:
            return super().paint(painter, option, widget)
        ratio = device.devicePixelRatioF()
        area = t.mapRect(self.boundingRect())                   # место кадра в окне
        fw, fh = frame.width(), frame.height()
        if fw < 2 or fh < 2 or area.width() < 2 or area.height() < 2:
            return super().paint(painter, option, widget)
        fit = min(area.width() / fw, area.height() / fh)        # кадр вписывается целиком, с сохранением пропорций
        w, h = max(1, round(fw * fit * ratio)), max(1, round(fh * fit * ratio))
        if w * h > self.LIMIT:
            return super().paint(painter, option, widget)
        if self._shot is None or self._shot_key != (w, h):
            image = frame_image(frame)
            if image.isNull():
                return super().paint(painter, option, widget)
            self._shot, self._shot_key = self._scaled(image, w, h), (w, h)
        shot = self._shot
        shot.setDevicePixelRatio(ratio)
        x = area.x() + (area.width() - w / ratio) / 2
        y = area.y() + (area.height() - h / ratio) / 2
        painter.save()
        painter.resetTransform()                                # картинка уже в точках экрана — кладём как есть
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, False)
        painter.drawImage(QPointF(round(x * ratio) / ratio, round(y * ratio) / ratio), shot)
        painter.restore()


class MiniMap(QWidget):
    """Карта кадра в углу окна просмотра: видна, пока картинка приближена. На ней уменьшенный кадр видео; то, что
    сейчас видно, — в бирюзовой рамке, остальное притемнено. Щелчок или протяжка по карте двигает вид."""

    WIDTH = 132

    def __init__(self, view) -> None:
        super().__init__(view)
        self.view = view
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setToolTip("Что сейчас видно в кадре. Потяните — вид сдвинется.")
        self.thumb: QImage | None = None         # уменьшенный кадр видео (его даёт главное окно)
        self.need_thumb = None                   # главное окно: дать кадр сейчас (карту только что показали)
        self.hide()

    def set_frame(self, image: QImage | None) -> None:
        self.thumb = image
        if self.isVisible():
            self.update()

    def place(self) -> None:
        """Размер по пропорциям кадра, место — правый нижний угол окна просмотра."""
        scene = self.view.scene().sceneRect()
        if self.view.zoom_level <= 1.0 or scene.width() <= 0 or scene.height() <= 0:
            self.hide()
            return
        w = self.WIDTH
        h = max(24, int(round(w * scene.height() / scene.width())))
        if h > 150:                                  # вертикальное видео: карта не выше 150
            w, h = max(24, int(round(150 * scene.width() / scene.height()))), 150
        self.setGeometry(self.view.width() - w - 14, self.view.height() - h - 14, w, h)
        if not self.isVisible() and self.need_thumb is not None:
            self.need_thumb()                    # карта появляется — сразу с кадром, а не после следующего кадра видео
        self.show()
        self.raise_()
        self.update()

    def _seen(self) -> QRectF:
        """Видимая часть кадра в координатах карты."""
        scene = self.view.scene().sceneRect()
        seen = self.view.mapToScene(self.view.viewport().rect()).boundingRect().intersected(scene)
        kx, ky = self.width() / scene.width(), self.height() / scene.height()
        return QRectF((seen.left() - scene.left()) * kx, (seen.top() - scene.top()) * ky, seen.width() * kx, seen.height() * ky)

    def paintEvent(self, _e) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        whole = QRectF(self.rect()).adjusted(0.5, 0.5, -0.5, -0.5)
        seen = self._seen()
        if self.thumb is not None and not self.thumb.isNull():
            frame = QPainterPath()
            frame.addRoundedRect(whole, 3, 3)
            p.save()
            p.setClipPath(frame)
            p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
            p.drawImage(whole, self.thumb)
            outside = QPainterPath()             # то, что за краем окна, — притемнено: видимая часть читается сразу
            outside.addRect(whole)
            inner = QPainterPath()
            inner.addRect(seen)
            p.fillPath(outside.subtracted(inner), QColor(0, 0, 0, 120))
            p.restore()
            p.setBrush(Qt.BrushStyle.NoBrush)
            p.setPen(QPen(QColor(0, 0, 0, 140), 1))
            p.drawRoundedRect(whole, 3, 3)
            p.setPen(QPen(QColor(0, 0, 0, 160), 3))
            p.drawRect(seen.adjusted(0.5, 0.5, -0.5, -0.5))
            p.setPen(QPen(QColor(70, 220, 225), 1.5))
            p.drawRect(seen.adjusted(0.5, 0.5, -0.5, -0.5))
        else:                                    # кадра ещё нет (видео не загружено) — как раньше, схемой
            p.setPen(QPen(QColor(0, 0, 0, 90), 1))
            p.setBrush(QColor(200, 200, 206, 150))
            p.drawRoundedRect(whole, 3, 3)
            p.setPen(QPen(QColor(255, 255, 255, 210), 1))
            p.setBrush(QColor(70, 200, 205, 215))
            p.drawRoundedRect(seen.adjusted(0.5, 0.5, -0.5, -0.5), 2, 2)
        p.end()

    def _go(self, pos) -> None:
        scene = self.view.scene().sceneRect()
        x = scene.left() + max(0.0, min(1.0, pos.x() / max(1, self.width()))) * scene.width()
        y = scene.top() + max(0.0, min(1.0, pos.y() / max(1, self.height()))) * scene.height()
        self.view.centerOn(QPointF(x, y))
        self.update()

    def mousePressEvent(self, e) -> None:
        if e.button() == Qt.MouseButton.LeftButton:
            self._go(e.position())
        e.accept()

    def mouseMoveEvent(self, e) -> None:
        if e.buttons() & Qt.MouseButton.LeftButton:
            self._go(e.position())
        e.accept()

    def mouseReleaseEvent(self, e) -> None:
        e.accept()

    def wheelEvent(self, e) -> None:                 # колёсико над картой приближает, как и над видео с Ctrl
        delta = e.angleDelta().y() or e.angleDelta().x()
        if delta:
            self.view.set_zoom(self.view.zoom_level * 1.2 ** (delta / 120.0))
        e.accept()


class PlayerView(QGraphicsView):
    """Видео лежит на графической сцене, поверх него — маски, субтитры и водяной знак."""

    maskDrawn = Signal(str, list, list)     # форма, рамка [cx, cy, w, h] в долях кадра, точки контура в долях рамки
    drawCancelled = Signal()
    strokeDrawn = Signal(list)              # штрих пера: точки [x, y, нажим] в долях кадра
    shapeDrawn = Signal(list)               # фигура пером: готовые штрихи {"points": …, "fill"?, "sharp"?}
    eraseBegin = Signal()                   # ластик (draw_tool == "eraser"): нажали, провели по точке, отпустили
    erasePoint = Signal(float, float)
    eraseEnd = Signal()
    contextRequested = Signal(object, object)   # правая кнопка мыши: место на экране и на кадре
    zoomChanged = Signal(float)             # приближение картинки (1 — весь кадр)
    emptyClicked = Signal()                 # щелчок по пустому месту кадра: не по субтитру, маске или рисунку
    samPoint = Signal(float, float, bool)   # draw_tool == "sampoints": точка-подсказка (доли кадра, True — «это он»)
    # карандаш и ластик маски (draw_tool "mbrush" / "merase"): "add" или "cut", точки [x, y] в долях кадра,
    # радиус кисти в долях высоты кадра
    maskPainted = Signal(str, list, float)

    def __init__(self) -> None:
        super().__init__()
        self.draw_tool: str | None = None    # "rect", "ellipse" или "poly", пока рисуется новая маска
        self.sam_prompt = None               # ([x0, y0, x1, y1], [[x, y, метка]]) — подсказки «Форме» на этом кадре
        self._flash = None                   # (время, [QPolygonF]) — вспышка мест после отмены
        self._point_born: dict[tuple, float] = {}   # когда появилась каждая точка-подсказка (для «щелчка»)
        self._anim_timer = QTimer(self)
        self._anim_timer.setInterval(16)
        self._anim_timer.timeout.connect(self._anim_tick)
        self._draw_from: QPointF | None = None
        self._draw_to: QPointF | None = None
        self._poly: list[QPointF] = []
        self.pen_color, self.pen_size = "#101010", 10.0      # перо рисунка от руки (draw_tool == "pen")
        self._stroke: list[list[float]] = []
        self._stroking = False
        self.pen_shape, self.pen_fill = "free", False         # фигура пером: rect, ellipse, line, arrow
        self._shape_a: tuple[float, float] | None = None
        self._shape_b: tuple[float, float] | None = None
        self._shape_even = False
        self.zoom_level = 1.0
        self.guides: list[tuple[str, float]] = []     # линии-подсказки при перетаскивании: ("v", x) или ("h", y) в пикселях кадра
        self._pan: QPointF | None = None
        self.eraser_size = 20.0              # радиус ластика в единицах кадра 1080
        self.mask_brush = 20.0               # радиус карандаша и ластика маски в единицах кадра 1080
        self._mstroke: list[QPointF] = []    # штрих маски, пока его рисуют
        self._mop = "add"
        self._mlast: QPointF | None = None   # где кончился прошлый штрих — для Shift+щелчка (ровная линия)
        self._erasing = False
        self._hover: QPointF | None = None
        self.setMouseTracking(True)
        self.setScene(QGraphicsScene(self))
        self.setBackgroundBrush(QColor("#0d0d10"))
        # Окно просмотра закрашивает себя целиком (фон и кадр). С этой отметкой Qt не перекрашивает под ним всё окно
        # перед каждой перерисовкой — на большом мониторе это экономит миллионы точек на кадр.
        self.viewport().setAttribute(Qt.WidgetAttribute.WA_OpaquePaintEvent, True)
        self.setFrameShape(QFrame.Shape.NoFrame)
        self.minimap = MiniMap(self)             # карта кадра в углу: видна, пока картинка приближена
        self.horizontalScrollBar().valueChanged.connect(lambda _v: self.minimap.update())
        self.verticalScrollBar().valueChanged.connect(lambda _v: self.minimap.update())
        self.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.setVerticalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        self.setMinimumHeight(200)
        self.video_item = VideoItem()
        self.scene().addItem(self.video_item)
        self.hint = ""
        self.set_frame_size(1920, 1080)

    def set_frame_size(self, w: int, h: int) -> None:
        """Размер кадра. Если он не поменялся — вид (приближение и место) не трогаем: иначе после каждой правки
        на видео картинка в приближении прыгала бы в центр. Новое разрешение — приближение сбрасывается."""
        rect = QRectF(0, 0, w, h)
        if rect == self.scene().sceneRect() and getattr(self, "_sized", False):
            return
        self._sized = True
        self.video_item.setSize(QSizeF(w, h))
        self.scene().setSceneRect(rect)
        self.zoom_level = 1.0
        self._fit()
        self.minimap.place()
        self.zoomChanged.emit(1.0)

    def reset_zoom(self) -> None:
        """Весь кадр в окне, без приближения (открыли другой проект)."""
        self.set_zoom(1.0)

    ZOOM_MAX = 12.0

    def set_zoom(self, level: float, at=None) -> None:
        """Приближение картинки (1 — весь кадр). at — точка окна, которая остаётся на месте; без неё — середина."""
        level = max(1.0, min(self.ZOOM_MAX, float(level)))
        if level < 1.05:
            level = 1.0
        if level == self.zoom_level:
            return
        pos = at if at is not None else self.viewport().rect().center()
        anchor = self.mapToScene(pos)
        self.zoom_level = level
        self._fit()
        shift = self.mapFromScene(anchor) - pos               # точка под мышью (или середина) остаётся на месте
        bars = self.horizontalScrollBar(), self.verticalScrollBar()
        bars[0].setValue(bars[0].value() + shift.x())
        bars[1].setValue(bars[1].value() + shift.y())
        self.minimap.place()
        self.zoomChanged.emit(level)

    hint_badge = False                   # подсказка поверх видео — на тёмной плашке, иначе её не разглядеть

    def set_hint(self, text: str, badge: bool = False) -> None:
        self.hint = text
        self.hint_badge = badge and bool(text)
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
            self.set_zoom(self.zoom_level * 1.2 ** (delta / 120.0), e.position().toPoint())
        elif self.zoom_level > 1.0:
            bar = bars[0] if e.modifiers() & Qt.KeyboardModifier.ShiftModifier else bars[1]
            bar.setValue(bar.value() - int(delta / 120.0 * 80))
        e.accept()

    def resizeEvent(self, e) -> None:
        # окно видео поменяло размер (например, панель справа стала выше) — что было по центру, остаётся по центру
        old = e.oldSize()
        centre = None
        if self.zoom_level > 1.0 and old.isValid() and old.width() > 0:
            from PySide6.QtCore import QPoint
            frame = self.frameWidth()
            centre = self.mapToScene(QPoint(old.width() // 2 - frame, old.height() // 2 - frame))
        super().resizeEvent(e)
        self._fit()
        if centre is not None:
            self.centerOn(centre)
        self.minimap.place()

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

    def _shape_parts(self) -> list:
        rect = self.scene().sceneRect()
        return shape_strokes(self.pen_shape, self._shape_a, self._shape_b, rect.width() / max(1.0, rect.height()),
                             self.pen_size, self.pen_fill, self._shape_even)

    def tabletEvent(self, e) -> None:
        """Графический планшет: то же перо, но с настоящим нажимом."""
        if self.draw_tool != "pen" or self.pen_shape != "free":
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

    def leaveEvent(self, e) -> None:
        if self.draw_tool in ("mbrush", "merase") and self._hover is not None:
            self._hover = None                  # мышь ушла с видео — кружок кисти не висит
            self.viewport().update()
        super().leaveEvent(e)

    def drawForeground(self, painter: QPainter, rect) -> None:
        if self.guides:                          # объект встал по центру кадра — показываем линию
            scene = self.scene().sceneRect()
            painter.setPen(QPen(QColor("#ff5fa2"), 0))
            for kind, value in self.guides:
                if kind == "v":
                    painter.drawLine(QPointF(value, scene.top()), QPointF(value, scene.bottom()))
                else:
                    painter.drawLine(QPointF(scene.left(), value), QPointF(scene.right(), value))
        if self.draw_tool in ("mbrush", "merase"):                     # кисть маски: кружок и штрих, пока рисуют
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing)
            radius = self.mask_brush * self.scene().sceneRect().height() / 1080.0
            px = 1.0 / max(1e-6, self.transform().m11())
            if len(self._mstroke) >= 1:
                cut = self._mop == "cut"
                tint = QColor(229, 72, 77, 110) if cut else QColor(47, 191, 113, 110)
                pen = QPen(tint, radius * 2)
                pen.setCapStyle(Qt.PenCapStyle.RoundCap)
                pen.setJoinStyle(Qt.PenJoinStyle.RoundJoin)
                painter.setPen(pen)
                if len(self._mstroke) == 1:
                    painter.setPen(Qt.PenStyle.NoPen)
                    painter.setBrush(tint)
                    painter.drawEllipse(self._mstroke[0], radius, radius)
                else:
                    painter.drawPolyline(QPolygonF(self._mstroke))
            if self._hover is not None:
                painter.setBrush(Qt.BrushStyle.NoBrush)
                painter.setPen(QPen(QColor(0, 0, 0, 200), 2.2 * px))
                painter.drawEllipse(self._hover, radius, radius)
                painter.setPen(QPen(QColor(255, 255, 255, 230), 1.1 * px))
                painter.drawEllipse(self._hover, radius, radius)
                if self.draw_tool == "merase":         # у ластика — минус в кружке
                    painter.drawLine(QPointF(self._hover.x() - radius * 0.4, self._hover.y()),
                                     QPointF(self._hover.x() + radius * 0.4, self._hover.y()))
            painter.restore()
        if self.draw_tool == "eraser" and self._hover is not None:      # кружок показывает, что сотрёт ластик
            radius = self.eraser_size * self.scene().sceneRect().height() / 1080.0
            painter.setRenderHint(QPainter.RenderHint.Antialiasing)
            painter.setBrush(QColor(255, 255, 255, 60))
            painter.setPen(QPen(QColor(0, 0, 0, 200), 0))
            painter.drawEllipse(self._hover, radius, radius)
        if self._stroke:
            scene = self.scene().sceneRect()
            draw_strokes(painter, [{"color": self.pen_color, "size": self.pen_size, "points": self._stroke}], scene.width(), scene.height())
        if self._shape_a is not None and self._shape_b is not None:      # фигура, пока её тянут
            scene = self.scene().sceneRect()
            parts = [{"color": self.pen_color, "size": self.pen_size, **part} for part in self._shape_parts()]
            draw_strokes(painter, parts, scene.width(), scene.height())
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
        if self.sam_prompt:                      # подсказки слежению «Форма»: рамка и точки «это он» / «это не он»
            scene = self.scene().sceneRect()
            box, pts = self.sam_prompt
            box = list(box)
            for x, y, lab in pts:                # рамка растёт, чтобы точки «это он» были внутри (как для нейросети)
                if lab:
                    box = [min(box[0], x - 0.03), min(box[1], y - 0.03), max(box[2], x + 0.03), max(box[3], y + 0.03)]
            box = [max(0.0, box[0]), max(0.0, box[1]), min(1.0, box[2]), min(1.0, box[3])]
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing)
            width = scene.height() / 400.0
            painter.setPen(QPen(QColor(255, 255, 255, 150), width, Qt.PenStyle.DotLine))
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.drawRect(QRectF(QPointF(box[0] * scene.width(), box[1] * scene.height()),
                                    QPointF(box[2] * scene.width(), box[3] * scene.height())))
            px = 1.0 / max(1e-6, self.transform().m11())        # один экранный пиксель в единицах кадра
            r0, width = 8 * px, 1.5 * px
            now = time.monotonic()
            seen = {}
            for x, y, lab in pts:
                key = (round(x, 4), round(y, 4), lab)
                born = self._point_born.get(key, now)
                seen[key] = born
                k = min(1.0, (now - born) / 0.22)
                r = r0 * (1 + 0.45 * math.sin(math.pi * k) * (1 - k * 0.3)) if k < 1 else r0   # «щелчок»: больше и обратно
                c = QPointF(x * scene.width(), y * scene.height())
                painter.setPen(QPen(QColor("#ffffff"), width * 1.2))
                painter.setBrush(QColor("#2fbf71") if lab else QColor("#e5484d"))
                painter.drawEllipse(c, r, r)
                painter.setPen(QPen(QColor("#ffffff"), width * 1.4))
                painter.drawLine(QPointF(c.x() - r * 0.5, c.y()), QPointF(c.x() + r * 0.5, c.y()))
                if lab:
                    painter.drawLine(QPointF(c.x(), c.y() - r * 0.5), QPointF(c.x(), c.y() + r * 0.5))
            if any(key not in self._point_born for key in seen):
                self._anim_timer.start()
            self._point_born = seen
            painter.restore()
        if self._flash:                          # вспышка после отмены: светлая заливка и рамка гаснут за 0,7 с
            k = min(1.0, (time.monotonic() - self._flash[0]) / 0.7)
            a = (1 - k) ** 2
            px = 1.0 / max(1e-6, self.transform().m11())
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing)
            painter.setPen(QPen(QColor(255, 255, 255, int(235 * a)), (2 + 3 * k) * px))
            painter.setBrush(QColor(255, 255, 255, int(90 * a)))
            for shape in self._flash[1]:
                painter.drawPolygon(shape)
            painter.restore()
        if not self.hint:
            return
        painter.resetTransform()
        font = painter.font()
        font.setPointSize(12)
        painter.setFont(font)
        if not self.hint_badge:
            painter.setPen(QColor("#7d7d86"))
            painter.drawText(self.viewport().rect(), Qt.AlignmentFlag.AlignCenter, self.hint)
            return
        # плашка сверху по центру: светлый текст на тёмном полупрозрачном фоне виден на любом кадре
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        metrics = painter.fontMetrics()
        w, h = metrics.horizontalAdvance(self.hint) + 32, metrics.height() + 16
        box = QRectF((self.viewport().width() - w) / 2, 28, w, h)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor(14, 14, 18, 215))
        painter.drawRoundedRect(box, h / 2, h / 2)
        painter.setPen(QColor("#f2f2f6"))
        painter.drawText(box, Qt.AlignmentFlag.AlignCenter, self.hint)

    def flash_shapes(self, shapes: list) -> None:
        """Короткая вспышка мест на кадре (после отмены — что именно вернулось). shapes — QPolygonF в координатах кадра."""
        if not shapes:
            return
        self._flash = (time.monotonic(), list(shapes))
        self._anim_timer.start()

    def pop_points(self) -> None:
        """Новая точка-подсказка появляется с лёгким «щелчком»: чуть больше, потом обычная."""
        self._anim_timer.start()

    def _anim_tick(self) -> None:
        now = time.monotonic()
        alive = False
        if self._flash and now - self._flash[0] < 0.7:
            alive = True
        else:
            self._flash = None
        if any(now - t0 < 0.22 for t0 in self._point_born.values()):
            alive = True
        if not alive:
            self._anim_timer.stop()
        self.viewport().update()

    def set_sam_prompt(self, prompt) -> None:
        if prompt != self.sam_prompt:
            self.sam_prompt = prompt
            self.viewport().update()

    def start_drawing(self, tool: str | None) -> None:
        self.draw_tool = tool
        self._erasing, self._hover = False, None
        self._draw_from = self._draw_to = None
        self._shape_a = self._shape_b = None
        self._poly = []
        self._mstroke = []
        if tool not in ("mbrush", "merase"):
            self._mlast = None
        self.viewport().setCursor(Qt.CursorShape.BlankCursor if tool in ("mbrush", "merase")
                                  else Qt.CursorShape.CrossCursor if tool else Qt.CursorShape.ArrowCursor)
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
        if self.draw_tool in ("pen", "eraser") and e.button() == Qt.MouseButton.LeftButton \
                and not self.scene().sceneRect().contains(self.mapToScene(e.position().toPoint())):
            self.start_drawing(None)                # щелчок мимо кадра — рисование выключается
            self.drawCancelled.emit()
            return
        if self.draw_tool in ("mbrush", "merase") and e.button() in (Qt.MouseButton.LeftButton, Qt.MouseButton.RightButton):
            pos = self.mapToScene(e.position().toPoint())
            right = e.button() == Qt.MouseButton.RightButton
            self._mop = "cut" if right or self.draw_tool == "merase" else "add"
            shift = bool(e.modifiers() & Qt.KeyboardModifier.ShiftModifier)
            self._mstroke = [self._mlast, pos] if shift and self._mlast is not None else [pos]
            self._hover = pos
            self.viewport().update()
            return
        if self.draw_tool == "sampoints" and e.button() == Qt.MouseButton.LeftButton:
            pos = self.mapToScene(e.position().toPoint())
            if not self.scene().sceneRect().contains(pos):
                self.start_drawing(None)            # щелчок мимо кадра — режим точек выключается
                self.drawCancelled.emit()
                return
            self.samPoint.emit(*self._norm(pos), not bool(e.modifiers() & Qt.KeyboardModifier.ControlModifier))
            return
        if self.draw_tool == "eraser" and e.button() == Qt.MouseButton.LeftButton:
            self._erasing = True
            self.eraseBegin.emit()
            self.erasePoint.emit(*self._norm(self.mapToScene(e.position().toPoint())))
            return
        if self.draw_tool == "pen" and e.button() == Qt.MouseButton.LeftButton:
            if self.pen_shape != "free":                # фигура: тянем от угла до угла (Shift — ровная)
                self._shape_a = self._shape_b = self._norm(self.mapToScene(e.position().toPoint()))
                self._shape_even = bool(e.modifiers() & Qt.KeyboardModifier.ShiftModifier)
                return
            self._pen_begin(e.position(), 1.0)          # у мыши нажима нет — линия полной толщины
            return
        if not self.draw_tool or e.button() != Qt.MouseButton.LeftButton:
            if self.draw_tool and e.button() == Qt.MouseButton.RightButton:
                self.start_drawing(None)
                self.drawCancelled.emit()
                return
            super().mousePressEvent(e)
            # Пусто — если щелчок не взял ни один слой (субтитр, маска, рисунок, знак). Раньше смотрели только,
            # что лежит под мышью, а слои масок и рисунка накрывают весь кадр — и выделение снималось лишь в «Чистке кадра».
            if not self.draw_tool and e.button() == Qt.MouseButton.LeftButton and self.scene().mouseGrabberItem() is None:
                self.setFocus()
                self.emptyClicked.emit()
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
        if self.draw_tool in ("mbrush", "merase"):
            pos = self.mapToScene(e.position().toPoint())
            self._hover = pos
            if self._mstroke:
                step = self.mask_brush * self.scene().sceneRect().height() / 1080.0 * 0.2
                if (pos - self._mstroke[-1]).manhattanLength() >= max(0.5, step):
                    self._mstroke.append(pos)
            self.viewport().update()
            return
        if self.draw_tool == "eraser":
            self._hover = self.mapToScene(e.position().toPoint())
            if self._erasing:
                self.erasePoint.emit(*self._norm(self._hover))
            self.viewport().update()
            return
        if self.draw_tool == "pen":
            if self._shape_a is not None:
                self._shape_b = self._norm(self.mapToScene(e.position().toPoint()))
                self._shape_even = bool(e.modifiers() & Qt.KeyboardModifier.ShiftModifier)
                self.viewport().update()
            elif self._stroking:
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
        if self.draw_tool in ("mbrush", "merase"):
            if self._mstroke and e.button() in (Qt.MouseButton.LeftButton, Qt.MouseButton.RightButton):
                pts = [list(self._norm(p)) for p in self._mstroke]
                self._mlast = self._mstroke[-1]
                self._mstroke = []
                self.viewport().update()
                self.maskPainted.emit(self._mop, pts, self.mask_brush / 1080.0)
            return
        if self.draw_tool == "eraser":
            if self._erasing and e.button() == Qt.MouseButton.LeftButton:
                self._erasing = False
                self.eraseEnd.emit()
            return
        if self.draw_tool == "pen":
            if self._shape_a is not None and e.button() == Qt.MouseButton.LeftButton:
                self._shape_b = self._norm(self.mapToScene(e.position().toPoint()))
                self._shape_even = bool(e.modifiers() & Qt.KeyboardModifier.ShiftModifier)
                (ax, ay), (bx, by) = self._shape_a, self._shape_b
                parts = self._shape_parts()
                self._shape_a = self._shape_b = None
                self.viewport().update()
                if abs(ax - bx) + abs(ay - by) > 0.008:        # случайный щелчок фигуру не создаёт
                    self.shapeDrawn.emit(parts)
            elif self._stroking and e.button() == Qt.MouseButton.LeftButton:
                self._pen_end()
            return
        if self.draw_tool == "sampoints":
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
    anchorChanged = Signal(object)      # красный курсор, от которого идёт просмотр (None — просмотра нет)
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

        # Время при воспроизведении идёт по своим часам, а не по видеоплееру: плеер после «Пуска»
        # и после перемотки разгоняется с задержкой, и звук, привязанный к нему, перезапускался.
        # Теперь картинка подстраивается под время, а звук просто идёт вместе с часами.
        self._clock = QElapsedTimer()
        self._clock_base = 0
        self.rate = 1.0                     # скорость предпросмотра (0,25…2); на готовое видео не влияет
        self._starting = False              # нажали «Пуск», ждём, пока видео реально тронется
        self._start_wait = QElapsedTimer()
        self._fix_clock = QElapsedTimer()   # когда последний раз подтягивали картинку к времени
        self._play_timer = QTimer(self)
        self._play_timer.setInterval(15)
        self._play_timer.timeout.connect(self._play_tick)

    # ---------- управление ----------
    anchor: int | None = None       # откуда запущен просмотр: красный курсор стоит здесь, пока бежит линия просмотра

    def toggle(self) -> None:
        """Пробел и кнопка ▶, как в Sony Vegas: запуск от красного курсора, остановка — обратно к нему."""
        self.stop_back() if self.playing else self.play()

    def toggle_here(self) -> None:
        """Enter, как в Sony Vegas: пауза там, где идёт видео, — красный курсор переезжает туда."""
        self.pause() if self.playing else self.play()

    def stop_back(self) -> None:
        back = self.anchor
        self.pause()
        if back is not None:                # ровно туда, где стоит красный курсор, даже если он посреди кадра
            self.seek(back, sound=False, exact=True)

    def _set_anchor(self, t: int | None) -> None:
        if t != self.anchor:
            self.anchor = t
            self.anchorChanged.emit(t)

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
        self._set_anchor(self.t)
        self._set_playing(True)
        self._sync()
        if self._clip is not None:          # звук и часы стартуют, когда видео покажет первый кадр
            self._starting = True
            self._start_wait.restart()
        else:
            self._begin()
        self._play_timer.start()
        self.timeChanged.emit(self.t)

    def _begin(self) -> None:
        self._starting = False
        self._clock_base = self.t
        self._clock.restart()
        self._fix_clock.restart()
        self.engine.start(self.t)

    def _now(self) -> int:
        """Время по часам воспроизведения — с учётом скорости предпросмотра."""
        return int(self._clock_base + self._clock.elapsed() * self.rate)

    def set_rate(self, rate: float) -> None:
        """Скорость предпросмотра. Звук идёт с той же скоростью, но его тон не меняется."""
        rate = max(0.1, min(4.0, float(rate)))
        if self.playing and not self._starting:
            self.t = min(self._now(), self.project.duration)
            self._clock_base = self.t
            self._clock.restart()
        self.rate = rate
        try:
            self.player.setPlaybackRate(rate)
        except Exception:  # noqa: BLE001
            pass
        self.engine.set_rate(rate)

    START_WAIT_MS = 400         # дольше видео не ждём — идём без него, оно догонит
    VIDEO_DRIFT_MS = 220        # картинка отстала или убежала больше — перематываем её к нужному месту

    def pause(self) -> None:
        if self.playing and not self._starting:
            self.t = min(self._now(), self.project.duration)
            self.timeChanged.emit(self.t)       # курсор встаёт точно туда, где остановилось видео
        self._starting = False
        self._set_playing(False)
        self._play_timer.stop()
        self.player.pause()
        self.engine.stop()
        self._set_anchor(None)

    def frame_time(self, index: int) -> int:
        """Время кадра с номером index в мс — так, чтобы оно гарантированно попадало внутрь этого кадра."""
        return int(math.ceil(max(0, index) * 1000.0 / max(1.0, self.project.fps) - 1e-6))

    def frame_index(self, t: float) -> int:
        return int(math.floor(t * max(1.0, self.project.fps) / 1000.0 + 1e-6))

    def seek(self, t: int, sound: bool = True, exact: bool = False) -> None:
        t = max(0, min(int(t), self.project.duration))
        if exact:
            self._exact_t = t
        if not self.playing and t != getattr(self, "_exact_t", None):
            # на паузе курсор стоит ровно на кадре: ключи масок и текста и маркеры попадают на границы кадров,
            # и движение получается ровным. Исключение — магнит: зацепившись за край клипа, курсор встаёт точно
            # на край (exact), даже если тот посреди кадра, и остаётся там, пока его не передвинут.
            t = min(self.frame_time(self.frame_index(t)), self.project.duration)
            self._exact_t = None
        self.t = t
        self.hover_t = None
        if self.playing:                    # щелчок по таймлайну во время просмотра: красный курсор переезжает туда
            self._set_anchor(t)
            self._sync()
            self._begin()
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
        if self.playing and self._starting and self._pending is None:
            self._begin()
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
            return
        self.view.video_item.setVisible(True)
        src_pos = clip.src_in + (now - clip.start)
        if not self.playing:
            # Плеер на паузе показывает кадр, который начался СТРОГО раньше позиции. Время кадра часто целое
            # (на 60 к/с — каждый третий: 300 мс, 350 мс…), и тогда показывался предыдущий кадр: в окне
            # просмотра картинка отставала на кадр от того, что потом выходило в рендере. Ставим позицию
            # в середину кадра — так показывается ровно он.
            fps = max(1.0, self.project.fps)
            frame_start = self.frame_time(self.frame_index(now))
            src_pos = clip.src_in + (frame_start - clip.start) + int(500.0 / fps)
        shown = view_path(clip.path)             # для 4K показываем лёгкую копию, если она готова
        # На паузе после правки, которая не сдвинула кадр (текст, стиль, маска), плеер заново не перематываем:
        # он бы снова декодировал тот же кадр — на 4K это заметная пауза после каждого движения ползунка.
        same = not self.playing and getattr(self, "_shown_pos", None) == (shown, src_pos)
        self._shown_pos = None if self.playing else (shown, src_pos)
        if self._src != shown:
            self._src = shown
            self._pending = src_pos
            self.player.setSource(QUrl.fromLocalFile(shown))
        elif self._pending is not None:
            self._pending = src_pos
        elif not same:
            self.player.setPosition(src_pos)
        self.player.play() if self.playing else self.player.pause()

    def _on_status(self, status) -> None:
        S = QMediaPlayer.MediaStatus
        if status in (S.LoadedMedia, S.BufferedMedia) and self._pending is not None:
            pos, self._pending = self._pending, None
            self.player.setPosition(pos)
            self.player.play() if self.playing else self.player.pause()
        elif status == S.InvalidMedia:
            self._pending = None

    def _on_position(self, pos: int) -> None:
        """Во время воспроизведения время ведут часы; плеер только сверяем и подтягиваем к ним."""
        clip = self._clip
        if not self.playing or self._starting or clip is None or self._pending is not None:
            return
        video_t = clip.start + (pos - clip.src_in)
        if abs(video_t - self.t) > self.VIDEO_DRIFT_MS and self._fix_clock.elapsed() > 1500:
            self._fix_clock.restart()                      # не чаще раза в полторы секунды — слабому ноутбуку не дёргаться
            lead = int(80 * self.rate)                      # перемотка сама занимает время — целимся чуть вперёд
            target = min(clip.end, self.t + lead)
            self.player.setPosition(clip.src_in + (target - clip.start))

    def _play_tick(self) -> None:
        if not self.playing:
            return
        if self._starting:
            if self._start_wait.elapsed() < self.START_WAIT_MS:
                return
            self._begin()
        t = self._now()
        if t >= self.project.duration:          # видео кончилось — как в Vegas, обратно к красному курсору
            self.t = self.project.duration
            self.timeChanged.emit(self.t)
            self.stop_back()
            return
        self.t = t
        top = self.project.top_clip_at(t)
        if (top.id if top else None) != (self._clip.id if self._clip else None):
            self._sync()                                    # следующий клип или пустой промежуток
        self.timeChanged.emit(self.t)
