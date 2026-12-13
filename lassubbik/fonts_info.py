"""Что известно о файлах шрифтов: какие шрифты в них лежат, какого они вида и когда появились.

Qt про вид шрифта (с засечками, без засечек, рукописный) не рассказывает, а новые шрифты, установленные в Windows
при открытой программе, сам не всегда замечает. Поэтому папки со шрифтами читаем сами: из каждого файла берём
только заголовок — названия и несколько служебных чисел. Это быстро, а результат запоминается в cache/fonts.json
и при следующем запуске читаются только новые и изменившиеся файлы.
"""
from __future__ import annotations

import json
import os
import struct
import sys
import time

from .paths import APP_DIR

FONTS_DIR = os.path.join(APP_DIR, "fonts")
CACHE_PATH = os.path.join(APP_DIR, "cache", "fonts.json")
CACHE_VERSION = 3
EXTENSIONS = (".ttf", ".otf", ".ttc", ".otc")
NEW_DAYS = 14                    # сколько дней шрифт считается «недавно добавленным»

KINDS = {"sans": "Без засечек", "serif": "С засечками", "hand": "Рукописные", "mono": "Моноширинные", "": "Прочие"}


def system_dirs() -> list[str]:
    """Папки, куда шрифты ставит система."""
    if sys.platform.startswith("win"):
        dirs = [os.path.join(os.environ.get("WINDIR", r"C:\Windows"), "Fonts")]
        local = os.environ.get("LOCALAPPDATA")
        if local:                                # шрифты, установленные «только для меня»
            dirs.append(os.path.join(local, "Microsoft", "Windows", "Fonts"))
        return dirs
    if sys.platform == "darwin":
        return ["/System/Library/Fonts", "/Library/Fonts", os.path.expanduser("~/Library/Fonts")]
    return ["/usr/share/fonts", "/usr/local/share/fonts", os.path.expanduser("~/.fonts"),
            os.path.expanduser("~/.local/share/fonts")]


def font_dirs() -> list[str]:
    return [FONTS_DIR] + system_dirs()


def _files(folder: str) -> list[str]:
    out = []
    try:
        for root, _dirs, names in os.walk(folder):
            out.extend(os.path.join(root, n) for n in names if n.lower().endswith(EXTENSIONS))
    except OSError:
        pass
    return out


def _u16(data: bytes, at: int) -> int:
    return struct.unpack_from(">H", data, at)[0]


def _u32(data: bytes, at: int) -> int:
    return struct.unpack_from(">I", data, at)[0]


def _face(f, start: int) -> dict | None:
    """Один шрифт внутри файла: названия семейства и числа, по которым угадывается вид."""
    f.seek(start)
    head = f.read(12)
    if len(head) < 12:
        return None
    count = _u16(head, 4)
    if not 0 < count < 200:
        return None
    records = f.read(16 * count)
    tables = {}
    for i in range(len(records) // 16):
        tag = records[16 * i:16 * i + 4]
        if tag in (b"name", b"OS/2", b"post"):
            tables[tag] = (_u32(records, 16 * i + 8), _u32(records, 16 * i + 12))

    def table(tag: bytes, limit: int) -> bytes:
        if tag not in tables:
            return b""
        f.seek(tables[tag][0])
        return f.read(min(limit, tables[tag][1]))

    names: list[str] = []
    data = table(b"name", 1 << 20)
    if len(data) >= 6:
        strings = _u16(data, 4)
        for i in range(_u16(data, 2)):
            at = 6 + 12 * i
            if at + 12 > len(data):
                break
            platform, _enc, _lang, name_id, length, offset = struct.unpack_from(">6H", data, at)
            if name_id not in (1, 16):           # 1 — семейство, 16 — семейство «по-типографски» (без начертания)
                continue
            raw = data[strings + offset:strings + offset + length]
            try:
                text = raw.decode("utf-16-be") if platform in (0, 3) else raw.decode("mac-roman")
            except (UnicodeDecodeError, LookupError):
                continue
            text = text.strip("\x00 ").strip()
            if text and text not in names:
                names.append(text)
    if not names:
        return None
    os2 = table(b"OS/2", 96)
    family_class = struct.unpack_from(">h", os2, 30)[0] >> 8 if len(os2) >= 32 else 0
    panose = list(os2[32:42]) if len(os2) >= 42 else [0] * 10
    post = table(b"post", 16)
    fixed = len(post) >= 16 and _u32(post, 12) != 0
    return {"names": names, "kind": kind_of(names, panose, family_class, fixed)}


def read_faces(path: str) -> list[dict]:
    """Шрифты из файла: [{"names": [...], "kind": "sans"|"serif"|"hand"|"mono"|""}]. Нечитаемый файл — пустой список."""
    try:
        with open(path, "rb") as f:
            head = f.read(12)
            if len(head) < 12:
                return []
            starts = [0]
            if head[:4] == b"ttcf":              # сборник: несколько шрифтов в одном файле
                n = min(_u32(head, 8), 64)
                starts = list(struct.unpack(f">{n}I", f.read(4 * n)))
            faces = [_face(f, s) for s in starts]
            return [face for face in faces if face]
    except (OSError, struct.error, ValueError):
        return []


_NAME_HINTS = (
    ("mono", ("mono", "courier", "consol", " code", "terminal", "fixed")),
    ("hand", ("script", "hand", "brush", "callig", "marker", "cursive", "pacifico", "caveat", "lobster")),
    ("sans", ("sans", "grotesk", "grotesque", "gothic", "arial", "helvet", "verdana", "tahoma", "segoe ui", "roboto", "inter")),
    ("serif", ("serif", "slab", "roman", "antiqua", "times", "georgia", "garamond", "bodoni", "didot", "playfair")),
)


# Многие свободные шрифты не несут в файле отметки о своём виде. Для ходовых (и для всех из каталога) вид записан здесь.
_KNOWN_TEXT = {
    "sans": "Montserrat, Rubik, Unbounded, Golos Text, Manrope, Inter, Oswald, Russo One, Dela Gothic One, Rubik Mono One, "
            "Tektur, Days One, Jost, Onest, Exo 2, Play, Roboto, Sofia Sans, Cuprum, Nunito, Rubik One, Balsamiq Sans, "
            "Comfortaa, Poiret One, Poppins, Open Sans, Lato, Raleway, Anton, Noto Sans, PT Sans, Ubuntu, Bebas Neue, "
            "Fira Sans, Source Sans, Work Sans, Mulish, Geologica, Commissioner, Arimo, IBM Plex Sans",
    "serif": "Yeseva One, Kelly Slab, Kurale, Lora, Bitter, Merriweather, Crimson Text, Gelasio, PT Serif, Playfair, "
             "Noto Serif, Cormorant, EB Garamond, Alegreya, Tinos, Source Serif, IBM Plex Serif, Roboto Slab, Roboto Serif",
    "hand": "Comic Relief, Neucha, Shantell Sans, Pangolin, Comforter, Playpen Sans, Lobster, Pacifico, Amatic SC, Caveat, "
            "Marck Script, Bad Script, Great Vibes, Pattaya, Underdog, Comic Sans",
    "mono": "Press Start 2P, Roboto Mono, PT Mono, Fira Mono, Fira Code, JetBrains Mono, Source Code, IBM Plex Mono, "
            "Noto Sans Mono, Ubuntu Mono, Cousine",
    "": "Kablammo, Oi, Seymour One, Ruslan Display, Stalinist One, Pixelify Sans, Tiny5, Handjet, Rubik Bubbles, "
        "Rubik Wet Paint, Rubik Dirt, Rubik Glitch, Rubik Doodle Shadow, Rubik Spray Paint, Rubik Puddles, "
        "Rubik Marker Hatch, Rubik Iso, Rubik Maze, Rubik Vinyl, Rubik Distressed, Rubik Burned, Rubik Microbe, Rubik Scribble",
}
KNOWN = {name.strip().casefold(): kind for kind, text in _KNOWN_TEXT.items() for name in text.split(",")}


def known_kind(name: str) -> str | None:
    """Вид по таблице ходовых шрифтов: точное название или название с начертанием («Poppins Light»)."""
    low = name.casefold()
    best = None
    for known, kind in KNOWN.items():
        if (low == known or low.startswith(known + " ")) and (best is None or len(known) > len(best[0])):
            best = (known, kind)
    return best[1] if best else None


def kind_by_name(name: str) -> str:
    known = known_kind(name)
    if known is not None:
        return known
    low = " " + name.casefold()
    for kind, words in _NAME_HINTS:
        if any(w in low for w in words):
            return kind
    return ""


def kind_of(names: list[str], panose: list[int], family_class: int, fixed: bool) -> str:
    """Вид шрифта — по тому, что записал в файл его автор; если он ничего не записал — по названию."""
    if fixed or (panose[0] == 2 and panose[3] == 9):
        return "mono"
    if panose[0] == 3 or family_class == 10:
        return "hand"
    if panose[0] == 2:
        if 2 <= panose[1] <= 10:
            return "serif"
        if 11 <= panose[1] <= 15:
            return "sans"
    if family_class in (1, 2, 3, 4, 5, 7):
        return "serif"
    if family_class == 8:
        return "sans"
    for name in names:
        kind = kind_by_name(name)
        if kind:
            return kind
    return ""


def scan(dirs: list[str] | None = None) -> dict:
    """Читает все папки шрифтов. Возвращает {путь: {"mtime", "size", "added", "faces": [...]}}.
    Можно звать из фонового потока: Qt здесь не используется."""
    try:
        with open(CACHE_PATH, encoding="utf-8") as f:
            cache = json.load(f)
        known = cache["files"] if cache.get("version") == CACHE_VERSION else {}
    except (OSError, ValueError, KeyError, TypeError):
        known = {}
    out: dict = {}
    fresh = False
    for folder in dirs or font_dirs():
        for path in _files(folder):
            try:
                st = os.stat(path)
            except OSError:
                continue
            old = known.get(path)
            if isinstance(old, dict) and old.get("mtime") == st.st_mtime and old.get("size") == st.st_size:
                out[path] = old
                continue
            fresh = True
            # Когда шрифт появился. Датам файла верить нельзя: у скопированного шрифта дата изменения старая, а после
            # обновления Windows «новыми» оказались бы сотни системных. Поэтому новым считается то, чего не было
            # при прошлом просмотре папок; при самом первом просмотре новых нет.
            added = old.get("added", 0.0) if isinstance(old, dict) else (time.time() if known else 0.0)
            out[path] = {"mtime": st.st_mtime, "size": st.st_size, "added": added, "faces": read_faces(path)}
    if fresh or len(out) != len(known):
        try:
            os.makedirs(os.path.dirname(CACHE_PATH), exist_ok=True)
            with open(CACHE_PATH + ".tmp", "w", encoding="utf-8") as f:
                json.dump({"version": CACHE_VERSION, "files": out}, f, ensure_ascii=False)
            os.replace(CACHE_PATH + ".tmp", CACHE_PATH)
        except OSError:
            pass
    return out


def families(files: dict) -> dict:
    """{название семейства в нижнем регистре: {"kind", "added", "path"}} по результату scan()."""
    out: dict = {}
    for path, info in files.items():
        for face in info.get("faces", []):
            for name in face["names"]:
                key = name.casefold()
                had = out.get(key)
                if had is None:
                    out[key] = {"kind": face["kind"], "added": info.get("added", 0.0), "path": path}
                else:                            # семейство из нескольких файлов: появилось тогда, когда пришёл первый
                    had["added"] = min(had["added"], info.get("added", 0.0))
                    if not had["kind"]:
                        had["kind"] = face["kind"]
    return out


def is_new(added: float) -> bool:
    return added > time.time() - NEW_DAYS * 86400
