"""Перевод через DeepL (нужен интернет и бесплатный ключ API: 500 000 знаков в месяц).

Ключ: оформить бесплатный тариф DeepL API Free на https://www.deepl.com/ru/pro/change-plan#api,
потом скопировать ключ в личном кабинете DeepL.
Реплики уходят пачками; соседние реплики идут как «контекст» — DeepL учитывает их, но не переводит и не считает.
"""
from __future__ import annotations

import json
import time
import urllib.error
import urllib.request

KEYS_URL = "https://www.deepl.com/ru/pro/change-plan#api"
BATCH = 40                  # реплик в одном запросе
CONTEXT_BEFORE = 6          # сколько предыдущих реплик идёт подсказкой


class NoInternet(RuntimeError):
    """До DeepL не достучаться — значит, пора предложить перевод без интернета."""


def endpoint(key: str) -> str:
    free = key.strip().endswith(":fx")          # ключи бесплатного тарифа кончаются на :fx
    return "https://api-free.deepl.com/v2/translate" if free else "https://api.deepl.com/v2/translate"


def _request(key: str, body: dict, url: str | None = None) -> dict:
    data = json.dumps(body).encode("utf-8")
    req = urllib.request.Request(url or endpoint(key), data, {"Content-Type": "application/json",
                                                              "Authorization": f"DeepL-Auth-Key {key.strip()}",
                                                              "User-Agent": "LasSubbik"})
    delay = 1.0
    for attempt in range(5):
        try:
            with urllib.request.urlopen(req, timeout=60) as r:
                return json.load(r)
        except urllib.error.HTTPError as exc:
            if exc.code == 403:
                raise RuntimeError("DeepL не принял ключ. Проверьте, что он скопирован целиком.") from None
            if exc.code == 456:
                raise RuntimeError("Бесплатные 500 000 знаков DeepL в этом месяце закончились. "
                                   "Переведите без интернета или подождите следующего месяца.") from None
            if exc.code in (429, 500, 502, 503, 504) and attempt < 4:
                time.sleep(delay)
                delay *= 2
                continue
            raise RuntimeError(f"DeepL ответил ошибкой {exc.code}.") from None
        except (urllib.error.URLError, TimeoutError, OSError) as exc:
            if attempt < 1:
                time.sleep(delay)
                continue
            raise NoInternet(f"Нет связи с DeepL: {getattr(exc, 'reason', exc)}") from None
    raise RuntimeError("DeepL не отвечает.")


def translate(report, key: str, texts: list[str], url: str | None = None) -> dict:
    """Фоновая задача: {"done": {номер: перевод}}. Оформление слов (<i>, <b>, <font>) DeepL сохраняет как разметку."""
    todo = [i for i, t in enumerate(texts) if t.strip()]
    out: dict[int, str] = {}
    for start in range(0, len(todo), BATCH):
        part = todo[start:start + BATCH]
        report(start * 100 // max(1, len(todo)), f"DeepL · реплики {start + 1}–{start + len(part)} из {len(todo)}")
        first = part[0]
        context = "\n".join(t for t in texts[max(0, first - CONTEXT_BEFORE):first] if t.strip())
        body = {"text": [texts[i] for i in part], "source_lang": "EN", "target_lang": "RU",
                "preserve_formatting": True, "model_type": "prefer_quality_optimized"}
        if context:
            body["context"] = context
        if any("<" in texts[i] for i in part):
            body["tag_handling"] = "html"
        answer = _request(key, body, url)
        for i, item in zip(part, answer.get("translations", [])):
            if item.get("text", "").strip():
                out[i] = item["text"]
    report(100, "Готово")
    return {"done": out}
