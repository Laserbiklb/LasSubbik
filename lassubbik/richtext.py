"""Оформление части строки: курсив, жирный, подчёркнутый, зачёркнутый, цвет, шрифт, размер и маркер отдельных слов.

Текст реплики хранится с простой разметкой, как в .srt:
<i>…</i>, <b>…</b>, <u>…</u>, <s>…</s>, <font color="#rrggbb" face="Шрифт" size="150%" bg="#ffff00">…</font>.
face — свой шрифт слов, size — их размер в процентах от размера строки, bg — цвет маркера за словами.
Строка без разметки — обычный текст, и всё работает как раньше. Остальные «<» в тексте — просто буквы.
"""
from __future__ import annotations

import functools
import html
import re

from PySide6.QtGui import QColor

FLAGS = ("b", "i", "u", "s")          # порядок тегов при записи
_TAG = re.compile(r"<(/?)(i|b|u|s|font)((?:\s+[a-z-]+\s*=\s*(?:\"[^\"]*\"|'[^']*'|[^\s>]+))*)\s*/?>", re.IGNORECASE)
_ATTR = re.compile(r"([a-z-]+)\s*=\s*(?:\"([^\"]*)\"|'([^']*)'|([^\s>]+))", re.IGNORECASE)
SIZE_MIN, SIZE_MAX = 30, 300                 # размер слов — в процентах от размера строки


def font_attrs(raw: str) -> dict:
    """Что задаёт тег <font …>: color, face, size (проценты), bg (маркер)."""
    out: dict = {}
    for m in _ATTR.finditer(raw or ""):
        name, value = m.group(1).lower(), next((g for g in m.groups()[1:] if g is not None), "").strip()
        if name in ("color", "bg"):
            c = color_hex(value)
            if c:
                out[name] = c
        elif name == "face" and value:
            out["face"] = value
        elif name == "size":
            try:
                pct = int(round(float(value.rstrip("%").strip())))
            except ValueError:
                continue
            if value.endswith("%") and pct != 100:          # размер html 1–7 из чужих .srt не берём: смысл другой
                out["size"] = max(SIZE_MIN, min(SIZE_MAX, pct))
    return out


def _font_tag(fmt: dict) -> str:
    attrs = []
    if fmt.get("color"):
        attrs.append(f'color="{fmt["color"]}"')
    if fmt.get("face"):
        attrs.append('face="' + str(fmt["face"]).replace('"', "") + '"')
    if fmt.get("size"):
        attrs.append(f'size="{int(fmt["size"])}%"')
    if fmt.get("bg"):
        attrs.append(f'bg="{fmt["bg"]}"')
    return f"<font {' '.join(attrs)}>" if attrs else ""


def _wrap(chunk: str, fmt: dict) -> str:
    font = _font_tag(fmt)
    open_tags = ([font] if font else []) + [f"<{k}>" for k in FLAGS if fmt.get(k)]
    close_tags = [f"</{k}>" for k in reversed(FLAGS) if fmt.get(k)] + (["</font>"] if font else [])
    return "".join(open_tags) + chunk + "".join(close_tags)


def color_hex(value: str) -> str | None:
    """Цвет из разметки (#rgb, #rrggbb, #rrggbbaa или имя вроде red) — в вид #rrggbb[aa]."""
    value = (value or "").strip()
    if re.fullmatch(r"#[0-9a-fA-F]{8}", value):
        return value.lower()
    c = QColor(value)
    if not c.isValid() and re.fullmatch(r"[0-9a-fA-F]{6}", value):
        c = QColor("#" + value)
    return c.name().lower() if c.isValid() else None


def runs(text: str) -> list[tuple[str, dict]]:
    """Текст кусками одинакового оформления: [(текст, {"i": True, "color": "#ff0000", …})]."""
    out: list[tuple[str, dict]] = []
    stack: list[tuple[str, dict | None]] = []
    pos = 0

    def current() -> dict:
        fmt: dict = {}
        for name, value in stack:
            if name == "font":
                fmt.update(value or {})
            else:
                fmt[name] = True
        return fmt

    def push_text(chunk: str) -> None:
        if not chunk:
            return
        fmt = current()
        if out and out[-1][1] == fmt:
            out[-1] = (out[-1][0] + chunk, fmt)
        else:
            out.append((chunk, fmt))

    for m in _TAG.finditer(text):
        push_text(text[pos:m.start()])
        pos = m.end()
        closing, name = m.group(1) == "/", m.group(2).lower()
        if closing:
            for k in range(len(stack) - 1, -1, -1):          # закрываем ближайший открытый такой же тег
                if stack[k][0] == name:
                    del stack[k]
                    break
        else:
            value = font_attrs(m.group(3) or "") if name == "font" else None
            stack.append((name, value))
    push_text(text[pos:])
    return out


def is_rich(text: str) -> bool:
    """Есть ли в тексте оформление части строки."""
    return "<" in text and any(fmt for _t, fmt in runs(text))


def plain(text: str) -> str:
    """Текст без разметки."""
    if "<" not in text:
        return text
    return _plain(text)


@functools.lru_cache(maxsize=8192)
def _plain(text: str) -> str:
    # имя реплики (текст без разметки) спрашивают таймлайн, список и проверка орфографии — на каждом кадре и правке;
    # строка неизменяемая, поэтому разобранный ответ можно запомнить
    return "".join(t for t, _f in runs(text))


def build(parts: list[tuple[str, dict]]) -> str:
    """Разметка из кусков. Соседние куски с одинаковым оформлением склеиваются."""
    merged: list[list] = []
    for chunk, fmt in parts:
        if not chunk:
            continue
        fmt = {k: v for k, v in fmt.items() if v}
        if merged and merged[-1][1] == fmt:
            merged[-1][0] += chunk
        else:
            merged.append([chunk, fmt])
    return "".join(_wrap(chunk, fmt) for chunk, fmt in merged)


def normalize(text: str) -> str:
    """Убирает пустые и лишние теги; строка без оформления становится обычным текстом."""
    if "<" not in text:
        return text
    parts = runs(text)
    return build(parts) if any(f for _t, f in parts) else "".join(t for t, _f in parts)


def words(text: str) -> list[str]:
    """Слова строки, каждое со своей разметкой: их можно разложить по двум репликам и снова склеить пробелом."""
    out: list[list[tuple[str, dict]]] = []
    current: list[tuple[str, dict]] = []
    for chunk, fmt in runs(text):
        for piece in re.split(r"(\s+)", chunk):
            if not piece:
                continue
            if piece.isspace():
                if current:
                    out.append(current)
                    current = []
            else:
                current.append((piece, fmt))
    if current:
        out.append(current)
    return [build(w) for w in out]


def join_words(items: list[str]) -> str:
    """Склеивает слова пробелом. Пробел внутри подчёркнутой или цветной фразы получает её оформление."""
    parts: list[tuple[str, dict]] = []
    for item in items:
        piece = runs(item)
        if not piece:
            continue
        if parts:
            left, right = parts[-1][1], piece[0][1]
            parts.append((" ", {k: v for k, v in left.items() if right.get(k) == v}))     # общее у соседей
        parts += piece
    return normalize(build(parts))


# ---------- для редактора с оформлением (QTextEdit) ----------
SIZE_PROP = 0x100000 + 41                    # QTextFormat.UserProperty + 41: размер слов в процентах


def char_format(fmt: dict, base_pt: float):
    """Оформление куска для редактора: так он и выглядит в поле правки."""
    from PySide6.QtGui import QColor, QFont, QTextCharFormat
    cf = QTextCharFormat()
    if fmt.get("b"):
        cf.setFontWeight(QFont.Weight.Bold)
    if fmt.get("i"):
        cf.setFontItalic(True)
    if fmt.get("u"):
        cf.setFontUnderline(True)
    if fmt.get("s"):
        cf.setFontStrikeOut(True)
    if fmt.get("color"):
        cf.setForeground(QColor(fmt["color"][:7]))
    if fmt.get("face"):
        cf.setFontFamilies([fmt["face"]])
    if fmt.get("size"):
        cf.setProperty(SIZE_PROP, int(fmt["size"]))
        cf.setFontPointSize(max(4.0, base_pt * int(fmt["size"]) / 100.0))
    if fmt.get("bg"):
        cf.setBackground(QColor(fmt["bg"][:7]))
    return cf



def to_html(text: str) -> str:
    out = []
    for chunk, fmt in runs(text):
        piece = html.escape(chunk).replace("\n", "<br>")
        for k in reversed(FLAGS):
            if fmt.get(k):
                piece = f"<{k}>{piece}</{k}>"
        css = []
        if fmt.get("color"):
            css.append(f"color:{fmt['color'][:7]}")
        if fmt.get("face"):
            css.append("font-family:'" + html.escape(str(fmt["face"]).replace("'", ""), quote=True) + "'")
        if fmt.get("bg"):
            css.append(f"background-color:{fmt['bg'][:7]}")
        if css:
            piece = f'<span style="{";".join(css)}">{piece}</span>'
        out.append(piece)
    return "".join(out)


def from_document(doc, base_color: str | None = None) -> str:
    """Разметка из документа редактора: курсив, жирный, подчёркнутый, зачёркнутый, цвет, шрифт, размер и маркер
    каждого кусочка."""
    from PySide6.QtGui import QFont, QTextFormat
    base_family = doc.defaultFont().family().casefold()

    parts: list[tuple[str, dict]] = []
    block = doc.begin()
    first = True
    while block.isValid():
        if not first:
            parts.append(("\n", {}))
        first = False
        it = block.begin()
        while not it.atEnd():
            frag = it.fragment()
            if frag.isValid():
                cf = frag.charFormat()
                fmt = {"b": cf.fontWeight() >= QFont.Weight.DemiBold, "i": cf.fontItalic(), "u": cf.fontUnderline(),
                       "s": cf.fontStrikeOut()}
                if cf.hasProperty(QTextFormat.Property.ForegroundBrush):
                    name = cf.foreground().color().name().lower()
                    if name != (base_color or "").lower()[:7]:
                        fmt["color"] = name
                families = cf.fontFamilies() if cf.hasProperty(QTextFormat.Property.FontFamilies) else None
                if families:
                    face = str(families[0])
                    if face.casefold() != base_family:
                        fmt["face"] = face
                size = cf.property(SIZE_PROP)
                if size:
                    fmt["size"] = int(size)
                if cf.hasProperty(QTextFormat.Property.BackgroundBrush) and cf.background().style() != 0:
                    fmt["bg"] = cf.background().color().name().lower()
                parts.append((frag.text().replace(" ", "\n"), fmt))
            it += 1
        block = block.next()
    return normalize(build(parts))


# ---------- теги ASS посреди строки: {\i1}…{\i0}, {\b1}, {\u1}, {\s1}, {\c&HBBGGRR&}, {\r} ----------
_ASS_BLOCK = re.compile(r"\{([^}]*)\}")
_ASS_FMT = re.compile(r"\\(1c|c|b|i|u|s|r)(?![a-z])(&H[0-9A-Fa-f]+&?|[^\\]*)")
_ASS_FMT_NAMES = {"1c", "c", "b", "i", "u", "s", "r"}


def ass_color(value: str) -> str | None:
    """&HBBGGRR& → #rrggbb."""
    m = re.fullmatch(r"&?[Hh]?([0-9A-Fa-f]+)&?", (value or "").strip())
    if not m:
        return None
    v = m.group(1).rjust(6, "0")[-6:]
    return f"#{v[4:6]}{v[2:4]}{v[0:2]}".lower()


def _apply_ass_fmt(state: dict, tags: str) -> None:
    for name, value in _ASS_FMT.findall(tags):
        v = value.strip()
        if name == "r":
            state.clear()
        elif name in ("c", "1c"):
            color = ass_color(v)
            if color:
                state["color"] = color
            else:
                state.pop("color", None)              # \c без значения — цвет стиля
        elif name == "b":
            if v:
                try:
                    n = int(v)
                except ValueError:
                    continue
                state["b"] = n == 1 or n >= 600
            else:
                state.pop("b", None)
        elif v in ("0", "1"):
            state[name] = v == "1"
        elif not v:
            state.pop(name, None)


def strip_ass_fmt(tags: str) -> str:
    """Теги блока без оформления букв (оно ушло в куски строки): остаются положение, движение, появление и т. п."""
    return _ASS_FMT.sub("", tags)


def ass_parts(body: str) -> tuple[str, str, list[tuple[str, dict]]]:
    """Разбирает текст реплики ASS: (теги начала строки, остальные теги без оформления букв, куски текста с изменениями
    оформления относительно стиля строки). Изменения — {"i": True/False, "b": …, "u": …, "s": …, "color": "#rrggbb"}."""
    lead, rest, parts = [], [], []
    state: dict = {}
    seen_text = False
    pos = 0
    for m in _ASS_BLOCK.finditer(body):
        chunk = body[pos:m.start()]
        if chunk:
            parts.append((chunk, dict(state)))
            seen_text = seen_text or bool(chunk.replace("\\N", "").replace("\\n", "").replace("\\h", "").strip())
        tags = m.group(1)
        if seen_text:
            rest.append(strip_ass_fmt(tags))
            _apply_ass_fmt(state, tags)
        else:
            lead.append(tags)                          # начало строки — оформление всей реплики
        pos = m.end()
    if body[pos:]:
        parts.append((body[pos:], dict(state)))
    return " ".join(lead), " ".join(rest), parts


def from_srt(line: str) -> str:
    """Строка .srt/.vtt: теги <i>, <b>, <u>, <s>, <font color> и {\\i1}…{\\i0} становятся оформлением,
    остальные (<c.класс>, <v Имя>, {\\an8} и т. п.) убираются."""
    if "{" in line:
        _lead, _rest, parts = ass_parts(line)
        pieces = []
        for chunk, ov in parts:
            pieces.append(_wrap(chunk, {k: v for k, v in ov.items() if v}))
        line = "".join(pieces)
    line = re.sub(r"<[^<>]*>", lambda m: m.group(0) if _TAG.fullmatch(m.group(0)) else "", line)
    return normalize(line)


def for_srt(text: str) -> str:
    """Разметка для .srt: цвет без прозрачности (#rrggbb), как понимают плееры. Размер слов и маркер — только наши,
    плееры их не знают: в .srt они не попадают (шрифт слов — попадает, его тег понимают многие плееры)."""
    if not is_rich(text):
        return plain(text)
    out = []
    for t, f in runs(text):
        f = {k: v for k, v in f.items() if k not in ("size", "bg")}
        if f.get("color"):
            f["color"] = f["color"][:7]
        out.append((t, f))
    return build(out)


def to_ass(text: str, style: dict) -> str:
    """Разметка → текст реплики ASS с тегами {\\i1}…{\\i0}. Возврат к стилю — значением стиля, а не \\r."""
    base = {"i": bool(style.get("italic")), "b": bool(style.get("bold")), "u": False, "s": False}
    base_color = str(style.get("color", "#ffffff"))[:7].lower()
    base_face = str(style.get("font", "") or "")
    out = []
    now = dict(base, color=base_color, face=base_face)
    for chunk, fmt in runs(text):
        want = {k: bool(fmt.get(k)) or base[k] for k in base}
        want["color"] = (fmt.get("color") or base_color)[:7].lower()
        want["face"] = fmt.get("face") or base_face
        tags = ""
        if want["face"] != now["face"] and want["face"]:
            tags += "\\fn" + want["face"]
        for k in ("i", "b", "u", "s"):
            if want[k] != now[k]:
                tags += f"\\{k}{1 if want[k] else 0}"
        if want["color"] != now["color"]:
            c = want["color"]
            tags += "\\1c&H" + f"{c[5:7]}{c[3:5]}{c[1:3]}".upper() + "&"
        now = want
        out.append((f"{{{tags}}}" if tags else "") + chunk.replace("\n", "\\N"))
    return "".join(out)


def vertical(text: str) -> str:
    """Буквы столбиком: каждая буква — своя строка. Пробел и перенос строки — пустая строка между словами.
    Курсив, цвет и прочее у букв сохраняются."""
    gap = "\u200b"                               # пустая строка, которую перенос по словам не выбросит
    parts: list[tuple[str, dict]] = []
    for chunk, fmt in runs(text):
        for ch in chunk:
            if parts:
                parts.append(("\n", {}))
            parts.append((gap if ch.isspace() else ch, fmt))
    return build(parts) if any(f for _c, f in parts) else "".join(c for c, _f in parts)
