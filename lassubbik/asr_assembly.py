"""Автосубтитры онлайн через AssemblyAI: компьютер не нагружается, распознаёт их сервер.

Новому аккаунту дают 50 долларов кредитов без карты, дальше оплата за час звука.
В отличие от Groq, сервис работает не сразу: звук загружается, ставится в очередь, программа ждёт готовности.
Слова приходят уже со временем (в миллисекундах) и со знаками препинания — реплики из них собирает asr.cues_from_words.
"""
from __future__ import annotations

import json
import subprocess
import time
import urllib.error
import urllib.request

import numpy as np

from .asr import RATE, cues_from_words, load_audio
from .asr_online import _wav

API = "https://api.assemblyai.com/v2"
KEY_PAGE = "https://www.assemblyai.com/dashboard/home"
SIGNUP_PAGE = "https://www.assemblyai.com/dashboard/signup"
# сначала самая точная модель; для языков, которых она не знает, сервис сам возьмёт вторую
MODELS = ["assemblyai-stt-3-7", "universal-2"]
POLL_S = 3.0


class AssemblyError(Exception):
    pass


def _flac(audio: np.ndarray) -> tuple[bytes, str]:
    """Звук для отправки. Сжимаем без потерь во FLAC (вдвое меньше WAV — быстрее уходит на сервер);
    если FFmpeg не скачан, шлём WAV как есть."""
    raw = (np.clip(audio, -1, 1) * 32767).astype("<i2").tobytes()
    try:
        from .fast_render import find_ffmpeg
        ffmpeg = find_ffmpeg()
        if ffmpeg:
            flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
            done = subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-f", "s16le", "-ar", str(RATE), "-ac", "1",
                                   "-i", "pipe:0", "-c:a", "flac", "-f", "flac", "pipe:1"],
                                  input=raw, capture_output=True, timeout=600, creationflags=flags)
            if done.returncode == 0 and len(done.stdout) > 1000:
                return done.stdout, "FLAC"
    except Exception:                    # сжать не вышло — не беда, отправим несжатый
        pass
    return _wav(audio), "WAV"


def _call(key: str, method: str, url: str, data: bytes | None = None, kind: str = "application/json",
          timeout: float = 120, tries: int = 4) -> dict:
    """Один запрос к AssemblyAI с понятными ошибками; при сбое сети и ошибке сервера пробует ещё."""
    for attempt in range(tries):
        req = urllib.request.Request(url, data=data, method=method, headers={
            "authorization": key, "Content-Type": kind, "User-Agent": "LasSubbik"})
        try:
            with urllib.request.urlopen(req, timeout=timeout) as resp:
                return json.loads(resp.read().decode("utf-8"))
        except urllib.error.HTTPError as exc:
            text = exc.read().decode("utf-8", "replace")
            try:
                message = json.loads(text).get("error", text)
            except ValueError:
                message = text
            if exc.code in (401, 403):
                raise AssemblyError("AssemblyAI не принял ключ. Проверьте его: Автосубтитры ▾ → «Ключ AssemblyAI…».") from None
            if exc.code == 402 or "balance" in str(message).lower() or "credit" in str(message).lower():
                raise AssemblyError("На счёте AssemblyAI закончились деньги. Бесплатные 50 долларов израсходованы — "
                                    "пополните счёт на сайте или распознайте на компьютере или через Groq.") from None
            if exc.code == 429 or exc.code >= 500:
                if attempt < tries - 1:
                    time.sleep(4 + attempt * 4)
                    continue
            raise AssemblyError(f"AssemblyAI ответил ошибкой {exc.code}: {str(message)[:300]}") from None
        except (urllib.error.URLError, TimeoutError, ConnectionError) as exc:
            if attempt < tries - 1:
                time.sleep(3 + attempt * 3)
                continue
            raise AssemblyError(f"Нет связи с AssemblyAI: {getattr(exc, 'reason', exc)}") from None
    raise AssemblyError("AssemblyAI не отвечает — попробуйте позже.")


def _recognise(report, key: str, audio: np.ndarray, pct: tuple[int, int], label: str) -> list[tuple[int, int, str]]:
    """Один клип: отправить звук, дождаться, вернуть слова (начало мс, конец мс, слово)."""
    lo, hi = pct
    report(lo, f"Готовлю звук{label}")
    data, kind = _flac(audio)
    report.check()
    report(lo + (hi - lo) // 10, f"Отправляю в AssemblyAI{label} · {len(data) / 2**20:.1f} МБ ({kind})")
    uploaded = _call(key, "POST", f"{API}/upload", data, "application/octet-stream", timeout=1800, tries=2)
    url = uploaded.get("upload_url")
    if not url:
        raise AssemblyError("AssemblyAI не принял звук — попробуйте ещё раз.")
    report.check()
    body = json.dumps({"audio_url": url, "speech_models": MODELS, "language_code": "en"}).encode("utf-8")
    job = _call(key, "POST", f"{API}/transcript", body)
    job_id = job.get("id")
    if not job_id:
        raise AssemblyError(f"AssemblyAI не взял задание: {str(job.get('error', job))[:300]}")
    seconds = len(audio) / RATE
    started = time.time()
    while True:
        report.check()
        state = _call(key, "GET", f"{API}/transcript/{job_id}", timeout=60)
        status = state.get("status")
        if status == "completed":
            break
        if status == "error":
            raise AssemblyError(f"AssemblyAI не смог распознать звук: {str(state.get('error', ''))[:300]}")
        waited = time.time() - started
        # сервис не сообщает, сколько осталось; полоса идёт по времени — он обычно в десятки раз быстрее самого звука
        share = min(0.95, waited / max(20.0, seconds / 12.0))
        report(lo + (hi - lo) // 5 + int((hi - lo) * 0.75 * share),
               f"AssemblyAI распознаёт{label} · {'в очереди' if status == 'queued' else 'идёт'} · {int(waited)} с")
        if waited > max(1800.0, seconds * 3):
            raise AssemblyError("AssemblyAI слишком долго не отвечает — попробуйте позже.")
        time.sleep(POLL_S)
    words = []
    for w in state.get("words") or []:
        text = str(w.get("text", "")).strip()
        if not text or w.get("start") is None or w.get("end") is None:
            continue
        start = int(w["start"])
        words.append((start, max(start + 60, int(w["end"])), text))
    return words


def transcribe(report, key: str, clips: list[tuple[str, int, int, int]]) -> dict:
    """Фоновая задача: как asr_online.transcribe, только распознаёт AssemblyAI.
    clips — (файл, начало в файле, длина, место на таймлайне), всё в миллисекундах."""
    if not key:
        raise AssemblyError("Нет ключа AssemblyAI: Автосубтитры ▾ → «Ключ AssemblyAI…».")
    started = time.time()
    total_ms = sum(d for _p, _s, d, _t in clips) or 1
    done_ms = 0
    cues: list[dict] = []
    for n, (path, src_in, duration, timeline_start) in enumerate(clips):
        report.check()
        lo = 2 + int(done_ms / total_ms * 96)
        hi = 2 + int((done_ms + duration) / total_ms * 96)
        label = f" · клип {n + 1} из {len(clips)}" if len(clips) > 1 else ""
        report(lo, f"Читаю звук{label}")
        audio = load_audio(path, src_in, duration)
        if len(audio) < RATE // 4:
            done_ms += duration
            continue
        words = _recognise(report, key, audio, (lo, hi), label)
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
    return {"cues": [c for c in cues if c["end"] - c["start"] >= 100], "device": "сервере AssemblyAI", "seconds": took,
            "speed": total / max(0.1, took), "note": ""}
