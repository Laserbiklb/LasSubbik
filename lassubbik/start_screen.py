"""Стартовый экран: зона «перетащите видео», последние проекты и восстановление после сбоя.

Экран лежит поверх редактора, пока проект пуст, и растворяется, когда появляется видео или открыт проект.
Всё рисуется вручную в одном виджете — так проще сделать плавные появления, наведение и переход.
"""
from __future__ import annotations

import hashlib
import math
import os
import time

from PySide6.QtCore import QPointF, QRectF, Qt, QTimer, Signal
from PySide6.QtGui import QColor, QFont, QFontMetricsF, QImage, QPainter, QPainterPath, QPen, QPixmap
from PySide6.QtWidgets import QWidget

from . import APP_NAME
from .paths import APP_DIR

RECENT_DIR = os.path.join(APP_DIR, "cache", "recent")
MAX_RECENT = 8
CARD_W, THUMB_H, CARD_H, GAP = 216, 122, 180, 16
BG, PANEL, LINE, TEXT, MUTED, ACCENT, ACCENT_DARK = "#141417", "#1b1b20", "#33333c", "#e8e8ee", "#8d8d98", "#5b8be0", "#3d62a8"


def thumb_path(project_path: str) -> str:
    key = hashlib.md5(os.path.normcase(os.path.abspath(project_path)).encode("utf-8")).hexdigest()[:16]
    return os.path.join(RECENT_DIR, key + ".jpg")


_thumb_made: dict = {}          # проект → из какого места видео уже сделана картинка (чтобы не делать её снова)


def make_thumb(project, project_path: str) -> None:
    """Кадр из первого видео проекта — картинка для списка последних проектов. Не получилось — карточка будет без кадра.

    Декодировать кадр видео — доли секунды, а на 4K и больше, поэтому это делается в отдельном потоке, уже после
    того как проект открыт или сохранён, и только если картинки ещё нет или первое видео сменилось."""
    clips = sorted(project.video_clips, key=lambda c: c.start)
    if not clips:
        return
    clip = clips[0]
    source = (clip.path, clip.src_in + min(clip.duration // 3, 5000))
    target = thumb_path(project_path)
    if _thumb_made.get(target) == source and os.path.exists(target):
        return
    _thumb_made[target] = source
    import threading
    threading.Thread(target=_write_thumb, args=(source[0], source[1], target), daemon=True, name="recent-thumb").start()


def _write_thumb(video: str, at: int, target: str) -> None:
    try:
        from .render import ClipReader
        reader = ClipReader(video)
        try:
            frame = reader.frame_at(at)
            pixels = frame.to_ndarray(format="rgb24")
        finally:
            reader.close()
        h, w = pixels.shape[:2]
        image = QImage(pixels.tobytes(), w, h, w * 3, QImage.Format.Format_RGB888)
        image = image.scaledToWidth(480, Qt.TransformationMode.SmoothTransformation)
        os.makedirs(RECENT_DIR, exist_ok=True)
        image.save(target + ".tmp.jpg", "JPG", 85)
        os.replace(target + ".tmp.jpg", target)
    except Exception:  # noqa: BLE001 — миниатюра не важнее сохранения проекта
        pass


def when_text(stamp: float) -> str:
    """«сегодня, 14:32», «вчера, 09:10», «3 дек»."""
    if not stamp or stamp < 86400 * 365:       # время не записано — не показываем «1 янв 1970»
        return ""
    then, now = time.localtime(stamp), time.localtime()
    days = (time.mktime(now[:3] + (0,) * 6) - time.mktime(then[:3] + (0,) * 6)) / 86400
    clock = time.strftime("%H:%M", then)
    if days < 0.5:
        return f"сегодня, {clock}"
    if days < 1.5:
        return f"вчера, {clock}"
    months = ("янв", "фев", "мар", "апр", "мая", "июн", "июл", "авг", "сен", "окт", "ноя", "дек")
    text = f"{then.tm_mday} {months[then.tm_mon - 1]}"
    return text if then.tm_year == now.tm_year else f"{text} {then.tm_year}"


def _mix(a: str, b: str, k: float) -> QColor:
    ca, cb = QColor(a), QColor(b)
    k = max(0.0, min(1.0, k))
    return QColor(round(ca.red() + (cb.red() - ca.red()) * k), round(ca.green() + (cb.green() - ca.green()) * k),
                  round(ca.blue() + (cb.blue() - ca.blue()) * k))


def _ease(x: float) -> float:
    x = max(0.0, min(1.0, x))
    return 1 - (1 - x) ** 3


class StartScreen(QWidget):
    filesDropped = Signal(list)
    chooseFiles = Signal()
    openProject = Signal()
    openRecent = Signal(str)
    removeRecent = Signal(str)
    recoverChosen = Signal(bool)          # True — восстановить, False — не нужно

    def __init__(self, parent: QWidget) -> None:
        super().__init__(parent)
        self.setMouseTracking(True)
        self.setAcceptDrops(True)
        self.recent: list[dict] = []
        self.recovery = ""                 # текст плашки восстановления; пусто — плашки нет
        self.alpha = 1.0                   # общая прозрачность: при уходе в редактор экран растворяется
        self.leaving = False
        self.t0 = time.monotonic()
        self.hover: str | None = None
        self.pressed: str | None = None
        self.glow: dict[str, float] = {}   # насколько «разгорелась» каждая кнопка и карточка под мышью, 0…1
        self.drag = 0.0                    # над окном несут файл: 0…1
        self.drag_on = False
        self._rects: dict[str, QRectF] = {}
        self._last = time.monotonic()
        self.timer = QTimer(self)
        self.timer.timeout.connect(self._tick)
        self.hide()

    # ---------- показ и уход ----------
    def enter(self, recent: list[dict]) -> None:
        self.set_recent(recent)
        if self.isVisible() and not self.leaving:
            self.update()
            return
        self.leaving = False
        self.alpha = 1.0
        self.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents, False)
        self.t0 = time.monotonic()
        self.show()
        self.raise_()
        self.timer.start(16)

    def leave(self) -> None:
        """Проект появился: экран плавно растворяется, под ним проступает редактор."""
        if not self.isVisible() or self.leaving:
            return
        self.leaving = True
        self.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents, True)
        self.timer.start(16)

    def showEvent(self, e) -> None:
        super().showEvent(e)
        self.t0 = self._last = time.monotonic()      # появление проигрывается, когда окно действительно показано
        self.timer.start(16)

    def hideEvent(self, e) -> None:
        super().hideEvent(e)
        self.timer.stop()

    def set_recent(self, recent: list[dict]) -> None:
        stamp = [(r["path"], r.get("time", 0), os.path.exists(r["path"])) for r in recent[:MAX_RECENT]]
        if stamp == getattr(self, "_stamp", None):       # список не менялся — картинки заново не читаем
            return
        self._stamp = stamp
        old = list(getattr(self, "recent", []))
        old_index = {e["path"]: i for i, e in enumerate(old)}
        for entry in recent[:MAX_RECENT]:
            path = entry["path"]
            pix = QPixmap(thumb_path(path)) if os.path.exists(thumb_path(path)) else QPixmap()
            self.recent.append({"path": path, "name": os.path.splitext(os.path.basename(path))[0],
                                "when": when_text(entry.get("time", 0)), "pix": pix, "missing": not os.path.exists(path)})
        # убранная карточка сжимается и гаснет, соседние переезжают на её место (и наоборот — при «Вернуть»)
        now_paths = {e["path"] for e in self.recent}
        gone = [(i, e) for i, e in enumerate(old) if e["path"] not in now_paths]
        if old and self.isVisible() and len(gone) <= 1 and self.alpha >= 1:
            self._gone = (gone[0][0], gone[0][1]) if gone else None
            self._moved = {e["path"]: old_index.get(e["path"]) for e in self.recent}
            self._shift_t0 = time.monotonic()
            self.timer.setInterval(16)
        self.update()

    def _shift(self) -> float:
        return _ease((time.monotonic() - getattr(self, "_shift_t0", 0.0)) / 0.24)

    def set_recovery(self, text: str) -> None:
        self.recovery = text
        self.update()

    # ---------- движение ----------
    def _tick(self) -> None:
        now = time.monotonic()
        dt, self._last = min(0.1, now - self._last), now
        busy = now - self.t0 < 1.4 or now - getattr(self, "_shift_t0", 0.0) < 0.3
        if self.leaving:
            self.alpha -= dt / 0.28
            if self.alpha <= 0:
                self.alpha = 0.0
                self.hide()
                return
            busy = True
        k = 1 - math.exp(-dt * 14)                   # плавный подход к цели, не зависящий от частоты кадров
        target = 1.0 if self.drag_on else 0.0
        if abs(target - self.drag) > 0.004:
            self.drag += (target - self.drag) * k
            busy = True
        else:
            self.drag = target
        for key in set(self.glow) | ({self.hover} if self.hover else set()):
            goal = 1.0 if key == self.hover else 0.0
            value = self.glow.get(key, 0.0)
            if abs(goal - value) > 0.004:
                self.glow[key] = value + (goal - value) * k
                busy = True
            elif goal:
                self.glow[key] = 1.0
            else:
                self.glow.pop(key, None)
        if busy or self.drag_on:
            self.timer.setInterval(16)
            self.update()
        else:                                        # в покое живёт только «дыхание» рамки — рисуем её одну и реже
            self.timer.setInterval(40)
            zone = self._rects.get("zone")
            self.update(zone.adjusted(-8, -8, 8, 8).toAlignedRect()) if zone else self.update()

    # ---------- раскладка ----------
    def _layout(self) -> dict[str, QRectF]:
        w, h = self.width(), self.height()
        col = min(w - 64.0, 4 * CARD_W + 3 * GAP)
        per_row = max(1, int((col + GAP) // (CARD_W + GAP)))
        banner = 54.0 if self.recovery else 0.0
        head, zone_h = 78.0, 214.0
        fixed = head + (banner + 14 if banner else 0) + zone_h + 30 + 34
        rows_fit = max(0, int((h - 40 - fixed + GAP) // (CARD_H + GAP)))
        count = min(len(self.recent), per_row * min(2, rows_fit))
        rows = math.ceil(count / per_row) if count else 0
        total = fixed + (rows * (CARD_H + GAP) - GAP if rows else 26)
        x = (w - col) / 2
        y = max(18.0, (h - total) * 0.42)
        r: dict[str, QRectF] = {"head": QRectF(x, y, col, head)}
        y += head
        if banner:
            r["banner"] = QRectF(x, y, col, banner)
            r["no"] = QRectF(x + col - 14 - 104, y + 11, 104, 32)
            r["yes"] = QRectF(r["no"].left() - 10 - 132, y + 11, 132, 32)
            y += banner + 14
        zone = QRectF(x, y, col, zone_h)
        r["zone"] = zone
        r["choose"] = QRectF(zone.center().x() - 86, zone.top() + 130, 172, 36)
        r["open"] = QRectF(zone.center().x() - 80, zone.top() + 172, 160, 26)
        y += zone_h + 30
        r["recent_title"] = QRectF(x, y, col, 24)
        y += 34
        used = per_row * CARD_W + (per_row - 1) * GAP
        left = x + (col - used) / 2 if count >= per_row else x
        for i in range(count):
            card = QRectF(left + (i % per_row) * (CARD_W + GAP), y + (i // per_row) * (CARD_H + GAP), CARD_W, CARD_H)
            r[f"card{i}"] = card
            r[f"x{i}"] = QRectF(card.right() - 30, card.top() + 6, 24, 24)
        r["count"] = QRectF(0, 0, count, 0)
        return r

    def _appear(self, index: int) -> float:
        """Доля появления элемента: каждый следующий начинает чуть позже предыдущего."""
        return _ease((time.monotonic() - self.t0 - 0.05 * index) / 0.42)

    # ---------- рисование ----------
    def paintEvent(self, _e) -> None:
        p = QPainter(self)
        p.setRenderHints(QPainter.RenderHint.Antialiasing | QPainter.RenderHint.TextAntialiasing | QPainter.RenderHint.SmoothPixmapTransform)
        p.setOpacity(self.alpha)
        p.fillRect(self.rect(), QColor(BG))
        r = self._rects = self._layout()
        base = QFont(self.font())

        def font(size: float, bold: bool = False) -> QFont:
            f = QFont(base)
            f.setPointSizeF(size)
            f.setWeight(QFont.Weight.DemiBold if bold else QFont.Weight.Normal)
            return f

        def stage(index: int) -> float:
            a = self._appear(index)
            p.setOpacity(self.alpha * a)
            return (1 - a) * 18              # элемент поднимается снизу на своё место

        # заголовок
        dy = stage(0)
        head = r["head"].translated(0, dy)
        p.setPen(QColor("#ffffff"))
        p.setFont(font(22, True))
        p.drawText(QRectF(head.left(), head.top(), head.width(), 42), Qt.AlignmentFlag.AlignHCenter | Qt.AlignmentFlag.AlignVCenter, APP_NAME)
        p.setPen(QColor(MUTED))
        p.setFont(font(10))
        p.drawText(QRectF(head.left(), head.top() + 42, head.width(), 24), Qt.AlignmentFlag.AlignHCenter | Qt.AlignmentFlag.AlignVCenter,
                   "Субтитры, перевод и чистка видео")

        # плашка восстановления
        if "banner" in r:
            dy = stage(1)
            box = r["banner"].translated(0, dy)
            p.setPen(QPen(QColor("#4f7fd9"), 1))
            p.setBrush(QColor("#232c44"))
            p.drawRoundedRect(box, 9, 9)
            p.setPen(QColor("#ffffff"))
            p.setFont(font(10))
            room = QRectF(box.left() + 16, box.top(), r["yes"].left() - box.left() - 28, box.height())
            p.drawText(room, Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft,
                       QFontMetricsF(p.font()).elidedText(self.recovery, Qt.TextElideMode.ElideMiddle, room.width()))
            self._button(p, r["yes"].translated(0, dy), "Восстановить", "yes", font(10, True), primary=True)
            self._button(p, r["no"].translated(0, dy), "Не нужно", "no", font(10))

        # зона для перетаскивания
        dy = stage(2)
        zone = r["zone"].translated(0, dy)
        breathe = 0.5 + 0.5 * math.sin(time.monotonic() * 2 * math.pi / 3.4)
        heat = max(self.drag, self.glow.get("zone", 0.0) * 0.55, 0.12 + 0.2 * breathe)
        grow = 1 + 0.022 * self.drag
        p.save()
        p.translate(zone.center())
        p.scale(grow, grow)
        p.translate(-zone.center())
        p.setBrush(_mix(PANEL, "#1d2740", self.drag))
        pen = QPen(_mix("#3a3a46", ACCENT, heat), 2)
        pen.setDashPattern([7, 5])
        pen.setDashOffset(-time.monotonic() * 14 if self.drag > 0.02 else 0)      # пока несут файл, пунктир бежит по кругу
        p.setPen(pen)
        p.drawRoundedRect(zone, 16, 16)
        self._arrow(p, QPointF(zone.center().x(), zone.top() + 46 + 5 * self.drag), _mix("#6d7fa6", "#8fb4ff", max(self.drag, heat)))
        p.setPen(QColor("#ffffff"))
        p.setFont(font(14, True))
        title = "Отпускайте" if self.drag_on else "Перетащите видео сюда"
        p.drawText(QRectF(zone.left(), zone.top() + 72, zone.width(), 30), Qt.AlignmentFlag.AlignCenter, title)
        p.setPen(QColor(MUTED))
        p.setFont(font(9.5))
        p.drawText(QRectF(zone.left(), zone.top() + 100, zone.width(), 22), Qt.AlignmentFlag.AlignCenter,
                   "Подойдут видео, звук, файл субтитров и проект .lassubbik")
        self._button(p, r["choose"].translated(0, dy), "Выбрать файлы…", "choose", font(10, True), primary=True)
        self._link(p, r["open"].translated(0, dy), "Открыть проект…", "open", font(9.5))
        p.restore()

        # последние проекты
        dy = stage(3)
        p.setPen(QColor(TEXT))
        p.setFont(font(10.5, True))
        p.drawText(r["recent_title"].translated(0, dy), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft, "Последние проекты")
        count = int(r["count"].width())
        if not count:
            p.setPen(QColor("#6f6f7a"))
            p.setFont(font(9.5))
            text = "Здесь появятся проекты, которые вы сохраните." if not self.recent else "Растяните окно, чтобы увидеть последние проекты."
            p.drawText(r["recent_title"].translated(0, dy + 30), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft, text)
        k = self._shift()
        moved = getattr(self, "_moved", {}) if k < 1 else {}
        for i in range(count):
            dy = stage(4 + i)
            rect = r[f"card{i}"].translated(0, dy)
            was = moved.get(self.recent[i]["path"]) if i < len(self.recent) else None
            if was is not None and was != i and f"card{was}" in r:        # переезжает со старого места
                a = r[f"card{was}"]
                rect = QRectF(a.left() + (rect.left() - a.left()) * k, a.top() + (rect.top() - a.top()) * k, rect.width(), rect.height())
            elif was is None and moved:                                    # вернулась — проявляется
                p.setOpacity(self.alpha * k)
            self._card(p, i, rect, font)
        gone = getattr(self, "_gone", None)
        if gone and k < 1 and f"card{gone[0]}" in r:                        # убранная — сжимается и гаснет
            rect = r[f"card{gone[0]}"]
            p.save()
            p.setOpacity(self.alpha * (1 - k))
            p.translate(rect.center())
            p.scale(1 - 0.25 * k, 1 - 0.25 * k)
            p.translate(-rect.center())
            self.recent.append(gone[1])
            try:
                self._card(p, len(self.recent) - 1, rect, font)
            finally:
                self.recent.pop()
            p.restore()
        p.end()

    def _arrow(self, p: QPainter, c: QPointF, color: QColor) -> None:
        """Стрелка вниз в лоток — «положите файл сюда»."""
        pen = QPen(color, 2.6, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
        p.setPen(pen)
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawLine(QPointF(c.x(), c.y() - 18), QPointF(c.x(), c.y() + 4))
        p.drawPolyline([QPointF(c.x() - 9, c.y() - 5), QPointF(c.x(), c.y() + 4), QPointF(c.x() + 9, c.y() - 5)])
        p.drawPolyline([QPointF(c.x() - 17, c.y() + 6), QPointF(c.x() - 17, c.y() + 14), QPointF(c.x() + 17, c.y() + 14), QPointF(c.x() + 17, c.y() + 6)])

    def _button(self, p: QPainter, rect: QRectF, text: str, key: str, font: QFont, primary: bool = False) -> None:
        g = self.glow.get(key, 0.0)
        down = 1.0 if self.pressed == key and self.hover == key else 0.0
        if primary:
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(_mix(_mix(ACCENT_DARK, "#4a74c4", g).name(), "#34548f", down))
        else:
            p.setPen(QPen(_mix("#4a5670", "#7d93bd", g), 1))
            p.setBrush(_mix("#232c44", "#2f3b5c", g))
        p.drawRoundedRect(rect.translated(0, down), 7, 7)
        p.setPen(QColor("#ffffff"))
        p.setFont(font)
        p.drawText(rect.translated(0, down), Qt.AlignmentFlag.AlignCenter, text)

    def _link(self, p: QPainter, rect: QRectF, text: str, key: str, font: QFont) -> None:
        g = self.glow.get(key, 0.0)
        font.setUnderline(g > 0.5)
        p.setFont(font)
        p.setPen(_mix("#9fb4dd", "#ffffff", g))
        p.drawText(rect, Qt.AlignmentFlag.AlignCenter, text)

    def _card(self, p: QPainter, i: int, rect: QRectF, font) -> None:
        item = self.recent[i]
        g = max(self.glow.get(f"card{i}", 0.0), self.glow.get(f"x{i}", 0.0))
        rect = rect.translated(0, -4 * g)            # под мышью карточка приподнимается
        dim = 0.45 if item["missing"] else 1.0
        opacity = p.opacity()
        if g > 0.01:                                 # мягкая тень под приподнятой карточкой
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor(0, 0, 0, int(70 * g)))
            p.drawRoundedRect(rect.translated(0, 5 + 3 * g).adjusted(4, 4, -4, 0), 10, 10)
        p.setPen(QPen(_mix("#2c2c33", ACCENT, g), 1 + 0.6 * g))
        p.setBrush(_mix(PANEL, "#22232b", g))
        p.drawRoundedRect(rect, 10, 10)
        thumb = QRectF(rect.left() + 1, rect.top() + 1, rect.width() - 2, THUMB_H)
        clip = QPainterPath()
        clip.addRoundedRect(QRectF(thumb.left(), thumb.top(), thumb.width(), thumb.height() + 12), 9, 9)
        cut = QPainterPath()
        cut.addRect(thumb)
        p.save()
        p.setClipPath(clip.intersected(cut))
        p.fillRect(thumb, QColor("#101013"))
        p.setOpacity(opacity * dim)
        pix: QPixmap = item["pix"]
        if not pix.isNull():
            zoom = max(thumb.width() / pix.width(), thumb.height() / pix.height()) * (1 + 0.06 * g)   # кадр чуть приближается
            w, h = pix.width() * zoom, pix.height() * zoom
            p.drawPixmap(QRectF(thumb.center().x() - w / 2, thumb.center().y() - h / 2, w, h), pix, QRectF(pix.rect()))
        else:
            p.setPen(QColor("#4a4a57"))
            p.setFont(font(9))
            p.drawText(thumb, Qt.AlignmentFlag.AlignCenter, "нет кадра")
        p.restore()
        p.setOpacity(opacity * dim)
        p.setPen(QColor(TEXT))
        p.setFont(font(10, True))
        room = QRectF(rect.left() + 12, rect.top() + THUMB_H + 8, rect.width() - 24, 22)
        p.drawText(room, Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft,
                   QFontMetricsF(p.font()).elidedText(item["name"], Qt.TextElideMode.ElideRight, room.width()))
        p.setOpacity(opacity)
        p.setPen(QColor("#d98b5b") if item["missing"] else QColor(MUTED))
        p.setFont(font(9))
        p.drawText(room.translated(0, 22), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft,
                   "файл не найден" if item["missing"] else item["when"])
        if g > 0.02:                                 # крестик «убрать из списка» виден только под мышью
            xg = self.glow.get(f"x{i}", 0.0)
            box = QRectF(rect.right() - 30, rect.top() + 6, 24, 24)
            p.setOpacity(opacity * g)
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(_mix("#000000", "#b0413e", xg))
            p.setOpacity(opacity * g * (0.55 + 0.45 * xg))
            p.drawEllipse(box)
            p.setOpacity(opacity * g)
            p.setPen(QPen(QColor("#ffffff"), 1.6, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
            c = box.center()
            p.drawLine(QPointF(c.x() - 4, c.y() - 4), QPointF(c.x() + 4, c.y() + 4))
            p.drawLine(QPointF(c.x() - 4, c.y() + 4), QPointF(c.x() + 4, c.y() - 4))
            p.setOpacity(opacity)

    # ---------- мышь ----------
    def _key_at(self, pos) -> str | None:
        r = self._rects or self._layout()
        point = QPointF(pos)
        count = int(r["count"].width())
        for i in range(count):
            if r[f"x{i}"].contains(point):
                return f"x{i}"
            if r[f"card{i}"].contains(point):
                return f"card{i}"
        for key in ("yes", "no", "choose", "open", "zone"):
            if key in r and r[key].contains(point):
                return key
        return None

    def mouseMoveEvent(self, e) -> None:
        key = self._key_at(e.position())
        if key != self.hover:
            self.hover = key
            self.setCursor(Qt.CursorShape.PointingHandCursor if key and key != "zone" else Qt.CursorShape.ArrowCursor)
            tip = ""
            if key and key.startswith("card"):
                tip = self.recent[int(key[4:])]["path"]
            elif key and key.startswith("x"):
                tip = "Убрать из списка (сам файл проекта останется)"
            self.setToolTip(tip)
            self.timer.setInterval(16)

    def leaveEvent(self, _e) -> None:
        self.hover = None
        self.timer.setInterval(16)

    def mousePressEvent(self, e) -> None:
        if e.button() == Qt.MouseButton.LeftButton:
            self.pressed = self._key_at(e.position())
            self.update()

    def mouseReleaseEvent(self, e) -> None:
        key, self.pressed = self.pressed, None
        self.update()
        if e.button() != Qt.MouseButton.LeftButton or key is None or key != self._key_at(e.position()):
            return
        if key == "choose":
            self.chooseFiles.emit()
        elif key == "open":
            self.openProject.emit()
        elif key in ("yes", "no"):
            self.recoverChosen.emit(key == "yes")
        elif key.startswith("x"):
            self.removeRecent.emit(self.recent[int(key[1:])]["path"])
        elif key.startswith("card"):
            self.openRecent.emit(self.recent[int(key[4:])]["path"])

    # ---------- перетаскивание файлов ----------
    def dragEnterEvent(self, e) -> None:
        if e.mimeData().hasUrls():
            self.drag_on = True
            self.timer.setInterval(16)
            e.acceptProposedAction()

    def dragMoveEvent(self, e) -> None:
        e.acceptProposedAction()

    def dragLeaveEvent(self, _e) -> None:
        self.drag_on = False

    def dropEvent(self, e) -> None:
        self.drag_on = False
        paths = [u.toLocalFile() for u in e.mimeData().urls() if u.isLocalFile()]
        e.acceptProposedAction()
        if paths:
            self.filesDropped.emit(paths)
