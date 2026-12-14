"""Меню шрифтов: одно окно на все шрифты программы.

Три колонки. Слева разделы — все шрифты, избранное, каталог (готовые категории, шрифты скачиваются по щелчку) и свои
категории, которые человек создаёт сам. Посередине список: название, вид и образец текста этим шрифтом; шрифты,
которыми пользовались недавно, стоят первыми. Справа — выбранный шрифт крупно и его категории. Сверху поиск и
образец, над списком фильтры. Новые шрифты — установленные в Windows, положенные в папку fonts или добавленные
кнопкой — появляются сразу, без перезапуска (см. FontLibrary).
"""
from __future__ import annotations

import os
import shutil
import threading

from PySide6.QtCore import QEvent, QFileSystemWatcher, QItemSelectionModel, QMimeData, QObject, QPoint, QPointF, QRect, QRectF, QSize, Qt, QTimer, Signal
from PySide6.QtGui import (
    QColor, QDrag, QFont, QFontDatabase, QFontMetrics, QGuiApplication, QIcon, QImage, QKeySequence, QPainter, QPainterPath,
    QPen, QPixmap, QPolygonF, QShortcut,
)
from PySide6.QtWidgets import (
    QAbstractButton, QAbstractItemView, QButtonGroup, QDialog, QFileDialog, QFontComboBox, QFrame, QHBoxLayout, QInputDialog,
    QLabel, QLayout, QLineEdit, QListWidget, QListWidgetItem, QMenu, QMessageBox, QPushButton, QSizePolicy, QStyle, QStyledItemDelegate,
    QVBoxLayout, QWidget,
)

from . import fonts_info
from .fonts_catalog import FONTS, FONTS_DIR, ROW_H, ROW_W, load_installed
from .models import fmt_size
from .widgets import plural

_HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_SAMPLE = "Съешь ещё этих мягких булок 123"
MIME = "application/x-lassubbik-fonts"
ROW = 46                         # высота строки шрифта
STAR_W = 34
NAME_X, NAME_W = 38, 152
RECENT_MAX = 30
ACCENT = "#3d62a8"
MUTED = "#9a9aa8"
DOTS = ("#6fe3e1", "#ffb347", "#c79bff", "#7fd49a", "#ff8f8f", "#8fb4ff", "#ffd866", "#f29ad8")
CATALOG_ICONS = {"Для роликов": "film", "Комиксовые": "chat", "Мультяшные": "smile", "Рукописные": "pen"}


class FontField(QFontComboBox):
    """Поле шрифта в панелях: по щелчку раскрываются несколько недавних шрифтов и пункт «Все шрифты…»,
    который открывает меню шрифтов. Колесо мыши и стрелки по-прежнему листают шрифты прямо в поле."""

    menuRequested = Signal()

    def __init__(self, *args) -> None:
        super().__init__(*args)
        self.setProperty("stars", True)          # старые звёздочки выпадающего списка этому полю не нужны
        self.setToolTip("Щелчок — недавние шрифты и «Все шрифты…»: поиск, избранное, категории, каталог")

    def showPopup(self) -> None:
        self.menuRequested.emit()


QUICK_COUNT = 5                  # сколько недавних шрифтов показывает поле шрифта


_FIXED: dict[str, bool] = {}


def fixed_size(family: str) -> bool:
    """Точечный (растровый) шрифт, например Fixedsys из Windows (файл .fon): буквы нарисованы точками в нескольких
    готовых размерах, и плавно увеличивать их Windows не умеет — текст таким шрифтом всегда одного размера."""
    if not family:
        return False
    if family not in _FIXED:
        try:
            known = family in QFontDatabase.families()
            _FIXED[family] = known and not QFontDatabase.isSmoothlyScalable(family)
        except Exception:  # noqa: BLE001
            _FIXED[family] = False
    return _FIXED[family]


def fixed_size_advice(family: str) -> str:
    """Что сказать человеку, выбравшему точечный шрифт."""
    tip = ("Поставьте масштабируемую версию — бесплатный шрифт «Fixedsys Excelsior» (файл .ttf)."
           if "fixedsys" in family.casefold() else
           f"Поищите масштабируемую версию этого шрифта — файл .ttf или .otf (например, «{family} TTF»).")
    return (f"«{family}» — точечный шрифт: его буквы нарисованы точками в нескольких готовых размерах, и Windows "
            "не умеет их увеличивать. Поэтому текст этим шрифтом не будет меняться в размере, сколько ни ставь "
            "в поле «Размер».\n\n" + tip + " Установите его (двойной щелчок по файлу → «Установить») или "
            "добавьте в программу кнопкой «Добавить шрифт…» в окне шрифтов, затем выберите его вместо этого.")


def remember_recent(settings, family: str) -> None:
    """Шрифт применили — он первый в недавних."""
    settings.font_recent = ([family] + [f for f in settings.font_recent if f != family])[:RECENT_MAX]
    try:
        settings.save()
    except OSError:
        pass


def quick_menu(field: QWidget, settings, current: str, apply, on_try=None, open_full=None) -> None:
    """Раскрывашка под полем шрифта: последние недавние шрифты, каждый своим шрифтом, и «Все шрифты…».

    apply(семейство) — применить; on_try(семейство | None) — примерить на видео при наведении (None — вернуть);
    open_full() — открыть полное меню шрифтов. Недавних ещё нет — сразу открывается полное меню."""
    have = {f.casefold() for f in QFontDatabase.families()}
    recent = [f for f in settings.font_recent if f.casefold() in have][:QUICK_COUNT]
    if not recent and open_full is not None:
        open_full()
        return
    menu = QMenu(field)
    menu.setMinimumWidth(max(field.width(), 260))
    if recent:
        title = menu.addAction("НЕДАВНИЕ")
        title.setEnabled(False)
        title.setFont(_ui_font(menu.font(), 10.5, 600, 0.9))
    for family in recent:
        act = menu.addAction(family)
        act.setData(family)
        font = QFont(family)
        font.setPixelSize(17)
        act.setFont(font)
        act.setCheckable(True)
        act.setChecked(family.casefold() == (current or "").casefold())
    if recent:
        menu.addSeparator()
    full = menu.addAction(QIcon(icon_pixmap("search", "#d3d3dc", 15)), "Все шрифты…")
    full.setFont(_ui_font(menu.font(), 13, 500))
    tried = [False]

    def hovered(act) -> None:
        if on_try is None:
            return
        family = act.data()
        if family:                               # наведение на шрифт — он сразу виден на видео
            tried[0] = True
            on_try(family)
        elif tried[0]:
            on_try(None)
    menu.hovered.connect(hovered)
    chosen = menu.exec(field.mapToGlobal(QPoint(0, field.height() + 2)))
    if tried[0] and on_try is not None:
        on_try(None)                             # примерку снимаем; выбранный шрифт применится ниже одним шагом
    if chosen is full:
        if open_full is not None:
            open_full()
    elif chosen is not None and chosen.data():
        remember_recent(settings, chosen.data())
        apply(chosen.data())


class FontLibrary(QObject):
    """Следит за папками шрифтов и знает про каждый шрифт то, чего не знает Qt: вид и когда он появился."""

    changed = Signal()                           # появились новые шрифты или пришли сведения о них
    _scanned = Signal(object)

    def __init__(self, parent=None) -> None:
        super().__init__(parent)
        self.info: dict = {}                     # семейство (нижний регистр) → {"kind", "added", "path"}
        self.session_new: list[str] = []         # семейства, добавленные за этот запуск (новые первыми)
        self._baseline: set[str] | None = None   # файлы, которые были при запуске: их Qt уже знает сам
        self._hooked: set[str] = set()
        self._cyr: dict[str, bool] = {}
        self._busy = False
        self._again = False
        self._scanned.connect(self._on_scanned)
        self._timer = QTimer(self)
        self._timer.setSingleShot(True)
        self._timer.setInterval(700)             # установка шрифта — несколько событий подряд; ждём, пока стихнет
        self._timer.timeout.connect(self.rescan)
        self._watcher = QFileSystemWatcher(self)
        self._watcher.directoryChanged.connect(lambda _p: self._timer.start())
        self._watch()
        app = QGuiApplication.instance()
        if app is not None:                      # вернулись в программу из проводника — проверим, не появилось ли шрифтов
            app.applicationStateChanged.connect(
                lambda state: state == Qt.ApplicationState.ApplicationActive and self._timer.start())
        self.rescan()

    def _watch(self) -> None:
        have = set(self._watcher.directories())
        for folder in fonts_info.font_dirs():
            # папки ещё нет (в Windows папка шрифтов «только для меня» появляется с первым таким шрифтом) —
            # следим за той, где она появится
            target = folder if os.path.isdir(folder) else os.path.dirname(folder)
            if os.path.isdir(target) and target not in have:
                self._watcher.addPath(target)
                have.add(target)

    def rescan(self) -> None:
        if self._busy:
            self._again = True
            return
        self._busy = True
        threading.Thread(target=lambda: self._scanned.emit(self._scan_safely()), daemon=True).start()

    @staticmethod
    def _scan_safely():
        try:
            return fonts_info.scan()
        except Exception:                        # сведения о шрифтах — удобство; без них меню просто беднее
            return {}

    def _on_scanned(self, files: dict) -> None:
        self._busy = False
        self._watch()                            # папку fonts могли создать только что
        load_installed()                         # всё из папки fonts программы — подключаем к программе
        first = self._baseline is None
        if first:
            self._baseline = set(files)
        was = set(self.info)
        self.info = fonts_info.families(files)
        fresh: list[str] = []
        if not first:
            known = {name.casefold() for name in QFontDatabase.families()}
            for path, info in files.items():
                if path in self._baseline or path in self._hooked:
                    continue
                self._hooked.add(path)
                names = [name for face in info.get("faces", []) for name in face["names"]]
                # шрифт установили в Windows, пока программа открыта: Qt мог его не заметить — подключаем сами
                if names and not any(name.casefold() in known for name in names) and not path.startswith(FONTS_DIR):
                    QFontDatabase.addApplicationFont(path)
                fresh += names[:1]
        for name in fresh:
            self.note_new(name)
        if first or fresh or set(self.info) != was:
            self._cyr.clear()
            self.changed.emit()
        if self._again:
            self._again = False
            self._timer.start()

    def note_new(self, family: str) -> None:
        if family in self.session_new:
            self.session_new.remove(family)
        self.session_new.insert(0, family)

    # ---------- сведения о шрифте ----------
    def kind(self, family: str) -> str:
        info = self.info.get(family.casefold())
        if info is not None and info["kind"]:
            return info["kind"]
        if QFontDatabase.isFixedPitch(family):
            return "mono"
        return fonts_info.kind_by_name(family)

    def added(self, family: str) -> float:
        info = self.info.get(family.casefold())
        return info["added"] if info else 0.0

    def is_new(self, family: str) -> bool:
        return family in self.session_new or fonts_info.is_new(self.added(family))

    def cyrillic(self, family: str) -> bool:
        if family not in self._cyr:
            self._cyr[family] = QFontDatabase.WritingSystem.Cyrillic in QFontDatabase.writingSystems(family)
        return self._cyr[family]

    @staticmethod
    def families() -> list[str]:
        """Шрифты, которые можно выбрать: без служебных и без «вертикальных» двойников Windows (@Шрифт)."""
        return [f for f in QFontDatabase.families() if not f.startswith("@") and not QFontDatabase.isPrivateFamily(f)]


def add_font_files(paths: list[str]) -> tuple[list[str], list[str]]:
    """Свои шрифты из файлов: копия в папку fonts программы (в Windows не ставятся) и сразу подключение.
    Возвращает (семейства, файлы, которые не получилось прочитать)."""
    os.makedirs(FONTS_DIR, exist_ok=True)
    added, failed = [], []
    for path in paths:
        target = os.path.join(FONTS_DIR, os.path.basename(path))
        try:
            if os.path.abspath(path) != os.path.abspath(target):
                shutil.copyfile(path, target)
        except OSError:
            failed.append(os.path.basename(path))
            continue
        font_id = QFontDatabase.addApplicationFont(target)
        names = QFontDatabase.applicationFontFamilies(font_id) if font_id >= 0 else []
        if not names:
            failed.append(os.path.basename(path))
            try:
                os.remove(target)
            except OSError:
                pass
            continue
        added += [n for n in names if n not in added]
    load_installed()
    return added, failed


# ---------- значки (рисуются на сетке 24×24) ----------
def _star_path(cx: float, cy: float, r: float) -> QPainterPath:
    import math
    path = QPainterPath()
    for i in range(10):
        a = -math.pi / 2 + i * math.pi / 5
        k = r if i % 2 == 0 else r * 0.45
        pt = QPointF(cx + k * math.cos(a), cy + k * math.sin(a))
        path.moveTo(pt) if i == 0 else path.lineTo(pt)
    path.closeSubpath()
    return path


def draw_icon(p: QPainter, name: str, box: QRectF, color, fill: bool = False) -> None:
    p.save()
    p.setRenderHint(QPainter.RenderHint.Antialiasing)
    p.translate(box.left(), box.top())
    p.scale(box.width() / 24.0, box.height() / 24.0)
    c = QColor(color)
    p.setPen(QPen(c, 1.7, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
    p.setBrush(c if fill else Qt.BrushStyle.NoBrush)
    if name == "star":
        p.drawPath(_star_path(12, 12.6, 9))
    elif name == "all":                          # буква А
        p.drawPolyline(QPolygonF([QPointF(5, 19), QPointF(11, 5), QPointF(13, 5), QPointF(19, 19)]))
        p.drawLine(QPointF(8, 14), QPointF(16, 14))
    elif name == "film":
        p.drawRoundedRect(QRectF(3.5, 5, 17, 14), 2.5, 2.5)
        p.drawPolygon(QPolygonF([QPointF(10, 9.5), QPointF(10, 14.5), QPointF(14.5, 12)]))
    elif name == "chat":
        path = QPainterPath()
        path.addRoundedRect(QRectF(4, 4, 16, 12), 2.5, 2.5)
        p.drawPath(path)
        p.drawPolyline(QPolygonF([QPointF(7, 16), QPointF(7, 20), QPointF(11.5, 16)]))
    elif name == "smile":
        p.drawEllipse(QPointF(12, 12), 8.5, 8.5)
        p.drawArc(QRectF(8.5, 9.5, 7, 7), 200 * 16, 140 * 16)
        p.setBrush(c)
        p.drawEllipse(QPointF(9, 10), 0.6, 0.6)
        p.drawEllipse(QPointF(15, 10), 0.6, 0.6)
    elif name == "pen":
        p.drawPolygon(QPolygonF([QPointF(4, 20), QPointF(8, 19), QPointF(19, 8), QPointF(16, 5), QPointF(5, 16)]))
    elif name == "search":
        p.setPen(QPen(c, 2, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawEllipse(QPointF(11, 11), 6.5, 6.5)
        p.drawLine(QPointF(16, 16), QPointF(20.5, 20.5))
    elif name == "plus":
        p.setPen(QPen(c, 2.2, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(QPointF(12, 5), QPointF(12, 19))
        p.drawLine(QPointF(5, 12), QPointF(19, 12))
    elif name == "down":
        p.setPen(QPen(c, 2, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
        p.drawLine(QPointF(12, 4), QPointF(12, 15))
        p.drawPolyline(QPolygonF([QPointF(7, 11), QPointF(12, 16), QPointF(17, 11)]))
        p.drawLine(QPointF(5, 20), QPointF(19, 20))
    elif name == "check":
        p.setPen(QPen(c, 3, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
        p.drawPolyline(QPolygonF([QPointF(5, 12.5), QPointF(9.5, 17), QPointF(19, 7.5)]))
    elif name == "dot":
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(c)
        p.drawEllipse(QPointF(12, 12), 5.5, 5.5)
    p.restore()


def icon_pixmap(name: str, color, size: int = 18, fill: bool = False) -> QPixmap:
    dpr = QGuiApplication.primaryScreen().devicePixelRatio() if QGuiApplication.primaryScreen() else 1.0
    pix = QPixmap(int(size * dpr), int(size * dpr))
    pix.setDevicePixelRatio(dpr)
    pix.fill(Qt.GlobalColor.transparent)
    p = QPainter(pix)
    draw_icon(p, name, QRectF(0, 0, size, size), color, fill)
    p.end()
    return pix


def _ui_font(base: QFont, px: float, weight: int = 400, spacing: float = 0.0) -> QFont:
    f = QFont(base)
    f.setPixelSize(int(round(px)))
    f.setWeight(QFont.Weight(weight))
    if spacing:
        f.setLetterSpacing(QFont.SpacingType.AbsoluteSpacing, spacing)
    return f


def link_text(entry: dict, busy: bool) -> str:
    """Надпись ссылки у нескачанного шрифта каталога: его размер или «качается»."""
    size = entry["font"]["size"]
    return "качается…" if busy else (fmt_size(size) if size >= 2**20 else f"{max(1, size // 1024)} КБ")


def link_rect(row: QRect, text: str, base: QFont) -> QRect:
    """Где в строке нескачанного шрифта стоит ссылка «скачать»: ширина — по надписи, чтобы та влезала целиком."""
    width = QFontMetrics(_ui_font(base, 12.5, 500)).horizontalAdvance(text) + 13 + 6 + 16
    return QRect(row.right() - 8 - width, row.center().y() - 13, width, 26)


class _Toggle(QAbstractButton):
    """Переключатель «вкл/выкл» с подписью. Ширина — по подписи, она всегда видна целиком."""

    def __init__(self, text: str, on: bool = False) -> None:
        super().__init__()
        self.setText(text)
        self.setCheckable(True)
        self.setChecked(on)
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setSizePolicy(QSizePolicy.Policy.Fixed, QSizePolicy.Policy.Fixed)

    def _font(self) -> QFont:
        return _ui_font(self.font(), 13)

    def sizeHint(self) -> QSize:
        return QSize(30 + 8 + QFontMetrics(self._font()).horizontalAdvance(self.text()) + 4, 24)

    def minimumSizeHint(self) -> QSize:
        return self.sizeHint()

    def paintEvent(self, _e) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        on = self.isChecked()
        r = QRectF(0, (self.height() - 18) / 2, 30, 18)
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(QColor(ACCENT if on else "#3a3a44"))
        p.drawRoundedRect(r, 9, 9)
        p.setBrush(QColor("#ffffff" if on else "#b9b9c4"))
        p.drawEllipse(QRectF(r.left() + (14 if on else 2), r.top() + 2, 14, 14))
        p.setFont(self._font())
        p.setPen(QColor("#d3d3dc"))
        p.drawText(QRect(38, 0, self.width() - 38, self.height()), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft, self.text())
        p.end()


class _Flow(QLayout):
    """Чипы в ряд с переносом на следующую строку."""

    def __init__(self, spacing: int = 6) -> None:
        super().__init__()
        self._items: list = []
        self._gap = spacing
        self.setContentsMargins(0, 0, 0, 0)

    def addItem(self, item) -> None:
        self._items.append(item)

    def count(self) -> int:
        return len(self._items)

    def itemAt(self, i: int):
        return self._items[i] if 0 <= i < len(self._items) else None

    def takeAt(self, i: int):
        return self._items.pop(i) if 0 <= i < len(self._items) else None

    def hasHeightForWidth(self) -> bool:
        return True

    def heightForWidth(self, width: int) -> int:
        return self._place(QRect(0, 0, width, 0), False)

    def setGeometry(self, rect: QRect) -> None:
        super().setGeometry(rect)
        self._place(rect, True)

    def sizeHint(self) -> QSize:
        return self.minimumSize()

    def minimumSize(self) -> QSize:
        size = QSize()
        for item in self._items:
            size = size.expandedTo(item.minimumSize())
        return size

    def _place(self, rect: QRect, move: bool) -> int:
        x, y, line = rect.x(), rect.y(), 0
        for item in self._items:
            hint = item.sizeHint()
            if x > rect.x() and x + hint.width() > rect.right() + 1:
                x, y, line = rect.x(), y + line + self._gap, 0
            if move:
                item.setGeometry(QRect(QPoint(x, y), hint))
            x += hint.width() + self._gap
            line = max(line, hint.height())
        return y + line - rect.y()


class _Row(QStyledItemDelegate):
    """Строка шрифта: звёздочка, название и вид, образец текста этим шрифтом; у нескачанного — кнопка «Скачать»."""

    def __init__(self, dialog) -> None:
        super().__init__(dialog.list)
        self.dialog = dialog
        self.sheet = QPixmap.fromImage(QImage(os.path.join(_HERE, "fonts_preview.png")))
        self.samples: dict = {}

    def sizeHint(self, _option, index) -> QSize:
        return QSize(200, 30 if index.data(Qt.ItemDataRole.UserRole) is None else ROW)

    def _sample(self, family: str, text: str, width: int, height: int, dpr: float) -> QPixmap:
        key = (family, text, width, height, dpr)
        pix = self.samples.get(key)
        if pix is None:
            if len(self.samples) > 500:
                self.samples.clear()
            pix = QPixmap(int(width * dpr), int(height * dpr))
            pix.setDevicePixelRatio(dpr)
            pix.fill(Qt.GlobalColor.transparent)
            font = QFont(family)
            font.setPixelSize(22)
            font.setStyleStrategy(QFont.StyleStrategy.NoFontMerging)    # нет буквы в шрифте — видно, что её нет
            p = QPainter(pix)
            p.setRenderHint(QPainter.RenderHint.TextAntialiasing)
            p.setFont(font)
            p.setPen(QColor("#f4f4f7"))
            # образец, который не влез, обрывается многоточием (ему и названию шрифта это можно)
            shown = QFontMetrics(font).elidedText(text, Qt.TextElideMode.ElideRight, width)
            p.drawText(QRect(0, 0, width, height), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft
                       | Qt.TextFlag.TextSingleLine, shown)
            p.end()
            self.samples[key] = pix
        return pix

    def paint(self, painter: QPainter, option, index) -> None:
        entry = index.data(Qt.ItemDataRole.UserRole)
        r = option.rect
        painter.save()
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        if entry is None:                        # подзаголовок группы
            painter.setPen(QColor(MUTED))
            painter.setFont(_ui_font(option.font, 10.5, 600, 0.9))
            painter.drawText(r.adjusted(10, 7, -8, 0), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft, index.data())
            painter.restore()
            return
        selected = bool(option.state & QStyle.StateFlag.State_Selected)
        hover = bool(option.state & QStyle.StateFlag.State_MouseOver)
        card = QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5)
        if selected:
            painter.setPen(QPen(QColor(ACCENT), 1))
            painter.setBrush(QColor("#1d2740"))
            painter.drawRoundedRect(card, 8, 8)
        elif hover:
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(QColor("#1b1b22"))
            painter.drawRoundedRect(card, 8, 8)
        family = entry["family"]
        ready = entry["installed"]
        fav = family in self.dialog.settings.font_favorites
        spot = QRectF(r.left() + 11, r.center().y() - 7.5, 16, 16)
        if fav:
            draw_icon(painter, "star", spot, "#ffcf4a", True)
        elif hover or selected:
            draw_icon(painter, "star", spot, "#6c6c7a")
        painter.setFont(_ui_font(option.font, 13, 500))
        painter.setPen(QColor("#f4f4f7") if ready else QColor("#c9c9d4"))
        painter.drawText(QRect(r.left() + NAME_X, r.top(), NAME_W, r.height()), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft,
                         QFontMetrics(painter.font()).elidedText(family, Qt.TextElideMode.ElideRight, NAME_W - 6))
        left = r.left() + NAME_X + NAME_W + 8
        link = None
        if ready and fixed_size(family):           # точечный шрифт: предупреждаем прямо в списке
            painter.setFont(_ui_font(option.font, 11, 600))
            tag = "не увеличивается"
            tw = QFontMetrics(painter.font()).horizontalAdvance(tag) + 14
            spot = QRectF(r.right() - 8 - tw, r.center().y() - 10, tw, 20)
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(QColor("#4a3412"))
            painter.drawRoundedRect(spot, 6, 6)
            painter.setPen(QColor("#ffb454"))
            painter.drawText(spot, Qt.AlignmentFlag.AlignCenter, tag)
            r = QRect(r.left(), r.top(), r.width() - int(tw) - 10, r.height())   # образец — левее пометки
        if not ready:
            text = link_text(entry, family in self.dialog.loading)
            link = link_rect(r, text, option.font)
        right = (link.left() - 8) if link is not None else r.right() - 8
        box = QRect(left, r.top() + 1, max(0, right - left), r.height() - 2)
        if ready:
            dpr = painter.device().devicePixelRatioF() if painter.device() is not None else 1.0
            if box.width() > 20:
                painter.drawPixmap(box.topLeft(), self._sample(family, self.dialog.sample_text(), box.width(), box.height(), dpr))
        elif entry.get("row") is not None:       # шрифт каталога ещё не скачан: образец — из заранее нарисованной картинки
            painter.setClipRect(box)
            painter.setOpacity(0.7)
            painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
            k = 0.9                              # картинка каталога нарисована крупнее строки — уменьшаем под неё
            painter.drawPixmap(QRectF(box.left(), box.center().y() - ROW_H * k / 2 + 1, ROW_W * k, ROW_H * k), self.sheet,
                               QRectF(0, entry["row"] * ROW_H, ROW_W, ROW_H))
            painter.setOpacity(1.0)
            painter.setClipping(False)
        if link is not None:
            busy = family in self.dialog.loading
            painter.setFont(_ui_font(option.font, 12.5, 500))
            painter.setPen(QColor("#a9c4ff"))
            x = link.left() + 8
            if not busy:
                draw_icon(painter, "down", QRectF(x, link.center().y() - 6, 13, 13), "#a9c4ff")
            painter.drawText(QRect(x + 19, link.top(), link.width() - 27, link.height()),
                             Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft, text)
        painter.restore()


class _FontList(QListWidget):
    """Список шрифтов: щелчок по звёздочке — избранное, по «Скачать» — скачивание; строки можно тащить на категорию."""

    starClicked = Signal(str)
    pillClicked = Signal(str)
    hovered = Signal(object)                     # шрифт под мышью (семейство) или None — мышь ушла со списка

    def __init__(self) -> None:
        super().__init__()
        self.setObjectName("fmList")
        self.setMouseTracking(True)
        self.setDragEnabled(True)
        self.setSelectionMode(QAbstractItemView.SelectionMode.ExtendedSelection)
        self.setVerticalScrollMode(QAbstractItemView.ScrollMode.ScrollPerPixel)
        self.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.setFrameShape(QFrame.Shape.NoFrame)
        self._hot: str | None = None

    def families(self) -> list[str]:
        return [e["family"] for e in (i.data(Qt.ItemDataRole.UserRole) for i in self.selectedItems()) if e]

    def _zone(self, pos) -> tuple[str, dict] | None:
        item = self.itemAt(pos)
        entry = item.data(Qt.ItemDataRole.UserRole) if item is not None else None
        if entry is None:
            return None
        rect = self.visualItemRect(item)
        if pos.x() < rect.left() + STAR_W:
            return "star", entry
        if not entry["installed"]:
            busy = self.window().loading if hasattr(self.window(), "loading") else ()
            if link_rect(rect, link_text(entry, entry["family"] in busy), self.font()).contains(pos):
                return "pill", entry
        return None

    def mousePressEvent(self, e) -> None:
        zone = self._zone(e.position().toPoint()) if e.button() == Qt.MouseButton.LeftButton else None
        self._hot = zone[0] if zone else None
        if self._hot:
            return
        super().mousePressEvent(e)

    def mouseReleaseEvent(self, e) -> None:
        if self._hot:
            zone = self._zone(e.position().toPoint())
            if zone and zone[0] == self._hot:
                (self.starClicked if self._hot == "star" else self.pillClicked).emit(zone[1]["family"])
            self._hot = None
            return
        super().mouseReleaseEvent(e)

    def mouseMoveEvent(self, e) -> None:
        if self._hot:
            return
        zone = self._zone(e.position().toPoint()) if not e.buttons() else None
        self.viewport().setCursor(Qt.CursorShape.PointingHandCursor if zone else Qt.CursorShape.ArrowCursor)
        if not e.buttons():
            item = self.itemAt(e.position().toPoint())
            entry = item.data(Qt.ItemDataRole.UserRole) if item is not None else None
            self.hovered.emit(entry["family"] if entry and entry["installed"] else None)
        super().mouseMoveEvent(e)

    def leaveEvent(self, e) -> None:
        self.hovered.emit(None)
        super().leaveEvent(e)

    def startDrag(self, _actions) -> None:
        names = self.families()
        if not names:
            return
        data = QMimeData()
        data.setData(MIME, "\n".join(names).encode("utf-8"))
        drag = QDrag(self)
        drag.setMimeData(data)
        drag.exec(Qt.DropAction.CopyAction)


KEY, ICON, COUNT = Qt.ItemDataRole.UserRole, Qt.ItemDataRole.UserRole + 1, Qt.ItemDataRole.UserRole + 2


class _SectionRow(QStyledItemDelegate):
    """Раздел слева: значок или цветная точка, название, справа — сколько в нём шрифтов."""

    def sizeHint(self, _option, index) -> QSize:
        return QSize(100, 38 if index.data(KEY) is None else 32)

    def paint(self, painter: QPainter, option, index) -> None:
        r = option.rect
        key = index.data(KEY)
        painter.save()
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        if key is None:                          # заголовок группы; у «Моих категорий» справа «+»
            painter.setPen(QColor(MUTED))
            painter.setFont(_ui_font(option.font, 10.5, 600, 0.9))
            painter.drawText(r.adjusted(9, 12, 0, 0), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft, index.data())
            if index.data(ICON) == "plus":
                draw_icon(painter, "plus", QRectF(r.right() - 21, r.top() + 17, 14, 14), "#b4b4c0")
            painter.restore()
            return
        selected = bool(option.state & QStyle.StateFlag.State_Selected)
        hover = bool(option.state & QStyle.StateFlag.State_MouseOver)
        card = QRectF(r).adjusted(0, 0.5, 0, -0.5)
        if selected or hover:
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(QColor("#24324f" if selected else "#1b1b22"))
            painter.drawRoundedRect(card, 7, 7)
        text = QColor("#ffffff" if selected else "#d3d3dc")
        icon = index.data(ICON) or ""
        spot = QRectF(r.left() + 9, r.center().y() - 8, 16, 16)
        if icon.startswith("#"):
            draw_icon(painter, "dot", spot, icon)
        elif icon:
            draw_icon(painter, icon, spot, text)
        count = str(index.data(COUNT))
        painter.setFont(_ui_font(option.font, 12))
        painter.setPen(QColor("#c5d6ff" if selected else MUTED))
        painter.drawText(r.adjusted(0, 0, -8, 0), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignRight, count)
        painter.setFont(_ui_font(option.font, 13, 600 if selected else 400))
        painter.setPen(text)
        room = r.width() - 34 - 14 - QFontMetrics(_ui_font(option.font, 12)).horizontalAdvance(count)
        painter.drawText(QRect(r.left() + 34, r.top(), max(10, room), r.height()), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft,
                         QFontMetrics(painter.font()).elidedText(index.data(), Qt.TextElideMode.ElideRight, max(10, room)))
        painter.restore()


class _Sections(QListWidget):
    """Разделы слева. На свою категорию и на «Избранное» можно бросить шрифты из списка."""

    dropped = Signal(str, list)                  # ключ раздела, семейства
    plusClicked = Signal()

    def __init__(self) -> None:
        super().__init__()
        self.setObjectName("fmList")
        self.setAcceptDrops(True)
        self.setMouseTracking(True)
        self.setFrameShape(QFrame.Shape.NoFrame)
        self.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.setItemDelegate(_SectionRow(self))

    def mousePressEvent(self, e) -> None:
        item = self.itemAt(e.position().toPoint())
        if item is not None and item.data(KEY) is None:
            if item.data(ICON) == "plus" and e.position().x() > self.viewport().width() - 28:
                self.plusClicked.emit()
            return
        super().mousePressEvent(e)

    def _target(self, pos) -> str | None:
        item = self.itemAt(pos)
        key = item.data(KEY) if item is not None else None
        return key if isinstance(key, str) and (key == "fav" or key.startswith("my:")) else None

    def dragEnterEvent(self, e) -> None:
        if e.mimeData().hasFormat(MIME):
            e.acceptProposedAction()

    def dragMoveEvent(self, e) -> None:
        if e.mimeData().hasFormat(MIME) and self._target(e.position().toPoint()):
            e.acceptProposedAction()
        else:
            e.ignore()

    def dropEvent(self, e) -> None:
        key = self._target(e.position().toPoint())
        if key and e.mimeData().hasFormat(MIME):
            names = bytes(e.mimeData().data(MIME)).decode("utf-8").split("\n")
            e.acceptProposedAction()
            self.dropped.emit(key, [n for n in names if n])


class _Preview(QWidget):
    """Карточка справа: выбранный шрифт крупно — образец и алфавит с цифрами."""

    def __init__(self, sheet: QPixmap) -> None:
        super().__init__()
        self.setFixedHeight(158)
        self.sheet = sheet
        self.entry: dict | None = None
        self.text = DEFAULT_SAMPLE

    def show_font(self, entry: dict | None, text: str) -> None:
        self.entry, self.text = entry, text
        self.update()

    def paintEvent(self, _e) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        r = QRectF(self.rect()).adjusted(0.5, 0.5, -0.5, -0.5)
        p.setPen(QPen(QColor("#24242c"), 1))
        p.setBrush(QColor("#0c0c0f"))
        p.drawRoundedRect(r, 8, 8)
        inner = self.rect().adjusted(14, 12, -14, -12)
        entry = self.entry
        if entry is None:
            p.setPen(QColor(MUTED))
            p.drawText(inner, Qt.AlignmentFlag.AlignCenter | Qt.TextFlag.TextWordWrap, "Выберите шрифт в списке")
        elif entry["installed"]:
            font = QFont(entry["family"])
            font.setStyleStrategy(QFont.StyleStrategy.NoFontMerging)
            font.setPixelSize(25)
            p.setFont(font)
            p.setPen(QColor("#ffffff"))
            p.setClipRect(inner.adjusted(0, 0, 0, -22))
            p.drawText(inner.adjusted(0, 0, 0, -22), Qt.AlignmentFlag.AlignTop | Qt.AlignmentFlag.AlignLeft | Qt.TextFlag.TextWordWrap, self.text)
            p.setClipRect(inner)
            font.setPixelSize(13)
            p.setFont(font)
            p.setPen(QColor(MUTED))
            p.drawText(inner, Qt.AlignmentFlag.AlignBottom | Qt.AlignmentFlag.AlignLeft | Qt.TextFlag.TextSingleLine, "АаБбВв AaBb 0123456789")
        else:
            if entry.get("row") is not None:
                p.setClipRect(inner)                 # образец из заранее нарисованной картинки каталога, в полный размер
                p.drawPixmap(inner.left(), inner.top() + 2, self.sheet, 0, entry["row"] * ROW_H, ROW_W, ROW_H)
            p.setClipRect(self.rect())
            p.setFont(_ui_font(self.font(), 12))
            p.setPen(QColor(MUTED))
            p.drawText(inner, Qt.AlignmentFlag.AlignBottom | Qt.AlignmentFlag.AlignLeft | Qt.TextFlag.TextWordWrap,
                       "Шрифт из каталога, ещё не скачан")
        p.end()


STYLE = """
QDialog#fontsDialog { background: #15151a; }
#fmHead { border-bottom: 1px solid #24242c; }
#fmNav { background: #121216; border-right: 1px solid #24242c; }
#fmAside { background: #121216; border-left: 1px solid #24242c; }
#fmAside QWidget#fmFlow, #fmBar QWidget#fmFlow { background: transparent; }
#fmBar { border-bottom: 1px solid #24242c; }
#fmFoot { border-top: 1px solid #24242c; }
#fmField { background: #1b1b21; border: 1px solid #2e2e38; border-radius: 8px; }
#fmField QLineEdit { background: transparent; border: none; padding: 0; color: #f4f4f7; font-size: 13px; }
#fmField QLabel { color: #9a9aa8; font-size: 12px; }
QListWidget#fmList { background: transparent; border: none; outline: none; }
QListWidget#fmList::item { padding: 0; border: none; background: transparent; }
QListWidget#fmList::item:selected { background: transparent; }
QPushButton#fmChip { min-height: 25px; max-height: 25px; padding: 0 11px; border-radius: 13px; border: 1px solid #2e2e38;
    background: transparent; color: #d3d3dc; font-size: 12px; font-weight: 400; }
QPushButton#fmChip:hover { border-color: #4a4a57; }
QPushButton#fmChip:checked { background: #3d62a8; border-color: #3d62a8; color: #ffffff; font-weight: 600; }
QPushButton#fmText { min-height: 26px; max-height: 26px; padding: 0 7px; border: none; border-radius: 6px; background: transparent;
    color: #a9c4ff; font-size: 12.5px; font-weight: 400; text-align: left; }
QPushButton#fmText:hover { background: #1b1b22; color: #c5d6ff; }
QPushButton#fmText:disabled { color: #6c6c7a; }
QPushButton#fmTag { min-height: 24px; max-height: 24px; padding: 0 8px; border-radius: 12px; border: none; background: #1f1f27; color: #f4f4f7; font-size: 12px; font-weight: 400; }
QPushButton#fmTag:hover { background: #3a2226; color: #ffb0b0; }
QPushButton#fmStar { min-width: 30px; max-width: 30px; min-height: 30px; max-height: 30px; padding: 0; border-radius: 6px; border: none; background: transparent; }
QPushButton#fmStar:hover { background: #1f1f27; }
QPushButton#fmBtn, QPushButton#primaryButton[fm="true"] { min-height: 30px; max-height: 30px; border-radius: 8px; font-size: 13px; padding: 0 14px; }
QPushButton#fmBtn { border: 1px solid #2e2e38; background: transparent; color: #d3d3dc; font-weight: 400; }
QPushButton#fmBtn:hover { border-color: #4a4a57; color: #ffffff; }
#fmName { color: #ffffff; font-size: 16px; font-weight: 600; }
#fmMeta { color: #9a9aa8; font-size: 12px; }
#fmGood { background: #16281f; color: #8fe0ac; border-radius: 11px; padding: 4px 8px; font-size: 11.5px; font-weight: 500; }
#fmBad { background: #2a1d1f; color: #ffb0b0; border-radius: 11px; padding: 4px 8px; font-size: 11.5px; font-weight: 500; }
#fmPlain { background: #1f1f27; color: #d3d3dc; border-radius: 11px; padding: 4px 8px; font-size: 11.5px; }
#fmEmpty { color: #9a9aa8; font-size: 13px; }
"""


def fit_size(widget) -> QSize:
    """Размер окна под экран: около 0,58 его ширины и 0,7 высоты, в разумных пределах."""
    screen = (widget.screen() if widget is not None else None) or QGuiApplication.primaryScreen()
    if screen is None:
        return QSize(1060, 680)
    area = screen.availableGeometry()
    width = max(940, min(1700, int(area.width() * 0.58)))
    height = max(580, min(1150, int(area.height() * 0.7)))
    return QSize(min(width, area.width() - 60), min(height, area.height() - 80))


class FontsDialog(QDialog):
    """Окно меню шрифтов. После exec(): self.family — выбранный шрифт или None.

    on_try(семейство | None) — примерка: шрифт, на котором стоит выделение, сразу виден на видео; None — вернуть как было.
    download(шрифты каталога, что сделать потом) — скачивание в фоне."""

    def __init__(self, parent, settings, library: FontLibrary, current: str = "", sample: str = "",
                 on_try=None, download=None) -> None:
        super().__init__(parent)
        self.setObjectName("fontsDialog")
        self.setWindowTitle("Шрифты")
        self.resize(fit_size(parent))            # под экран: на большом мониторе окно крупнее, на маленьком — меньше
        self.setMinimumSize(860, 500)
        self.setStyleSheet(STYLE)
        self.settings, self.library = settings, library
        self.on_try, self.download = on_try, download
        self.family: str | None = None
        self.current = current
        self.loading: set[str] = set()
        self.late_apply = None                   # чем применить шрифт, если окно закрыли, пока он качался
        self._apply_after: str | None = None
        self._tried: str | None = None
        self._filling = False
        self.section = "all"
        self.shown = 0
        self._styles: dict[str, int] = {}

        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(0)

        # ----- шапка: поиск и образец -----
        head = QWidget()
        head.setObjectName("fmHead")
        head.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        head.setFixedHeight(52)
        top = QHBoxLayout(head)
        top.setContentsMargins(12, 0, 14, 0)
        top.setSpacing(10)
        self.search = QLineEdit()
        self.search.setPlaceholderText("Поиск по названию")
        self.search.setClearButtonEnabled(True)
        self.search.textChanged.connect(lambda _t: self._fill())
        self.search.installEventFilter(self)
        glass = QLabel()
        glass.setPixmap(icon_pixmap("search", MUTED, 15))
        self.search.setToolTip("Поиск по названию шрифта (Ctrl+F)")
        top.addWidget(self._field(glass, self.search), 1)
        self.sample = QLineEdit(sample.strip().splitlines()[0][:80] if sample.strip() else "")
        self.sample.setPlaceholderText(DEFAULT_SAMPLE)
        self.sample.setClearButtonEnabled(True)
        self.sample.setToolTip("Текст образца: каждая строка списка показывает его своим шрифтом")
        self.sample.textChanged.connect(self._sample_changed)
        box = self._field(QLabel("Образец"), self.sample)
        box.setMinimumWidth(220)
        box.setMaximumWidth(360)
        top.addWidget(box, 1)
        self.cyr = _Toggle("Русские буквы", bool(settings.font_cyr))
        self.cyr.setToolTip("Показывать только шрифты, в которых есть русские буквы")
        self.cyr.toggled.connect(self._cyr_toggled)
        top.addSpacing(4)
        top.addWidget(self.cyr)
        # примерка на видео: шрифт под мышью и выбранный в списке сразу видны на видео
        self.on_video = _Toggle("Показывать на видео", bool(getattr(settings, "font_on_video", True)))
        self.on_video.setToolTip("Шрифт под мышью и выбранный в списке сразу виден на видео. «Закрыть» вернёт прежний")
        self.on_video.toggled.connect(self._on_video_toggled)
        self.on_video.setVisible(on_try is not None)
        top.addSpacing(4)
        top.addWidget(self.on_video)
        root.addWidget(head)
        QShortcut(QKeySequence(QKeySequence.StandardKey.Find), self, activated=lambda: (self.search.setFocus(), self.search.selectAll()))

        body = QHBoxLayout()
        body.setContentsMargins(0, 0, 0, 0)
        body.setSpacing(0)
        root.addLayout(body, 1)

        # ----- слева: разделы -----
        nav = QWidget()
        nav.setObjectName("fmNav")
        nav.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        nav.setFixedWidth(206)
        col = QVBoxLayout(nav)
        col.setContentsMargins(8, 10, 8, 10)
        col.setSpacing(4)
        self.sections = _Sections()
        self.sections.currentItemChanged.connect(self._section_changed)
        self.sections.setContextMenuPolicy(Qt.ContextMenuPolicy.CustomContextMenu)
        self.sections.customContextMenuRequested.connect(self._section_menu)
        self.sections.dropped.connect(self._dropped)
        self.sections.plusClicked.connect(self._add_category)
        col.addWidget(self.sections, 1)
        add = QPushButton(" Добавить шрифт…")
        add.setObjectName("fmText")
        add.setCursor(Qt.CursorShape.PointingHandCursor)
        add.setIcon(QIcon(icon_pixmap("plus", "#a9c4ff", 13)))
        add.setToolTip("Свои шрифты из файлов (.ttf, .otf): копируются в папку fonts программы и сразу появляются в меню.\n"
                       "В Windows они не устанавливаются.")
        add.clicked.connect(self._add_files)
        col.addWidget(add)
        body.addWidget(nav)

        # ----- посередине: фильтры и список -----
        mid = QVBoxLayout()
        mid.setContentsMargins(0, 0, 0, 0)
        mid.setSpacing(0)
        bar = QWidget()
        bar.setObjectName("fmBar")
        bar.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        holder = QVBoxLayout(bar)
        holder.setContentsMargins(12, 9, 12, 9)
        strip = QWidget()                        # чипы переносятся на вторую строку, если окно узкое, — не обрезаются
        strip.setObjectName("fmFlow")
        chips = _Flow(6)
        strip.setLayout(chips)
        policy = QSizePolicy(QSizePolicy.Policy.Preferred, QSizePolicy.Policy.Minimum)
        policy.setHeightForWidth(True)
        strip.setSizePolicy(policy)
        holder.addWidget(strip)
        self.kinds = QButtonGroup(self)
        self.kinds.setExclusive(True)
        self._kind = None
        for key_, title in ((None, "Все"), ("sans", "Без засечек"), ("serif", "С засечками"), ("hand", "Рукописные"),
                            ("mono", "Моно"), ("", "Прочие")):
            chip = QPushButton(title)
            chip.setObjectName("fmChip")
            chip.setCheckable(True)
            chip.setChecked(key_ is None)
            chip.setCursor(Qt.CursorShape.PointingHandCursor)
            chip.setProperty("kind", "any" if key_ is None else key_)
            chip.clicked.connect(lambda _=False, k=key_: self._set_kind(k))
            if key_ == "":
                chip.setToolTip("Шрифты, вид которых определить не удалось: декоративные, символьные и те, чей автор "
                                "не записал вид в файл")
            chip.setSizePolicy(QSizePolicy.Policy.Fixed, QSizePolicy.Policy.Fixed)
            self.kinds.addButton(chip)
            chips.addWidget(chip)
        mid.addWidget(bar)
        self.list = _FontList()
        self.list.setItemDelegate(_Row(self))
        self.list.starClicked.connect(self._toggle_fav)
        self.list.pillClicked.connect(lambda family: self._download([self.entries[family]["font"]]))
        self._hover_family = None
        self._hover_timer = QTimer(self)        # примерка под мышью — когда мышь задержалась, а не на каждой строке
        self._hover_timer.setSingleShot(True)
        self._hover_timer.setInterval(140)
        self._hover_timer.timeout.connect(self._hover_show)
        self.list.hovered.connect(self._hovered)
        self.list.itemDoubleClicked.connect(lambda _i: self._apply())
        self.list.itemSelectionChanged.connect(self._selection)
        self.list.setContextMenuPolicy(Qt.ContextMenuPolicy.CustomContextMenu)
        self.list.customContextMenuRequested.connect(self._font_menu)
        self.empty = QLabel(self.list)
        self.empty.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.empty.setWordWrap(True)
        self.empty.setObjectName("fmEmpty")
        self.empty.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents)
        wrap = QVBoxLayout()
        wrap.setContentsMargins(8, 4, 3, 4)
        wrap.addWidget(self.list)
        mid.addLayout(wrap, 1)
        self.foot = QWidget()                    # раздел каталога: скачать всё, чего ещё нет
        self.foot.setObjectName("fmFoot")
        self.foot.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        self.foot.setFixedHeight(40)
        foot = QHBoxLayout(self.foot)
        foot.setContentsMargins(12, 0, 8, 0)
        self.foot_note = QLabel()
        self.foot_note.setObjectName("fmMeta")
        self.all_btn = QPushButton()
        self.all_btn.setObjectName("fmText")
        self.all_btn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.all_btn.setIcon(QIcon(icon_pixmap("down", "#a9c4ff", 12)))
        self.all_btn.clicked.connect(self._download_all)
        foot.addWidget(self.foot_note, 1)
        foot.addWidget(self.all_btn)
        mid.addWidget(self.foot)
        body.addLayout(mid, 1)

        # ----- справа: выбранный шрифт -----
        aside = QWidget()
        aside.setObjectName("fmAside")
        aside.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        aside.setFixedWidth(264)
        side = QVBoxLayout(aside)
        side.setContentsMargins(13, 13, 13, 13)
        side.setSpacing(10)
        self.preview = _Preview(self.list.itemDelegate().sheet)
        side.addWidget(self.preview)
        title = QHBoxLayout()
        title.setSpacing(6)
        names = QVBoxLayout()
        names.setSpacing(2)
        self.name = QLabel()
        self.name.setObjectName("fmName")
        self.meta_label = QLabel()
        self.meta_label.setObjectName("fmMeta")
        self.meta_label.setWordWrap(True)
        names.addWidget(self.name)
        names.addWidget(self.meta_label)
        title.addLayout(names, 1)
        self.star = QPushButton()
        self.star.setObjectName("fmStar")
        self.star.setCursor(Qt.CursorShape.PointingHandCursor)
        self.star.clicked.connect(lambda: self._entry() and self._toggle_fav(self._entry()["family"], self.list.families()))
        title.addWidget(self.star, 0, Qt.AlignmentFlag.AlignTop)
        side.addLayout(title)
        self.badges = QWidget()
        self.badges.setObjectName("fmFlow")
        self.badges.setSizePolicy(self._hfw())
        self.badge_flow = _Flow(5)
        self.badges.setLayout(self.badge_flow)
        side.addWidget(self.badges)
        self.cats = QWidget()
        self.cats.setObjectName("fmFlow")
        self.cats.setSizePolicy(self._hfw())
        self.cat_flow = _Flow(5)
        self.cats.setLayout(self.cat_flow)
        side.addWidget(self.cats)
        side.addStretch(1)
        buttons = QHBoxLayout()
        buttons.setSpacing(6)
        close = QPushButton("Закрыть")
        close.setObjectName("fmBtn")
        close.clicked.connect(self.reject)
        self.apply_btn = QPushButton("Применить")
        self.apply_btn.setObjectName("primaryButton")
        self.apply_btn.setProperty("fm", True)
        self.apply_btn.clicked.connect(self._apply)
        for b in (add, self.all_btn, close, self.apply_btn, self.star):
            b.setAutoDefault(False)
        buttons.addStretch(1)
        buttons.addWidget(close)
        buttons.addWidget(self.apply_btn)
        side.addLayout(buttons)
        body.addWidget(aside)

        library.changed.connect(self._library_changed)
        QGuiApplication.instance().fontDatabaseChanged.connect(self._fonts_changed)
        self._refill = QTimer(self)
        self._refill.setSingleShot(True)
        self._refill.setInterval(120)
        self._refill.timeout.connect(self._rebuild)
        self._build_entries()
        self._fill_sections()
        self._fill(select=current)
        self.search.setFocus()
        library.rescan()                         # пока окно было закрыто, шрифты могли поставить

    @staticmethod
    def _hfw() -> QSizePolicy:
        """Высота по ширине: ряд чипов сам становится выше, когда они переносятся на новую строку."""
        policy = QSizePolicy(QSizePolicy.Policy.Preferred, QSizePolicy.Policy.Minimum)
        policy.setHeightForWidth(True)
        return policy

    @staticmethod
    def _field(*widgets) -> QFrame:
        box = QFrame()
        box.setObjectName("fmField")
        box.setFixedHeight(32)
        row = QHBoxLayout(box)
        row.setContentsMargins(10, 0, 6, 0)
        row.setSpacing(7)
        for w in widgets:
            row.addWidget(w, 1 if isinstance(w, QLineEdit) else 0)
        return box

    # ---------- данные ----------
    def sample_text(self) -> str:
        return self.sample.text().strip() or DEFAULT_SAMPLE

    def _sample_changed(self, _text: str = "") -> None:
        self.list.viewport().update()
        self.preview.show_font(self._entry(), self.sample_text())

    def kind_of(self, entry: dict) -> str:
        return self.library.kind(entry["family"]) if entry["installed"] else fonts_info.kind_by_name(entry["family"])

    def meta(self, entry: dict) -> str:
        """Подпись под названием: вид шрифта и откуда он."""
        kind = {"sans": "Без засечек", "serif": "С засечками", "hand": "Рукописный", "mono": "Моноширинный"}.get(self.kind_of(entry), "")
        where = "каталог" if not entry["installed"] else ""
        return " · ".join(part for part in (kind, where) if part) or "Шрифт"

    def _style_count(self, family: str) -> int:
        if family not in self._styles:
            self._styles[family] = max(1, len(QFontDatabase.styles(family)))
        return self._styles[family]

    def _build_entries(self) -> None:
        """Все шрифты: подключённые к программе и те из каталога, что ещё не скачаны."""
        have = self.library.families()
        low = {f.casefold(): f for f in have}
        catalog = {}
        for row, font in enumerate(FONTS):
            catalog[font["family"].casefold()] = (row, font)
        self.entries: dict[str, dict] = {}
        for family in have:
            hit = catalog.get(family.casefold())
            self.entries[family] = {"family": family, "installed": True, "row": hit[0] if hit else None,
                                    "font": hit[1] if hit else None}
        for key, (row, font) in catalog.items():
            if key not in low:
                # файл мог скачаться, а Qt ещё не подключить — считаем скачанным только то, что уже можно выбрать
                self.entries[font["family"]] = {"family": font["family"], "installed": False, "row": row, "font": font}

    def _by_recent(self, names: list[str]) -> list[str]:
        """Недавние — первыми: сначала шрифты, которые применяли последними, потом недавно добавленные,
        дальше — в том порядке, в каком пришли."""
        used = {f: n for n, f in enumerate(self.settings.font_recent)}
        fresh = {f: n for n, f in enumerate(self.library.session_new)}

        def rank(pair):
            n, f = pair
            if f in used:
                return (0, used[f], 0.0, n)
            if self.entries[f]["installed"] and self.library.is_new(f):
                return (1, fresh.get(f, len(fresh)), -self.library.added(f), n)
            return (2, 0, 0.0, n)
        return [f for _n, f in sorted(enumerate(names), key=rank)]

    def _members(self, key: str) -> list[str]:
        """Шрифты раздела — по порядку показа, без учёта поиска и фильтров."""
        if key == "all":
            return self._by_recent([f for f in sorted(self.entries, key=str.casefold) if self.entries[f]["installed"]])
        if key == "fav":
            return self._by_recent([f for f in self.settings.font_favorites if f in self.entries])
        if key.startswith("cat:"):
            return self._by_recent([f["family"] for f in FONTS if f["category"] == key[4:] and f["family"] in self.entries])
        if key.startswith("my:"):
            return self._by_recent([f for f in self.settings.font_categories.get(key[3:], []) if f in self.entries])
        return []

    def _passes(self, family: str) -> bool:
        entry = self.entries[family]
        text = self.search.text().strip().casefold()
        if text and text not in family.casefold():
            return False
        if self.cyr.isChecked() and entry["installed"] and not self.library.cyrillic(family):
            return False                         # в каталоге все шрифты с русскими буквами
        if self._kind is not None and self.kind_of(entry) != self._kind:
            return False
        return True

    def _filtered(self) -> bool:
        return bool(self.search.text().strip() or self.cyr.isChecked() or self._kind is not None)

    def _set_kind(self, kind) -> None:
        self._kind = kind
        self._fill()

    # ---------- разделы ----------
    def _color(self, category: str) -> str:
        colors = self.settings.font_category_colors
        if category not in colors:
            used = set(colors.values())
            colors[category] = next((c for c in DOTS if c not in used), DOTS[len(colors) % len(DOTS)])
        return colors[category]

    def _fill_sections(self) -> None:
        keep = self.section
        self.sections.blockSignals(True)
        self.sections.clear()

        def add(key, title: str, icon: str = "", count=0) -> None:
            item = QListWidgetItem(title)
            item.setData(KEY, key)
            item.setData(ICON, icon)
            item.setData(COUNT, count)
            if key is None:
                item.setFlags(Qt.ItemFlag.ItemIsEnabled)
            self.sections.addItem(item)

        add("all", "Все шрифты", "all", len(self._members("all")))
        add("fav", "Избранное", "star", len(self._members("fav")))
        add(None, "КАТАЛОГ")
        for name in dict.fromkeys(f["category"] for f in FONTS):
            add("cat:" + name, name, CATALOG_ICONS.get(name, "all"), len(self._members("cat:" + name)))
        add(None, "МОИ КАТЕГОРИИ", "plus")
        for name in self.settings.font_categories:
            add("my:" + name, name, self._color(name), len(self._members("my:" + name)))
        self.sections.blockSignals(False)
        self._select_section(keep)

    def _select_section(self, key: str) -> None:
        for i in range(self.sections.count()):
            if self.sections.item(i).data(KEY) == key:
                self.sections.blockSignals(True)
                self.sections.setCurrentRow(i)
                self.sections.blockSignals(False)
                self.section = key
                return
        self.section = "all"
        self.sections.blockSignals(True)
        self.sections.setCurrentRow(0)
        self.sections.blockSignals(False)

    def _section_changed(self, item, _before=None) -> None:
        key = item.data(KEY) if item is not None else None
        if key is None:
            return
        self.section = key
        self._fill()

    def _section_title(self) -> str:
        key = self.section
        return {"all": "Все шрифты", "fav": "Избранное"}.get(key, key.split(":", 1)[-1])

    def _ask_name(self, title: str, text: str = "") -> str | None:
        name, ok = QInputDialog.getText(self, title, "Название категории", text=text)
        name = name.strip()[:40]
        if not ok or not name:
            return None
        if name in self.settings.font_categories and name != text:
            QMessageBox.information(self, title, f"Категория «{name}» уже есть.")
            return None
        return name

    def _new_category(self, fonts: list[str] | None = None) -> str | None:
        name = self._ask_name("Новая категория")
        if name is None:
            return None
        self.settings.font_categories[name] = list(fonts or [])
        self._color(name)
        self._save()
        return name

    def _add_category(self) -> None:
        name = self._new_category()
        if name:
            self._fill_sections()
            self._select_section("my:" + name)
            self._fill()

    def _section_menu(self, pos) -> None:
        item = self.sections.itemAt(pos)
        key = item.data(KEY) if item is not None else None
        menu = QMenu(self)
        if not isinstance(key, str) or not key.startswith("my:"):
            menu.addAction("Новая категория…").triggered.connect(self._add_category)
            menu.exec(self.sections.mapToGlobal(pos))
            return
        name = key[3:]
        rename = menu.addAction("Переименовать…")
        colors = menu.addMenu("Цвет метки")
        for color in DOTS:
            act = colors.addAction(QIcon(icon_pixmap("dot", color, 16)), "")
            act.setCheckable(True)
            act.setChecked(self._color(name) == color)
            act.triggered.connect(lambda _=False, c=color: self._set_color(name, c))
        menu.addSeparator()
        delete = menu.addAction("Удалить категорию")
        chosen = menu.exec(self.sections.mapToGlobal(pos))
        if chosen is rename:
            new = self._ask_name("Переименовать категорию", name)
            if not new or new == name:
                return
            self.settings.font_categories = {(new if k == name else k): v for k, v in self.settings.font_categories.items()}
            if name in self.settings.font_category_colors:
                self.settings.font_category_colors[new] = self.settings.font_category_colors.pop(name)
            if self.section == key:
                self.section = "my:" + new
        elif chosen is delete:
            count = len(self.settings.font_categories.get(name, []))
            if count and QMessageBox.question(self, "Удалить категорию",
                                              f"Удалить категорию «{name}»? Сами шрифты останутся.") != QMessageBox.StandardButton.Yes:
                return
            self.settings.font_categories.pop(name, None)
            self.settings.font_category_colors.pop(name, None)
        else:
            return
        self._save()
        self._fill_sections()
        self._fill()

    def _set_color(self, category: str, color: str) -> None:
        self.settings.font_category_colors[category] = color
        self._save()
        self._fill_sections()
        self._show_entry()

    def _dropped(self, key: str, names: list[str]) -> None:
        if key != "fav":
            self._put(key[3:], names, True)
            return
        for name in names:
            if name not in self.settings.font_favorites:
                self.settings.font_favorites.append(name)
        self._save()
        self._fill_sections()
        self._fill()

    def _put(self, category: str, names: list[str], on: bool) -> None:
        have = self.settings.font_categories.setdefault(category, [])
        for name in names:
            if on and name not in have:
                have.append(name)
            elif not on and name in have:
                have.remove(name)
        self._save()
        self._fill_sections()
        if self.section == "my:" + category:
            self._fill()
        else:
            self._show_entry()

    def _save(self) -> None:
        try:
            self.settings.save()
        except OSError:
            pass

    # ---------- список ----------
    def _rows(self) -> list:
        """Что показать: семейства и подзаголовки (строки, начинающиеся с «#»)."""
        names = [f for f in self._members(self.section) if self._passes(f)]
        rows: list = []
        if self.section == "all":                # избранные — отдельной группой сверху
            favs = [f for f in names if f in self.settings.font_favorites]
            rest = [f for f in names if f not in self.settings.font_favorites]
            if favs:
                rows += [f"#ИЗБРАННЫЕ · {len(favs)}"] + favs
            if rest:
                rows += [f"#ВСЕ ШРИФТЫ · {len(rest)}"] + rest
            if self.search.text().strip():       # поиск по всем шрифтам находит и те, что ещё лежат в каталоге
                more = [f for f in sorted(self.entries, key=str.casefold) if not self.entries[f]["installed"] and self._passes(f)]
                if more:
                    rows += [f"#В КАТАЛОГЕ · {len(more)}"] + more
        elif names:
            rows += [f"#{self._section_title().upper()} · {len(names)}"] + names
        return rows

    def _fill(self, select: str | None = None) -> None:
        keep = select or (self.list.families() or [None])[0]
        self._filling = True
        self.list.clear()
        shown = 0
        for row in self._rows():
            item = QListWidgetItem()
            if row.startswith("#"):
                item.setText(row[1:])
                item.setFlags(Qt.ItemFlag.NoItemFlags)
            else:
                item.setData(Qt.ItemDataRole.UserRole, self.entries[row])
                shown += 1
            self.list.addItem(item)
            if row == keep:
                self.list.setCurrentItem(item, QItemSelectionModel.SelectionFlag.ClearAndSelect)
        self._filling = False
        self.shown = shown
        if self.list.currentItem() is not None:
            self.list.scrollToItem(self.list.currentItem(), QAbstractItemView.ScrollHint.EnsureVisible)
        self._empty_note(shown)
        catalog = self.section.startswith("cat:")
        missing = [self.entries[f]["font"] for f in self._members(self.section) if catalog and not self.entries[f]["installed"]]
        self.foot.setVisible(catalog and bool(missing))
        self.all_btn.setEnabled(bool(missing) and self.download is not None)
        self.all_btn.setText(f" Скачать все · {fmt_size(sum(f['size'] for f in missing))}")
        self.foot_note.setText("Не скачано: " + plural(len(missing), "шрифт", "шрифта", "шрифтов"))
        self._selection(preview=False)

    def _empty_note(self, shown: int) -> None:
        text = ""
        if not shown:
            if self._filtered() and self._members(self.section):
                text = "Под поиск и фильтры ничего не подошло."
            elif self.section == "fav":
                text = "Избранных шрифтов пока нет.\nНажмите звёздочку слева от названия шрифта — он появится здесь."
            elif self.section.startswith("my:"):
                text = "В категории пока пусто.\nПеретащите сюда шрифты из списка или нажмите «+ В категорию» в карточке шрифта."
            else:
                text = "Под поиск и фильтры ничего не подошло."
        self.empty.setText(text)
        self.empty.setVisible(bool(text))
        self.empty.setGeometry(self.list.rect().adjusted(24, 24, -24, -24))

    def resizeEvent(self, e) -> None:
        super().resizeEvent(e)
        self.empty.setGeometry(self.list.rect().adjusted(40, 40, -40, -40))

    def _entry(self) -> dict | None:
        item = self.list.currentItem()
        return item.data(Qt.ItemDataRole.UserRole) if item is not None and item.isSelected() else None

    def _selection(self, preview: bool = True) -> None:
        if self._filling:
            return
        entry = self._entry()
        self._show_entry()
        if preview and entry is not None and entry["installed"] and self._try_on() \
                and entry["family"] != (self._tried or self.current):
            self._tried = entry["family"]        # примерка: выбранный в списке шрифт сразу виден на видео
            self.on_try(entry["family"])

    def _try_on(self) -> bool:
        return self.on_try is not None and self.on_video.isChecked()

    def _on_video_toggled(self, on: bool) -> None:
        self.settings.font_on_video = bool(on)
        self.settings.save()
        if not self._try_on():                   # выключили — на видео снова прежний шрифт
            if self._tried is not None and self.on_try is not None:
                self.on_try(None)
            self._tried = None
            self._shown_hover = None
        else:
            entry = self._entry()
            if entry is not None and entry["installed"]:
                self._tried = entry["family"]
                self.on_try(entry["family"])

    def _hovered(self, family) -> None:
        """Мышь над шрифтом — он на видео; ушла со списка — на видео выбранный в списке (или прежний)."""
        if not self._try_on():
            return
        self._hover_family = family
        self._hover_timer.start()

    def _hover_show(self) -> None:
        if not self._try_on():
            return
        family = self._hover_family
        if family is None:
            entry = self._entry()
            family = entry["family"] if entry is not None and entry["installed"] else None
        if family == getattr(self, "_shown_hover", self._tried):
            return
        self._shown_hover = family
        if family is None or family == self.current:
            self.on_try(None)
            self._tried = None
        else:
            self._tried = family
            self.on_try(family)

    # ---------- карточка выбранного шрифта ----------
    @staticmethod
    def _clear(flow: _Flow) -> None:
        while flow.count():
            widget = flow.takeAt(0).widget()
            if widget is not None:
                widget.setParent(None)
                widget.deleteLater()

    def _show_entry(self) -> None:
        entry = self._entry()
        names = self.list.families()
        self.preview.show_font(entry, self.sample_text())
        self._clear(self.badge_flow)
        self._clear(self.cat_flow)
        some = entry is not None
        for w in (self.star, self.cats, self.badges):
            w.setVisible(some)
        busy = some and entry["family"] in self.loading
        self.apply_btn.setEnabled(some and not busy and (entry["installed"] or self.download is not None))
        self.apply_btn.setText("Применить" if not some or entry["installed"] else "Качается…" if busy else "Скачать")
        self.apply_btn.setToolTip("" if not some else "Шрифт скачается в папку программы и сразу применится" if not entry["installed"]
                                  else "Шрифт уже примерен на видео: «Применить» запишет его, «Закрыть» вернёт прежний" if self.on_try else "")
        if not some:
            self.name.setText("")
            self.meta_label.setText("")
            return
        family = entry["family"]
        self.name.setText(QFontMetrics(_ui_font(self.name.font(), 16, 600)).elidedText(family, Qt.TextElideMode.ElideRight, 196))
        self.name.setToolTip(family)
        kind = fonts_info.KINDS.get(self.kind_of(entry), "Прочие")
        parts = [kind]
        if entry["installed"]:
            parts.append(plural(self._style_count(family), "начертание", "начертания", "начертаний"))
            if fixed_size(family):
                parts.append("точечный — не увеличивается")
        if len(names) > 1:
            parts.append(f"выбрано: {len(names)}")
        self.meta_label.setText(" · ".join(parts))
        fav = family in self.settings.font_favorites
        self.star.setIcon(QIcon(icon_pixmap("star", "#ffcf4a" if fav else "#d3d3dc", 17, fav)))
        self.star.setToolTip("Убрать из избранного" if fav else "В избранное")

        def badge(text: str, style: str) -> None:
            label = QLabel(text)
            label.setObjectName(style)
            self.badge_flow.addWidget(label)

        if not entry["installed"] or self.library.cyrillic(family):
            badge("✓ Русские буквы", "fmGood")
        else:
            badge("Нет русских букв", "fmBad")
        if entry.get("font") is not None:
            badge("Каталог · скачан" if entry["installed"] else "Каталог · " + fmt_size(entry["font"]["size"]), "fmPlain")
        if entry["installed"] and self.library.is_new(family):
            badge("Новый", "fmPlain")
        for category, have in self.settings.font_categories.items():
            if family in have:
                tag = QPushButton(" " + QFontMetrics(_ui_font(self.font(), 12)).elidedText(category, Qt.TextElideMode.ElideRight, 150) + "  ✕")
                tag.setObjectName("fmTag")
                tag.setIcon(QIcon(icon_pixmap("dot", self._color(category), 12)))
                tag.setCursor(Qt.CursorShape.PointingHandCursor)
                tag.setAutoDefault(False)
                tag.setToolTip(f"Убрать из категории «{category}»")
                tag.clicked.connect(lambda _=False, c=category: self._put(c, self.list.families() or [family], False))
                self.cat_flow.addWidget(tag)
        more = QPushButton("+ категория")
        more.setObjectName("fmText")
        more.setCursor(Qt.CursorShape.PointingHandCursor)
        more.setAutoDefault(False)
        more.setToolTip("Положить шрифт в свою категорию. Шрифты можно и перетащить на категорию слева.")
        more.clicked.connect(lambda: self._category_menu(self.list.families() or [family]).exec(more.mapToGlobal(QPoint(0, more.height() + 4))))
        self.cat_flow.addWidget(more)
        self.cats.updateGeometry()
        self.badges.updateGeometry()

    def eventFilter(self, obj, e) -> bool:
        if obj is self.search and e.type() == QEvent.Type.KeyPress:
            if e.key() in (Qt.Key.Key_Down, Qt.Key.Key_Up, Qt.Key.Key_PageDown, Qt.Key.Key_PageUp):
                self._step(1 if e.key() in (Qt.Key.Key_Down, Qt.Key.Key_PageDown) else -1,
                           8 if e.key() in (Qt.Key.Key_PageDown, Qt.Key.Key_PageUp) else 1)
                return True
            if e.key() in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
                self._apply()
                return True
        return super().eventFilter(obj, e)

    def _step(self, direction: int, count: int = 1) -> None:
        """Стрелки в поле поиска листают список шрифтов (подзаголовки пропускаются)."""
        row = self.list.currentRow()
        last = row
        for _ in range(count):
            nxt = last + direction
            while 0 <= nxt < self.list.count() and self.list.item(nxt).data(Qt.ItemDataRole.UserRole) is None:
                nxt += direction
            if not 0 <= nxt < self.list.count():
                break
            last = nxt
        if last != row and last >= 0:
            self.pick(last)

    def pick(self, row: int) -> None:
        """Выбрать одну строку (прежнее выделение снимается)."""
        self.list.setCurrentRow(row, QItemSelectionModel.SelectionFlag.ClearAndSelect)

    def keyPressEvent(self, e) -> None:
        if e.key() in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
            self._apply()
            return
        super().keyPressEvent(e)

    # ---------- избранное и категории шрифта ----------
    def _toggle_fav(self, family: str, names: list[str] | None = None) -> None:
        favs = self.settings.font_favorites
        names = names if names and family in names else [family]
        on = family not in favs
        for name in names:
            if on and name not in favs:
                favs.append(name)
            elif not on and name in favs:
                favs.remove(name)
        self._save()
        self._fill_sections()
        if self.section in ("fav", "all"):
            self._fill()
        else:
            self.list.viewport().update()
            self._show_entry()

    def _category_menu(self, names: list[str]) -> QMenu:
        menu = QMenu(self)
        for category, have in self.settings.font_categories.items():
            act = menu.addAction(QIcon(icon_pixmap("dot", self._color(category), 14)), category)
            act.setCheckable(True)
            inside = bool(names) and all(n in have for n in names)
            act.setChecked(inside)
            act.triggered.connect(lambda _=False, c=category, on=not inside: self._put(c, names, on))
        if self.settings.font_categories:
            menu.addSeparator()
        new = menu.addAction("Новая категория…")
        new.triggered.connect(lambda: self._new_category(names) and (self._fill_sections(), self._fill()))
        return menu

    def _font_menu(self, pos) -> None:
        item = self.list.itemAt(pos)
        entry = item.data(Qt.ItemDataRole.UserRole) if item is not None else None
        if entry is None:
            return
        names = self.list.families()
        if entry["family"] not in names:
            names = [entry["family"]]
        menu = QMenu(self)
        fav = entry["family"] in self.settings.font_favorites
        menu.addAction("Убрать из избранного" if fav else "В избранное").triggered.connect(
            lambda: self._toggle_fav(entry["family"], names))
        sub = self._category_menu(names)
        sub.setTitle("Категории")
        menu.addMenu(sub)
        if self.section.startswith("my:"):
            menu.addAction("Убрать из этой категории").triggered.connect(lambda: self._put(self.section[3:], names, False))
        if not entry["installed"] and self.download is not None and entry["family"] not in self.loading:
            menu.addSeparator()
            menu.addAction("Скачать").triggered.connect(lambda: self._download([entry["font"]]))
        menu.exec(self.list.viewport().mapToGlobal(pos))

    # ---------- применить, скачать, добавить ----------
    def _apply(self) -> None:
        entry = self._entry()
        if entry is None or entry["family"] in self.loading:
            return
        if entry["installed"]:
            self._accept(entry["family"])
        elif self.download is not None:
            self._apply_after = entry["family"]
            self._download([entry["font"]])

    def _accept(self, family: str) -> None:
        remember_recent(self.settings, family)
        self.family = family
        self.accept()

    def _download(self, fonts: list[dict]) -> None:
        fonts = [f for f in fonts if f["family"] not in self.loading]
        if not fonts or self.download is None:
            return
        names = [f["family"] for f in fonts]
        self.loading.update(names)
        self.list.viewport().update()
        self._show_entry()

        def done(*_a) -> None:
            load_installed()
            after = None
            try:
                after = self._apply_after if self._apply_after in names else None
                self.loading.difference_update(names)
                for name in names:
                    self.library.note_new(name)
                if after:
                    self._apply_after = None
                if self.isVisible():
                    self._rebuild()
                    if after and after in self.entries and self.entries[after]["installed"]:
                        self._accept(after)
                        return
                # окно закрыли, пока шрифт качался, — нажатый «Применить» всё равно выполняем
                if after and self.late_apply is not None:
                    remember_recent(self.settings, after)
                    self.late_apply(after)
            except RuntimeError:                 # окно уже удалено — шрифты всё равно скачались и подключились
                pass

        def fail(*_a) -> None:                   # не скачалось — шрифт снова можно скачать, а не «Качается…» навсегда
            try:
                self.loading.difference_update(names)
                if self._apply_after in names:
                    self._apply_after = None
                self.list.viewport().update()
                self._show_entry()
            except RuntimeError:
                pass

        try:
            self.download(fonts, done, fail)
        except TypeError:                        # скачивание без сообщения о неудаче
            self.download(fonts, done)

    def _download_all(self) -> None:
        self._download([self.entries[f]["font"] for f in self._members(self.section) if not self.entries[f]["installed"]])

    def _add_files(self) -> None:
        paths, _f = QFileDialog.getOpenFileNames(self, "Добавить шрифты", "", "Шрифты (*.ttf *.otf *.ttc *.TTF *.OTF *.TTC)")
        if not paths:
            return
        added, failed = add_font_files(paths)
        for name in reversed(added):
            self.library.note_new(name)
        self.library.rescan()
        self._build_entries()
        if added:                                # новый шрифт — в начале «Всех шрифтов»: показываем его там
            self.search.clear()
            self.section = "all"
        self._fill_sections()
        self._fill(select=added[0] if added else None)
        if failed:
            QMessageBox.warning(self, "Добавить шрифты", "Не получилось прочитать как шрифт: " + ", ".join(failed))

    def _cyr_toggled(self, on: bool) -> None:
        self.settings.font_cyr = bool(on)
        self._save()
        self._fill()

    def _library_changed(self) -> None:
        self._refill.start()

    def _fonts_changed(self) -> None:
        self._refill.start()

    def _rebuild(self) -> None:
        """Шрифты прибавились (поставили в Windows, положили в папку, скачали) — список обновляется на месте."""
        self._styles.clear()
        self._build_entries()
        self._fill_sections()
        self._fill()

    def done(self, result: int) -> None:
        if result != QDialog.DialogCode.Accepted and self._tried is not None and self.on_try is not None:
            self.on_try(None)                    # закрыли без выбора — примерку снимаем
        try:
            self.library.changed.disconnect(self._library_changed)
            QGuiApplication.instance().fontDatabaseChanged.disconnect(self._fonts_changed)
        except (RuntimeError, TypeError):
            pass
        super().done(result)
