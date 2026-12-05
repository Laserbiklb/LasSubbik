"""libass — та же библиотека, что рисует .ass в mpv, VLC и FFmpeg. Нужна вкладке «Субтитры» в режиме ASS:
все теги (анимация \\t, \\move, \\clip, \\blur, караоке, рисование \\p) показываются точно как в плеерах.

Библиотека — один файл lassubbik/bin/libass.dll (собран вместе со шрифтовыми библиотеками, ничего ставить не нужно,
приходит вместе с обновлениями программы). Как собран — tools/build_libass.sh.
"""
from __future__ import annotations

import ctypes
import os
import re
import sys

import numpy as np

LIBASS_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "bin")
DLL_NAME = "libass.dll" if sys.platform == "win32" else "libass.so"

FONTPROVIDER_AUTODETECT = 1


class _Image(ctypes.Structure):
    pass


_Image._fields_ = [("w", ctypes.c_int), ("h", ctypes.c_int), ("stride", ctypes.c_int),
                   ("bitmap", ctypes.POINTER(ctypes.c_ubyte)), ("color", ctypes.c_uint32),
                   ("dst_x", ctypes.c_int), ("dst_y", ctypes.c_int), ("next", ctypes.POINTER(_Image)),
                   ("type", ctypes.c_int)]

_MSG_CB = ctypes.CFUNCTYPE(None, ctypes.c_int, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_void_p)

_lib = None
_load_error = ""


def dll_path() -> str:
    override = os.environ.get("LASSUBBIK_LIBASS")
    return override or os.path.join(LIBASS_DIR, DLL_NAME)


def ready() -> bool:
    return os.path.isfile(dll_path())


def _load():
    global _lib, _load_error
    if _lib is not None:
        return _lib
    path = dll_path()
    try:
        lib = ctypes.CDLL(path)
    except OSError as exc:
        _load_error = str(exc)
        return None
    vp, cp, ci = ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int
    sig = {
        "ass_library_version": (ci, []),
        "ass_library_init": (vp, []),
        "ass_library_done": (None, [vp]),
        "ass_set_fonts_dir": (None, [vp, cp]),
        "ass_set_extract_fonts": (None, [vp, ci]),
        "ass_set_message_cb": (None, [vp, _MSG_CB, vp]),
        "ass_renderer_init": (vp, [vp]),
        "ass_renderer_done": (None, [vp]),
        "ass_set_frame_size": (None, [vp, ci, ci]),
        "ass_set_storage_size": (None, [vp, ci, ci]),
        "ass_set_fonts": (None, [vp, cp, cp, ci, cp, ci]),
        "ass_render_frame": (ctypes.POINTER(_Image), [vp, vp, ctypes.c_longlong, ctypes.POINTER(ci)]),
        "ass_read_memory": (vp, [vp, cp, ctypes.c_size_t, cp]),
        "ass_free_track": (None, [vp]),
        "ass_add_font": (None, [vp, cp, cp, ci]),
    }
    for name, (res, args) in sig.items():
        fn = getattr(lib, name)
        fn.restype, fn.argtypes = res, args
    _lib = lib
    return lib


def available() -> tuple[bool, str]:
    """Можно ли пользоваться libass: (да/нет, причина)."""
    if not ready():
        return False, "не найден файл " + dll_path()
    return (_load() is not None), _load_error


_FONT_SUB = re.compile(r"fontselect: \((.*?), (\d+), (\d+)\) -> (.*?), (\d+), (.*)$")
_FONT_NONE = re.compile(r"fontselect: failed to find any fallback with glyph|Glyph 0x[0-9A-F]+ not found, selecting one more font for \((.*?),")


class AssRenderer:
    """Один скрипт .ass и рисовальщик кадров для него."""

    def __init__(self, fonts_dir: str | None = None) -> None:
        lib = _load()
        if lib is None:
            raise RuntimeError("Не удалось загрузить libass: " + (_load_error or "файл не найден"))
        self.lib = lib
        self.messages: list[str] = []
        self.substituted: dict[str, str] = {}   # шрифт из файла → чем его заменили (нужного нет на компьютере)
        self._cb = _MSG_CB(self._message)       # держим ссылку, иначе сборщик мусора уберёт обратный вызов
        self.library = lib.ass_library_init()
        lib.ass_set_message_cb(self.library, self._cb, None)
        lib.ass_set_extract_fonts(self.library, 1)          # шрифты, вложенные в сам .ass ([Fonts]) — берём оттуда
        if fonts_dir and os.path.isdir(fonts_dir):
            lib.ass_set_fonts_dir(self.library, fonts_dir.encode("utf-8"))
        self.renderer = lib.ass_renderer_init(self.library)
        lib.ass_set_fonts(self.renderer, None, b"Arial", FONTPROVIDER_AUTODETECT, None, 1)
        self.track = None
        self.size = (0, 0)
        self._last: tuple | None = None

    def _message(self, level, fmt, va, _data) -> None:
        if level > 5:
            return
        try:
            text = fmt.decode("utf-8", "replace")
            if va and "%" in text:                       # строку формата с аргументами раскрыть безопасно нельзя
                text = _format_va(fmt, va) or text
        except Exception:  # noqa: BLE001
            return
        self.messages.append(text)
        del self.messages[:-200]
        m = _FONT_SUB.search(text.strip())
        if m:
            want = re.sub(r"[^a-z0-9]", "", m.group(1).lower().lstrip("@"))
            got = re.sub(r"[^a-z0-9]", "", (m.group(6) + " " + m.group(4)).lower())
            if want and want not in got:                     # просили один шрифт, а взяли другой
                self.substituted[m.group(1).strip().lstrip("@")] = m.group(6).strip()

    def set_script(self, text: str) -> None:
        """Новый текст скрипта .ass (целиком: стили и реплики)."""
        if self.track:
            self.lib.ass_free_track(self.track)
            self.track = None
        data = text.encode("utf-8")
        buf = ctypes.create_string_buffer(data, len(data))
        self.track = self.lib.ass_read_memory(self.library, buf, len(data), b"UTF-8")
        self._last = None

    def add_font(self, name: str, data: bytes) -> None:
        self.lib.ass_add_font(self.library, name.encode("utf-8"), data, len(data))

    def render(self, t_ms: int, width: int, height: int, storage: tuple[int, int] | None = None):
        """Кадр в момент t_ms: (BGRA-картинка с умноженной прозрачностью, x, y) — только область с надписями; None — пусто."""
        if not self.track or width <= 0 or height <= 0:
            return None
        if self.size != (width, height):
            self.lib.ass_set_frame_size(self.renderer, width, height)
            self.lib.ass_set_storage_size(self.renderer, *(storage or (width, height)))
            self.size = (width, height)
            self._last = None
        change = ctypes.c_int(0)
        img = self.lib.ass_render_frame(self.renderer, self.track, int(t_ms), ctypes.byref(change))
        if self._last is not None and change.value == 0:
            return self._last[1]
        out = compose(img, width, height)
        self._last = (t_ms, out)
        return out

    def missing_fonts(self, times: list[int]) -> list[str]:
        """Каких шрифтов скрипта нет: рисуем по кадру в начале каждой строки и смотрим, где libass взяла замену."""
        self.substituted.clear()
        self.size = (0, 0)
        for t in times:
            self.render(int(t), 320, 180)
        self.size = (0, 0)
        self._last = None
        return sorted(self.substituted)

    def close(self) -> None:
        if getattr(self, "track", None):
            self.lib.ass_free_track(self.track)
            self.track = None
        if getattr(self, "renderer", None):
            self.lib.ass_renderer_done(self.renderer)
            self.renderer = None
        if getattr(self, "library", None):
            self.lib.ass_library_done(self.library)
            self.library = None

    def __del__(self) -> None:
        try:
            self.close()
        except Exception:  # noqa: BLE001
            pass


def compose(img, width: int, height: int):
    """Складывает картинки libass (маски с цветом) в одну BGRA-картинку с умноженной прозрачностью — только по области,
    где есть надписи. Возвращает (картинка h×w×4, x, y на кадре) или None, если рисовать нечего."""
    parts = []
    while img:
        im = img.contents
        img = im.next
        if im.w > 0 and im.h > 0:
            parts.append(im)
    if not parts:
        return None
    x0 = max(0, min(p.dst_x for p in parts))
    y0 = max(0, min(p.dst_y for p in parts))
    x1 = min(width, max(p.dst_x + p.w for p in parts))
    y1 = min(height, max(p.dst_y + p.h for p in parts))
    if x1 <= x0 or y1 <= y0:
        return None
    out = np.zeros((y1 - y0, x1 - x0, 4), dtype=np.float32)
    for im in parts:
        size = im.stride * (im.h - 1) + im.w
        raw = np.ctypeslib.as_array(im.bitmap, shape=(size,))
        rows = np.lib.stride_tricks.as_strided(raw, shape=(im.h, im.w), strides=(im.stride, 1))
        c = im.color
        r, g, b, inv = (c >> 24) & 255, (c >> 16) & 255, (c >> 8) & 255, c & 255
        dx, dy = im.dst_x - x0, im.dst_y - y0
        region = out[max(0, dy):dy + im.h, max(0, dx):dx + im.w]
        src = rows[max(0, -dy):max(0, -dy) + region.shape[0], max(0, -dx):max(0, -dx) + region.shape[1]]
        a = src.astype(np.float32) * ((255 - inv) / (255.0 * 255.0))
        a = a[..., None]
        region *= 1.0 - a
        region += a * np.array([b, g, r, 255], dtype=np.float32)
    return np.clip(out + 0.5, 0, 255).astype(np.uint8), x0, y0


def _format_va(fmt: bytes, va) -> str | None:
    """Сообщение libass с подставленными значениями (через vsnprintf из C-библиотеки)."""
    try:
        if sys.platform == "win32":
            libc = ctypes.cdll.msvcrt
            vsn = libc._vsnprintf
        else:
            libc = ctypes.CDLL(None)
            vsn = libc.vsnprintf
        vsn.restype = ctypes.c_int
        vsn.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_void_p]
        buf = ctypes.create_string_buffer(1024)
        vsn(buf, 1024, fmt, va)
        return buf.value.decode("utf-8", "replace")
    except Exception:  # noqa: BLE001
        return None
