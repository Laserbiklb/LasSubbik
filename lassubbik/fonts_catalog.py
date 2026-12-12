"""Каталог шрифтов с кириллицей: посмотреть образцы в программе и скачать нужные в папку fonts рядом с программой.

Шрифты — из открытой коллекции Google Fonts (свободные лицензии). Скачанные подключаются только к LasSubbik,
в Windows они не устанавливаются.
"""
from __future__ import annotations

import json
import os
import urllib.parse

from PySide6.QtCore import QRect, QSize, Qt
from PySide6.QtGui import QColor, QFontDatabase, QImage, QPainter, QPixmap
from PySide6.QtWidgets import (
    QDialog, QHBoxLayout, QLabel, QListWidget, QListWidgetItem, QPushButton, QStyledItemDelegate, QVBoxLayout,
)

from .models import _fetch_single, fmt_size
from .paths import APP_DIR

FONTS_DIR = os.path.join(APP_DIR, "fonts")
HOSTS = ("https://raw.githubusercontent.com/google/fonts/main/", "https://cdn.jsdelivr.net/gh/google/fonts@main/")
_HERE = os.path.dirname(os.path.abspath(__file__))
with open(os.path.join(_HERE, "fonts_catalog.json"), encoding="utf-8") as _f:
    _DATA = json.load(_f)
ROW_W, ROW_H = _DATA["row"]
FONTS: list[dict] = _DATA["fonts"]           # {"category", "family", "files": [путь в коллекции], "size"}
CATEGORIES = ["Все"] + list(dict.fromkeys(f["category"] for f in FONTS))
_loaded: set[str] = set()


def _local(path: str) -> str:
    return os.path.join(FONTS_DIR, os.path.basename(path))


def installed(font: dict) -> bool:
    return all(os.path.exists(_local(p)) for p in font["files"])


_families: dict[str, list[str]] = {}


def files_for(families: set[str]) -> list[str]:
    """Файлы из папки fonts, в которых лежат эти шрифты (их кладут в собранный проект). Системные шрифты не входят."""
    if not os.path.isdir(FONTS_DIR):
        return []
    wanted = {name.casefold() for name in families}
    out = []
    for name in sorted(os.listdir(FONTS_DIR)):
        path = os.path.join(FONTS_DIR, name)
        if not name.lower().endswith((".ttf", ".otf")):
            continue
        if path not in _families:
            font_id = QFontDatabase.addApplicationFont(path)
            _loaded.add(path)
            _families[path] = list(QFontDatabase.applicationFontFamilies(font_id)) if font_id >= 0 else []
        if any(family.casefold() in wanted for family in _families[path]):
            out.append(path)
    return out


def load_installed() -> None:
    """Подключает к программе все шрифты из папки fonts (и скачанные из каталога, и положенные туда вручную)."""
    if not os.path.isdir(FONTS_DIR):
        return
    for name in sorted(os.listdir(FONTS_DIR)):
        path = os.path.join(FONTS_DIR, name)
        if name.lower().endswith((".ttf", ".otf")) and path not in _loaded:
            _loaded.add(path)
            QFontDatabase.addApplicationFont(path)


def download(report, fonts: list[dict]) -> int:
    """Фоновая задача: скачивает шрифты, которых ещё нет. Возвращает, сколько шрифтов скачано."""
    todo = [f for f in fonts if not installed(f)]
    total = max(1, sum(f["size"] for f in todo))
    done = 0
    os.makedirs(FONTS_DIR, exist_ok=True)
    for n, font in enumerate(todo):
        def progress(count: int, resumed: bool = False) -> None:
            nonlocal done
            done += count
            report(min(99, done * 100 // total), f"{font['family']} · {n + 1} из {len(todo)}")
        for path in font["files"]:
            if not os.path.exists(_local(path)):
                _fetch_single([host + urllib.parse.quote(path) for host in HOSTS], _local(path), progress, report.check)
    report(100, "Готово")
    return len(todo)


class _Row(QStyledItemDelegate):
    """Строка каталога: образец шрифта слева, справа — скачан он или сколько весит."""

    def __init__(self, sheet: QImage, parent) -> None:
        super().__init__(parent)
        self.sheet = QPixmap.fromImage(sheet)

    def sizeHint(self, _option, _index) -> QSize:
        return QSize(ROW_W + 150, ROW_H + 8)

    def paint(self, painter: QPainter, option, index) -> None:
        from PySide6.QtWidgets import QStyle
        font = FONTS[index.data(Qt.ItemDataRole.UserRole)]
        painter.save()
        if option.state & QStyle.StateFlag.State_Selected:
            painter.fillRect(option.rect, QColor("#2d4470"))
        row = index.data(Qt.ItemDataRole.UserRole)
        painter.drawPixmap(option.rect.left() + 10, option.rect.top() + 4, self.sheet, 0, row * ROW_H, ROW_W, ROW_H)
        ready = installed(font)
        painter.setPen(QColor("#7fd49a" if ready else "#8d8d98"))
        note = "✓ скачан" if ready else fmt_size(font["size"]) if font["size"] >= 2**20 else f"{max(1, font['size'] // 1024)} КБ"
        painter.drawText(QRect(option.rect.right() - 130, option.rect.top(), 120, option.rect.height()),
                         Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignRight, note)
        painter.restore()


class FontCatalogDialog(QDialog):
    """Окно каталога. После закрытия: self.action = ("apply", шрифт) | ("all", список шрифтов) | None."""

    def __init__(self, parent) -> None:
        super().__init__(parent)
        self.setWindowTitle("Каталог шрифтов")
        self.resize(760, 640)
        self.action: tuple | None = None
        self.category = "Все"
        root = QVBoxLayout(self)
        hint = QLabel("Шрифты с русскими буквами: для роликов, комиксовые, мультяшные и рукописные. Выберите шрифт — он скачается "
                      "в папку программы и сразу применится к субтитрам. Двойной щелчок делает то же самое.")
        hint.setWordWrap(True)
        hint.setObjectName("progressDetail")
        root.addWidget(hint)
        tabs = QHBoxLayout()
        self.cat_buttons: dict[str, QPushButton] = {}
        for name in CATEGORIES:
            btn = QPushButton(name)
            btn.setCheckable(True)
            btn.setChecked(name == "Все")
            btn.clicked.connect(lambda _=False, n=name: self._set_category(n))
            self.cat_buttons[name] = btn
            tabs.addWidget(btn)
        tabs.addStretch(1)
        root.addLayout(tabs)
        self.list = QListWidget()
        self.list.setItemDelegate(_Row(QImage(os.path.join(_HERE, "fonts_preview.png")), self.list))
        self.list.setVerticalScrollMode(QListWidget.ScrollMode.ScrollPerPixel)
        self.list.itemDoubleClicked.connect(lambda _i: self._apply())
        self.list.itemSelectionChanged.connect(self._selection)
        root.addWidget(self.list, 1)
        row = QHBoxLayout()
        self.all_btn = QPushButton()
        self.all_btn.clicked.connect(self._all)
        from_file = QPushButton("Из файла…")
        from_file.setToolTip("Подключить свой шрифт (.ttf или .otf) без установки в Windows: он скопируется в папку "
                             "fonts программы и сразу применится")
        from_file.clicked.connect(self._from_file)
        self.apply_btn = QPushButton("Применить")
        self.apply_btn.setObjectName("primaryButton")
        self.apply_btn.clicked.connect(self._apply)
        close = QPushButton("Закрыть")
        close.clicked.connect(self.reject)
        row.addWidget(self.all_btn)
        row.addWidget(from_file)
        row.addStretch(1)
        row.addWidget(close)
        row.addWidget(self.apply_btn)
        root.addLayout(row)
        self._fill()

    def _visible(self) -> list[int]:
        return [i for i, f in enumerate(FONTS) if self.category in ("Все", f["category"])]

    def _set_category(self, name: str) -> None:
        self.category = name
        for key, btn in self.cat_buttons.items():
            btn.setChecked(key == name)
        self._fill()

    def _fill(self) -> None:
        self.list.clear()
        for i in self._visible():
            item = QListWidgetItem()
            item.setData(Qt.ItemDataRole.UserRole, i)
            item.setToolTip(FONTS[i]["family"])
            self.list.addItem(item)
        missing = [FONTS[i] for i in self._visible() if not installed(FONTS[i])]
        self.all_btn.setEnabled(bool(missing))
        self.all_btn.setText(f"Скачать все в этом разделе ({fmt_size(sum(f['size'] for f in missing))})" if missing
                             else "Все шрифты раздела скачаны")
        self._selection()

    def _current(self) -> dict | None:
        items = self.list.selectedItems()
        return FONTS[items[0].data(Qt.ItemDataRole.UserRole)] if items else None

    def _selection(self) -> None:
        font = self._current()
        self.apply_btn.setEnabled(font is not None)
        self.apply_btn.setText("Применить" if font is None or installed(font) else "Скачать и применить")

    def _apply(self) -> None:
        font = self._current()
        if font:
            self.action = ("apply", font)
            self.accept()

    def _from_file(self) -> None:
        """Свой шрифт из файла: копия в папку fonts — подключается только к программе, в Windows не ставится."""
        import shutil
        from PySide6.QtWidgets import QFileDialog, QMessageBox
        path, _f = QFileDialog.getOpenFileName(self, "Шрифт из файла", "", "Шрифты (*.ttf *.otf *.TTF *.OTF)")
        if not path:
            return
        os.makedirs(FONTS_DIR, exist_ok=True)
        target = os.path.join(FONTS_DIR, os.path.basename(path))
        try:
            if os.path.abspath(path) != os.path.abspath(target):
                shutil.copyfile(path, target)
        except OSError as exc:
            QMessageBox.warning(self, "Шрифт из файла", f"Не получилось скопировать шрифт: {exc}")
            return
        font_id = QFontDatabase.addApplicationFont(target)
        _loaded.add(target)
        families = QFontDatabase.applicationFontFamilies(font_id) if font_id >= 0 else []
        if not families:
            QMessageBox.warning(self, "Шрифт из файла", "Этот файл не читается как шрифт.")
            return
        self.action = ("file", families[0])
        self.accept()

    def _all(self) -> None:
        self.action = ("all", [FONTS[i] for i in self._visible()])
        self.accept()
