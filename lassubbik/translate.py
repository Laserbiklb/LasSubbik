"""Перевод через чат ChatGPT вручную: программа готовит текст для копирования и разбирает вставленный ответ.

Локальной модели перевода и запросов в интернет здесь нет.
"""
from __future__ import annotations

import re

PART_LINES = 100        # столько реплик уходит в одно сообщение
PART_CHARS = 7000

# Эту часть можно поменять в настройках («Промты для ChatGPT»): как переводить.
DEFAULT_RULES = (
    "Переведи субтитры с английского на русский.\n"
    "Правила:\n"
    "- Переводи по смыслу, живой разговорной речью, с учётом соседних реплик — это один связный диалог.\n"
    "- Длина перевода должна быть близка к оригиналу: это субтитры, их читают с экрана.\n"
)
# А эта добавляется всегда: без неё программа не разберёт ответ.
FORMAT_RULES = (
    "- Каждая реплика начинается с номера в квадратных скобках. Сохрани эти номера.\n"
    "- Одна реплика — одна строка. Не объединяй, не разделяй и не пропускай реплики.\n"
    "- Ответь одним блоком кода, в котором только строки вида «[номер] перевод». Без пояснений.\n"
)
INSTRUCTION = DEFAULT_RULES + FORMAT_RULES

_LINE = re.compile(r"^\s*\[\s*(\d+)\s*\]\s*(.*\S)\s*$")
_LOOSE = re.compile(r"^\s*(\d+)\s*[.):|]\s+(.*\S)\s*$")   # если ChatGPT всё же ответил обычным списком «12. текст»


def make_parts(texts: list[str]) -> list[list[int]]:
    """Делит реплики на части, каждая из которых помещается в одно сообщение. Возвращает номера строк (с нуля)."""
    parts: list[list[int]] = [[]]
    chars = 0
    for i, text in enumerate(texts):
        if not text.strip():
            continue
        if parts[-1] and (len(parts[-1]) >= PART_LINES or chars + len(text) > PART_CHARS):
            parts.append([])
            chars = 0
        parts[-1].append(i)
        chars += len(text)
    return [p for p in parts if p]


TAGS_RULE = ("- В некоторых репликах есть теги оформления <i>, <b>, <u>, <s>, <font color=…>. Оставь их "
             "вокруг тех слов перевода, которые соответствуют выделенным словам оригинала.\n")


def build_prompt(texts: list[str], part: list[int], part_no: int, total_parts: int, rules: str = "") -> str:
    """rules — свой текст «как переводить» из настроек (пусто — обычный)."""
    from .richtext import is_rich
    rules = (rules or DEFAULT_RULES).rstrip() + "\n"
    head = rules + FORMAT_RULES
    if any(is_rich(texts[i]) for i in part):
        head += TAGS_RULE
    if total_parts > 1:
        head += f"\nЭто часть {part_no} из {total_parts} одного и того же видео.\n"
    body = "\n".join(f"[{i + 1}] {' '.join(texts[i].split())}" for i in part)
    return f"{head}\n{body}\n"


def parse_answer(answer: str, part: list[int]) -> tuple[dict[int, str], list[int]]:
    """Разбирает ответ ChatGPT. Возвращает {номер строки с нуля: перевод} и список пропущенных номеров (с единицы)."""
    wanted = set(part)
    found: dict[int, str] = {}
    for pattern in (_LINE, _LOOSE):
        for line in answer.splitlines():
            m = pattern.match(line)
            if m:
                index = int(m.group(1)) - 1
                if index in wanted and index not in found:
                    found[index] = m.group(2).strip()
        if found:
            break
    missing = [i + 1 for i in part if i not in found]
    return found, missing


_TAGS = re.compile(r"\{[^}]*\}")


def split_ass(text: str) -> tuple[str, str]:
    """Строка ASS → (теги в начале, сам текст для переводчика). Теги посреди строки переводчику не нужны."""
    m = re.match(r"(\s*\{[^}]*\})*", text)
    lead = m.group(0) if m else ""
    body = _TAGS.sub("", text[len(lead):]).replace("\\N", "\n").replace("\\n", "\n").replace("\\h", " ")
    return lead, body


def join_ass(lead: str, body: str) -> str:
    return lead + body.strip().replace("\n", "\\N")
