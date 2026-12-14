"""Каталог шрифтов с кириллицей: какие шрифты в нём есть и как скачать нужные в папку fonts рядом с программой.
Сам каталог показывает меню шрифтов (fonts_menu.py).

Шрифты — из открытой коллекции Google Fonts (свободные лицензии). Скачанные подключаются только к LasSubbik,
в Windows они не устанавливаются.
"""
from __future__ import annotations

import json
import os
import urllib.parse

from PySide6.QtGui import QFontDatabase

from .models import _fetch_single
from .paths import APP_DIR

FONTS_DIR = os.path.join(APP_DIR, "fonts")
HOSTS = ("https://raw.githubusercontent.com/google/fonts/main/", "https://cdn.jsdelivr.net/gh/google/fonts@main/")
_HERE = os.path.dirname(os.path.abspath(__file__))
with open(os.path.join(_HERE, "fonts_catalog.json"), encoding="utf-8") as _f:
    _DATA = json.load(_f)
ROW_W, ROW_H = _DATA["row"]
FONTS: list[dict] = _DATA["fonts"]           # {"category", "family", "files": [путь в коллекции], "size"}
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
                # шрифт маленький: не отвечает один адрес за 12 с — сразу пробуем запасной, а не ждём по 40 с дважды
                _fetch_single([host + urllib.parse.quote(path) for host in HOSTS], _local(path), progress, report.check,
                              timeout=12, per_host=1)
    report(100, "Готово")
    return len(todo)
