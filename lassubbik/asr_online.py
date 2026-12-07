"""Автосубтитры онлайн через Groq (Whisper Large v3): компьютер не нагружается, бесплатный тариф без срока.

Бесплатно: 20 запросов в минуту, 2 часа звука в час, 8 часов в сутки, файл до 25 МБ.
Звук режется на куски по ~10 минут (по тихому месту), каждый уходит отдельным запросом.
Слова со временем приходят без знаков препинания — их берём из текста отрывков, как и в asr.py.
"""
from __future__ import annotations

import io
import json
import time
import urllib.error
import urllib.request
import uuid
import wave

import numpy as np

from .asr import RATE, _with_punctuation, cues_from_words, load_audio

URL = "https://api.groq.com/openai/v1/audio/transcriptions"
MODEL = "whisper-large-v3"
KEY_PAGE = "https://console.groq.com/keys"
PIECE_S = 600.0          # кусок звука: 10 минут — это ~19 МБ WAV, меньше лимита 25 МБ бесплатного тарифа
SEARCH_S = 25.0          # тихое место для разреза ищем в последних секундах куска
NO_SPEECH = 0.6          # отрывок, где «речи нет» с такой уверенностью и текст сомнительный, — выдумка Whisper
LOW_LOGPROB = -1.0


class GroqError(Exception):
    pass


def _wav(audio: np.ndarray) -> bytes:
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes((np.clip(audio, -1, 1) * 32767).astype("<i2").tobytes())
    return buf.getvalue()


def _pieces(audio: np.ndarray) -> list[tuple[int, int]]:
    """Режет звук на куски не длиннее PIECE_S — по самому тихому месту в конце куска, чтобы не разрезать слово."""
    out, start, n = [], 0, len(audio)
    step, search = int(PIECE_S * RATE), int(SEARCH_S * RATE)
    win = RATE // 10
    while n - start > step:
        lo, hi = start + step - search, start + step
        seg = audio[lo:hi]
        frames = len(seg) // win
        if frames > 0:
            energy = (seg[: frames * win].reshape(frames, win) ** 2).mean(axis=1)
            cut = lo + int(np.argmin(energy)) * win + win // 2
        else:
            cut = hi
        out.append((start, cut))
        start = cut
    if n - start > RATE // 4:
        out.append((start, n))
    return out


def _post(key: str, data: bytes, report) -> dict:
    """Один запрос к Groq; при лимите ждёт столько, сколько скажет сервер, и пробует снова."""
    boundary = uuid.uuid4().hex
    fields = {"model": MODEL, "response_format": "verbose_json", "language": "en", "temperature": "0"}
    body = io.BytesIO()
    for name, value in fields.items():
        body.write(f"--{boundary}\r\nContent-Disposition: form-data; name=\"{name}\"\r\n\r\n{value}\r\n".encode())
    for gran in ("word", "segment"):
        body.write(f"--{boundary}\r\nContent-Disposition: form-data; name=\"timestamp_granularities[]\"\r\n\r\n{gran}\r\n".encode())
    body.write(f"--{boundary}\r\nContent-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\n"
               "Content-Type: audio/wav\r\n\r\n".encode())
    body.write(data)
    body.write(f"\r\n--{boundary}--\r\n".encode())
    payload = body.getvalue()
    for attempt in range(8):
        report.check()
        req = urllib.request.Request(URL, data=payload, method="POST", headers={
            "Authorization": f"Bearer {key}", "Content-Type": f"multipart/form-data; boundary={boundary}",
            "User-Agent": "LasSubbik"})
        try:
            with urllib.request.urlopen(req, timeout=180) as resp:
                return json.loads(resp.read().decode("utf-8"))
        except urllib.error.HTTPError as exc:
            text = exc.read().decode("utf-8", "replace")
            try:
                message = json.loads(text).get("error", {}).get("message", text)
            except ValueError:
                message = text
            if exc.code == 401:
                raise GroqError("Groq не принял ключ. Проверьте его: Автосубтитры ▾ → «Ключ Groq…».") from None
            if exc.code == 429:                   # бесплатный лимит: ждём, сколько просит сервер
                wait = float(exc.headers.get("retry-after") or 30)
                if wait > 15 * 60:
                    raise GroqError("Бесплатный лимит Groq на сегодня исчерпан (8 часов звука в сутки). "
                                    "Попробуйте позже или распознайте на компьютере.") from None
                for left in range(int(wait), 0, -1):
                    report.check()
                    report(report_pct[0], f"Лимит бесплатного Groq — жду {left} с")
                    time.sleep(1)
                continue
            if exc.code >= 500 and attempt < 7:
                time.sleep(3 + attempt * 2)
                continue
            raise GroqError(f"Groq ответил ошибкой {exc.code}: {message[:300]}") from None
        except urllib.error.URLError as exc:
            if attempt < 3:
                time.sleep(3)
                continue
            raise GroqError(f"Нет связи с Groq: {exc.reason}") from None
    raise GroqError("Groq не отвечает — попробуйте позже.")


report_pct = [0]     # последний процент — чтобы ожидание лимита не сбрасывало полосу


def _words(result: dict, offset_s: float) -> list[tuple[int, int, str]]:
    """Слова куска во времени клипа; выдумки Whisper на тишине и стонах (отрывки «без речи») отбрасываются."""
    bad = [(s["start"], s["end"]) for s in result.get("segments", [])
           if s.get("no_speech_prob", 0) > NO_SPEECH and s.get("avg_logprob", 0) < LOW_LOGPROB]
    items = [{"text": w["word"], "start_time": w["start"], "end_time": w["end"]} for w in result.get("words", [])
             if not any(a <= (w["start"] + w["end"]) / 2 <= b for a, b in bad)]
    text = " ".join(s.get("text", "").strip() for s in result.get("segments", []) if (s["start"], s["end"]) not in bad)
    out = []
    for s, e, w in _with_punctuation(text or result.get("text", ""), items):
        start = int(round((offset_s + s) * 1000))
        out.append((start, max(start + 60, int(round((offset_s + e) * 1000))), w.strip()))
    return [w for w in out if w[2]]


def transcribe(report, key: str, clips: list[tuple[str, int, int, int]]) -> dict:
    """Фоновая задача: как asr.transcribe_best, только распознаёт Groq. clips — (файл, начало, длина, место на таймлайне)."""
    if not key:
        raise GroqError("Нет ключа Groq: Автосубтитры ▾ → «Ключ Groq…».")
    started = time.time()
    total_ms = sum(d for _p, _s, d, _t in clips) or 1
    done_ms = 0
    cues: list[dict] = []
    for path, src_in, duration, timeline_start in clips:
        report.check()
        report_pct[0] = 2 + int(done_ms / total_ms * 96)
        report(report_pct[0], "Читаю звук")
        audio = load_audio(path, src_in, duration)
        words: list[tuple[int, int, str]] = []
        pieces = _pieces(audio)
        for n, (a, b) in enumerate(pieces):
            report_pct[0] = 2 + int((done_ms + a / RATE * 1000) / total_ms * 96)
            report(report_pct[0], f"Отправляю в Groq · кусок {n + 1} из {len(pieces)}")
            result = _post(key, _wav(audio[a:b]), report)
            words += _words(result, a / RATE)
        for cue in cues_from_words(words):
            start = min(cue["start"], duration - 100)
            end = min(cue["end"], duration)
            if end - start >= 100:
                cues.append({"start": timeline_start + start, "end": timeline_start + end, "text": cue["text"]})
        done_ms += duration
    cues.sort(key=lambda c: c["start"])
    for a, b in zip(cues, cues[1:]):
        a["end"] = min(a["end"], b["start"])
    report(100, "Готово")
    took = time.time() - started
    total = total_ms / 1000.0
    return {"cues": [c for c in cues if c["end"] - c["start"] >= 100], "device": "сервере Groq", "seconds": took,
            "speed": total / max(0.1, took), "note": ""}
