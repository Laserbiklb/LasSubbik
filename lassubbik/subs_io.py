"""Чтение готовых субтитров из файлов .srt, .vtt и .ass."""
from __future__ import annotations

import re

from . import richtext

SUB_EXT = (".srt", ".vtt", ".ass", ".ssa")
_TIME = r"(?:(\d+):)?(\d{1,2}):(\d{1,2})[.,](\d{1,3})"
_CUE = re.compile(_TIME + r"\s*-->\s*" + _TIME)
_TAGS = re.compile(r"<[^>]+>|\{[^}]*\}")


def is_subs(path: str) -> bool:
    return path.lower().endswith(SUB_EXT)


def _ms(h, m, s, frac) -> int:
    return (int(h or 0) * 3600 + int(m) * 60 + int(s)) * 1000 + int(frac.ljust(3, "0")[:3])


def read_text(path: str) -> str:
    """Файлы субтитров бывают в разных кодировках — пробуем самые частые."""
    with open(path, "rb") as f:
        data = f.read()
    for encoding in ("utf-8-sig", "utf-16", "cp1251"):
        try:
            return data.decode(encoding)
        except UnicodeError:
            continue
    return data.decode("utf-8", errors="replace")


def parse_cues(text: str) -> list[tuple[int, int, str]]:
    """Формат SRT и VTT: строка времени «начало --> конец», под ней текст до пустой строки."""
    cues = []
    lines = text.replace("\r\n", "\n").replace("\r", "\n").split("\n")
    i = 0
    while i < len(lines):
        m = _CUE.search(lines[i])
        i += 1
        if not m:
            continue
        g = m.groups()
        body = []
        while i < len(lines) and lines[i].strip() and not _CUE.search(lines[i]):
            body.append(richtext.from_srt(lines[i]).strip())     # <i>, <b>, {\\i1}… — оформление слов, прочие теги убираются
            i += 1
        if body and body[-1].isdigit() and i < len(lines) and _CUE.search(lines[i]):
            body.pop()                      # номер следующей реплики, прилипший без пустой строки
        content = "\n".join(b for b in body if b)
        start, end = _ms(*g[:4]), _ms(*g[4:])
        if content and end > start:
            cues.append((start, end, content))
    return cues


def parse_ass(text: str) -> list[tuple[int, int, str]]:
    cues = []
    fields = ["layer", "start", "end", "style", "name", "marginl", "marginr", "marginv", "effect", "text"]
    for line in text.replace("\r", "").split("\n"):
        if line.lower().startswith("format:") and "text" in line.lower():
            fields = [f.strip().lower() for f in line.split(":", 1)[1].split(",")]
        if not line.startswith("Dialogue:"):
            continue
        parts = line.split(":", 1)[1].split(",", len(fields) - 1)
        if len(parts) < len(fields):
            continue
        row = dict(zip(fields, (p.strip() for p in parts)))
        times = []
        for key in ("start", "end"):
            m = re.fullmatch(r"(\d+):(\d{1,2}):(\d{1,2})[.,](\d{1,3})", row.get(key, ""))
            if m:
                times.append(_ms(*m.groups()))
        content = richtext.from_srt(row.get("text", "")).replace("\\N", "\n").replace("\\n", "\n").replace("\\h", " ").strip()
        if len(times) == 2 and content and times[1] > times[0]:
            cues.append((times[0], times[1], content))
    return cues


def load_subs(path: str) -> list[tuple[int, int, str]]:
    """Возвращает реплики (начало мс, конец мс, текст) по порядку."""
    text = read_text(path)
    cues = parse_ass(text) if path.lower().endswith((".ass", ".ssa")) else parse_cues(text)
    return sorted(cues)
