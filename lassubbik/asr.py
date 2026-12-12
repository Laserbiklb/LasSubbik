"""Автосубтитры: звук из видео → Qwen3-ASR 1.7B (текст) → Qwen3 ForcedAligner (время каждого слова) → реплики.

Речь в звуке сначала находит Silero VAD; соседние куски речи склеиваются в отрывки до ~3 минут — так модель
слышит фразы целиком, с соседними словами, и не теряет смысл на стыках.
"""
from __future__ import annotations

import re

import numpy as np

from .models import ALIGN, ASR, VAD

RATE = 16000
MAX_CHARS = 84          # две строки по 42 знака
MAX_CUE_MS = 6000
MIN_CUE_MS = 700
PAUSE_MS = 700          # такая пауза между словами всегда начинает новую реплику
SENTENCE_END = (".", "?", "!", "…")
CHUNK_S = 170.0         # отрывок для модели — не длиннее этого (чем длиннее, тем лучше она держит имена и смысл)
GAP_S = 20.0            # паузу длиннее этого внутри отрывка не оставляем — начинаем новый
PAD_S = 0.25            # запас по краям отрывка, чтобы не срезать первые и последние звуки
LANGUAGE = "English"

_loaded: dict = {}      # модели загружаются один раз за запуск программы — это полминуты


def load_audio(path: str, start_ms: int, duration_ms: int) -> np.ndarray:
    """Кусок звуковой дорожки файла: моно, 16 кГц, float32."""
    import av

    chunks: list[np.ndarray] = []
    first_time = None
    end_s = (start_ms + duration_ms) / 1000.0
    with av.open(path) as container:
        if not container.streams.audio:
            return np.zeros(0, dtype=np.float32)
        stream = container.streams.audio[0]
        resampler = av.AudioResampler(format="s16", layout="mono", rate=RATE)
        if start_ms > 0:
            container.seek(int(start_ms * 1000), backward=True)   # время в микросекундах
        for frame in container.decode(stream):
            if frame.time is None:
                continue
            if first_time is None:
                first_time = frame.time
            if frame.time > end_s:
                break
            for out in resampler.resample(frame):
                chunks.append(out.to_ndarray().reshape(-1))
        for out in resampler.resample(None):
            chunks.append(out.to_ndarray().reshape(-1))
    if not chunks:
        return np.zeros(0, dtype=np.float32)
    audio = np.concatenate(chunks).astype(np.float32) / 32768.0
    skip = max(0, int(round((start_ms / 1000.0 - (first_time or 0.0)) * RATE)))
    return audio[skip: skip + int(duration_ms / 1000.0 * RATE)]


def cues_from_words(words: list[tuple[int, int, str]]) -> list[dict]:
    """Собирает слова в реплики: по концу предложения, паузе, длине и длительности."""
    cues: list[dict] = []
    cur: list[tuple[int, int, str]] = []

    def flush() -> None:
        if cur:
            cues.append({"start": cur[0][0], "end": cur[-1][1], "text": " ".join(w for *_t, w in cur)})
            cur.clear()

    for i, word in enumerate(words):
        start, end, text = word
        if cur:
            length = sum(len(w) + 1 for *_t, w in cur) + len(text)
            if start - cur[-1][1] >= PAUSE_MS or length > MAX_CHARS or end - cur[0][0] > MAX_CUE_MS:
                # при переполнении стараемся резать по последней запятой
                cut = next((k for k in range(len(cur) - 1, 0, -1) if cur[k][2].endswith((",", ";", ":"))), None)
                if cut is not None and start - cur[-1][1] < PAUSE_MS and cut >= len(cur) // 2:
                    tail = cur[cut + 1:]
                    del cur[cut + 1:]
                    flush()
                    cur.extend(tail)
                else:
                    flush()
        cur.append(word)
        if text.endswith(SENTENCE_END):
            flush()
    flush()

    # реплики не должны мелькать и наезжать друг на друга
    for i, cue in enumerate(cues):
        limit = cues[i + 1]["start"] if i + 1 < len(cues) else cue["end"] + 2000
        cue["end"] = min(max(cue["end"] + 150, cue["start"] + MIN_CUE_MS), max(limit, cue["start"] + 100))
    return cues


def transcribe_best(report, clips: list[tuple[str, int, int, int]], speeds: dict) -> dict:
    """Фоновая задача: автосубтитры. Возвращает {"cues", "device", "seconds", "speed", "note"}."""
    import time

    from . import torch_cuda
    from .tasks import Cancelled
    total = sum(d for _p, _s, d, _t in clips) / 1000.0
    note = ""
    started = time.time()
    if torch_cuda.ready():     # torch с CUDA есть — считает видеокарта NVIDIA в отдельном процессе
        try:
            cues = torch_cuda.transcribe(report, clips)
            took = time.time() - started
            return {"cues": cues, "device": "видеокарте", "seconds": took, "speed": total / max(0.1, took), "note": ""}
        except Cancelled:
            raise
        except Exception as exc:  # noqa: BLE001 — не завелось: убираем дополнение и считаем на процессоре
            note = str(exc)
            if any(k in note for k in ("не видит видеокарту", "ImportError", "OSError", "DLL", "закрылся без ответа")):
                torch_cuda.remove(note)          # само дополнение не работает на этом компьютере
            else:
                torch_cuda._log(f"ASR on GPU failed, CPU used: {note}")
            started = time.time()
    cues, device = transcribe(report, clips)
    took = time.time() - started
    return {"cues": cues, "device": device, "seconds": took, "speed": total / max(0.1, took), "note": note,
            "gpu_failed": bool(note)}


def _models(report):
    """Модель текста, модель времени слов и поиск речи. На видеокарте NVIDIA (если torch её видит) — там."""
    if _loaded:
        return _loaded
    import os

    import onnx_asr
    import torch
    from transformers import AutoModelForMultimodalLM, AutoModelForTokenClassification, AutoProcessor
    os.environ.setdefault("HF_HUB_OFFLINE", "1")          # всё уже скачано в папку моделей — в интернет не ходим
    report(2, "Загружаю модель распознавания (первый раз за запуск — до минуты)")
    cuda = torch.cuda.is_available()
    if not cuda:
        torch.set_num_threads(max(1, os.cpu_count() or 1))
    device = "cuda" if cuda else "cpu"
    asr = AutoModelForMultimodalLM.from_pretrained(ASR.dir, dtype=torch.bfloat16).to(device).eval()
    report(4, "Загружаю модель времени слов")
    align = AutoModelForTokenClassification.from_pretrained(ALIGN.dir, dtype=torch.bfloat16).to(device).eval()
    _loaded.update(asr=asr, asr_proc=AutoProcessor.from_pretrained(ASR.dir), align=align,
                   align_proc=AutoProcessor.from_pretrained(ALIGN.dir), vad=onnx_asr.load_vad("silero", VAD.dir),
                   device="видеокарте" if cuda else "процессоре")
    return _loaded


def speech_chunks(vad, audio: np.ndarray) -> list[tuple[int, int]]:
    """Где в звуке речь: отрывки (начало, конец) в отсчётах, каждый до CHUNK_S секунд."""
    if len(audio) < RATE // 4:
        return []
    if hasattr(vad, "segment_batch"):                      # onnx-asr до 0.13: отрывки в отсчётах
        segments = list(next(iter(vad.segment_batch(audio[None, :], np.array([len(audio)], dtype=np.int64), RATE))))
    else:                                                  # onnx-asr 0.13 и новее: отрывки в секундах
        mono = np.ascontiguousarray(audio, dtype=np.float32)
        segments = [(a * RATE, b * RATE) for a, b in vad.segment(mono, sample_rate=RATE)]
    out: list[list[int]] = []
    for a, b in segments:
        a, b = int(a), int(b)
        while b - a > CHUNK_S * RATE:                      # очень длинная речь без пауз — режем ровно
            out.append([a, a + int(CHUNK_S * RATE)])
            a += int(CHUNK_S * RATE)
        if out and a - out[-1][1] <= GAP_S * RATE and b - out[-1][0] <= CHUNK_S * RATE:
            out[-1][1] = b
        else:
            out.append([a, b])
    pad = int(PAD_S * RATE)
    return [(max(0, a - pad), min(len(audio), b + pad)) for a, b in out]


_NORM = re.compile(r"[^\w']+", re.UNICODE)


def _with_punctuation(transcript: str, items: list[dict]) -> list[tuple[float, float, str]]:
    """Время слов от выравнивателя приходит без знаков препинания — берём слова из текста с ними."""
    tokens = transcript.split()
    out, k = [], 0
    for item in items:
        word = _NORM.sub("", str(item["text"])).lower()
        found = None
        for j in range(k, min(len(tokens), k + 4)):        # слово впереди, но недалеко
            if _NORM.sub("", tokens[j]).lower() == word:
                found = j
                break
        text = item["text"]
        if found is not None:
            text, k = tokens[found], found + 1
        out.append((float(item["start_time"]), float(item["end_time"]), text))
    return out


def transcribe(report, clips: list[tuple[str, int, int, int]]) -> tuple[list[dict], str]:
    """clips: (файл, начало в файле, длина, позиция на таймлайне) в мс. Возвращает (реплики во времени таймлайна, где считалось)."""
    import torch
    m = _models(report)
    total_ms = sum(d for _p, _s, d, _t in clips) or 1
    done_ms = 0
    cues: list[dict] = []
    for path, src_in, duration, timeline_start in clips:
        report.check()
        report(5 + int(done_ms / total_ms * 95), "Читаю звук")
        audio = load_audio(path, src_in, duration)
        words: list[tuple[int, int, str]] = []
        chunks = speech_chunks(m["vad"], audio)
        for n, (a, b) in enumerate(chunks):
            report.check()
            report(5 + int((done_ms + a / RATE * 1000) / total_ms * 95), f"Распознаю речь · отрывок {n + 1} из {len(chunks)}")
            piece = audio[a:b]
            inputs = m["asr_proc"].apply_transcription_request(audio=piece, language=LANGUAGE)
            inputs = inputs.to(m["asr"].device, m["asr"].dtype)
            with torch.inference_mode():
                out = m["asr"].generate(**inputs, max_new_tokens=512)
            text = m["asr_proc"].decode(out[:, inputs["input_ids"].shape[1]:], return_format="transcription_only")[0].strip()
            if not text:
                continue
            ai, lists = m["align_proc"].prepare_forced_aligner_inputs(audio=piece, transcript=text, language=LANGUAGE)
            ai = ai.to(m["align"].device, m["align"].dtype)
            with torch.inference_mode():
                logits = m["align"](**ai).logits
            items = m["align_proc"].decode_forced_alignment(logits=logits, input_ids=ai["input_ids"], word_lists=lists,
                                                            timestamp_token_id=m["align"].config.timestamp_token_id)[0]
            offset = a / RATE
            for s, e, w in _with_punctuation(text, items):
                start = int(round((offset + s) * 1000))
                end = max(start + 60, int(round((offset + e) * 1000)))
                words.append((start, end, w))
        for cue in cues_from_words(words):
            start = min(cue["start"], duration - 100)
            end = min(cue["end"], duration)
            if end - start >= 100:
                cues.append({"start": timeline_start + start, "end": timeline_start + end, "text": cue["text"]})
        done_ms += duration
    cues.sort(key=lambda c: c["start"])
    for a, b in zip(cues, cues[1:]):   # клипы на разных дорожках могут пересечься
        a["end"] = min(a["end"], b["start"])
    report(100, "Готово")
    return [c for c in cues if c["end"] - c["start"] >= 100], m["device"]
