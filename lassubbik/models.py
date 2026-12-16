"""Модели для офлайн-работы: что нужно скачать, куда положить, и сама загрузка с докачкой."""
from __future__ import annotations

import json
import os
import threading
import time
from collections import deque
import urllib.error
import urllib.request
from dataclasses import dataclass

from .paths import MODELS_DIR

# Если основной сайт недоступен, пробуем зеркало.
HF_HOSTS = ("https://huggingface.co", "https://hf-mirror.com")


@dataclass(frozen=True)
class ModelSpec:
    title: str
    folder: str
    repo: str
    files: tuple[tuple[str, int], ...]   # (имя файла, размер в байтах)
    urls: tuple[str, ...] = ()           # свои адреса папки с файлами (если модель лежит не на Hugging Face)

    @property
    def dir(self) -> str:
        return os.path.join(MODELS_DIR, self.folder)

    def path(self, name: str | None = None) -> str:
        return os.path.join(self.dir, name or self.files[-1][0])

    def missing(self) -> list[tuple[str, int]]:
        return [(n, s) for n, s in self.files if not os.path.exists(self.path(n))]

    @property
    def ready(self) -> bool:
        # скачанная модель никуда не девается: найдя её файлы один раз, диск больше не спрашиваем — эту проверку
        # зовут на каждое движение маски, а на медленном диске (или под антивирусом) она занимала сотни миллисекунд
        if self.folder in _READY:
            return True
        if self.missing():
            return False
        _READY.add(self.folder)
        return True


_READY: set[str] = set()                 # модели, все файлы которых уже нашлись на диске


ASR = ModelSpec(
    "Распознавание речи — Qwen3-ASR 1.7B", "qwen3-asr-1.7b", "Qwen/Qwen3-ASR-1.7B-hf",
    (("config.json", 2_399), ("generation_config.json", 165), ("chat_template.jinja", 1_434),
     ("processor_config.json", 487), ("tokenizer.json", 11_429_653), ("tokenizer_config.json", 998),
     ("model.safetensors", 4_076_193_080)),
)
ALIGN = ModelSpec(
    "Время каждого слова — Qwen3 ForcedAligner 0.6B", "qwen3-aligner-0.6b", "Qwen/Qwen3-ForcedAligner-0.6B-hf",
    (("config.json", 248_029), ("chat_template.jinja", 551), ("processor_config.json", 487),
     ("tokenizer.json", 11_429_842), ("tokenizer_config.json", 998), ("model.safetensors", 1_835_545_960)),
)
OLD_ASR_DIR = "parakeet-tdt-0.6b-v2"      # прежняя модель распознавания: удаляется, чтобы не занимала 2,4 ГБ
VAD = ModelSpec(
    "Поиск речи в звуке — Silero VAD", "silero-vad", "istupakov/silero-vad-onnx",
    (("config.json", 30), ("silero_vad.onnx", 2_204_103)),
)
LAMA = ModelSpec(
    "Умная заливка (убирает объекты с видео) — LaMa", "lama", "Carve/LaMa-ONNX",
    (("lama_fp32.onnx", 208_044_816),),
)
SAM2 = ModelSpec(
    "Маска по форме объекта — SAM 2.1 tiny", "sam2", "onnx-community/sam2.1-hiera-tiny-ONNX",
    (("onnx/prompt_encoder_mask_decoder.onnx_data", 20_958_208), ("onnx/prompt_encoder_mask_decoder.onnx", 213_114),
     ("onnx/vision_encoder.onnx_data", 134_084_864), ("onnx/vision_encoder.onnx", 354_238)),
)
OCR = ModelSpec(
    "Чтение текста с картинки — PP-OCR", "ocr", "SWHL/RapidOCR",
    (("PP-OCRv4/en_PP-OCRv3_det_infer.onnx", 2_423_224), ("PP-OCRv3/en_PP-OCRv3_rec_infer.onnx", 8_967_018)),
)

SAM2V = ModelSpec(
    "Слежение по форме объекта — SAM 2 (видео)", "sam2-video", "facebook/sam2.1-hiera-tiny",
    (("config.json", 5_695), ("preprocessor_config.json", 683), ("processor_config.json", 95),
     ("video_preprocessor_config.json", 705), ("model.safetensors", 155_908_064)),
)
VOICE = ModelSpec(
    "Отделение голоса от музыки и звуков — BandIt v2 (CC BY-SA 4.0)", "bandit-v2-speech", "",
    (("voice_sep.onnx", 79_630_596),),
    ("https://raw.githubusercontent.com/Laserbiklb/LasSubbik/models/bandit-v2-speech",),
)
VIT = ModelSpec(
    "Слежение за быстрым объектом — VitTrack", "vittrack", "opencv/object_tracking_vittrack",
    (("object_tracking_vittrack_2023sep.onnx", 714_726),),
)


def fmt_size(n: int) -> str:
    return f"{n / 2**30:.1f} ГБ" if n >= 2**30 else f"{max(1, round(n / 2**20))} МБ"


def missing_size(specs: list[ModelSpec]) -> int:
    return sum(size for spec in specs for _name, size in spec.missing())


# ---------- загрузка ----------
THREADS = 8                 # столько соединений качают один большой файл одновременно
MULTI_MIN = 16 * 2**20      # файлы меньше этого качаются одним соединением
UA = {"User-Agent": "LasSubbik"}


def _open(url: str, start: int | None = None, end: int | None = None, timeout: float = 40):
    headers = dict(UA)
    if start is not None:
        headers["Range"] = f"bytes={start}-{'' if end is None else end - 1}"
    return urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=timeout)


def _probe(urls: list[str], check=None) -> tuple[list[str], int]:
    """Проверяет адреса: какие отвечают, умеют ли отдавать файл кусками и какой из них быстрее.

    Возвращает адреса от быстрого к медленному и размер файла (0, если докачка кусками недоступна).
    """
    timed: list[tuple[float, str]] = []
    size = 0
    for url in urls:
        if check:
            check()
        try:
            began = time.time()
            with _open(url, 0, 1 << 20, timeout=10) as resp:
                total = resp.headers.get("Content-Range", "").rpartition("/")[2]
                if resp.status != 206 or not total.isdigit():
                    continue
                got = 0
                while chunk := resp.read(1 << 16):      # маленькими порциями — чтобы «Отмена» срабатывала сразу
                    got += len(chunk)
                    if check:
                        check()
                    if time.time() - began > 20:        # сервер еле отвечает — хватит замера
                        break
            size = size or int(total)
            if int(total) == size:
                timed.append(((time.time() - began) / max(1, got), url))
        except (urllib.error.URLError, OSError, TimeoutError, ValueError):
            continue
    return [u for _t, u in sorted(timed)], size


def _fetch_single(urls: list[str], dest: str, on_bytes, check, timeout: float = 40, per_host: int = 2) -> None:
    """Одно соединение с докачкой — для маленьких файлов и серверов без поддержки кусков.
    per_host — сколько попыток подряд на один адрес, прежде чем перейти к запасному."""
    part = dest + ".part"
    last_error: Exception | None = None
    have = os.path.getsize(part) if os.path.exists(part) else 0
    on_bytes(have, resumed=True)
    for attempt in range(10):
        check()
        url = urls[(attempt // per_host) % len(urls)]
        have = os.path.getsize(part) if os.path.exists(part) else 0
        try:
            with _open(url, have if have else None, timeout=timeout) as resp:
                resumed = have and resp.status == 206
                if have and not resumed:
                    on_bytes(-have)
                    have = 0
                expected = have + int(resp.headers.get("Content-Length") or 0)
                with open(part, "ab" if resumed else "wb") as f:
                    while chunk := resp.read(1 << 18):
                        check()
                        f.write(chunk)
                        on_bytes(len(chunk))
            if expected and os.path.getsize(part) < expected:
                raise OSError("соединение оборвалось")
            os.replace(part, dest)
            return
        except urllib.error.HTTPError as exc:
            if exc.code == 416 and have:   # файл уже скачан целиком
                os.replace(part, dest)
                return
            last_error = exc
        except (urllib.error.URLError, OSError, TimeoutError) as exc:
            last_error = exc
        time.sleep(2)
    raise RuntimeError(f"Не удалось скачать {os.path.basename(dest)}. Проверьте интернет.\n({last_error})")


def _fetch(urls: list[str], dest: str, on_bytes, check) -> None:
    """Качает файл в несколько соединений с докачкой после обрыва или отмены.

    urls — основной адрес и запасные; для загрузки выбирается самый быстрый.
    Состояние кусков хранится в файле .part.json, поэтому прерванная загрузка продолжается с того же места.
    """
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    part, state_path = dest + ".part", dest + ".part.json"
    hosts, size = _probe(urls, check)
    if not hosts or size < MULTI_MIN:
        if os.path.exists(state_path):      # остатки многопоточной загрузки одним потоком не продолжить
            for leftover in (part, state_path):
                if os.path.exists(leftover):
                    os.remove(leftover)
        _fetch_single(hosts or urls, dest, on_bytes, check)
        return

    # куски: [начало, конец, сколько уже скачано до]
    segments: list[list[int]] = []
    try:
        with open(state_path, encoding="utf-8") as f:
            state = json.load(f)
        if state.get("size") == size and os.path.exists(part):
            segments = [list(map(int, seg)) for seg in state["segments"]]
    except (OSError, ValueError, KeyError, TypeError):
        pass
    if not segments:
        # файл .part без .json остался от старой версии: это непрерывное начало файла
        have = min(os.path.getsize(part), size) if os.path.exists(part) else 0
        step = max(1 << 20, (size - have + THREADS - 1) // THREADS)
        segments = [[0, have, have]] if have else []
        segments += [[a, min(size, a + step), a] for a in range(have, size, step)]
    on_bytes(sum(pos - start for start, _end, pos in segments), resumed=True)

    lock = threading.Lock()
    stop = threading.Event()
    counter = [0]
    errors: list[Exception] = []

    def save_state() -> None:
        with lock:
            data = {"size": size, "segments": segments}
            with open(state_path + ".tmp", "w", encoding="utf-8") as f:
                json.dump(data, f)
            os.replace(state_path + ".tmp", state_path)

    def worker(index: int, seg: list[int], out) -> None:
        failures = 0
        while seg[2] < seg[1] and not stop.is_set():
            url = hosts[(index + failures) % len(hosts)] if failures else hosts[0]
            try:
                with _open(url, seg[2], seg[1]) as resp:
                    if resp.status != 206:
                        raise OSError("сервер не отдаёт файл кусками")
                    while not stop.is_set():
                        chunk = resp.read(1 << 18)
                        if not chunk:
                            break
                        chunk = chunk[: seg[1] - seg[2]]
                        with lock:
                            if stop.is_set():          # отмена: файл уже закрывается, писать нельзя
                                return
                            out.seek(seg[2])
                            out.write(chunk)
                            seg[2] += len(chunk)
                            counter[0] += len(chunk)
                        failures = 0
            except (urllib.error.URLError, OSError, TimeoutError) as exc:
                failures += 1
                if failures >= 12:
                    errors.append(exc)
                    stop.set()
                    return
                stop.wait(min(20, 2 * failures))

    with open(part, "r+b" if os.path.exists(part) else "w+b") as out:
        threads = [threading.Thread(target=worker, args=(i, seg, out), daemon=True)
                   for i, seg in enumerate(segments) if seg[2] < seg[1]]
        for th in threads:
            th.start()
        last_save = time.time()
        try:
            while any(th.is_alive() for th in threads):
                time.sleep(0.25)
                with lock:
                    delta, counter[0] = counter[0], 0
                if delta:
                    on_bytes(delta)
                if time.time() - last_save > 3:
                    save_state()
                    last_save = time.time()
                check()
        finally:
            with lock:                           # после этого ни один поток уже ничего не запишет
                stop.set()
                out.flush()
            deadline = time.time() + 2           # не ждём зависшие соединения: потоки фоновые, сами отвалятся
            for th in threads:
                th.join(max(0.0, deadline - time.time()))
            save_state()
    with lock:
        delta, counter[0] = counter[0], 0
    if delta:
        on_bytes(delta)
    if errors or any(pos < end for _start, end, pos in segments):
        raise RuntimeError(f"Не удалось скачать {os.path.basename(dest)}. Проверьте интернет и нажмите кнопку ещё раз — "
                           f"загрузка продолжится с того же места.\n({errors[0] if errors else 'соединение оборвалось'})")
    os.replace(part, dest)
    os.remove(state_path)


def prepare(report, specs: list[ModelSpec]) -> bool:
    """Фоновая задача: докачивает недостающие модели."""
    todo = [(spec, name, size) for spec in specs for name, size in spec.missing()]
    total = sum(size for *_x, size in todo)
    done = 0
    label = ""
    window: deque = deque()   # (время, скачано) за последние секунды — для скорости

    def progress(n: int, resumed: bool = False) -> None:
        nonlocal done
        done += n
        now = time.time()
        if resumed or n < 0:
            window.clear()
        window.append((now, done))
        while len(window) > 2 and now - window[0][0] > 8:
            window.popleft()
        text = f"{label} · {fmt_size(max(0, done))} из {fmt_size(total)}"
        span = now - window[0][0]
        if span >= 1.5:
            speed = (done - window[0][1]) / span
            if speed > 0:
                left = max(0, total - done) / speed
                eta = f"{int(left // 3600)} ч {int(left % 3600 // 60)} мин" if left >= 3600 else \
                    f"{int(left // 60)} мин" if left >= 60 else "меньше минуты"
                text += f" · {speed / 2**20:.1f} МБ/с · осталось {eta}"
        report(min(99, int(done / max(1, total) * 100)), text)

    for spec, name, size in todo:
        label = spec.title
        urls = [f"{base}/{name}" for base in spec.urls] or \
            [f"{host}/{spec.repo}/resolve/main/{name}" for host in HF_HOSTS]
        _fetch(urls, spec.path(name), progress, report.check)
    report(100, "Готово")
    return True
