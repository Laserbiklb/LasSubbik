"""Цвета с прозрачностью.

В проекте цвет хранится строкой "#rrggbb" (сплошной) или "#rrggbbaa" (последние две цифры — непрозрачность:
ff — сплошной, 00 — невидимый). Важно: QColor("#...") понимает восемь цифр как #aarrggbb (прозрачность
спереди), поэтому строки из проекта переводим в QColor только через qcolor().
"""
from __future__ import annotations

from PySide6.QtGui import QColor


def qcolor(text: str | None, default: str = "#000000") -> QColor:
    """Цвет из строки проекта (#rrggbb или #rrggbbaa)."""
    s = (text or default).strip()
    if s.startswith("#") and len(s) == 9:
        c = QColor(s[:7])
        try:
            c.setAlpha(int(s[7:9], 16))
        except ValueError:
            pass
        return c
    c = QColor(s)
    return c if c.isValid() else QColor(default)


def to_text(c: QColor) -> str:
    """Строка для проекта: сплошной цвет — #rrggbb, с прозрачностью — #rrggbbaa."""
    base = c.name()
    return base if c.alpha() >= 255 else f"{base}{c.alpha():02x}"


def alpha(text: str | None) -> float:
    """Непрозрачность цвета 0…1."""
    return qcolor(text).alphaF()


def css(text: str | None) -> str:
    """Цвет для стилей Qt (там тоже #aarrggbb, поэтому — через rgba)."""
    c = qcolor(text)
    return f"rgba({c.red()}, {c.green()}, {c.blue()}, {c.alpha()})"


def solid(text: str | None) -> str:
    """Тот же цвет без прозрачности: #rrggbb."""
    return qcolor(text).name()
