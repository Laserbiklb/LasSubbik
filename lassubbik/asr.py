"""Автосубтитры: звук из видео → Parakeet TDT → реплики с таймингами."""
from __future__ import annotations

import numpy as np

from .models import ASR, VAD

RATE = 16000
MAX_CHARS = 84          # две строки по 42 знака
MAX_CUE_MS = 6000
MIN_CUE_MS = 700
PAUSE_MS = 700          # такая пауза между словами всегда начинает новую реплику
SENTENCE_END = (".", "?", "!", "…")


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


def words_from_segments(segments) -> list[tuple[int, int, str]]:
    """Сегменты распознавания → слова (начало мс, конец мс, текст)."""
    words: list[tuple[int, int, str]] = []
    for seg in segments:
        seg_start, seg_end = int(seg.start * 1000), int(seg.end * 1000)
        seg_words: list[list] = []
        for token, ts in zip(seg.tokens or [], seg.timestamps or []):
            t = min(seg_end, seg_start + int(ts * 1000))
            if token.startswith(" ") or not seg_words:
                seg_words.append([t, token.strip()])
            else:
                seg_words[-1][1] += token
        for i, (t, text) in enumerate(seg_words):
            nxt = seg_words[i + 1][0] if i + 1 < len(seg_words) else max(seg_end, t + 200)
            if text:
                # длину слова оцениваем по числу букв, чтобы паузы внутри сегмента оставались видны
                words.append((t, max(t + 60, min(nxt, t + 200 + 80 * len(text))), text))
    return words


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
    """Фоновая задача: автосубтитры на видеокарте или процессоре — на том, что на этом компьютере быстрее.

    speeds — замеры прошлых запусков {"gpu": секунд звука в секунду, "cpu": …}. Незамеренный способ пробуем один раз.
    Возвращает {"cues", "device", "seconds", "speed", "note"}.
    """
    import time

    from . import gpu_runtime
    from .tasks import Cancelled
    total = sum(d for _p, _s, d, _t in clips) / 1000.0
    use_gpu = gpu_runtime.dml_ready()           # автосубтитры на видеокарте идут через DirectML
    if use_gpu and "gpu" in speeds:
        # видеокарту уже мерили: если процессор ещё нет — меряем его; иначе берём того, кто быстрее
        use_gpu = "cpu" in speeds and speeds["gpu"] >= speeds["cpu"]
    note = ""
    started = time.time()
    if use_gpu:
        try:
            cues = _transcribe_gpu(report, clips)
            took = time.time() - started
            return {"cues": cues, "device": "gpu", "seconds": took, "speed": total / max(0.1, took), "note": ""}
        except Cancelled:
            raise
        except Exception as exc:  # noqa: BLE001 — видеокарта не справилась: считаем на процессоре
            note = str(exc)
            started = time.time()
    cues = transcribe(report, clips)
    took = time.time() - started
    return {"cues": cues, "device": "cpu", "seconds": took, "speed": total / max(0.1, took), "note": note, "gpu_failed": bool(note)}


def _transcribe_gpu(report, clips) -> list[dict]:
    """Запускает asr_worker.py с библиотекой для видеокарты и передаёт его прогресс."""
    import json
    import os
    import subprocess
    import sys

    from . import gpu_runtime
    from .paths import APP_DIR
    from .tasks import Cancelled
    env = dict(os.environ)
    env["PYTHONPATH"] = os.pathsep.join([gpu_runtime.DML_DIR, APP_DIR, env.get("PYTHONPATH", "")])
    env["PYTHONIOENCODING"] = "utf-8"
    with open(gpu_runtime.LOG, "ab") as log:
        proc = subprocess.Popen([sys.executable, "-m", "lassubbik.asr_worker"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                stderr=log, env=env, cwd=APP_DIR, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        try:
            proc.stdin.write(json.dumps([list(c) for c in clips]).encode("utf-8"))
            proc.stdin.close()
            for raw in proc.stdout:
                line = raw.decode("utf-8", "replace").rstrip("\r\n")
                try:
                    report.check()
                except Cancelled:
                    proc.kill()
                    raise
                if line.startswith("P "):
                    parts = line.split(" ", 2)
                    report(int(parts[1]), (parts[2] if len(parts) > 2 else "") + " · видеокарта")
                elif line.startswith("R "):
                    return json.loads(line[2:])
                elif line.startswith("E "):
                    raise RuntimeError(line[2:])
            raise RuntimeError("процесс распознавания завершился без результата")
        finally:
            if proc.poll() is None:
                proc.kill()


def transcribe(report, clips: list[tuple[str, int, int, int]], providers: list | None = None) -> list[dict]:
    """Фоновая задача. clips: (файл, начало в файле, длина, позиция на таймлайне) в мс.

    Возвращает реплики [{start, end, text}] во времени таймлайна.
    """
    import onnx_asr

    report(1, "Загружаю модель распознавания")
    extra = {}
    if providers:                              # видеокарта через DirectML требует таких настроек
        import onnxruntime as ort
        options = ort.SessionOptions()
        options.enable_mem_pattern = False
        options.execution_mode = ort.ExecutionMode.ORT_SEQUENTIAL
        extra = {"providers": providers, "sess_options": options}
    model = onnx_asr.load_model("nemo-parakeet-tdt-0.6b-v2", ASR.dir, **extra)
    vad = onnx_asr.load_vad("silero", VAD.dir)
    recognizer = model.with_vad(vad).with_timestamps()

    total_ms = sum(d for _p, _s, d, _t in clips) or 1
    done_ms = 0
    cues: list[dict] = []
    for path, src_in, duration, timeline_start in clips:
        report.check()
        report(5 + int(done_ms / total_ms * 95), "Читаю звук")
        audio = load_audio(path, src_in, duration)
        segments = []
        if len(audio) > RATE // 4:
            for seg in recognizer.recognize(audio, sample_rate=RATE):
                report.check()
                segments.append(seg)
                pos = done_ms + min(duration, int(seg.end * 1000))
                report(5 + int(pos / total_ms * 95), "Распознаю речь")
        for cue in cues_from_words(words_from_segments(segments)):
            start = min(cue["start"], duration - 100)
            end = min(cue["end"], duration)
            if end - start >= 100:
                cues.append({"start": timeline_start + start, "end": timeline_start + end, "text": cue["text"]})
        done_ms += duration
    cues.sort(key=lambda c: c["start"])
    for a, b in zip(cues, cues[1:]):   # клипы на разных дорожках могут пересечься
        a["end"] = min(a["end"], b["start"])
    report(100, "Готово")
    return [c for c in cues if c["end"] - c["start"] >= 100]
