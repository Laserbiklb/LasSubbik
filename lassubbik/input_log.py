"""Журнал колёсика и тачпада: что приходит от Windows и что с этим делает таймлайн.
Нужен, чтобы найти, почему у кого-то не работает Alt + колёсико. Файл lassubbik-input.log в папке программы."""
import os
import time

from .paths import APP_DIR

PATH = os.path.join(APP_DIR, "lassubbik-input.log")
_MAX = 2 * 1024 * 1024


def _mods(m) -> str:
    from PySide6.QtCore import Qt
    K = Qt.KeyboardModifier
    out = [n for n, f in (("Ctrl", K.ControlModifier), ("Alt", K.AltModifier), ("Shift", K.ShiftModifier),
                          ("Win", K.MetaModifier)) if m & f]
    return "+".join(out) or "-"


def wheel(where: str, e, extra: str = "") -> None:
    """Одна строка о событии колёсика: где поймано, клавиши, сдвиг по осям, откуда пришло."""
    try:
        from PySide6.QtGui import QGuiApplication
        a, p = e.angleDelta(), e.pixelDelta()
        live = _mods(QGuiApplication.queryKeyboardModifiers())
        dev = e.device()
        dev_s = f"{dev.type().name}:{dev.name()}" if dev is not None else "?"
        line(f"{where} | клавиши в событии={_mods(e.modifiers())} зажаты сейчас={live} | angle=({a.x()},{a.y()}) "
             f"pixel=({p.x()},{p.y()}) | фаза={e.phase().name} перевёрнуто={e.inverted()} | устройство={dev_s}"
             + (f" | {extra}" if extra else ""))
    except Exception as err:
        line(f"{where} | не смог записать событие: {err}")


def line(text: str) -> None:
    try:
        if os.path.exists(PATH) and os.path.getsize(PATH) > _MAX:
            os.replace(PATH, PATH + ".old")
        with open(PATH, "a", encoding="utf-8") as f:
            f.write(time.strftime("%H:%M:%S") + f".{int(time.time() * 1000) % 1000:03d} {text}\n")
    except OSError:
        pass
