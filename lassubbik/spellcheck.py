"""Проверка орфографии, грамматики и пунктуации реплик.

С интернетом — LanguageTool (бесплатный сервис: ошибки в словах, согласование, запятые, лишние пробелы).
Без интернета — словарь на компьютере (pyspellchecker): только ошибки в словах.
Язык определяется по тексту: русский или английский.
"""
from __future__ import annotations

from bisect import bisect_right
import json
import re
import time
import urllib.parse
import urllib.request

LT_URL = "https://api.languagetool.org/v2/check"
CHUNK = 15000                 # бесплатный LanguageTool: до 20 КБ за раз и до 20 запросов в минуту
KINDS = {"misspelling": "Орфография", "typographical": "Пунктуация и пробелы", "grammar": "Грамматика",
         "style": "Стиль", "duplication": "Повтор", "whitespace": "Пробелы", "inconsistency": "Согласованность",
         "uncategorized": "Другое"}
_WORD = re.compile(r"[A-Za-zА-Яа-яЁё]+(?:['’-][A-Za-zА-Яа-яЁё]+)*")

_checkers: dict = {}


def _language(text: str) -> str:
    cyr = len(re.findall(r"[А-Яа-яЁё]", text))
    lat = len(re.findall(r"[A-Za-z]", text))
    return "ru" if cyr >= lat else "en"


def _offline(lang: str):
    if lang not in _checkers:
        from spellchecker import SpellChecker
        _checkers[lang] = SpellChecker(language=lang, distance=1)
    return _checkers[lang]


def offline_words(text: str, ignore: set[str] | None = None) -> list[tuple[int, int]]:
    """Слова с ошибкой (по словарю на компьютере): [(начало, длина)]. Имена (с большой буквы) не трогаем."""
    ignore = ignore or set()
    try:
        sp = _offline(_language(text))
    except Exception:  # noqa: BLE001
        return []
    out = []
    for m in _WORD.finditer(text):
        word = m.group()
        if len(word) < 3 or word.lower() in ignore:
            continue
        if word[0].isupper() and (m.start() > 0 or word.isupper()):
            continue
        if word.lower() in sp.unknown([word.lower()]):
            out.append((m.start(), len(word)))
    return out


def _check_online(texts: list[str], report, cancel) -> list[dict]:
    """LanguageTool по кусочкам: реплики одного языка склеены через пустую строку, ответ раскладывается обратно."""
    issues: list[dict] = []
    batches: list[list[int]] = []
    for lang in ("ru", "en"):
        group = [i for i, t in enumerate(texts) if t.strip() and _language(t) == lang]
        size = CHUNK + 1
        for i in group:
            if size + len(texts[i]) + 2 > CHUNK:
                batches.append([])
                size = 0
            batches[-1].append(i)
            size += len(texts[i]) + 2
    for b, batch in enumerate(batches):
        if cancel and cancel():
            break
        if report:
            report(int(b / len(batches) * 100), f"LanguageTool · часть {b + 1} из {len(batches)}")
        starts, parts, pos = [], [], 0
        for i in batch:
            starts.append(pos)
            parts.append(texts[i])
            pos += len(texts[i]) + 2
        body = "\n\n".join(parts)
        language = "ru-RU" if _language(texts[batch[0]]) == "ru" else "en-US"
        data = urllib.parse.urlencode({"text": body, "language": language}).encode()
        req = urllib.request.Request(LT_URL, data=data, headers={"User-Agent": "LasSubbik"})
        for attempt in range(3):
            try:
                with urllib.request.urlopen(req, timeout=30) as resp:
                    answer = json.loads(resp.read().decode("utf-8"))
                break
            except urllib.error.HTTPError as exc:
                if exc.code == 429 and attempt < 2:        # слишком часто — подождать и повторить
                    time.sleep(8)
                    continue
                raise
        for m in answer.get("matches", []):
            off, length = int(m["offset"]), int(m["length"])
            k = max(0, bisect_right(starts, off) - 1)   # starts по возрастанию: строка с ошибкой — делением пополам
            i, local = batch[k], off - starts[k]
            if local + length > len(texts[i]):
                continue
            rule = m.get("rule", {})
            kind = rule.get("issueType", "uncategorized")
            issues.append({"i": i, "offset": local, "length": length, "message": m.get("message", ""),
                           "kind": KINDS.get(kind, rule.get("category", {}).get("name", "Другое")),
                           "spelling": kind == "misspelling",
                           "replacements": [r["value"] for r in m.get("replacements", [])[:5]]})
        if b + 1 < len(batches):
            time.sleep(3)
    return issues


def check(texts: list[str], ignore: set[str] | None = None, report=None, cancel=None) -> tuple[list[dict], bool]:
    """Проверяет тексты. Возвращает (ошибки, проверено ли онлайн). Слова из ignore не считаются ошибками."""
    ignore = {w.lower() for w in (ignore or set())}
    try:
        issues = _check_online(texts, report, cancel)
        online = True
    except Exception:  # noqa: BLE001 — нет интернета, сервис недоступен или лимит: проверяем словарём
        online = False
        issues = []
        for i, text in enumerate(texts):
            if report and i % 20 == 0:
                report(int(i / max(1, len(texts)) * 100), "Проверяю словарём на компьютере")
            lang = _language(text)
            for off, length in offline_words(text, ignore):
                word = text[off:off + length]
                try:
                    cands = sorted(_offline(lang).candidates(word.lower()) or [])[:5]
                except Exception:  # noqa: BLE001
                    cands = []
                cands = [c for c in cands if c != word.lower()]
                if word[:1].isupper():
                    cands = [c[:1].upper() + c[1:] for c in cands]
                issues.append({"i": i, "offset": off, "length": length, "message": "Возможно, ошибка в слове.",
                               "kind": "Орфография", "spelling": True, "replacements": cands})
    issues = [x for x in issues if not (x["spelling"] and texts[x["i"]][x["offset"]:x["offset"] + x["length"]].lower() in ignore)]
    return issues, online


# ---------- текст реплики ↔ текст без разметки ----------
_MARKUP = re.compile(r"<(/?)(i|b|u|s|font)((?:\s+[a-z-]+\s*=\s*(?:\"[^\"]*\"|'[^']*'|[^\s>]+))*)\s*/?>", re.IGNORECASE)


def _tokens(text: str, ass: bool) -> list[tuple[str, str]]:
    """Куски текста реплики: (как записано, что видно). Теги видны как пустое место, \\N — как перенос."""
    out: list[tuple[str, str]] = []
    pattern = re.compile(r"\{[^}]*\}|\\[Nnh]") if ass else _MARKUP
    pos = 0
    for m in pattern.finditer(text):
        out += [(c, c) for c in text[pos:m.start()]]
        raw = m.group()
        out.append((raw, "\n" if raw in ("\\N", "\\n") else " " if raw == "\\h" else ""))
        pos = m.end()
    out += [(c, c) for c in text[pos:]]
    return out


def visible(text: str, ass: bool) -> str:
    return "".join(v for _r, v in _tokens(text, ass))


def replace(text: str, start: int, end: int, new: str, ass: bool) -> str:
    """Заменяет видимые буквы start…end на new, не трогая теги и разметку вокруг."""
    tokens = _tokens(text, ass)
    out, seen, placed = [], 0, False
    for raw, vis in tokens:
        n = len(vis)
        if n and start <= seen < end:                   # буква внутри заменяемого куска
            if not placed:
                out.append(new)
                placed = True
        else:
            if not placed and n and seen >= end:
                out.append(new)
                placed = True
            out.append(raw)
        seen += n
    if not placed:
        out.append(new)
    return "".join(out)
