"""Меню шрифтов: одно окно на все шрифты программы.

Слева разделы — все шрифты, избранное, недавние, каталог (готовые категории, шрифты скачиваются по щелчку) и свои
категории, которые человек создаёт сам. Сверху поиск, образец текста и фильтры. Новые шрифты — установленные в
Windows, положенные в папку fonts или добавленные кнопкой — появляются сразу, без перезапуска (см. FontLibrary).
"""
from __future__ import annotations

import os
import shutil
import threading

from PySide6.QtCore import QEvent, QMimeData, QObject, QFileSystemWatcher, QRect, QSize, Qt, QTimer, Signal
from PySide6.QtGui import QColor, QDrag, QFont, QFontDatabase, QFontMetrics, QGuiApplication, QImage, QPainter, QPixmap
from PySide6.QtWidgets import (
    QAbstractItemView, QCheckBox, QComboBox, QDialog, QFileDialog, QFontComboBox, QHBoxLayout, QInputDialog, QLabel,
    QLineEdit, QListWidget, QListWidgetItem, QMenu, QMessageBox, QPushButton, QStyle, QStyledItemDelegate, QVBoxLayout,
)

from . import fonts_info
from .fonts_catalog import FONTS, FONTS_DIR, ROW_H, ROW_W, load_installed
from .models import fmt_size

_HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_SAMPLE = "Съешь ещё этих мягких булок 123"
MIME = "application/x-lassubbik-fonts"
ROW = 46                         # высота строки шрифта
STAR_W = 36
NAME_W = 220
RECENT_MAX = 15


class FontField(QFontComboBox):
    """Поле шрифта в панелях: по щелчку открывается не выпадающий список, а меню шрифтов.
    Колесо мыши и стрелки по-прежнему листают шрифты прямо в поле."""

    menuRequested = Signal()

    def __init__(self, *args) -> None:
        super().__init__(*args)
        self.setToolTip("Щелчок — меню шрифтов: поиск, избранное, категории, каталог")

    def showPopup(self) -> None:
        self.menuRequested.emit()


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


class _Row(QStyledItemDelegate):
    """Строка шрифта: звёздочка, название обычным шрифтом, справа — образец текста этим шрифтом."""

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
            if len(self.samples) > 400:
                self.samples.clear()
            pix = QPixmap(int(width * dpr), int(height * dpr))
            pix.setDevicePixelRatio(dpr)
            pix.fill(Qt.GlobalColor.transparent)
            font = QFont(family)
            font.setPixelSize(24)
            font.setStyleStrategy(QFont.StyleStrategy.NoFontMerging)    # нет буквы в шрифте — видно, что её нет
            p = QPainter(pix)
            p.setRenderHint(QPainter.RenderHint.TextAntialiasing)
            p.setFont(font)
            p.setPen(QColor("#f2f2f5"))
            p.drawText(QRect(0, 0, width, height), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft
                       | Qt.TextFlag.TextSingleLine, text)
            p.end()
            self.samples[key] = pix
        return pix

    def paint(self, painter: QPainter, option, index) -> None:
        entry = index.data(Qt.ItemDataRole.UserRole)
        r = option.rect
        painter.save()
        if entry is None:                        # подзаголовок внутри списка
            painter.setPen(QColor("#8d8d98"))
            f = QFont(option.font)
            f.setBold(True)
            painter.setFont(f)
            painter.drawText(r.adjusted(12, 0, -8, 0), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft, index.data())
            painter.restore()
            return
        selected = bool(option.state & QStyle.StateFlag.State_Selected)
        hover = bool(option.state & QStyle.StateFlag.State_MouseOver)
        if selected:
            painter.fillRect(r, QColor("#2d4470"))
        elif hover:
            painter.fillRect(r, QColor("#1f1f26"))
        painter.setPen(QColor("#222228"))
        painter.drawLine(r.left(), r.bottom(), r.right(), r.bottom())
        family = entry["family"]
        fav = family in self.dialog.settings.font_favorites
        if fav or hover or selected:
            f = QFont(option.font)
            f.setPointSizeF(13)
            painter.setFont(f)
            painter.setPen(QColor("#ffcf4a") if fav else QColor(255, 255, 255, 110))
            painter.drawText(QRect(r.left(), r.top(), STAR_W, r.height()), Qt.AlignmentFlag.AlignCenter, "★" if fav else "☆")
        painter.setFont(option.font)
        painter.setPen(QColor("#ffffff") if entry["installed"] else QColor("#b9b9c4"))
        name_rect = QRect(r.left() + STAR_W, r.top(), NAME_W, r.height())
        painter.drawText(name_rect, Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft,
                         QFontMetrics(option.font).elidedText(family, Qt.TextElideMode.ElideRight, NAME_W - 8))
        note = ""
        if not entry["installed"]:
            size = entry["font"]["size"]
            note = "качается…" if family in self.dialog.loading else \
                "скачать · " + (fmt_size(size) if size >= 2**20 else f"{max(1, size // 1024)} КБ")
        note_w = 140 if note else 0
        left = name_rect.right() + 10
        box = QRect(left, r.top(), max(0, r.right() - note_w - left - 6), r.height())
        painter.setClipRect(box)
        if entry["installed"]:
            dpr = painter.device().devicePixelRatioF() if painter.device() is not None else 1.0
            painter.drawPixmap(box.topLeft(), self._sample(family, self.dialog.sample_text(), max(40, box.width()), box.height(), dpr))
        elif entry.get("row") is not None:       # шрифт каталога ещё не скачан: образец — из заранее нарисованной картинки
            painter.setOpacity(0.75)
            painter.drawPixmap(box.left(), box.top() + (box.height() - ROW_H) // 2, self.sheet, 0, entry["row"] * ROW_H, ROW_W, ROW_H)
            painter.setOpacity(1.0)
        painter.setClipping(False)
        if note:
            painter.setPen(QColor("#8fb4ff"))
            painter.drawText(QRect(r.right() - note_w, r.top(), note_w - 10, r.height()),
                             Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignRight, note)
        painter.restore()


class _FontList(QListWidget):
    """Список шрифтов: щелчок по звёздочке — избранное, строки можно тащить на категорию слева."""

    starClicked = Signal(str)

    def __init__(self) -> None:
        super().__init__()
        self.setMouseTracking(True)
        self.setDragEnabled(True)
        self.setSelectionMode(QAbstractItemView.SelectionMode.ExtendedSelection)
        self.setVerticalScrollMode(QAbstractItemView.ScrollMode.ScrollPerPixel)
        self.setUniformItemSizes(False)
        self._star_press = False

    def families(self) -> list[str]:
        return [e["family"] for e in (i.data(Qt.ItemDataRole.UserRole) for i in self.selectedItems()) if e]

    def mousePressEvent(self, e) -> None:
        item = self.itemAt(e.position().toPoint())
        self._star_press = (e.button() == Qt.MouseButton.LeftButton and item is not None
                            and item.data(Qt.ItemDataRole.UserRole) is not None and e.position().x() < STAR_W)
        if self._star_press:
            return
        super().mousePressEvent(e)

    def mouseReleaseEvent(self, e) -> None:
        if self._star_press:
            self._star_press = False
            item = self.itemAt(e.position().toPoint())
            if item is not None and item.data(Qt.ItemDataRole.UserRole) is not None and e.position().x() < STAR_W:
                self.starClicked.emit(item.data(Qt.ItemDataRole.UserRole)["family"])
            return
        super().mouseReleaseEvent(e)

    def startDrag(self, _actions) -> None:
        names = self.families()
        if not names:
            return
        data = QMimeData()
        data.setData(MIME, "\n".join(names).encode("utf-8"))
        drag = QDrag(self)
        drag.setMimeData(data)
        drag.exec(Qt.DropAction.CopyAction)


class _Sections(QListWidget):
    """Разделы слева. На свою категорию и на «Избранное» можно бросить шрифты из списка."""

    dropped = Signal(str, list)                  # ключ раздела, семейства

    def __init__(self) -> None:
        super().__init__()
        self.setAcceptDrops(True)
        self.setFixedWidth(230)

    def _target(self, pos) -> str | None:
        item = self.itemAt(pos)
        key = item.data(Qt.ItemDataRole.UserRole) if item is not None else None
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


class FontsDialog(QDialog):
    """Окно меню шрифтов. После exec(): self.family — выбранный шрифт или None.

    on_try(семейство | None) — примерка: шрифт, на котором стоит выделение, сразу виден на видео; None — вернуть как было.
    download(шрифты каталога, что сделать потом) — скачивание в фоне."""

    def __init__(self, parent, settings, library: FontLibrary, current: str = "", sample: str = "",
                 on_try=None, download=None) -> None:
        super().__init__(parent)
        self.setWindowTitle("Шрифты")
        self.resize(1040, 700)
        self.settings, self.library = settings, library
        self.on_try, self.download = on_try, download
        self.family: str | None = None
        self.current = current
        self.loading: set[str] = set()
        self._apply_after: str | None = None
        self._tried: str | None = None
        self._filling = False
        self.section = "all"

        root = QVBoxLayout(self)
        top = QHBoxLayout()
        self.search = QLineEdit()
        self.search.setPlaceholderText("Поиск шрифта по названию")
        self.search.setClearButtonEnabled(True)
        self.search.textChanged.connect(lambda _t: self._fill())
        self.search.installEventFilter(self)
        self.sample = QLineEdit(sample.strip().splitlines()[0][:80] if sample.strip() else "")
        self.sample.setPlaceholderText(DEFAULT_SAMPLE)
        self.sample.setClearButtonEnabled(True)
        self.sample.setToolTip("Текст образца: каждая строка списка показывает его своим шрифтом")
        self.sample.textChanged.connect(lambda _t: self.list.viewport().update())
        top.addWidget(self.search, 2)
        top.addWidget(QLabel("Образец"))
        top.addWidget(self.sample, 3)
        root.addLayout(top)

        filters = QHBoxLayout()
        self.cyr = QCheckBox("Только с русскими буквами")
        self.cyr.setChecked(bool(settings.font_cyr))
        self.cyr.toggled.connect(self._cyr_toggled)
        self.kind = QComboBox()
        self.kind.addItem("Любой вид", None)
        for key in ("sans", "serif", "hand", "mono", ""):
            self.kind.addItem(fonts_info.KINDS[key], key)
        self.kind.setToolTip("Вид шрифта программа определяет сама — по отметкам в файле шрифта и по названию.\n"
                             "Шрифты, вид которых определить не удалось, лежат в «Прочие».")
        self.kind.currentIndexChanged.connect(lambda _i: self._fill())
        self.count = QLabel()
        self.count.setObjectName("progressDetail")
        filters.addWidget(self.cyr)
        filters.addSpacing(14)
        filters.addWidget(QLabel("Вид"))
        filters.addWidget(self.kind)
        filters.addStretch(1)
        filters.addWidget(self.count)
        root.addLayout(filters)

        body = QHBoxLayout()
        self.sections = _Sections()
        self.sections.currentItemChanged.connect(self._section_changed)
        self.sections.setContextMenuPolicy(Qt.ContextMenuPolicy.CustomContextMenu)
        self.sections.customContextMenuRequested.connect(self._section_menu)
        self.sections.dropped.connect(self._dropped)
        self.list = _FontList()
        self.list.setItemDelegate(_Row(self))
        self.list.starClicked.connect(self._toggle_fav)
        self.list.itemDoubleClicked.connect(lambda _i: self._apply())
        self.list.itemSelectionChanged.connect(self._selection)
        self.list.setContextMenuPolicy(Qt.ContextMenuPolicy.CustomContextMenu)
        self.list.customContextMenuRequested.connect(self._font_menu)
        self.empty = QLabel(self.list)
        self.empty.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.empty.setWordWrap(True)
        self.empty.setObjectName("progressDetail")
        self.empty.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents)
        body.addWidget(self.sections)
        body.addWidget(self.list, 1)
        root.addLayout(body, 1)

        row = QHBoxLayout()
        add = QPushButton("Добавить шрифт…")
        add.setToolTip("Свои шрифты из файлов (.ttf, .otf): копируются в папку fonts программы и сразу появляются в меню.\n"
                       "В Windows они не устанавливаются.")
        add.clicked.connect(self._add_files)
        self.all_btn = QPushButton()
        self.all_btn.clicked.connect(self._download_all)
        self.to_cat = QPushButton("В категорию ▾")
        self.to_cat.setToolTip("Положить выбранные шрифты в свою категорию. Их можно и перетащить на категорию слева.")
        self.to_cat.clicked.connect(lambda: self._category_menu(self.list.families()).exec(
            self.to_cat.mapToGlobal(self.to_cat.rect().topLeft())))
        self.apply_btn = QPushButton("Применить")
        self.apply_btn.setObjectName("primaryButton")
        self.apply_btn.clicked.connect(self._apply)
        close = QPushButton("Закрыть")
        close.clicked.connect(self.reject)
        for b in (add, self.all_btn, self.to_cat, close, self.apply_btn):
            b.setAutoDefault(False)
        row.addWidget(add)
        row.addWidget(self.to_cat)
        row.addWidget(self.all_btn)
        row.addStretch(1)
        row.addWidget(close)
        row.addWidget(self.apply_btn)
        root.addLayout(row)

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

    # ---------- данные ----------
    def sample_text(self) -> str:
        return self.sample.text().strip() or DEFAULT_SAMPLE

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

    def _members(self, key: str) -> list[str]:
        """Шрифты раздела — по порядку показа, без учёта поиска и фильтров."""
        names = sorted(self.entries, key=str.casefold)
        favs = [f for f in self.settings.font_favorites if f in self.entries]
        if key == "all":                         # избранные — в начале, как раньше в списке шрифтов
            return favs + [f for f in names if self.entries[f]["installed"] and f not in favs]
        if key == "fav":
            return favs
        if key.startswith("cat:"):
            return [f["family"] for f in FONTS if f["category"] == key[4:] and f["family"] in self.entries]
        if key.startswith("my:"):
            return [f for f in self.settings.font_categories.get(key[3:], []) if f in self.entries]
        return []

    def _recent(self) -> tuple[list[str], list[str]]:
        used = [f for f in self.settings.font_recent if f in self.entries and self.entries[f]["installed"]]
        new = [f for f in self.entries if self.entries[f]["installed"] and self.library.is_new(f)]
        order = {f: n for n, f in enumerate(self.library.session_new)}
        new.sort(key=lambda f: (order.get(f, len(order)), -self.library.added(f), f.casefold()))
        return used, new

    def _passes(self, family: str) -> bool:
        entry = self.entries[family]
        text = self.search.text().strip().casefold()
        if text and text not in family.casefold():
            return False
        if self.cyr.isChecked() and entry["installed"] and not self.library.cyrillic(family):
            return False                         # в каталоге все шрифты с русскими буквами
        kind = self.kind.currentData()
        if kind is not None:
            own = self.library.kind(family) if entry["installed"] else fonts_info.kind_by_name(family)
            if own != kind:
                return False
        return True

    # ---------- разделы ----------
    def _fill_sections(self) -> None:
        keep = self.section
        self.sections.blockSignals(True)
        self.sections.clear()

        def add(key, title: str) -> None:
            item = QListWidgetItem(title)
            item.setData(Qt.ItemDataRole.UserRole, key)
            if key is None:                      # заголовок группы
                item.setFlags(Qt.ItemFlag.NoItemFlags)
                f = item.font()
                f.setBold(True)
                item.setFont(f)
                item.setForeground(QColor("#8d8d98"))
            self.sections.addItem(item)

        add("all", f"Все шрифты   {len(self._members('all'))}")
        add("fav", f"★ Избранное   {len(self._members('fav'))}")
        used, new = self._recent()
        add("recent", f"Недавние   {len(dict.fromkeys(used + new))}")
        add(None, "КАТАЛОГ")
        for name in dict.fromkeys(f["category"] for f in FONTS):
            add("cat:" + name, f"{name}   {len(self._members('cat:' + name))}")
        add(None, "МОИ КАТЕГОРИИ")
        for name in self.settings.font_categories:
            add("my:" + name, f"{name}   {len(self._members('my:' + name))}")
        add("new", "+ Новая категория…")
        self.sections.blockSignals(False)
        self._select_section(keep)

    def _select_section(self, key: str) -> None:
        for i in range(self.sections.count()):
            if self.sections.item(i).data(Qt.ItemDataRole.UserRole) == key:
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
        key = item.data(Qt.ItemDataRole.UserRole) if item is not None else None
        if key == "new":
            name = self._new_category()
            self._fill_sections()
            if name:
                self._select_section("my:" + name)
            else:
                self._select_section(self.section)
            self._fill()
            return
        if key is None:
            return
        self.section = key
        self._fill()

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
        self._save()
        return name

    def _section_menu(self, pos) -> None:
        item = self.sections.itemAt(pos)
        key = item.data(Qt.ItemDataRole.UserRole) if item is not None else None
        if not isinstance(key, str) or not key.startswith("my:"):
            return
        name = key[3:]
        menu = QMenu(self)
        rename = menu.addAction("Переименовать…")
        delete = menu.addAction("Удалить категорию")
        chosen = menu.exec(self.sections.mapToGlobal(pos))
        if chosen is rename:
            new = self._ask_name("Переименовать категорию", name)
            if new and new != name:
                self.settings.font_categories = {(new if k == name else k): v for k, v in self.settings.font_categories.items()}
                if self.section == key:
                    self.section = "my:" + new
        elif chosen is delete:
            count = len(self.settings.font_categories.get(name, []))
            if count and QMessageBox.question(self, "Удалить категорию",
                                              f"Удалить категорию «{name}»? Сами шрифты останутся.") != QMessageBox.StandardButton.Yes:
                return
            self.settings.font_categories.pop(name, None)
        else:
            return
        self._save()
        self._fill_sections()
        self._fill()

    def _dropped(self, key: str, names: list[str]) -> None:
        if key == "fav":
            for name in names:
                if name not in self.settings.font_favorites:
                    self.settings.font_favorites.append(name)
        else:
            self._put(key[3:], names, True)
            return
        self._save()
        self._fill_sections()
        self.list.viewport().update()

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

    def _save(self) -> None:
        try:
            self.settings.save()
        except OSError:
            pass

    # ---------- список ----------
    def _rows(self) -> list:
        """Что показать: семейства и подзаголовки (строки, начинающиеся с «#»)."""
        searching = bool(self.search.text().strip())
        if self.section == "recent":
            used, new = self._recent()
            used, new = [f for f in used if self._passes(f)], [f for f in new if self._passes(f)]
            return (["#Использовались недавно"] + used if used else []) + (["#Добавлены недавно"] + new if new else [])
        rows = [f for f in self._members(self.section) if self._passes(f)]
        if self.section == "all" and searching:  # поиск по всем шрифтам находит и те, что ещё лежат в каталоге
            more = [f for f in sorted(self.entries, key=str.casefold) if not self.entries[f]["installed"] and self._passes(f)]
            if more:
                rows += ["#В каталоге — скачаются по щелчку"] + more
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
                item.setToolTip(row)
                shown += 1
            self.list.addItem(item)
            if row == keep:
                self.list.setCurrentItem(item)
        self._filling = False
        if self.list.currentItem() is not None:
            self.list.scrollToItem(self.list.currentItem(), QAbstractItemView.ScrollHint.PositionAtCenter)
        self.count.setText(f"Показано: {shown}")
        self._empty_note(shown)
        missing = [self.entries[f]["font"] for f in self._members(self.section)
                   if self.section.startswith("cat:") and not self.entries[f]["installed"]]
        self.all_btn.setVisible(self.section.startswith("cat:"))
        self.all_btn.setEnabled(bool(missing) and self.download is not None)
        self.all_btn.setText(f"Скачать все в разделе ({fmt_size(sum(f['size'] for f in missing))})" if missing
                             else "Все шрифты раздела скачаны")
        self._selection(preview=False)

    def _empty_note(self, shown: int) -> None:
        text = ""
        if not shown:
            filtered = bool(self.search.text().strip() or self.cyr.isChecked() or self.kind.currentData() is not None)
            if filtered and (self.section == "recent" or self._members(self.section)):
                text = "Под поиск и фильтры ничего не подошло."
            elif self.section == "fav":
                text = "Избранных шрифтов пока нет.\nНажмите ☆ слева от названия шрифта — он появится здесь."
            elif self.section == "recent":
                text = "Здесь появятся шрифты, которые вы применяли последними, и недавно добавленные."
            elif self.section.startswith("my:"):
                text = "В категории пока пусто.\nПеретащите сюда шрифты из списка или нажмите по шрифту правой кнопкой → «Категории»."
        self.empty.setText(text)
        self.empty.setVisible(bool(text))
        self.empty.setGeometry(self.list.rect().adjusted(40, 40, -40, -40))

    def resizeEvent(self, e) -> None:
        super().resizeEvent(e)
        self.empty.setGeometry(self.list.rect().adjusted(40, 40, -40, -40))

    def _entry(self) -> dict | None:
        item = self.list.currentItem()
        entry = item.data(Qt.ItemDataRole.UserRole) if item is not None and item.isSelected() else None
        return entry

    def _selection(self, preview: bool = True) -> None:
        if self._filling:
            return
        entry = self._entry()
        self.to_cat.setEnabled(bool(self.list.families()))
        self.apply_btn.setEnabled(entry is not None and (entry["installed"] or self.download is not None)
                                  and (entry is None or entry["family"] not in self.loading))
        self.apply_btn.setText("Применить" if entry is None or entry["installed"] else "Скачать и применить")
        if preview and entry is not None and entry["installed"] and self.on_try is not None \
                and entry["family"] != (self._tried or self.current):
            self._tried = entry["family"]        # примерка: выбранный в списке шрифт сразу виден на видео
            self.on_try(entry["family"])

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
            self.list.setCurrentRow(last)

    def keyPressEvent(self, e) -> None:
        if e.key() in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
            self._apply()
            return
        super().keyPressEvent(e)

    # ---------- избранное и категории шрифта ----------
    def _toggle_fav(self, family: str, names: list[str] | None = None) -> None:
        favs = self.settings.font_favorites
        names = names or [family]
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

    def _category_menu(self, names: list[str]) -> QMenu:
        menu = QMenu(self)
        for category, have in self.settings.font_categories.items():
            act = menu.addAction(category)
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
        recent = [family] + [f for f in self.settings.font_recent if f != family]
        self.settings.font_recent = recent[:RECENT_MAX]
        self._save()
        self.family = family
        self.accept()

    def _download(self, fonts: list[dict]) -> None:
        fonts = [f for f in fonts if f["family"] not in self.loading]
        if not fonts or self.download is None:
            return
        names = [f["family"] for f in fonts]
        self.loading.update(names)
        self.list.viewport().update()
        self._selection(preview=False)

        def done(*_a) -> None:
            try:
                self.loading.difference_update(names)
                load_installed()
                for name in names:
                    self.library.note_new(name)
                self._rebuild()
                after, self._apply_after = self._apply_after, None
                if after in names and after in self.entries and self.entries[after]["installed"] and self.isVisible():
                    self._accept(after)
            except RuntimeError:                 # окно уже закрыли — шрифты всё равно скачались и подключились
                load_installed()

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
        self.search.clear()
        self.section = "recent" if added else self.section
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

