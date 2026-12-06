"""Оформление части строки: курсив, жирный, подчёркнутый, зачёркнутый и цвет отдельных слов.

Текст реплики хранится с простой разметкой, как в .srt:
<i>…</i>, <b>…</b>, <u>…</u>, <s>…</s>, <font color="#rrggbb">…</font>.
Строка без разметки — обычный текст, и всё работает как раньше. Остальные «<» в тексте — просто буквы.
"""
from __future__ import annotations

import html
import re

from PySide6.QtGui import QColor

FLAGS = ("b", "i", "u", "s")          # порядок тегов при записи
_TAG = re.compile(r"<(/?)(i|b|u|s|font)((?:\s+[a-z-]+\s*=\s*(?:\"[^\"]*\"|'[^']*'|[^\s>]+))*)\s*/?>", re.IGNORECASE)
_COLOR_ATTR = re.compile(r"color\s*=\s*(?:\"([^\"]*)\"|'([^']*)'|([^\s>]+))", re.IGNORECASE)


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
    stack: list[tuple[str, str | None]] = []
    pos = 0

    def current() -> dict:
        fmt: dict = {}
        for name, value in stack:
            if name == "font":
                if value:
                    fmt["color"] = value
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
            value = None
            if name == "font":
                cm = _COLOR_ATTR.search(m.group(3) or "")
                value = color_hex(next((g for g in cm.groups() if g), "")) if cm else None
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
    out = []
    for chunk, fmt in merged:
        open_tags = ([f'<font color="{fmt["color"]}">'] if fmt.get("color") else []) + [f"<{k}>" for k in FLAGS if fmt.get(k)]
        close_tags = [f"</{k}>" for k in reversed(FLAGS) if fmt.get(k)] + (["</font>"] if fmt.get("color") else [])
        out.append("".join(open_tags) + chunk + "".join(close_tags))
    return "".join(out)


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
def to_html(text: str) -> str:
    out = []
    for chunk, fmt in runs(text):
        piece = html.escape(chunk).replace("\n", "<br>")
        for k in reversed(FLAGS):
            if fmt.get(k):
                piece = f"<{k}>{piece}</{k}>"
        if fmt.get("color"):
            piece = f'<span style="color:{fmt["color"][:7]}">{piece}</span>'
        out.append(piece)
    return "".join(out)


def from_document(doc, base_color: str | None = None) -> str:
    """Разметка из документа редактора: курсив, жирный, подчёркнутый, зачёркнутый и цвет каждого кусочка."""
    from PySide6.QtGui import QFont, QTextFormat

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
            fmt = {k: v for k, v in ov.items() if v}
            open_tags = ([f'<font color="{fmt["color"]}">'] if fmt.get("color") else []) + [f"<{k}>" for k in FLAGS if fmt.get(k)]
            close_tags = [f"</{k}>" for k in reversed(FLAGS) if fmt.get(k)] + (["</font>"] if fmt.get("color") else [])
            pieces.append("".join(open_tags) + chunk + "".join(close_tags))
        line = "".join(pieces)
    line = re.sub(r"<[^<>]*>", lambda m: m.group(0) if _TAG.fullmatch(m.group(0)) else "", line)
    return normalize(line)


def for_srt(text: str) -> str:
    """Разметка для .srt: цвет без прозрачности (#rrggbb), как понимают плееры."""
    if not is_rich(text):
        return plain(text)
    return build([(t, {**f, "color": f["color"][:7]} if f.get("color") else f) for t, f in runs(text)])


def to_ass(text: str, style: dict) -> str:
    """Разметка → текст реплики ASS с тегами {\\i1}…{\\i0}. Возврат к стилю — значением стиля, а не \\r."""
    base = {"i": bool(style.get("italic")), "b": bool(style.get("bold")), "u": False, "s": False}
    base_color = str(style.get("color", "#ffffff"))[:7].lower()
    out = []
    now = dict(base, color=base_color)
    for chunk, fmt in runs(text):
        want = {k: bool(fmt.get(k)) or base[k] for k in base}
        want["color"] = (fmt.get("color") or base_color)[:7].lower()
        tags = ""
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
