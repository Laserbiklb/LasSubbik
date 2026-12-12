"""Субтитры в формате ASS (Advanced SubStation Alpha) — как у плееров на libass: с оформлением.

Импорт переводит стили файла и теги в начале реплик (шрифт, размер, цвета, обводка, тень, плашка, положение,
поворот, плавное появление, движение \\move) в наши стили. Экспорт делает обратное, чтобы субтитры можно было
отдать отдельным файлом, а в плеере они выглядели почти как у нас.

Размеры у нас заданы для кадра высотой 1080 (см. subtitles.REF_HEIGHT), а в ASS — в координатах PlayResX×PlayResY.
Размер шрифта в ASS — это высота строки (подъём + спуск букв), у нас — кегль; переводим по метрикам шрифта.
"""
from __future__ import annotations

import re

from . import richtext
from .project import DEFAULT_STYLE, Sub

REF = 1080.0
_TIME = re.compile(r"(\d+):(\d{1,2}):(\d{1,2})[.,](\d{1,3})")
_BLOCK = re.compile(r"\{([^}]*)\}")
_TAG = re.compile(r"\\(1c|2c|3c|4c|1a|2a|3a|4a|alpha|an|bord|shad|fsp|fscx|fscy|fs|fn|frz|fr|fad|move|pos|b|i|c|p|k[fo]?|K|q|s|u)"
                  r"(\([^)]*\)|[^\\]*)")


def _ms(text: str) -> int | None:
    m = _TIME.fullmatch(text.strip())
    if not m:
        return None
    h, mi, s, frac = m.groups()
    return (int(h) * 3600 + int(mi) * 60 + int(s)) * 1000 + int(frac.ljust(3, "0")[:3])


def _color(value: str) -> tuple[str, int] | None:
    """&HAABBGGRR (или &HBBGGRR) → ("#rrggbb", непрозрачность 0…100)."""
    v = value.strip().strip("&").lstrip("Hh").rstrip("&")
    try:
        n = int(v, 16) if v else 0
    except ValueError:
        try:
            n = int(value) & 0xFFFFFFFF        # бывает и десятичное число
        except ValueError:
            return None
    a, b, g, r = (n >> 24) & 255, (n >> 16) & 255, (n >> 8) & 255, n & 255
    return f"#{r:02x}{g:02x}{b:02x}", round((255 - a) * 100 / 255)


def _with_alpha(color: str, opacity: int) -> str:
    return color if opacity >= 100 else f"{color}{round(max(0, opacity) * 255 / 100):02x}"


def _alpha(value: str) -> int | None:
    v = value.strip().strip("&").lstrip("Hh").rstrip("&")
    try:
        return round((255 - (int(v, 16) & 255)) * 100 / 255)
    except ValueError:
        return None


def _ass_color(color: str, opacity: int = 100) -> str:
    c = color.lstrip("#")
    r, g, b = int(c[0:2], 16), int(c[2:4], 16), int(c[4:6], 16)
    own = int(c[6:8], 16) / 255 if len(c) >= 8 else 1.0      # у цвета своя прозрачность (#rrggbbaa)
    a = 255 - round(max(0, min(100, opacity)) * 255 / 100 * own)
    return f"&H{a:02X}{b:02X}{g:02X}{r:02X}"


def _size_ratio(font: str, bold: bool) -> float:
    """Во сколько раз кегль меньше высоты строки у этого шрифта (у Arial ≈ 0,87)."""
    try:
        from PySide6.QtGui import QFont, QFontMetricsF
        f = QFont(font)
        f.setPixelSize(100)
        f.setBold(bold)
        fm = QFontMetricsF(f)
        return max(0.5, min(1.2, 100.0 / max(1.0, fm.ascent() + fm.descent())))
    except Exception:  # noqa: BLE001
        return 0.87


def _sections(text: str) -> dict[str, list[str]]:
    out: dict[str, list[str]] = {}
    name = ""
    for line in text.replace("\r", "").split("\n"):
        line = line.strip()
        if line.startswith("[") and line.endswith("]"):
            name = line[1:-1].strip().lower()
            out.setdefault(name, [])
        elif line and not line.startswith(";"):
            out.setdefault(name, []).append(line)
    return out


def _rows(lines: list[str], kinds: tuple[str, ...]) -> list[tuple[str, dict]]:
    fields: list[str] = []
    rows = []
    for line in lines:
        key, _, rest = line.partition(":")
        key = key.strip().lower()
        if key == "format":
            fields = [f.strip().lower() for f in rest.split(",")]
        elif key in kinds and fields:
            parts = rest.split(",", len(fields) - 1)
            if len(parts) == len(fields):
                rows.append((key, dict(zip(fields, (p.strip() for p in parts)))))
    return rows


def _num(row: dict, key: str, default: float = 0.0) -> float:
    try:
        return float(row.get(key, default))
    except ValueError:
        return default


def read_ass(text: str, width: int, height: int) -> dict | None:
    """Разбирает файл. Возвращает {"cues": [(начало, конец, текст, стиль, ключи)], "main": стиль самого частого
    оформления, "styled": есть ли в файле своё оформление} или None, если это не ASS."""
    sec = _sections(text)
    events = next((v for k, v in sec.items() if k == "events"), None)
    if events is None:
        return None
    info = {}
    for line in sec.get("script info", []):
        k, _, v = line.partition(":")
        info[k.strip().lower()] = v.strip()
    try:
        res_y = float(info.get("playresy") or 0)
        res_x = float(info.get("playresx") or 0)
    except ValueError:
        res_x = res_y = 0.0
    if not res_y and not res_x:
        res_x, res_y = 384.0, 288.0                  # так считают плееры, если в файле размеров нет
    elif not res_y:
        res_y = res_x * 3 / 4 if res_x == 1280 else res_x * height / max(1, width)
    elif not res_x:
        res_x = res_y * 4 / 3 if res_y == 1024 else res_y * width / max(1, height)
    ref_w = REF * width / max(1, height)
    sx, sy = ref_w / res_x, REF / res_y

    styles: dict[str, dict] = {}
    style_rows = []
    for k, v in sec.items():
        if "styles" in k:
            style_rows += _rows(v, ("style",))
    for _kind, row in style_rows:
        styles[row.get("name", "Default").strip().lower()] = _style_from_row(row, sx, sy)
    default = styles.get("default") or (next(iter(styles.values())) if styles else _style_from_row({}, sx, sy))

    cues = []
    used: dict[str, int] = {}
    for _kind, row in _rows(events, ("dialogue",)):
        start, end = _ms(row.get("start", "")), _ms(row.get("end", ""))
        if start is None or end is None or end <= start:
            continue
        name = row.get("style", "Default").strip().lower().lstrip("*")
        base = dict(styles.get(name, default))
        body = row.get("text", "")
        if re.search(r"\\p[1-9]", " ".join(_BLOCK.findall(body))):     # векторный рисунок, а не текст
            continue
        # теги в начале — оформление всей строки; теги посреди — оформление отдельных слов (курсив, цвет…)
        lead, rest, parts = richtext.ass_parts(body)
        style, keys = _apply_tags(base, lead + " " + rest, sx, sy)
        text = _inline(parts, style)
        if not text:
            continue
        margins = [_num(row, k) for k in ("marginl", "marginr", "marginv")]
        style = _place(style, richtext.plain(text), margins, sx, sy, ref_w, keys)
        used[name] = used.get(name, 0) + 1
        cues.append((start, end, text, style, keys))
    if not cues:
        return {"cues": [], "main": default, "styled": bool(styles)}
    main_name = max(used, key=used.get)
    main = next((c[3] for c in cues if (c[3].get("_style_name") == main_name)), cues[0][3])
    main = {k: v for k, v in main.items() if not k.startswith("_")}
    clean = [(s, e, t, {k: v for k, v in st.items() if not k.startswith("_")}, keys) for s, e, t, st, keys in cues]
    return {"cues": clean, "main": main, "styled": bool(styles)}


def _style_from_row(row: dict, sx: float, sy: float) -> dict:
    st = dict(DEFAULT_STYLE)
    st["_style_name"] = row.get("name", "Default").strip().lower()
    st["font"] = row.get("fontname", "Arial").strip().lstrip("@") or "Arial"
    b = _num(row, "bold")
    st["bold"] = b < 0 or b == 1 or b >= 600         # -1 — жирный (так пишет большинство программ), бывает и толщина
    st["italic"] = _num(row, "italic") != 0
    st["_ass_size"] = _num(row, "fontsize", 20) * sy
    for key, target in (("primarycolour", "color"), ("outlinecolour", "outline_color"), ("backcolour", "shadow_color")):
        parsed = _color(row.get(key, ""))
        if parsed:
            # прозрачность ASS у каждого цвета своя — так же и у нас (#rrggbbaa)
            st[target] = _with_alpha(parsed[0], parsed[1])
            if key == "outlinecolour":
                st["_outline_alpha"] = parsed[1]
    st["letter_spacing"] = round(_num(row, "spacing") * sx, 1)
    st["scale_x"] = int(round(_num(row, "scalex", 100) or 100))
    st["scale_y"] = int(round(_num(row, "scaley", 100) or 100))
    st["rotation"] = int(round(-_num(row, "angle")))
    outline, shadow = _num(row, "outline", 2) * sy, _num(row, "shadow", 2) * sy
    if int(_num(row, "borderstyle", 1)) == 3:     # непрозрачная плашка под текстом
        st.update(box=True, box_color=st["outline_color"][:7], box_opacity=st.pop("_outline_alpha", 100),
                  box_pad=max(4, int(round(outline * 2 + 6))), outline_on=False, shadow=False)
    else:
        st.update(box=False, outline_on=outline > 0, outline=max(0, int(round(outline))),
                  shadow=shadow > 0, shadow_offset=max(0, int(round(shadow))))
    st["_an"] = int(_num(row, "alignment", 2)) or 2
    st["_margins"] = [_num(row, k) for k in ("marginl", "marginr", "marginv")]
    return st


def _inline(parts: list, style: dict) -> str:
    """Куски реплики с тегами посреди строки → текст с разметкой. Если весь текст курсивный (жирный, одного цвета) —
    это уходит в стиль строки; если только часть — эта часть размечается, а стиль строки остаётся обычным."""
    clean = []
    for chunk, ov in parts:
        piece = chunk.replace("\\N", "\n").replace("\\n", "\n").replace("\\h", " ")
        if piece:
            clean.append((piece, ov))
    base = {"i": bool(style.get("italic")), "b": bool(style.get("bold")), "u": False, "s": False}
    base_color = str(style.get("color", "#ffffff"))[:7].lower()
    absolute = [(c, {**{k: ov.get(k, base[k]) for k in base}, "color": ov.get("color", base_color)}) for c, ov in clean]
    visible = [f for c, f in absolute if c.strip()]
    if not visible:
        return ""
    for key, style_key in (("i", "italic"), ("b", "bold")):
        values = {f[key] for f in visible}
        style[style_key] = values.pop() if len(values) == 1 else False
        base[key] = style[style_key]
    colors = {f["color"] for f in visible}
    if len(colors) == 1 and colors != {base_color}:      # вся строка другого цвета — это цвет строки
        style["color"] = colors.pop() + str(style.get("color", "#ffffff"))[7:9]
        base_color = style["color"][:7]
    pieces = []
    for chunk, f in absolute:
        fmt = {k: True for k in ("i", "b", "u", "s") if f[k] and not base[k]}
        if f["color"] != base_color:
            fmt["color"] = f["color"]
        pieces.append((chunk, fmt))
    lines = [line.strip() for line in richtext.build(pieces).split("\n")]
    return richtext.normalize("\n".join(line for line in lines if richtext.plain(line).strip()))


def _apply_tags(style: dict, tags: str, sx: float, sy: float) -> tuple[dict, list]:
    """Теги переопределения из начала (и середины) реплики. Берётся первое значение каждого тега —
    оформление половины строки другим цветом мы не поддерживаем, оно станет общим."""
    st = dict(style)
    seen = set()
    keys: list = []
    for name, value in _TAG.findall(tags):
        if name in seen and name not in ("k", "kf", "ko", "K"):
            continue
        seen.add(name)
        v = value.strip()
        arg = v[1:-1] if v.startswith("(") else v
        try:
            if name == "b" and v:
                st["bold"] = v != "0" and (int(v) == 1 or int(v) >= 600)
            elif name == "i" and v:
                st["italic"] = v != "0"
            elif name == "fs" and v:
                st["_ass_size"] = float(v) * sy
            elif name == "fn" and v:
                st["font"] = v
            elif name in ("c", "1c") and v:
                st["color"] = (_color(v) or (st["color"], 0))[0] + st["color"][7:9]
            elif name == "3c" and v:
                st["outline_color"] = (_color(v) or (st["outline_color"], 0))[0]
                if st.get("box"):
                    st["box_color"] = st["outline_color"]
            elif name == "4c" and v:
                st["shadow_color"] = (_color(v) or (st["shadow_color"], 0))[0]
            elif name in ("alpha", "1a") and v:
                a = _alpha(v)
                if a is not None:
                    st["color"] = _with_alpha(st["color"][:7], a)
            elif name == "bord" and v:
                w = float(v) * sy
                st["outline_on"], st["outline"] = w > 0, int(round(w))
            elif name == "shad" and v:
                d = float(v) * sy
                st["shadow"], st["shadow_offset"] = d > 0, int(round(d))
            elif name == "fsp" and v:
                st["letter_spacing"] = round(float(v) * sx, 1)
            elif name in ("frz", "fr") and v:
                st["rotation"] = int(round(-float(v)))
            elif name == "an" and v:
                st["_an"] = int(v)
            elif name == "pos":
                x, y = (float(t) for t in arg.split(",")[:2])
                st["_pos"] = (x * sx, y * sy)
            elif name == "move":
                parts = [float(t) for t in arg.split(",")]
                st["_pos"] = (parts[0] * sx, parts[1] * sy)
                st["_move"] = (parts[2] * sx, parts[3] * sy, parts[4] if len(parts) >= 6 else None,
                               parts[5] if len(parts) >= 6 else None)
            elif name == "fad":
                a, b = (float(t) for t in arg.split(",")[:2])
                st["anim"], st["anim_ms"] = "fade", int(max(40, min(2000, (a + b) / 2)))
        except (ValueError, TypeError):
            continue
    return st, keys


def _place(st: dict, text: str, margins: list[float], sx: float, sy: float, ref_w: float, keys: list) -> dict:
    """Размер шрифта и положение: из выравнивания ASS (цифра как на цифровой клавиатуре), полей и \\pos —
    в наши «отступ снизу» и «сдвиг от центра»."""
    from PySide6.QtGui import QFontMetricsF
    from .subtitles import MAX_WIDTH, make_font, wrap_text
    st["size"] = max(8, int(round(st.pop("_ass_size", 20 * sy) * _size_ratio(st["font"], st["bold"]))))
    font = make_font(st, 1.0)
    fm = QFontMetricsF(font)
    lines = wrap_text(text, fm, ref_w * MAX_WIDTH)
    text_w = max((fm.horizontalAdvance(line) for line in lines), default=0.0)
    line_h = fm.lineSpacing() * max(10, st.get("line_spacing", 100)) / 100.0
    block_h = line_h * (max(1, len(lines)) - 1) + fm.lineSpacing()
    an = st.pop("_an", 2)
    col, row = (an - 1) % 3, (an - 1) // 3             # col: 0 слева, 1 по центру, 2 справа; row: 0 низ, 1 середина, 2 верх
    ml, mr, mv = [m if m else d for m, d in zip(margins, st.pop("_margins", [10, 10, 10]))]
    pos = st.pop("_pos", None)

    def place(x: float | None, y: float | None) -> tuple[int, int]:
        if x is None:                                  # по полям
            if col == 0:
                cx = ml * sx + text_w / 2
            elif col == 2:
                cx = ref_w - mr * sx - text_w / 2
            else:
                cx = (ml * sx + ref_w - mr * sx) / 2
        else:
            cx = x + (text_w / 2 if col == 0 else -text_w / 2 if col == 2 else 0)
        if y is None:
            margin = mv * sy if row == 0 else (REF - block_h) / 2 if row == 1 else REF - mv * sy - block_h
        else:
            margin = REF - y if row == 0 else REF - y - block_h / 2 if row == 1 else REF - y - block_h
        return int(round(cx - ref_w / 2)), int(round(margin))

    st["offset_x"], st["margin"] = place(*(pos if pos else (None, None)))
    move = st.pop("_move", None)
    if move:                                           # \move — два ключевых кадра движения
        x2, y2, t1, t2 = move
        ox, mg = place(x2, y2)
        keys += [{"t": int(t1 or 0), "offset_x": st["offset_x"], "margin": st["margin"]},
                 {"t": int(t2) if t2 else -1, "offset_x": ox, "margin": mg}]
    st.pop("_outline_alpha", None)
    return st


# ---------- экспорт ----------

STYLE_FIELDS = ("Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, "
                "Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, "
                "MarginL, MarginR, MarginV, Encoding")


def _stamp(ms: int) -> str:
    cs = max(0, int(round(ms / 10)))
    s, cs = divmod(cs, 100)
    m, s = divmod(s, 60)
    h, m = divmod(m, 60)
    return f"{h}:{m:02d}:{s:02d}.{cs:02d}"


def _style_line(name: str, st: dict, ref_w: float) -> str:
    size = st["size"] / _size_ratio(st["font"], st["bold"])
    opacity = st.get("opacity", 100)
    side = ref_w * (1 - 0.86) / 2                      # поля по бокам — как ширина строки у нас
    shift = st.get("offset_x", 0)
    ml, mr = side + max(0, 2 * shift), side + max(0, -2 * shift)
    if st.get("box"):
        border, outline_color = 3, _ass_color(st["box_color"], st.get("box_opacity", 60))
        outline, shadow = max(1, st.get("box_pad", 20) / 2), 0
    else:
        border, outline_color = 1, _ass_color(st["outline_color"], opacity)
        outline = st.get("outline", 0) if st.get("outline_on", True) else 0
        shadow = st.get("shadow_offset", 0) if st.get("shadow") else 0
    return ("Style: " + ",".join(str(v) for v in (
        name, st["font"], round(size), _ass_color(st["color"], opacity), _ass_color(st["color"], opacity), outline_color,
        _ass_color(st.get("shadow_color", "#000000"), round(opacity * (1 if len(st.get("shadow_color", "")) > 7 else 0.75))),
        -1 if st["bold"] else 0,
        -1 if st["italic"] else 0, 0, 0, round(st.get("scale_x", 100)), round(st.get("scale_y", 100)),
        round(st.get("letter_spacing", 0), 1), -st.get("rotation", 0),
        border, round(outline, 1), round(shadow, 1), 2, round(ml), round(mr), round(st.get("margin", 60)), 1)))


def write_ass(subs: list[Sub], style_for, width: int, height: int) -> str:
    """Текст файла .ass: общий стиль проекта — «Default», свои стили строк — отдельными стилями."""
    ref_w = REF * width / max(1, height)
    names: dict[tuple, str] = {}
    lines_style, events = [], []
    for sub in sorted(subs, key=lambda s: s.start):
        st = style_for(sub)
        sig = tuple(sorted((k, str(v)) for k, v in st.items() if not k.startswith("_")))
        if sig not in names:
            names[sig] = "Default" if not names else f"Style{len(names)}"
            lines_style.append(_style_line(names[sig], st, ref_w))
        tags = ""
        from .project import anim_spec, anim_times
        kin, _a, kout, _b, _loop, _speed = anim_spec(st)
        if kin != "none" or kout != "none":         # в файле ASS любая анимация ввода и вывода — плавное появление
            in_ms, out_ms = anim_times(st, sub.duration)
            tags += f"\\fad({in_ms if kin != 'none' else 0},{out_ms if kout != 'none' else 0})"
        if sub.keys and len(sub.keys) >= 2:            # движение по ключам — двумя крайними точками (\move)
            a, b = sub.keys[0], sub.keys[-1]

            def point(key: dict) -> tuple[int, int]:
                return (round(ref_w / 2 + key.get("offset_x", st.get("offset_x", 0))),
                        round(REF - key.get("margin", st.get("margin", 60))))
            (x1, y1), (x2, y2) = point(a), point(b)
            tags += f"\\an2\\move({x1},{y1},{x2},{y2},{int(a['t'])},{int(b['t'])})"
        text = richtext.to_ass(sub.text, st)        # курсив, жирный и цвет части строки — тегами посреди строки
        events.append(f"Dialogue: 0,{_stamp(sub.start)},{_stamp(sub.end)},{names[sig]},,0,0,0,,"
                      + (f"{{{tags}}}" if tags else "") + text)
    return "\n".join([
        "[Script Info]", "; Сделано в LasSubbik", "ScriptType: v4.00+", f"PlayResX: {round(ref_w)}", f"PlayResY: {int(REF)}",
        "WrapStyle: 0", "ScaledBorderAndShadow: yes", "YCbCr Matrix: TV.709", "",
        "[V4+ Styles]", f"Format: {STYLE_FIELDS}", *lines_style, "",
        "[Events]", "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text", *events, ""])
