"""Отдельный процесс: отделяет речь от остального звука (музыка, эффекты) нейросетью BandIt v2.

Запускается с обычным onnxruntime (процессор) или с onnxruntime-directml / onnxruntime-gpu (видеокарта): нужная
библиотека подключается через PYTHONPATH, как у умной заливки. На входе (stdin) — JSON задания, на выходе (stdout)
строки: «P процент текст», в конце «R json» или «E ошибка».

Звук берётся из служебной копии программы (44,1 кГц, 16 бит, стерео) — ровно тот, что играет на таймлайне.
Сеть обучена на 48 кГц: звук переводится в 48 кГц, сеть находит речь, речь переводится обратно в 44,1 кГц.
Фон = исходный звук минус речь — поэтому голос и фон вместе дают исходный звук точь-в-точь.
"""
import json
import os
import sys
import time

import numpy as np

SR_IN = 44100                 # служебная копия звука в программе
SR_NET = 48000                # на этой частоте обучена сеть
N_FFT, HOP = 2048, 512
CHUNK = SR_NET * 8            # сеть обучена на кусках по 8 секунд
STEP = SR_NET * 4             # куски перекрываются наполовину и плавно сшиваются
FRAMES = 1 + CHUNK // HOP     # столбцов спектра в куске
WIN = (0.5 - 0.5 * np.cos(2 * np.pi * np.arange(N_FFT) / N_FFT)).astype(np.float32)   # окно Ханна
NORM = np.float32(np.sqrt((WIN ** 2).sum()))                                          # как у torchaudio (normalized)


def say(line: str) -> None:
    sys.stdout.write(line.replace("\n", " ") + "\n")
    sys.stdout.flush()


def stft(x: np.ndarray) -> np.ndarray:
    """[каналы, отсчёты] → [каналы, столбцы, частоты], как torchaudio.Spectrogram(center, reflect, normalized)."""
    pad = N_FFT // 2
    xp = np.pad(x, ((0, 0), (pad, pad)), mode="reflect")
    count = 1 + (xp.shape[1] - N_FFT) // HOP
    idx = np.arange(N_FFT)[None, :] + HOP * np.arange(count)[:, None]
    return (np.fft.rfft(xp[:, idx] * WIN, axis=-1) / NORM).astype(np.complex64)


_WSUM: dict[int, np.ndarray] = {}


def istft(spec: np.ndarray, length: int) -> np.ndarray:
    frames = np.fft.irfft(spec * NORM, n=N_FFT, axis=-1).astype(np.float32) * WIN
    channels, count, _ = frames.shape
    total = N_FFT + HOP * (count - 1)
    out = np.zeros((channels, total), np.float32)
    if count not in _WSUM:
        w = np.zeros(total, np.float32)
        for t in range(count):
            w[t * HOP:t * HOP + N_FFT] += WIN ** 2
        _WSUM[count] = np.maximum(w, 1e-8)
    for t in range(count):
        out[:, t * HOP:t * HOP + N_FFT] += frames[:, t]
    out /= _WSUM[count]
    pad = N_FFT // 2
    return out[:, pad:pad + length]


def resample(x: np.ndarray, src: int, dst: int) -> np.ndarray:
    """Перевод частоты через libswresample (PyAV). [каналы, отсчёты] float32 → то же на новой частоте.
    Проверено: туда-обратно звук возвращается без сдвига по времени."""
    import av
    r = av.AudioResampler(format="flt", layout="stereo", rate=dst)
    parts, pts, step = [], 0, src * 10
    for s in range(0, x.shape[1], step):
        seg = np.ascontiguousarray(x[:, s:s + step].T.reshape(1, -1).astype(np.float32))
        frame = av.AudioFrame.from_ndarray(seg, format="flt", layout="stereo")
        frame.sample_rate, frame.pts = src, pts
        pts += seg.shape[1] // 2
        parts += [f.to_ndarray().reshape(-1, 2) for f in r.resample(frame)]
    parts += [f.to_ndarray().reshape(-1, 2) for f in r.resample(None)]
    y = np.concatenate(parts).T if parts else np.zeros((2, 0), np.float32)
    want = int(round(x.shape[1] * dst / src))
    if y.shape[1] < want:
        y = np.pad(y, ((0, 0), (0, want - y.shape[1])))
    return np.ascontiguousarray(y[:, :want])


def write_flac(path: str, data: np.ndarray) -> None:
    """[2, отсчёты] int16 → FLAC (без потерь, примерно вдвое меньше WAV)."""
    import av
    tmp = path + ".part.flac"
    with av.open(tmp, "w") as container:
        stream = container.add_stream("flac", rate=SR_IN, layout="stereo")
        stream.format = "s16"
        for s in range(0, data.shape[1], SR_IN * 10):
            seg = np.ascontiguousarray(data[:, s:s + SR_IN * 10].T.reshape(1, -1))
            frame = av.AudioFrame.from_ndarray(seg, format="s16", layout="stereo")
            frame.sample_rate = SR_IN
            for packet in stream.encode(frame):
                container.mux(packet)
        for packet in stream.encode(None):
            container.mux(packet)
    os.replace(tmp, path)


def cuda_libraries() -> None:
    from lassubbik.lama_worker import cuda_libraries as load
    load()


def open_session(model: str, kind: str):
    """Сеанс сети: kind — "cuda", "dml" или "cpu". Число каналов и длина куска закреплены — так быстрее."""
    if kind == "cuda" and sys.platform == "win32":
        cuda_libraries()
    import onnxruntime as ort
    options = ort.SessionOptions()
    options.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_ALL
    options.add_free_dimension_override_by_name("batch", 2)
    options.add_free_dimension_override_by_name("time", FRAMES)
    available = ort.get_available_providers()
    if kind == "cuda":
        if "CUDAExecutionProvider" not in available:
            raise RuntimeError("в этом onnxruntime нет CUDA")
        providers = ["CUDAExecutionProvider"]
    elif kind == "dml":
        if "DmlExecutionProvider" not in available:
            raise RuntimeError("в этом onnxruntime нет DirectML")
        providers = ["DmlExecutionProvider"]
        options.enable_mem_pattern = False             # так требует DirectML
        options.execution_mode = ort.ExecutionMode.ORT_SEQUENTIAL
    else:
        providers = []
        options.intra_op_num_threads = max(1, os.cpu_count() or 1)
    session = ort.InferenceSession(model, sess_options=options, providers=providers + ["CPUExecutionProvider"])
    used = session.get_providers()[0]
    if kind == "cuda" and used != "CUDAExecutionProvider":
        raise RuntimeError(f"CUDA не завелась, считает {used}")
    if kind == "dml" and used != "DmlExecutionProvider":
        raise RuntimeError(f"DirectML не завёлся, считает {used}")
    return session, used


def masks(session, spec: np.ndarray) -> np.ndarray:
    """Комплексная маска речи для спектра [2, FRAMES, 1025]."""
    feed = np.stack([spec.real, spec.imag], -1).astype(np.float32)
    m = session.run(None, {"spec": feed})[0]
    if not np.isfinite(m).all():
        raise RuntimeError("сеть вернула испорченные числа")
    return m[..., 0] + 1j * m[..., 1]


def check_gpu(session, model: str) -> None:
    """Видеокарта иногда считает такие сети неверно — сверяем один кусок с процессором."""
    rng = np.random.default_rng(0)
    probe = stft((rng.standard_normal((2, CHUNK)) * 0.05).astype(np.float32))
    gpu = masks(session, probe)
    cpu_session, _ = open_session(model, "cpu")
    cpu = masks(cpu_session, probe)
    err = float(np.abs(gpu - cpu).max()) / max(1e-6, float(np.abs(cpu).max()))
    if err > 0.02:
        raise RuntimeError(f"видеокарта считает с ошибкой ({err:.3f}) — нужен процессор")


def main() -> int:
    try:
        sys.stdout.reconfigure(encoding="utf-8")
        job = json.loads(sys.stdin.buffer.read().decode("utf-8"))
        started = time.time()
        session, used = open_session(job["model"], job["kind"])
        if job["kind"] != "cpu":
            check_gpu(session, job["model"])
        say(f"P 1 Звук · {used}")
        pcm = np.memmap(job["pcm"], dtype=np.int16, mode="r").reshape(-1, 2)
        a, n = int(job["start"]), int(job["count"])
        source = np.zeros((2, n), np.int16)                # клип может выходить за конец звука — там тишина
        have = max(0, min(n, len(pcm) - a))
        if have:
            source[:, :have] = np.asarray(pcm[a:a + have]).T
        del pcm
        x = resample(source.astype(np.float32) / 32768.0, SR_IN, SR_NET)     # длинный ролик — экономим память
        total = x.shape[1]
        padded = CHUNK if total <= CHUNK else STEP * int(np.ceil((total - CHUNK) / STEP)) + CHUNK
        xp = np.zeros((2, padded), np.float32)
        xp[:, :total] = x
        del x
        starts = list(range(0, padded - CHUNK + 1, STEP))
        fade = np.hanning(CHUNK).astype(np.float32)
        voice = np.zeros_like(xp)
        weight = np.zeros(padded, np.float32)
        for i, s in enumerate(starts):
            seg = xp[:, s:s + CHUNK]
            spec = stft(seg)
            part = istft(spec * masks(session, spec), CHUNK)
            w = fade.copy()
            if i == 0:
                w[:STEP] = 1
            if i == len(starts) - 1:
                w[STEP:] = 1
            voice[:, s:s + CHUNK] += part * w
            weight[s:s + CHUNK] += w
            done = (i + 1) / len(starts)
            spent = time.time() - started
            left = spent / done * (1 - done)
            eta = f" · осталось ~{int(left // 60)} мин" if left >= 60 else f" · осталось ~{max(5, int(left))} с"
            say(f"P {int(3 + done * 92)} Отделяю голос{eta}")
        voice = voice[:, :total] / np.maximum(weight[:total], 1e-4)
        voice = resample(voice, SR_NET, SR_IN)[:, :n]
        say("P 96 Сохраняю голос и фон")
        voice16 = np.clip(np.rint(voice * 32768.0), -32768, 32767).astype(np.int16)
        background = np.clip(source.astype(np.int32) - voice16.astype(np.int32), -32768, 32767).astype(np.int16)
        write_flac(job["voice_out"], voice16)
        write_flac(job["bg_out"], background)
        say("R " + json.dumps({"provider": used, "seconds": time.time() - started}))
        return 0
    except Exception as exc:  # noqa: BLE001
        say("E " + f"{type(exc).__name__}: {exc}"[:900])
        return 3


if __name__ == "__main__":
    sys.exit(main())
