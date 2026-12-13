"""Режим ASS для вкладки «Субтитры»: реплики — настоящие строки .ass (стили по имени, слои, теги), показ и рендер — libass.

Что хранится в проекте (project.ass):
  info     — [Script Info] как список пар (ключ, значение), PlayResX/PlayResY в том числе;
  styles   — стили [V4+ Styles], словари с полями как в файле (name, fontname, fontsize, primarycolour, …);
  comments — строки «Comment:» из [Events], как были;
  extra    — прочие разделы файла как есть ([Fonts], [Graphics], служебные разделы Aegisub).
У реплики (Sub) в режиме ASS: text — текст строки с тегами ({\\i1}, \\N …), sub.ass — стиль, слой, имя, поля, эффект,
а также «over» — значения, выставленные на панели (положение, масштаб, поворот, цвета…), и пресет появления.

Ключи панели (sub.keys) в режиме ASS хранят значения свойств ASS. При показе и рендере они превращаются в теги:
\\t(…) для размера, поворота, цветов и прочего, \\move — для положения. Плавность «Разгон» — ускорение в \\t,
«Плавно» и «Торможение» — несколько \\t подряд по кривой, «Скачком» — мгновенный \\t. Положение у ASS умеет
двигаться только ровно и только одним \\move на строку — поэтому, если нужно больше, строка режется на куски.
"""
from __future__ import annotations

import math
import functools
import re

import numpy as np

from .project import FrameGrid, Sub, apply_h, ease, invert_h

# ---------- поля и значения по умолчанию ----------
STYLE_FORMAT = ("Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, "
                "Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, "
                "MarginL, MarginR, MarginV, Encoding")
STYLE_KEYS = [k.strip().lower() for k in STYLE_FORMAT.split(",")]
EVENT_FORMAT = "Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text"
EVENT_KEYS = [k.strip().lower() for k in EVENT_FORMAT.split(",")]

DEFAULT_STYLE = {
    "name": "Default", "fontname": "Arial", "fontsize": "56", "primarycolour": "&H00FFFFFF", "secondarycolour": "&H000000FF",
    "outlinecolour": "&H00000000", "backcolour": "&H80000000", "bold": "-1", "italic": "0", "underline": "0",
    "strikeout": "0", "scalex": "100", "scaley": "100", "spacing": "0", "angle": "0", "borderstyle": "1",
    "outline": "3", "shadow": "1.5", "alignment": "2", "marginl": "40", "marginr": "40", "marginv": "50", "encoding": "1",
}
DEFAULT_INFO = [("ScriptType", "v4.00+"), ("PlayResX", "1920"), ("PlayResY", "1080"), ("WrapStyle", "0"),
                ("ScaledBorderAndShadow", "yes"), ("YCbCr Matrix", "TV.709")]

# Свойства, которые можно выставить на панели и анимировать ключами. Тип: pos — пара (x, y), num — число,
# color — «#rrggbb», opacity — непрозрачность в % (в ASS это \alpha).
PROPS = {
    "pos": "pos", "org": "pos", "fs": "num", "fscx": "num", "fscy": "num", "fsp": "num",
    "frz": "num", "frx": "num", "fry": "num", "fax": "num", "fay": "num",
    "bord": "num", "shad": "num", "blur": "num", "be": "num",
    "opacity": "opacity", "1c": "color", "3c": "color", "4c": "color",
}
PROP_NAMES = {
    "pos": "Положение", "org": "Центр поворота (\\org)", "fs": "Размер шрифта", "fscx": "Масштаб по ширине, %", "fscy": "Масштаб по высоте, %",
    "fsp": "Между буквами", "frz": "Поворот", "frx": "Наклон вперёд-назад (3D)", "fry": "Поворот вокруг вертикали (3D)",
    "fax": "Скос по горизонтали", "fay": "Скос по вертикали", "bord": "Обводка", "shad": "Тень", "blur": "Размытие краёв",
    "be": "Размытие краёв (мягкое)", "opacity": "Непрозрачность, %", "1c": "Цвет текста", "3c": "Цвет обводки",
    "4c": "Цвет тени",
}


# ---------- цвета ASS ----------
def ass_to_hex(value: str) -> tuple[str, int]:
    """&HAABBGGRR → («#rrggbb», непрозрачность 0…255)."""
    m = re.search(r"([0-9A-Fa-f]{1,8})", str(value or ""))
    v = (m.group(1) if m else "0").rjust(8, "0")[-8:]
    return f"#{v[6:8]}{v[4:6]}{v[2:4]}".lower(), 255 - int(v[0:2], 16)


def hex_to_ass(color: str, alpha: int = 255) -> str:
    c = (color or "#000000").lstrip("#").ljust(6, "0")
    return f"&H{255 - max(0, min(255, alpha)):02X}{c[4:6]}{c[2:4]}{c[0:2]}".upper().replace("&h", "&H")


def _bgr(color: str) -> str:
    c = (color or "#000000").lstrip("#").ljust(6, "0")
    return f"&H{c[4:6]}{c[2:4]}{c[0:2]}&".upper()


# ---------- разбор файла ----------
def _raw_sections(text: str) -> list[tuple[str, list[str]]]:
    """Разделы файла с сырыми строками (без отбрасывания «;» — в [Fonts] это часть данных)."""
    out: list[tuple[str, list[str]]] = [("", [])]
    for line in text.replace("\r\n", "\n").replace("\r", "\n").lstrip("\ufeff").split("\n"):
        s = line.strip()
        if s.startswith("[") and s.endswith("]"):
            out.append((s[1:-1].strip(), []))
        else:
            out[-1][1].append(line.rstrip())
    return out


def _fields(line: str) -> list[str]:
    return [f.strip().lower() for f in line.split(":", 1)[1].split(",")]


def ms_of(stamp: str) -> int | None:
    m = re.fullmatch(r"\s*(\d+):(\d{1,2}):(\d{1,2})[.,](\d{1,3})\s*", stamp or "")
    if not m:
        return None
    h, mi, s, frac = m.groups()
    return (int(h) * 3600 + int(mi) * 60 + int(s)) * 1000 + int(frac.ljust(3, "0")[:3]) if len(frac) == 3 \
        else (int(h) * 3600 + int(mi) * 60 + int(s)) * 1000 + int(frac.ljust(2, "0")[:2]) * 10


def stamp_of(ms: int) -> str:
    cs = max(0, int(round(ms / 10)))
    s, cs = divmod(cs, 100)
    m, s = divmod(s, 60)
    h, m = divmod(m, 60)
    return f"{h}:{m:02d}:{s:02d}.{cs:02d}"


def parse_script(text: str) -> dict:
    """Файл .ass → {"info", "styles", "comments", "extra", "events": [(начало, конец, текст, поля строки)]}."""
    info: list[tuple[str, str]] = []
    styles: list[dict] = []
    events: list[tuple[int, int, str, dict]] = []
    comments: list[str] = []
    extra: list[str] = []
    for name, lines in _raw_sections(text):
        low = name.lower()
        if low == "script info":
            for line in lines:
                if line.strip() and not line.lstrip().startswith(";") and ":" in line:
                    k, _, v = line.partition(":")
                    info.append((k.strip(), v.strip()))
        elif low in ("v4+ styles", "v4 styles", "v4 styles+"):
            fields: list[str] = []
            for line in lines:
                key = line.split(":", 1)[0].strip().lower()
                if key == "format":
                    fields = _fields(line)
                elif key == "style" and fields:
                    parts = line.split(":", 1)[1].split(",", len(fields) - 1)
                    if len(parts) == len(fields):
                        row = {f: p.strip() for f, p in zip(fields, parts)}
                        if low == "v4 styles" and "alignment" in row:      # старый SSA: другая нумерация выравнивания
                            row["alignment"] = str(_ssa_align(row["alignment"]))
                        styles.append({k: row.get(k, DEFAULT_STYLE[k]) for k in STYLE_KEYS})
        elif low == "events":
            fields = []
            for line in lines:
                key = line.split(":", 1)[0].strip().lower()
                if key == "format":
                    fields = _fields(line)
                elif key == "comment":
                    comments.append(line)
                elif key == "dialogue" and fields:
                    rest = line.split(":", 1)[1].lstrip(" ")
                    parts = rest.split(",", len(fields) - 1)
                    if len(parts) != len(fields):
                        continue
                    row = dict(zip(fields, parts))
                    start, end = ms_of(row.get("start", "")), ms_of(row.get("end", ""))
                    if start is None or end is None or end <= start:
                        continue
                    meta = {"style": row.get("style", "Default").strip().lstrip("*") or "Default",
                            "layer": _int(row.get("layer", "0")), "name": row.get("name", "").strip(),
                            "marginl": _int(row.get("marginl", "0")), "marginr": _int(row.get("marginr", "0")),
                            "marginv": _int(row.get("marginv", "0")), "effect": row.get("effect", "").strip()}
                    events.append((start, end, row.get("text", ""), meta))
        elif name:
            extra.append(f"[{name}]")
            extra += lines
    if not styles:
        styles = [dict(DEFAULT_STYLE)]
    return {"info": info or list(DEFAULT_INFO), "styles": styles, "comments": comments,
            "extra": "\n".join(extra).strip(), "events": events}


def _int(v) -> int:
    try:
        return int(float(str(v).strip() or 0))
    except ValueError:
        return 0


def _ssa_align(value: str) -> int:
    v = _int(value)
    base, row = v & 3, (1 if v & 4 else 0) + (2 if v & 8 else 0)      # 1..3 низ, +4 верх, +8 середина
    return {0: base, 2: base + 3, 1: base + 6}.get(row, base or 2)


def info_value(project, key: str, default: str = "") -> str:
    for k, v in (project.ass or {}).get("info", []):
        if k.lower() == key.lower():
            return v
    return default


def play_res(project) -> tuple[float, float]:
    """Размер «холста» скрипта (PlayResX × PlayResY): в этих координатах заданы \\pos, поля и размеры."""
    try:
        x = float(info_value(project, "PlayResX", "0") or 0)
        y = float(info_value(project, "PlayResY", "0") or 0)
    except ValueError:
        x = y = 0.0
    if not x and not y:
        return 384.0, 288.0
    if not y:
        y = x * 3 / 4 if x == 1280 else x * project.height / max(1, project.width)
    if not x:
        x = y * 4 / 3 if y == 1024 else y * project.width / max(1, project.height)
    return x, y


def style_by_name(project, name: str) -> dict:
    styles = (project.ass or {}).get("styles") or [DEFAULT_STYLE]
    for st in styles:
        if st["name"] == name:
            return st
    for st in styles:
        if st["name"].lower() == (name or "").lower():
            return st
    return next((st for st in styles if st["name"].lower() == "default"), styles[0])


# ---------- значения свойств ----------
def base_value(project, sub: Sub, prop: str):
    """Значение свойства без анимации: выставленное на панели или из стиля строки."""
    over = (sub.ass or {}).get("over", {})
    if prop in over:
        return over[prop]
    st = style_by_name(project, (sub.ass or {}).get("style", "Default"))
    if prop in ("pos", "org"):                         # без \org строка вращается вокруг своей точки привязки
        return over.get("pos") or default_pos(project, sub)
    num = {"fs": "fontsize", "fscx": "scalex", "fscy": "scaley", "fsp": "spacing", "frz": "angle",
           "bord": "outline", "shad": "shadow"}
    if prop in num:
        try:
            return float(st.get(num[prop], 0) or 0)
        except ValueError:
            return 0.0
    if prop in ("frx", "fry", "fax", "fay", "blur", "be"):
        return 0.0
    if prop == "opacity":
        return 100.0
    color_key = {"1c": "primarycolour", "3c": "outlinecolour", "4c": "backcolour"}[prop]
    return ass_to_hex(st.get(color_key, "&H00FFFFFF"))[0]


def default_pos(project, sub: Sub) -> tuple[float, float]:
    """Точка привязки строки без \\pos: по выравниванию стиля и полям (как считает libass)."""
    st = style_by_name(project, (sub.ass or {}).get("style", "Default"))
    rx, ry = play_res(project)
    meta = sub.ass or {}
    ml = meta.get("marginl") or _int(st.get("marginl", 0))
    mr = meta.get("marginr") or _int(st.get("marginr", 0))
    mv = meta.get("marginv") or _int(st.get("marginv", 0))
    an = _int(st.get("alignment", 2)) or 2
    m = re.search(r"\\an([1-9])", sub.text or "")
    if m:
        an = int(m.group(1))
    col, row = (an - 1) % 3, (an - 1) // 3
    x = ml if col == 0 else rx - mr if col == 2 else (rx + ml - mr) / 2
    y = ry - mv if row == 0 else ry / 2 if row == 1 else mv
    return round(x, 2), round(y, 2)


def mix(a, b, f: float, kind: str):
    if kind == "pos":
        return (a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f)
    if kind == "color":
        ca, cb = a.lstrip("#"), b.lstrip("#")
        return "#" + "".join(f"{round(int(ca[i:i + 2], 16) + (int(cb[i:i + 2], 16) - int(ca[i:i + 2], 16)) * f):02x}"
                             for i in (0, 2, 4))
    return a + (b - a) * f


def _num(v: float) -> str:
    v = round(float(v), 2)
    return str(int(v)) if v == int(v) else f"{v:g}"


def tag(prop: str, value) -> str:
    kind = PROPS[prop]
    if prop == "org":
        return f"\\org({_num(value[0])},{_num(value[1])})"
    if kind == "pos":
        return f"\\pos({_num(value[0])},{_num(value[1])})"
    if kind == "opacity":
        return f"\\alpha&H{255 - round(max(0.0, min(100.0, float(value))) * 2.55):02X}&"
    if kind == "color":
        return f"\\{prop}{_bgr(value)}"
    return f"\\{prop}{_num(value)}"


# ---------- плавность как набор \t ----------
def _fit_pieces(mode: str, count: int = 4) -> list[tuple[float, float, float, float, float]]:
    """Кривая плавности кусками: (доля времени от, до, доля пути от, до, ускорение \\t). Ускорение подбирается так,
    чтобы степенная кривая ASS внутри куска легла на нашу кривую."""
    pieces = []
    for i in range(count):
        k0, k1 = i / count, (i + 1) / count
        f0, f1 = ease(k0, mode), ease(k1, mode)
        best, best_err = 1.0, 1e9
        if abs(f1 - f0) > 1e-9:
            for step in range(-40, 41):
                a = 2 ** (step / 10)
                err = 0.0
                for j in range(1, 10):
                    u = j / 10
                    want = (ease(k0 + (k1 - k0) * u, mode) - f0) / (f1 - f0)
                    err += (u ** a - want) ** 2
                if err < best_err:
                    best, best_err = a, err
        pieces.append((k0, k1, f0, f1, round(best, 3)))
    return pieces


CURVES = {"linear": [(0.0, 1.0, 0.0, 1.0, 1.0)], "in": [(0.0, 1.0, 0.0, 1.0, 3.0)],
          "ease": _fit_pieces("ease"), "out": _fit_pieces("out")}


def _transforms(prop: str, v0, v1, t0: int, t1: int, mode: str) -> str:
    """Теги \\t, которые ведут свойство от v0 к v1 между t0 и t1 (мс от начала строки) с плавностью mode."""
    kind = PROPS[prop]
    if v0 == v1:
        return ""
    if mode == "hold":
        return f"\\t({t1},{t1},{tag(prop, v1)})"
    out = ""
    span = t1 - t0
    for k0, k1, f0, f1, accel in CURVES.get(mode, CURVES["linear"]):
        a, b = t0 + round(span * k0), t0 + round(span * k1)
        if b <= a:
            continue
        acc = "" if accel == 1.0 else f"{_num(accel)},"
        out += f"\\t({a},{b},{acc}{tag(prop, mix(v0, v1, f1, kind))})"
    return out


# ---------- строка → строки .ass ----------
def key_values(project, sub: Sub) -> tuple[list[dict], list[str]]:
    """Ключи, у каждого — значения всех анимируемых свойств (недостающие — как у предыдущего ключа или базовые)."""
    keys = sorted((k for k in (sub.keys or []) if 0 <= k.get("t", 0) <= sub.duration), key=lambda k: k["t"])
    if not keys:
        return [], []
    props = [p for p in PROPS if any(p in k for k in keys)]
    full = []
    last = {p: base_value(project, sub, p) for p in props}
    for k in keys:
        cur = {p: (tuple(k[p]) if PROPS[p] == "pos" else k[p]) if p in k else last[p] for p in props}
        last = cur
        full.append({"t": int(k["t"]), "ease": k.get("ease", "linear"), **cur})
    moving = [p for p in props if any(full[i][p] != full[0][p] for i in range(len(full)))]
    return full, moving


def _static_tags(project, sub: Sub, values: dict, skip_pos: bool = False) -> str:
    over = (sub.ass or {}).get("over", {})
    out = ""
    for prop in PROPS:
        if prop == "pos" and skip_pos:
            continue
        if prop in values:
            out += tag(prop, values[prop])
        elif prop in over:
            out += tag(prop, over[prop])
    return out


def _preset(sub: Sub, project, start_off: int, length: int, pos_free: bool, base_pos) -> str:
    """Появление и исчезновение строки (пресет панели) тегами. start_off — где внутри строки начинается этот кусок."""
    meta = sub.ass or {}
    kind = meta.get("anim", "none")
    if kind not in ("fade", "pop", "slide"):
        return ""
    ms = max(40, min(int(meta.get("anim_ms", 250)), sub.duration // 2))
    t1, t2, t3, t4 = -start_off, -start_off + ms, sub.duration - ms - start_off, sub.duration - start_off
    if kind == "fade" or (kind == "slide" and not pos_free):
        if start_off == 0 and length == sub.duration:
            return f"\\fad({ms},{ms})"
        return f"\\fade(255,0,255,{t1},{t2},{t3},{t4})"
    if kind == "pop":
        sx, sy = base_value(project, sub, "fscx"), base_value(project, sub, "fscy")
        return (f"\\fscx{_num(sx * 0.6)}\\fscy{_num(sy * 0.6)}\\t({t1},{t2},0.5,\\fscx{_num(sx)}\\fscy{_num(sy)})"
                f"\\t({t3},{t4},2,\\fscx{_num(sx * 0.85)}\\fscy{_num(sy * 0.85)})\\fade(255,0,255,{t1},{t2},{t3},{t4})")
    x, y = base_pos
    rx, ry = play_res(project)
    drop = 70 * ry / 1080.0
    return f"\\move({_num(x)},{_num(y + drop)},{_num(x)},{_num(y)},{max(0, t1)},{max(0, t2)})\\fade(255,0,255,{t1},{t2},{t3},{t4})"


def vertical_text(text: str) -> str:
    """Буквы столбиком: между видимыми буквами — перенос \\N, пробел — пустая строка. Теги {…} не трогаются."""
    out: list[str] = []
    first = True
    for piece in re.split(r"(\{[^}]*\})", (text or "").replace("\n", "\\N")):
        if piece.startswith("{") and piece.endswith("}"):
            out.append(piece)
            continue
        for tok in re.findall(r"\\[Nnh]|.", piece, re.S):
            ch = " " if tok in ("\\N", "\\n", "\\h") or tok.isspace() else tok
            if not first:
                out.append("\\N")
            out.append("" if ch == " " else ch)
            first = False
    return "".join(out)


def event_parts(project, sub: Sub, grid: FrameGrid | None = None) -> list[tuple[int, int, str]]:
    """Строки .ass для одной реплики: [(начало, конец, текст)]. Обычно одна; при сложном движении — несколько."""
    text = sub.text or ""
    if (sub.ass or {}).get("vertical"):              # буквы столбиком
        text = vertical_text(text)
    if sub.attach and project.parent_delta(sub.attach, sub.start) is not None:
        return _attached_parts(project, sub, text, grid)
    keys, moving = key_values(project, sub)
    if "org" in moving or ("pos" in moving and has_org(sub)):   # \org в ASS не анимируется — пишем по кадрам
        return _attached_parts(project, sub, text, grid, attached=False)
    over = (sub.ass or {}).get("over", {})
    pos_moves = "pos" in moving
    if not keys or not moving:
        values = {p: keys[0][p] for p in (keys[0] if keys else {}) if p in PROPS}
        pos = values.get("pos", over.get("pos"))
        pos_free = pos is None
        lead = _static_tags(project, sub, values, skip_pos=pos_free)
        lead += _preset(sub, project, 0, sub.duration, pos_free, pos or default_pos(project, sub))
        return [(sub.start, sub.end, _with_lead(text, lead))]
    pos_segments = [i for i in range(len(keys) - 1) if keys[i]["pos"] != keys[i + 1]["pos"]] if pos_moves else []
    single = len(pos_segments) <= 1 and all(keys[i]["ease"] == "linear" for i in pos_segments)
    others = [p for p in moving if p != "pos"]
    if single:
        first = keys[0]
        lead = _static_tags(project, sub, {p: first[p] for p in first if p in PROPS}, skip_pos=pos_moves)
        if pos_moves:
            i = pos_segments[0]
            (x0, y0), (x1, y1) = keys[i]["pos"], keys[i + 1]["pos"]
            lead += f"\\move({_num(x0)},{_num(y0)},{_num(x1)},{_num(y1)},{keys[i]['t']},{keys[i + 1]['t']})"
        for i in range(len(keys) - 1):
            for p in others:
                lead += _transforms(p, keys[i][p], keys[i + 1][p], keys[i]["t"], keys[i + 1]["t"], keys[i]["ease"])
        lead += _preset(sub, project, 0, sub.duration, False, first.get("pos") or default_pos(project, sub))
        return [(sub.start, sub.end, _with_lead(text, lead))]
    # сложное движение: режем строку по ключам; где положение едет не ровно — по кадрам
    grid = grid or FrameGrid(project.fps)
    out: list[tuple[int, int, str]] = []

    def piece(a: int, b: int, values: dict, extra: str = "") -> None:
        if b <= a:
            return
        lead = _static_tags(project, sub, values) + extra
        lead += _preset(sub, project, a, b - a, False, values.get("pos") or default_pos(project, sub))
        out.append((sub.start + a, sub.start + b, _with_lead(text, lead)))

    first, last = keys[0], keys[-1]
    piece(0, first["t"], {p: first[p] for p in first if p in PROPS})
    for i in range(len(keys) - 1):
        ka, kb = keys[i], keys[i + 1]
        a, b = ka["t"], kb["t"]
        if b <= a:
            continue
        mode = ka["ease"]
        if ka["pos"] == kb["pos"] or mode in ("linear", "hold"):
            values = {p: ka[p] for p in ka if p in PROPS}
            extra = ""
            if ka["pos"] != kb["pos"] and mode == "linear":
                values.pop("pos")
                (x0, y0), (x1, y1) = ka["pos"], kb["pos"]
                extra += f"\\move({_num(x0)},{_num(y0)},{_num(x1)},{_num(y1)},0,{b - a})"
            for p in others:
                extra += _transforms(p, ka[p], kb[p], 0, b - a, mode)
            piece(a, b, values, extra)
            continue
        # положение с плавностью: кусок на каждый кадр, внутри кадра — ровный \move до следующего кадра
        n0, n1 = grid.frame(sub.start + a), grid.frame(sub.start + b)
        times = sorted({a, b} | {grid.time(n) - sub.start for n in range(n0, n1 + 1) if a < grid.time(n) - sub.start < b})
        for ta, tb in zip(times, times[1:]):
            fa, fb = ease((ta - a) / (b - a), mode), ease((tb - a) / (b - a), mode)
            values = {p: mix(ka[p], kb[p], fa, PROPS[p]) for p in moving}
            values.update({p: ka[p] for p in ka if p in PROPS and p not in moving})
            pb = mix(ka["pos"], kb["pos"], fb, "pos")
            pa = values.pop("pos")
            piece(ta, tb, values, f"\\move({_num(pa[0])},{_num(pa[1])},{_num(pb[0])},{_num(pb[1])},0,{tb - ta})")
    piece(last["t"], sub.duration, {p: last[p] for p in last if p in PROPS})
    return out


TRANSFORM = ("pos", "org", "frx", "fry", "frz", "fscx", "fscy")


def has_org(sub: Sub) -> bool:
    """Задан ли у строки свой центр поворота \\org (на панели или в ключах)."""
    return "org" in (sub.ass or {}).get("over", {}) or any("org" in k for k in (sub.keys or []))


def camera(project) -> float:
    """Расстояние до «камеры» libass в единицах скрипта (312,5 пикселя видео — так считают libass и VSFilter)."""
    _rx, ry = play_res(project)
    return 312.5 * ry / max(1, project.height)


def project_points(values: dict, pts, dist: float) -> np.ndarray:
    """Куда libass ставит точки плоскости текста (u, v — от точки привязки при масштабе 100 %) с данными тегами."""
    pts = np.asarray(pts, dtype=float)
    px, py = values["pos"]
    ox, oy = values.get("org") or values["pos"]
    x1 = px + pts[:, 0] * float(values.get("fscx", 100)) / 100 - ox
    y1 = py + pts[:, 1] * float(values.get("fscy", 100)) / 100 - oy
    a, b, c = (math.radians(float(values.get(k, 0))) for k in ("frx", "fry", "frz"))
    sx, cx, sy, cy, sz, cz = -math.sin(a), math.cos(a), math.sin(b), math.cos(b), -math.sin(c), math.cos(c)
    x2, y2 = x1 * cz - y1 * sz, x1 * sz + y1 * cz
    y3, z3 = y2 * cx, y2 * sx
    x4, z4 = x2 * cy - z3 * sy, x2 * sy + z3 * cy
    k = dist / np.maximum(z4 + dist, 1e-3)
    return np.stack([ox + x4 * k, oy + y3 * k], axis=1)


def _pack(v: dict) -> np.ndarray:
    org = v.get("org") or v["pos"]
    return np.array([v["pos"][0], v["pos"][1], org[0], org[1], float(v.get("frx", 0)), float(v.get("fry", 0)),
                     float(v.get("frz", 0)), float(v.get("fscx", 100)), float(v.get("fscy", 100))])


def _unpack(x) -> dict:
    return {"pos": (round(float(x[0]), 2), round(float(x[1]), 2)), "org": (round(float(x[2]), 2), round(float(x[3]), 2)),
            "frx": round(float(x[4]), 3), "fry": round(float(x[5]), 3), "frz": round(float(x[6]), 3),
            "fscx": round(float(x[7]), 3), "fscy": round(float(x[8]), 3)}


def fit_quad(project, pts, target, start: dict) -> dict:
    """Теги \\pos, \\org, \\frx, \\fry, \\frz, \\fscx, \\fscy, при которых точки pts плоскости текста
    встают в target (единицы скрипта). Подбор от start — меняется как можно меньше."""
    dist = camera(project)
    target = np.asarray(target, dtype=float)
    x = _pack(start)
    weights = np.array([1e-3, 1e-3, 1e-4, 1e-4, 1e-3, 1e-3, 1e-3, 1e-3, 1e-3])     # что охотнее менять
    x0 = x.copy()
    lam = 1e-2

    def resid(v):
        got = project_points(_unpack_raw(v), pts, dist)
        return np.concatenate([(got - target).ravel(), (v - x0) * weights])

    r = resid(x)
    cost = float(r @ r)
    steps = np.array([0.05, 0.05, 0.05, 0.05, 0.01, 0.01, 0.01, 0.01, 0.01])
    for _ in range(60):
        jac = np.empty((len(r), len(x)))
        for i in range(len(x)):
            d = np.zeros_like(x)
            d[i] = steps[i]
            jac[:, i] = (resid(x + d) - r) / steps[i]
        a = jac.T @ jac
        g = jac.T @ r
        improved = False
        for _try in range(8):
            try:
                dx = -np.linalg.solve(a + lam * np.diag(np.diag(a) + 1e-9), g)
            except np.linalg.LinAlgError:
                lam *= 10
                continue
            nx = x + dx
            nx[7:9] = np.maximum(nx[7:9], 1.0)
            nr = resid(nx)
            nc = float(nr @ nr)
            if nc < cost:
                x, r, cost = nx, nr, nc
                lam = max(1e-7, lam / 5)
                improved = True
                break
            lam *= 10
        if not improved or np.abs(dx).max() < 1e-5:
            break
    return _unpack(x)


def _unpack_raw(x) -> dict:
    return {"pos": (x[0], x[1]), "org": (x[2], x[3]), "frx": x[4], "fry": x[5], "frz": x[6], "fscx": x[7], "fscy": x[8]}


_FIT_CACHE: dict = {}


def _through(project, values: dict, h: list, guess: dict | None = None) -> dict:
    """Строка с тегами values, пропущенная через перспективу h (пиксели кадра): новые теги."""
    rx, ry = play_res(project)
    kx, ky = project.width / rx, project.height / ry
    size = max(20.0, float(values.get("fs", 0) or 0) * 0.5, 40.0)
    pts = [(-size, -size), (size, -size), (size, size), (-size, size)]
    src = project_points(values, pts, camera(project))
    target = []
    for x, y in src:
        u, v = apply_h(h, x * kx, y * ky)
        target.append((u / kx, v / ky))
    key = (tuple(round(float(v), 3) for v in _pack(values)), tuple(round(v, 3) for q in target for v in q))
    if key in _FIT_CACHE:
        return dict(_FIT_CACHE[key])
    start = guess or values
    fitted = fit_quad(project, pts, target, {**values, **{k: start[k] for k in TRANSFORM if k in start}})
    if len(_FIT_CACHE) > 20000:
        _FIT_CACHE.clear()
    _FIT_CACHE[key] = fitted
    return dict(fitted)


def _plain_line(sub: Sub, values: dict) -> bool:
    """Строка без 3D и без своего \\org: трекер без перспективы двигает её простыми \\pos, \\frz и масштабом."""
    return not has_org(sub) and not float(values.get("frx", 0) or 0) and not float(values.get("fry", 0) or 0)


def _similar(h: list, project) -> bool:
    rx, ry = play_res(project)
    if abs(project.width / rx - project.height / ry) > 1e-6 or abs(h[6]) > 1e-9 or abs(h[7]) > 1e-9:
        return False
    return abs(h[0] - h[4]) < 1e-6 * max(1.0, abs(h[0])) and abs(h[1] + h[3]) < 1e-6 * max(1.0, abs(h[1]))


def attached_values(project, sub: Sub, rel: int, inverse: bool = False, values: dict | None = None,
                    guess: dict | None = None) -> dict:
    """Положение, поворот, масштаб и перспектива строки с учётом трекера в момент rel (мс от начала строки).
    inverse=True — обратно: из того, что видно на кадре, в собственные значения строки."""
    if values is None:
        values = {p: value_at(project, sub, rel, p) for p in ("pos", "frz", "fscx", "fscy", "frx", "fry")
                  + (("org",) if has_org(sub) else ())}
    delta = project.parent_delta(sub.attach, sub.start + rel)
    if delta is None:
        return values
    h = delta[4]
    if inverse:
        own = {p: value_at(project, sub, rel, p) for p in TRANSFORM + ("fs",)}
        shown = {**attached_values(project, sub, rel, values={k: own[k] for k in TRANSFORM}), **values}
        if _plain_line(sub, own) and _similar(h, project) and "org" not in values:
            return _simple(project, values, delta, True)
        back = _through(project, {**own, **shown}, invert_h(h), guess=own)
        return {k: back[k] for k in TRANSFORM}
    full = {p: values.get(p, value_at(project, sub, rel, p)) for p in TRANSFORM + ("fs",)}
    if _plain_line(sub, full) and _similar(h, project):
        return {**values, **_simple(project, values, delta, False)}
    out = _through(project, full, h, guess=guess)
    return {**values, **out}


def _simple(project, values: dict, delta, inverse: bool) -> dict:
    rx, ry = play_res(project)
    kx, ky = project.width / rx, project.height / ry
    out = dict(values)
    if "pos" in values:
        x, y = project._move_point(values["pos"][0] * kx, values["pos"][1] * ky, delta, inverse)
        out["pos"] = (round(x / kx, 2), round(y / ky, 2))
    da, ds = delta[2], delta[3]
    if "frz" in values:                                  # \frz считается против часовой, трекер — по часовой
        out["frz"] = round(float(values["frz"]) + (da if inverse else -da), 2)
    for p in ("fscx", "fscy"):
        if p in values:
            out[p] = round(float(values[p]) * (1 / ds if inverse else ds), 2)
    return out


def _attached_parts(project, sub: Sub, text: str, grid: FrameGrid | None, attached: bool = True) -> list[tuple[int, int, str]]:
    """Строка прицеплена к трекеру (или её \\org едет): пишем строку по кадрам с точными значениями."""
    grid = grid or FrameGrid(project.fps)
    n0, n1 = grid.frame(sub.start), grid.frame(sub.end)
    times = sorted({0, sub.duration} | {grid.time(n) - sub.start for n in range(n0, n1 + 1)
                                       if 0 < grid.time(n) - sub.start < sub.duration})
    _keys, moving = key_values(project, sub)
    props = set(moving) | {"pos", "frz", "fscx", "fscy"} | ({"org"} if has_org(sub) else set())
    out = []
    guess = None
    for a, b in zip(times, times[1:]):
        values = {p: value_at(project, sub, a, p) for p in props}
        if attached:
            values = attached_values(project, sub, a, values=values, guess=guess)
            guess = values
        lead = _static_tags(project, sub, values) + _preset(sub, project, a, b - a, False, values["pos"])
        out.append((sub.start + a, sub.start + b, _with_lead(text, lead)))
    return out


def _with_lead(text: str, lead: str) -> str:
    """Наши теги — отдельным блоком сразу после начальных тегов строки: они главнее тегов текста."""
    if not lead:
        return text
    m = re.match(r"(\{[^}]*\})*", text)
    head = m.group(0) if m else ""
    return head + "{" + lead + "}" + text[len(head):]


# ---------- проект → файл .ass ----------
def build_script(project, subs: list[tuple[int, Sub]] | None = None, grid: FrameGrid | None = None, offset: int = 0) -> str:
    """Весь скрипт .ass проекта. subs — пары (ранг дорожки, реплика); по умолчанию — все видимые дорожки субтитров.
    offset — сдвиг всех времён (кусок фонового рендера: строки в нём сдвинуты к нулю, а анимации считаются от их начала)."""
    data = project.ass or {}
    info = list(data.get("info") or DEFAULT_INFO)
    if not any(k.lower() == "scripttype" for k, _ in info):
        info.insert(0, ("ScriptType", "v4.00+"))
    if subs is None:
        subs = []
        ranks = [t for t in project.tracks if t.kind == "subs"]
        for rank, track in enumerate(reversed(ranks)):        # верхняя дорожка рисуется поверх нижней
            if track.hidden:
                continue
            subs += [(rank, s) for s in track.clips]
    lines = ["[Script Info]", "; Сделано в LasSubbik"] + [f"{k}: {v}" for k, v in info]
    lines += ["", "[V4+ Styles]", f"Format: {STYLE_FORMAT}"]
    for st in data.get("styles") or [DEFAULT_STYLE]:
        lines.append("Style: " + ",".join(str(st.get(k, DEFAULT_STYLE[k])) for k in STYLE_KEYS))
    lines += ["", "[Events]", f"Format: {EVENT_FORMAT}"]
    rows = []
    for rank, sub in subs:
        meta = sub.ass or {}
        layer = int(meta.get("layer", 0)) + rank * 1000
        for a, b, text in event_parts(project, sub, grid):
            a, b = a + offset, b + offset
            rows.append((a, f"Dialogue: {layer},{stamp_of(a)},{stamp_of(b)},{meta.get('style', 'Default')},"
                            f"{meta.get('name', '')},{int(meta.get('marginl', 0))},{int(meta.get('marginr', 0))},"
                            f"{int(meta.get('marginv', 0))},{meta.get('effect', '')},{text.replace(chr(10), chr(92) + 'N')}"))
    rows.sort(key=lambda r: r[0])
    lines += [r[1] for r in rows] + list(data.get("comments") or [])
    if data.get("extra"):
        lines += ["", data["extra"]]
    return "\n".join(lines) + "\n"


# ---------- переключение режима ----------
def new_ass_data(project) -> dict:
    return {"info": [("ScriptType", "v4.00+"), ("PlayResX", str(round(1080 * project.width / max(1, project.height)))),
                     ("PlayResY", "1080"), ("WrapStyle", "0"), ("ScaledBorderAndShadow", "yes"), ("YCbCr Matrix", "TV.709")],
            "styles": [], "comments": [], "extra": ""}


def to_ass(project) -> None:
    """Обычный режим → ASS: оформление проекта и своё оформление строк становятся стилями, ключи — ключами ASS."""
    from .ass import write_ass
    subs = project.subs
    script = write_ass(subs, project.style_for, project.width, project.height)
    parsed = parse_script(script)
    project.ass = new_ass_data(project)
    project.ass["info"] = parsed["info"]
    project.ass["styles"] = parsed["styles"]
    by_start: dict[int, list] = {}
    for start, end, text, meta in parsed["events"]:
        by_start.setdefault(start, []).append((text, meta))
    for sub in subs:
        found = by_start.get(sub.start, [])
        text, meta = found.pop(0) if found else (sub.text, {"style": "Default"})
        text = re.sub(r"^\{[^}]*\\move\([^}]*\}", "", text)       # \move из ключей — снова станут ключами
        sub.ass = {**{"layer": 0, "name": "", "marginl": 0, "marginr": 0, "marginv": 0, "effect": ""}, **meta}
        st = project.style_for(sub)
        from .project import anim_spec
        kin, in_ms, kout, _out_ms, _loop, _speed = anim_spec(st)
        if kin != "none" or kout != "none":         # у режима ASS свои три появления; остальные виды переходят в плавное
            kind = {"zoom_in": "pop", "slide_up": "slide"}.get(kin if kin != "none" else kout, "fade")
            sub.ass["anim"], sub.ass["anim_ms"] = kind, int(in_ms)
            text = re.sub(r"\\fad\(\d+,\d+\)", "", text).replace("{}", "")
        sub.text = text.replace("\\N", "\n")
        sub.keys = _plain_keys_to_ass(project, sub)
        sub.style = None
    project.subs_mode = "ass"


def _plain_keys_to_ass(project, sub: Sub) -> list:
    if not sub.keys:
        return []
    rx, ry = play_res(project)
    k = ry / 1080.0
    base = default_pos(project, sub)
    st = style_by_name(project, sub.ass.get("style", "Default"))
    size0 = float(st.get("fontsize", 56) or 56)
    out = []
    for key in sub.keys:
        nk = {"t": key["t"], "ease": key.get("ease", "linear")}
        if "offset_x" in key or "margin" in key:
            nk["pos"] = (round(rx / 2 + key.get("offset_x", 0) * k, 2), round(ry - key.get("margin", 60) * k, 2))
        if "size" in key:
            nk["fs"] = round(size0 * key["size"] / max(1.0, size0), 2)
        if "rotation" in key:
            nk["frz"] = -float(key["rotation"])
        if "opacity" in key:
            nk["opacity"] = float(key["opacity"])
        out.append(nk)
    if all("pos" not in k for k in out):
        return out
    for k in out:
        k.setdefault("pos", base)
    return out


LOSSY = [(r"\\t\(", "плавные изменения тегами \\t"), (r"\\clip|\\iclip", "обрезка \\clip"), (r"\\p[1-9]", "рисование фигур \\p"),
         (r"\\[kK][fo]?\d", "караоке \\k"), (r"\\fr[xy]", "3D-поворот \\frx/\\fry"), (r"\\fa[xy]", "скос \\fax/\\fay"),
         (r"\\org", "точка поворота \\org"), (r"\\(?:blur|be)\d", "размытие \\blur"), (r"\\fsc[xy]", "масштаб \\fscx/\\fscy"),
         (r"\\[1-4]a|\\alpha", "прозрачность частей"), (r"\\[24]c", "второй и четвёртый цвет")]


def lossy_features(project) -> list[str]:
    """Что пропадёт при переходе из ASS в обычный режим."""
    found = []
    texts = " ".join(event[2] for event in parse_script(build_script(project))["events"])
    for pattern, title in LOSSY:
        if re.search(pattern, texts) and title not in found:
            found.append(title)
    if len((project.ass or {}).get("styles") or []) > 1:
        found.append("несколько именованных стилей (каждая строка получит своё оформление)")
    if (project.ass or {}).get("comments"):
        found.append("закомментированные строки")
    return found


def to_plain(project) -> None:
    """ASS → обычный режим: строки переводятся через тот же разбор, что и при загрузке .ass (с потерей лишнего)."""
    from .ass import read_ass
    parsed = read_ass(build_script(project), project.width, project.height) or {"cues": [], "main": {}}
    cues = parsed["cues"]
    project.style = {**project.style, **parsed.get("main", {})}
    subs = project.subs
    by_start: dict[int, list] = {}
    for start, end, text, st, keys in cues:
        by_start.setdefault(start, []).append((text, st))
    for sub in subs:
        found = by_start.get(sub.start, [])
        text, st = found.pop(0) if found else (sub.text, {})
        own = {k: v for k, v in st.items() if project.style.get(k) != v}
        sub.text = text
        sub.style = {**project.style, **own} if own else None
        sub.ass = None
        sub.keys = []
    project.subs_mode = "plain"


def load_into(project, text: str, on_top: bool = False) -> int:
    """Загружает файл .ass в проект в режиме ASS: стили, строки, комментарии, вложенные шрифты. Возвращает число строк."""
    parsed = parse_script(text)
    if project.subs_mode != "ass" or not on_top or not project.ass:
        project.ass = {"info": parsed["info"], "styles": parsed["styles"], "comments": parsed["comments"],
                       "extra": parsed["extra"]}
    else:                                          # добавляем поверх: недостающие стили — к своим
        names = {s["name"] for s in project.ass["styles"]}
        project.ass["styles"] += [s for s in parsed["styles"] if s["name"] not in names]
        project.ass["comments"] += parsed["comments"]
    project.subs_mode = "ass"
    new = [Sub(start, end - start, text.replace("\\N", "\n").replace("\\n", "\n"), ass={**meta, "over": {}})
           for start, end, text, meta in parsed["events"]]
    for sub in new:                                   # \pos, \move, \t и простые теги начала строки — на панель
        absorb_tags(project, sub)
    layers: list[list[Sub]] = []
    for sub in sorted(new, key=lambda s: (s.ass.get("layer", 0), s.start)):
        layer = next((lay for lay in layers if lay[-1].end <= sub.start and lay[-1].ass.get("layer", 0) == sub.ass.get("layer", 0)), None)
        if layer is None:
            layer = []
            layers.append(layer)
        layer.append(sub)
    if not on_top:
        project.set_subs(layers[0] if layers else [])
        rest = layers[1:]
    else:
        rest = layers
    for layer in rest:
        project.add_track("subs").clips = layer
    return len(new)


def used_fonts(project) -> list[str]:
    """Шрифты, которые просит скрипт: из стилей и тегов \\fn."""
    names = {st.get("fontname", "").lstrip("@") for st in (project.ass or {}).get("styles", [])}
    for sub in project.subs:
        names |= {m.lstrip("@") for m in re.findall(r"\\fn([^\\}]+)", sub.text or "")}
    return sorted(n.strip() for n in names if n.strip())


# ---------- значения в момент времени и правка с панели / мышью ----------
def value_at(project, sub: Sub, rel: int, prop: str):
    """Значение свойства в момент rel (мс от начала строки) с учётом ключей и их плавности."""
    keys, _moving = key_values(project, sub)
    if prop == "org" and not has_org(sub):              # \org не задан — центр поворота едет вместе с \pos
        return value_at(project, sub, rel, "pos")
    if not keys or prop not in keys[0]:
        return base_value(project, sub, prop)
    if rel <= keys[0]["t"]:
        return keys[0][prop]
    for a, b in zip(keys, keys[1:]):
        if rel < b["t"]:
            k = (rel - a["t"]) / max(1, b["t"] - a["t"])
            return mix(a[prop], b[prop], ease(k, a.get("ease", "linear")), PROPS[prop])
    return keys[-1][prop]


def set_value(project, sub: Sub, rel: int, prop: str, value) -> None:
    """Значение с панели или мышью. Есть ключи — ставится (или правится) ключ в этом месте; нет — значение строки."""
    if sub.ass is None:
        return
    if PROPS[prop] == "pos":
        value = (round(float(value[0]), 2), round(float(value[1]), 2))
    if not sub.keys:
        sub.ass.setdefault("over", {})[prop] = value
        return
    rel = max(0, min(sub.duration, int(rel)))
    key = next((k for k in sub.keys if abs(k["t"] - rel) <= 1), None)
    from . import project as _project
    if key is None and not _project.RECORD:      # запись выключена: новый ключ не ставим
        if prop not in {pp for k in sub.keys for pp in k}:
            sub.ass.setdefault("over", {})[prop] = value         # свойство не анимировано — меняется у всей строки
            return
        was = value_at(project, sub, rel, prop)
        for k in sub.keys:                       # анимировано — сдвигается всё движение на ту же величину
            if isinstance(value, (tuple, list)) and isinstance(k.get(prop), (tuple, list)):
                k[prop] = tuple(round(float(a) + float(n) - float(w), 2) for a, n, w in zip(k[prop], value, was))
            elif isinstance(value, (int, float)) and isinstance(k.get(prop), (int, float)) and isinstance(was, (int, float)):
                k[prop] = type(k[prop])(k[prop] + value - was) if isinstance(k[prop], int) else round(k[prop] + value - was, 3)
            else:
                k[prop] = value
        return
    if key is None:
        _keys, moving = key_values(project, sub)
        key = {"t": rel, "ease": segment_ease(sub, rel)}
        for p in set(moving) | {pp for k in sub.keys for pp in k if pp in PROPS}:
            key[p] = value_at(project, sub, rel, p)
        sub.keys.append(key)
        sub.keys.sort(key=lambda k: k["t"])
    if prop not in {pp for k in sub.keys for pp in k}:        # свойство раньше не анимировалось — у всех ключей база
        base = base_value(project, sub, prop)
        for k in sub.keys:                                   # центр поворота до сих пор ехал вместе с \pos
            k[prop] = value_at(project, sub, k["t"], "pos") if prop == "org" else base
    key[prop] = value


def segment_ease(sub: Sub, rel: int) -> str:
    before = [k for k in sub.keys if k["t"] <= rel]
    return before[-1].get("ease", "linear") if before else "linear"


def add_key(project, sub: Sub, rel: int) -> None:
    """Ключ на этом кадре: запоминает текущие значения всего, что уже анимируется (или положение, если ничего)."""
    if sub.ass is None:
        return
    rel = max(0, min(sub.duration, int(rel)))
    if any(abs(k["t"] - rel) <= 1 for k in sub.keys):
        return
    props = {p for k in sub.keys for p in k if p in PROPS} or {"pos"}
    key = {"t": rel, "ease": segment_ease(sub, rel)}
    for p in props:
        key[p] = value_at(project, sub, rel, p)
    sub.keys.append(key)
    sub.keys.sort(key=lambda k: k["t"])
    if len(sub.keys) == 1:                                   # первый ключ: значения строки переходят в ключ
        for p in props:
            sub.ass.get("over", {}).pop(p, None)


def plain_text(text: str) -> str:
    return _plain_text(text or "")


@functools.lru_cache(maxsize=8192)
def _plain_text(text: str) -> str:
    # текст строки ASS без тегов: его спрашивают на каждой перерисовке таймлайна и списка — запоминаем
    if re.search(r"\\p[1-9]", text or ""):                 # векторный рисунок: в списке — пометка, а не координаты
        return "▲ рисунок (\\p)"
    return re.sub(r"\{[^}]*\}", "", text or "").replace("\\N", "\n").replace("\\n", "\n").replace("\\h", " ")


# ---------- обратно: теги начала строки → значения панели и ключи ----------
_TAG_NAMES = sorted(["xbord", "ybord", "xshad", "yshad", "fscx", "fscy", "fsp", "frx", "fry", "frz", "fax", "fay", "bord",
                     "shad", "blur", "alpha", "move", "pos", "org", "fade", "fad", "clip", "iclip", "an", "a", "fn", "fs",
                     "fe", "fr", "be", "1c", "2c", "3c", "4c", "1a", "2a", "3a", "4a", "c", "b", "i", "u", "s", "q", "r",
                     "t", "pbo", "p", "kf", "ko", "k", "K"], key=len, reverse=True)
_NUM_TAGS = {"fs": "fs", "fscx": "fscx", "fscy": "fscy", "fsp": "fsp", "frz": "frz", "fr": "frz", "frx": "frx", "fry": "fry",
             "fax": "fax", "fay": "fay", "bord": "bord", "shad": "shad", "blur": "blur", "be": "be"}
_COLOR_TAGS = {"c": "1c", "1c": "1c", "3c": "3c", "4c": "4c"}


def _tokens(block: str) -> list[tuple[str, str, str]]:
    """Теги блока {…}: (имя, аргумент, как записан). Скобки внутри \\t и \\clip учитываются."""
    out, i, n = [], 0, len(block)
    while i < n:
        j = block.find("\\", i)
        if j < 0:
            if block[i:].strip():
                out.append(("?", "", block[i:]))
            break
        if j > i and block[i:j].strip():
            out.append(("?", "", block[i:j]))
        name = next((nm for nm in _TAG_NAMES if block.startswith(nm, j + 1)), "")
        k = j + 1 + len(name)
        if not name:
            end = block.find("\\", j + 1)
            end = n if end < 0 else end
            out.append(("?", "", block[j:end]))
            i = end
            continue
        if k < n and block[k] == "(":
            depth, m = 0, k
            while m < n:
                if block[m] == "(":
                    depth += 1
                elif block[m] == ")":
                    depth -= 1
                    if depth == 0:
                        break
                m += 1
            arg, end = block[k + 1:m], min(n, m + 1)
        else:
            end = block.find("\\", k)
            end = n if end < 0 else end
            arg = block[k:end]
        out.append((name, arg, block[j:end]))
        i = end
    return out


def _prop_of(name: str, arg: str):
    """Тег → (свойство панели, значение) или None, если ключами это не задаётся."""
    from .richtext import ass_color
    arg = arg.strip()
    if name in _NUM_TAGS:
        try:
            return _NUM_TAGS[name], float(arg)
        except ValueError:
            return None
    if name in _COLOR_TAGS:
        color = ass_color(arg) if arg else None
        return (_COLOR_TAGS[name], color) if color else None
    if name == "alpha":
        m = re.fullmatch(r"&?[Hh]?([0-9A-Fa-f]{1,2})&?", arg)
        return ("opacity", (255 - int(m.group(1), 16)) / 2.55) if m else None
    return None


def absorb_tags(project, sub: Sub) -> bool:
    """Теги начала строки, которые панель умеет показывать и анимировать, переходят в значения строки и ключи:
    \\pos, \\move, \\fad, простые \\fs, \\frz, \\fscx, цвета… и \\t с ускорением 1 или 3 (как «Ровно» и «Разгон»).
    Если что-то перевести без изменения вида нельзя — строка остаётся как была. True — что-то перенесено."""
    text = sub.text or ""
    head_m = re.match(r"(?:\{[^}]*\})+", text)
    if not head_m or sub.ass is None:
        return False
    blocks = re.findall(r"\{([^}]*)\}", head_m.group(0))
    dur = sub.duration
    static: dict = {}
    transforms: list[tuple[int, int, float, str, object]] = []    # (t1, t2, ускорение, свойство, конечное значение)
    move = None
    fade = None
    kept_blocks: list[list[str]] = []
    animated: set[str] = set()
    for block in blocks:
        kept: list[str] = []
        for name, arg, raw in _tokens(block):
            prop = _prop_of(name, arg)
            if prop is not None:
                if prop[0] in animated:                 # статичный тег после \t того же свойства — так не переносим
                    return False
                static[prop[0]] = prop[1]
                continue
            if name == "pos":
                try:
                    x, y = (float(v) for v in arg.split(",")[:2])
                except ValueError:
                    kept.append(raw)
                    continue
                if move is not None:
                    return False
                static["pos"] = (x, y)
                continue
            if name == "move":
                try:
                    vals = [float(v) for v in arg.split(",")]
                except ValueError:
                    return False
                if len(vals) not in (4, 6) or "pos" in static or move is not None:
                    return False
                t1, t2 = (int(vals[4]), int(vals[5])) if len(vals) == 6 else (0, dur)
                if t2 < t1 or (len(vals) == 6 and t1 == t2 == 0):
                    t1, t2 = 0, dur
                move = (max(0, t1), min(dur, t2), (vals[0], vals[1]), (vals[2], vals[3]))
                continue
            if name == "fad":
                try:
                    a, b = (int(float(v)) for v in arg.split(",")[:2])
                except ValueError:
                    kept.append(raw)
                    continue
                if a == b and fade is None and 40 <= a and 2 * a <= dur:     # пресет «Плавно» делает ровно так
                    fade = a
                    continue
                kept.append(raw)
                continue
            if name == "t":
                params, _, inner = arg.partition("\\")
                inner = "\\" + inner
                nums = [p.strip() for p in params.split(",") if p.strip()]
                try:
                    nums = [float(v) for v in nums]
                except ValueError:
                    return False
                if len(nums) == 0:
                    t1, t2, accel = 0, dur, 1.0
                elif len(nums) == 1:
                    t1, t2, accel = 0, dur, nums[0]
                elif len(nums) == 2:
                    t1, t2, accel = int(nums[0]), int(nums[1]), 1.0
                else:
                    t1, t2, accel = int(nums[0]), int(nums[1]), nums[2]
                if accel not in (1.0, 3.0) or t2 <= t1:
                    return False
                for tname, targ, _traw in _tokens(inner):
                    prop = _prop_of(tname, targ)
                    if prop is None:
                        return False
                    transforms.append((max(0, t1), min(dur, t2), accel, prop[0], prop[1]))
                    animated.add(prop[0])
                continue
            kept.append(raw)
        kept_blocks.append(kept)
    if not (static or transforms or move or fade is not None):
        return False
    # значения свойств во времени — так же, как считает libass
    def timeline(prop: str):
        start = static.get(prop, base_value(project, sub, prop))
        steps = sorted((t for t in transforms if t[3] == prop), key=lambda t: t[0])
        for a, b in zip(steps, steps[1:]):
            if b[0] < a[1]:
                raise ValueError("перекрываются")
        return start, steps

    def value_of(prop: str, t: float):
        if prop == "pos" and move is not None:
            t1, t2, p0, p1 = move
            k = 0.0 if t <= t1 else 1.0 if t >= t2 else (t - t1) / (t2 - t1)
            return mix(p0, p1, k, "pos")
        start, steps = timeline(prop)
        cur = start
        for t1, t2, accel, _p, v1 in steps:
            if t <= t1:
                return cur
            if t < t2:
                return mix(cur, v1, ((t - t1) / (t2 - t1)) ** accel, PROPS[prop])
            cur = v1
        return cur

    try:
        for prop in animated:
            timeline(prop)
    except ValueError:
        return False
    times = sorted({t for tr in transforms for t in tr[:2]} | ({move[0], move[1]} if move else set()))
    segments = []
    for a, b in zip(times, times[1:]):
        active = [tr for tr in transforms if tr[0] <= a and tr[1] >= b]
        moving = bool(move and move[0] <= a and move[1] >= b and move[2] != move[3])
        if any(tr[2] == 3.0 for tr in active):           # «Разгон» точно переносится, только если отрезок целиком его
            if moving or any(tr[2] != 3.0 or tr[0] != a or tr[1] != b for tr in active):
                return False
            segments.append("in")
        else:
            segments.append("linear")
    over = sub.ass.setdefault("over", {})
    keyed = set(animated) | ({"pos"} if move else set())
    for prop, value in static.items():
        if prop not in keyed:
            over[prop] = value
    if keyed:
        keys = []
        for i, t in enumerate(times):
            key = {"t": int(t), "ease": segments[i] if i < len(segments) else "linear"}
            for prop in keyed:
                v = value_of(prop, t)
                key[prop] = (round(v[0], 3), round(v[1], 3)) if PROPS[prop] == "pos" else (round(v, 4) if isinstance(v, float) else v)
            keys.append(key)
        sub.keys = keys
    if fade is not None:
        sub.ass["anim"], sub.ass["anim_ms"] = "fade", fade
    head = "".join("{" + "".join(k) + "}" for k in kept_blocks if k)
    sub.text = head + text[head_m.end():]
    return True
