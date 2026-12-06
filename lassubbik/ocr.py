"""Поиск вшитых в картинку субтитров: находим строки текста в кадре и читаем их (английский).

Считает процессор или видеокарта (отдельный процесс ocr_worker.py с onnxruntime для CUDA или DirectML) —
что на этом компьютере быстрее, программа замеряет сама и запоминает."""
from __future__ import annotations

import difflib

import numpy as np

from .inpaint import _resize
from .models import OCR
from .tasks import Reporter

WIDTH = 960               # ширина копии кадра для поиска текста
STEP_MS = 160             # как часто смотрим кадры
MIN_MS = 350              # надпись короче этого субтитром не считаем
_MEAN = np.array([0.485, 0.456, 0.406], dtype=np.float32)
_STD = np.array([0.229, 0.224, 0.225], dtype=np.float32)


PROVIDERS: list = ["CPUExecutionProvider"]     # в процессе-помощнике заменяется на видеокарту
FIRST = "CPUExecutionProvider"


class Ocr:
    def __init__(self) -> None:
        import onnxruntime as ort
        self.det = ort.InferenceSession(OCR.path(OCR.files[0][0]), providers=PROVIDERS)
        self.rec = ort.InferenceSession(OCR.path(OCR.files[1][0]), providers=PROVIDERS)
        if FIRST not in self.det.get_providers():
            raise RuntimeError(f"{FIRST} не завёлся")
        chars = self.rec.get_modelmeta().custom_metadata_map["character"].split("\n")
        while chars and chars[-1] == "":
            chars.pop()
        self.labels = [""] + chars + [" "]

    def lines(self, rgb: np.ndarray) -> list[tuple[int, int, int, int]]:
        """Рамки строк текста (x0, y0, x1, y1) в картинке rgb."""
        h, w = rgb.shape[:2]
        ph, pw = -(-h // 32) * 32, -(-w // 32) * 32
        x = np.zeros((ph, pw, 3), dtype=np.float32)
        x[:h, :w] = (rgb[..., ::-1] / 255.0 - _MEAN) / _STD
        prob = self.det.run(None, {"x": x.transpose(2, 0, 1)[None]})[0][0, 0, :h, :w]
        text = prob > 0.3
        out = []
        for y0, y1 in _runs(text.sum(axis=1) >= 4, gap=1):
            if y1 - y0 < 5:
                continue
            band = text[y0:y1]
            height = y1 - y0
            for x0, x1 in _runs(band.sum(axis=0) >= 1, gap=int(height * 2.5)):
                if x1 - x0 < height:                       # одиночный значок, а не строка
                    continue
                rows = np.flatnonzero(band[:, x0:x1].any(axis=1))
                a, b = y0 + int(rows[0]), y0 + int(rows[-1]) + 1
                grow_y, grow_x = int((b - a) * 0.45) + 2, int((b - a) * 0.5) + 2    # сеть отмечает строку с запасом внутрь
                out.append((max(0, x0 - grow_x), max(0, a - grow_y), min(w, x1 + grow_x), min(h, b + grow_y)))
        return out

    def read(self, rgb: np.ndarray) -> tuple[str, float]:
        """Текст одной строки и уверенность 0…1."""
        h, w = rgb.shape[:2]
        new_w = int(np.clip(round(w * 48 / max(1, h)), 16, 1600))
        x = (_resize(rgb, new_w, 48)[..., ::-1].astype(np.float32) / 255.0 - 0.5) / 0.5
        probs = self.rec.run(None, {"x": np.ascontiguousarray(x.transpose(2, 0, 1)[None])})[0][0]
        ids, conf = probs.argmax(axis=1), probs.max(axis=1)
        chars, scores, last = [], [], 0
        for i, c in zip(ids, conf):
            if i != 0 and i != last:
                chars.append(self.labels[i])
                scores.append(float(c))
            last = i
        return "".join(chars).strip(), (float(np.mean(scores)) if scores else 0.0)


def _runs(flags: np.ndarray, gap: int) -> list[tuple[int, int]]:
    """Отрезки подряд идущих истинных значений; разрывы не длиннее gap склеиваются."""
    idx = np.flatnonzero(flags)
    if idx.size == 0:
        return []
    out, start, prev = [], int(idx[0]), int(idx[0])
    for i in idx[1:]:
        i = int(i)
        if i - prev > gap + 1:
            out.append((start, prev + 1))
            start = i
        prev = i
    out.append((start, prev + 1))
    return out


def _same(a: str, b: str) -> bool:
    a, b = a.lower(), b.lower()
    return a == b or difflib.SequenceMatcher(None, a, b).ratio() >= 0.7


def _overlap(a: list, b: list) -> bool:
    return min(a[2], b[2]) > max(a[0], b[0]) and min(a[3], b[3]) > max(a[1], b[1])


def find_hardsubs(report: Reporter, path: str, src_from: int, src_to: int, region: list) -> list[dict]:
    """Ищет вшитые субтитры в исходнике на отрезке src_from…src_to (мс) внутри region = [x0, y0, x1, y1] в долях кадра.

    Возвращает [{"start", "end" (мс исходника), "text", "box": [x0, y0, x1, y1] в долях кадра,
                 "keys": [(мс, рамка), …] — где надпись на каждом кадре, если она двигается}].

    Сначала кадры просматриваются с шагом STEP_MS (читать буквы на каждом кадре слишком долго). Потом у каждой
    найденной надписи уточняется первый и последний кадр, а если она едет — её место на каждом кадре
    (там уже только ищется рамка текста рядом с прошлым местом, без чтения букв — это быстро).
    """
    import av
    report(0, "Загрузка…")
    ocr = Ocr()
    open_: list[dict] = []        # надписи, которые видны прямо сейчас
    found: list[dict] = []
    span = max(1, src_to - src_from)
    with av.open(path) as container:
        stream = container.streams.video[0]
        stream.thread_type = "AUTO"
        height = max(2, int(round(WIDTH * stream.height / max(1, stream.width) / 2)) * 2)
        rx0, ry0, rx1, ry1 = int(region[0] * WIDTH), int(region[1] * height), int(region[2] * WIDTH), int(region[3] * height)
        container.seek(int(max(0, src_from) * 1000), backward=True)
        next_ms, last_view, last_items = src_from, None, []
        for frame in container.decode(stream):
            report.check()
            ms = int(round((frame.time or 0) * 1000))
            if ms > src_to:
                break
            if ms < next_ms:
                continue
            next_ms = ms + STEP_MS
            view = frame.reformat(WIDTH, height, "rgb24").to_ndarray()[ry0:ry1, rx0:rx1]
            small = view[::4, ::4].astype(np.int16)
            if last_view is not None and float(np.abs(small - last_view).mean()) < 0.6:
                items = last_items                           # картинка не изменилась — читать заново незачем
            else:
                items = []
                for x0, y0, x1, y1 in ocr.lines(view):
                    text, conf = ocr.read(view[y0:y1, x0:x1])
                    if conf >= 0.6 and sum(ch.isalpha() for ch in text) >= 2:
                        items.append({"text": text, "box": [(rx0 + x0) / WIDTH, (ry0 + y0) / height, (rx0 + x1) / WIDTH, (ry0 + y1) / height]})
                items = _join_lines(items)
            last_view, last_items = small, items
            still = []
            for item in items:
                match = next((o for o in open_ if _overlap(o["box"], item["box"]) and _same(o["texts"][-1], item["text"])), None)
                if match is None:          # та же надпись, но уехала из прежней рамки — это движение, а не новая надпись
                    match = next((o for o in open_ if _same(o["texts"][-1], item["text"])
                                  and _near(o["track"][-1][1], item["box"])), None)
                if match:
                    open_.remove(match)
                    match["end"] = ms
                    match["texts"].append(item["text"])
                    match["track"].append((ms, item["box"]))
                    b = match["box"]
                    match["box"] = [min(b[0], item["box"][0]), min(b[1], item["box"][1]), max(b[2], item["box"][2]), max(b[3], item["box"][3])]
                    still.append(match)
                else:
                    still.append({"start": ms, "end": ms, "texts": [item["text"]], "box": item["box"], "track": [(ms, item["box"])]})
            found += open_                                   # эти надписи с экрана пропали
            open_ = still
            report(min(99, (ms - src_from) * 100 // span), f"Поиск вшитых субтитров… найдено: {len(found) + len(open_)}")
    found += open_
    found = [f for f in sorted(found, key=lambda f: f["start"]) if f["end"] - f["start"] + STEP_MS >= MIN_MS]
    out = []
    with av.open(path) as container:
        frames = _Frames(container, height)
        for n, f in enumerate(found):
            report(99, f"Уточняю кадры надписей · {n + 1} из {len(found)}")
            text = max(dict.fromkeys(f["texts"]), key=f["texts"].count)    # тот вариант, что читался чаще всего (при равенстве — первый)
            item = {"text": text, "box": f["box"]}
            item.update(_refine(ocr, frames, f, src_from, src_to, report))
            out.append(item)
    report(100, "Готово")
    return out


def _near(a: list, b: list) -> bool:
    """Рамки одной и той же надписи на соседних проверках: похожего размера и недалеко друг от друга."""
    ha, hb = a[3] - a[1], b[3] - b[1]
    if not (0.6 < (hb / max(1e-6, ha)) < 1.6):
        return False
    dx = abs((a[0] + a[2]) / 2 - (b[0] + b[2]) / 2)
    dy = abs((a[1] + a[3]) / 2 - (b[1] + b[3]) / 2)
    return dx < 0.4 and dy < 0.4


class _Frames:
    """Кадры исходника в уменьшенном виде (как при поиске) — подряд на отрезке, с запасом назад."""

    def __init__(self, container, height: int) -> None:
        self.container, self.height = container, height
        self.stream = container.streams.video[0]
        self.stream.thread_type = "AUTO"

    def between(self, a_ms: float, b_ms: float, check) -> list[tuple[int, np.ndarray]]:
        """[(мс, картинка)] всех кадров, которые начинаются на отрезке [a_ms, b_ms]."""
        self.container.seek(int(max(0, a_ms - 1500) * 1000), backward=True)
        out = []
        for frame in self.container.decode(self.stream):
            check()
            t = (frame.time or 0) * 1000
            if t < a_ms - 0.5:
                continue
            if t > b_ms + 0.5:
                break
            out.append((int(round(t)), frame.reformat(WIDTH, self.height, "rgb24").to_ndarray()))
        return out


def _find_near(ocr: "Ocr", view: np.ndarray, box: list, margin: float) -> list | None:
    """Рамка текста рядом с местом box (доли кадра) на картинке view или None — текста там нет."""
    h, w = view.shape[:2]
    bw, bh = box[2] - box[0], box[3] - box[1]
    mx, my = bw * margin + bh * 0.6, bh * (0.6 + margin)
    x0, y0 = max(0, int((box[0] - mx) * w)), max(0, int((box[1] - my) * h))
    x1, y1 = min(w, int(np.ceil((box[2] + mx) * w))), min(h, int(np.ceil((box[3] + my) * h)))
    if x1 - x0 < 8 or y1 - y0 < 8:
        return None
    lines = ocr.lines(view[y0:y1, x0:x1])
    hits = [((x0 + a) / w, (y0 + b) / h, (x0 + c) / w, (y0 + d) / h) for a, b, c, d in lines]
    if not hits:
        return None
    # строки той же надписи: высотой похожи на неё и стоят рядом друг с другом
    hits = [b for b in hits if bh * 0.2 < (b[3] - b[1]) < bh * 1.6]     # строки этой надписи, а не крупный фон
    if not hits:
        return None
    return [min(b[0] for b in hits), min(b[1] for b in hits), max(b[2] for b in hits), max(b[3] for b in hits)]


def _refine(ocr: "Ocr", frames: _Frames, f: dict, src_from: int, src_to: int, report) -> dict:
    """Точные первый и последний кадр надписи; если она двигается — её рамка на каждом кадре."""
    track = f["track"]
    first, last = track[0], track[-1]
    # начало: между прошлой проверкой (надписи ещё не было) и первой, где она видна — ищем делением пополам
    before = frames.between(max(src_from, first[0] - STEP_MS), first[0], report.check)
    lo, hi = 0, len(before) - 1                   # before[hi] — надпись точно есть
    while lo < hi:
        mid = (lo + hi) // 2
        if _find_near(ocr, before[mid][1], first[1], 0.5) is not None:
            hi = mid
        else:
            lo = mid + 1
    start = before[hi][0] if before else first[0]
    after = frames.between(last[0], min(src_to, last[0] + STEP_MS), report.check)
    lo, hi = 0, len(after) - 1                    # after[lo] — надпись точно есть
    while lo < hi:
        mid = (lo + hi + 1) // 2
        if _find_near(ocr, after[mid][1], last[1], 0.5) is not None:
            lo = mid
        else:
            hi = mid - 1
    if after and lo + 1 < len(after):
        end = after[lo + 1][0]                    # следующий кадр, где надписи уже нет
    else:
        step = (after[1][0] - after[0][0]) if len(after) > 1 else 33
        end = (after[lo][0] if after else last[0]) + step
    result = {"start": start, "end": min(src_to, end)}
    centres = [((b[0] + b[2]) / 2, (b[1] + b[3]) / 2) for _ms, b in track]
    moved = max(max(abs(c[0] - centres[0][0]), abs(c[1] - centres[0][1])) for c in centres)
    if moved < 0.01:                              # стоит на месте — одной рамки достаточно
        return result
    # едет: ищем рамку на каждом кадре рядом с прошлым местом (между проверками помогает прошлое движение)
    keys: list[tuple[int, list]] = []
    known = sorted(track)
    prev = list(first[1])
    velocity = (0.0, 0.0)
    for ms, view in frames.between(start, result["end"] - 1, report.check):
        guess = [prev[0] + velocity[0], prev[1] + velocity[1], prev[2] + velocity[0], prev[3] + velocity[1]]
        box = _find_near(ocr, view, guess, 0.35)
        if box is None:                           # не нашлась (размытие, вспышка) — берём между проверками по прямой
            box = _between(known, ms)
        if keys:
            velocity = ((box[0] + box[2] - prev[0] - prev[2]) / 2, (box[1] + box[3] - prev[1] - prev[3]) / 2)
        keys.append((ms, [float(v) for v in box]))
        prev = box
    if keys:
        result["keys"] = keys
        result["box"] = [min(k[1][0] for k in keys), min(k[1][1] for k in keys),
                         max(k[1][2] for k in keys), max(k[1][3] for k in keys)]
    return result


def _between(track: list, ms: int) -> list:
    if ms <= track[0][0]:
        return list(track[0][1])
    for (ta, a), (tb, b) in zip(track, track[1:]):
        if ms <= tb:
            k = (ms - ta) / max(1, tb - ta)
            return [x + (y - x) * k for x, y in zip(a, b)]
    return list(track[-1][1])


def _join_lines(items: list[dict]) -> list[dict]:
    """Строки, стоящие одна под другой, — это один субтитр в две строки."""
    items = sorted(items, key=lambda i: i["box"][1])
    out: list[dict] = []
    for item in items:
        b = item["box"]
        height = b[3] - b[1]
        prev = out[-1] if out else None
        if prev and b[1] - prev["box"][3] < height * 0.8 and min(b[2], prev["box"][2]) > max(b[0], prev["box"][0]):
            p = prev["box"]
            prev["text"] += " " + item["text"]
            prev["box"] = [min(p[0], b[0]), p[1], max(p[2], b[2]), b[3]]
        else:
            out.append({"text": item["text"], "box": list(b)})
    return out


def find_all(report: Reporter, jobs: list[tuple], region: list) -> list[dict]:
    """Фоновая задача: поиск по нескольким клипам. jobs = [(файл, начало в исходнике, конец, сдвиг на таймлайн)]."""
    out = []
    for n, (path, src_from, src_to, shift) in enumerate(jobs):
        def part(percent: int, text: str = "", n=n) -> None:
            report((n * 100 + percent) // len(jobs), text)
        part.check = report.check
        for item in find_hardsubs(part, path, src_from, src_to, region):
            moved = {"keys": [(ms + shift, box) for ms, box in item["keys"]]} if item.get("keys") else {}
            out.append({**item, "start": item["start"] + shift, "end": item["end"] + shift, **moved})
    return sorted(out, key=lambda i: i["start"])


def read_region(report: Reporter, path: str, src_ms: int, region: list) -> dict:
    """Текст в рамке region = [x0, y0, x1, y1] (доли кадра) на кадре src_ms исходника — например, сообщения на экране
    телефона. Строки одного «пузыря» склеиваются, разные пузыри идут с новой строки.

    Возвращает {"text", "box": [x0, y0, x1, y1] — где нашёлся текст, в долях кадра}."""
    from .render import ClipReader
    report(0, "Загрузка нейросети…")
    ocr = Ocr()
    report(30, "Читаю кадр…")
    reader = ClipReader(path)
    try:
        frame = reader.frame_at(int(src_ms))
        rgb = frame.to_ndarray(format="rgb24") if frame is not None else None
    finally:
        reader.close()
    if rgb is None:
        return {"text": "", "box": region}
    h, w = rgb.shape[:2]
    x0, y0 = int(max(0.0, region[0]) * w), int(max(0.0, region[1]) * h)
    x1, y1 = int(min(1.0, region[2]) * w), int(min(1.0, region[3]) * h)
    crop = rgb[y0:y1, x0:x1]
    if crop.shape[0] < 4 or crop.shape[1] < 4:
        return {"text": "", "box": region}
    # мелкий текст читается лучше, если рамку увеличить; огромную — уменьшаем, чтобы не считать долго
    k = float(np.clip(1100.0 / max(crop.shape[1], crop.shape[0] * 1.6), 0.5, 4.0))
    cw, ch = max(8, int(round(crop.shape[1] * k))), max(8, int(round(crop.shape[0] * k)))
    view = _resize(crop, cw, ch) if (cw, ch) != (crop.shape[1], crop.shape[0]) else crop
    view = np.ascontiguousarray(view[..., :3]).astype(np.uint8)
    report(60, "Распознаю текст…")
    items = []
    for a, b, c, d in ocr.lines(view):
        text, conf = ocr.read(view[b:d, a:c])
        if text and conf >= 0.35:
            items.append({"text": text, "box": [a / cw, b / ch, c / cw, d / ch]})
    blocks = _join_lines(items)
    blocks.sort(key=lambda i: (round(i["box"][1], 2), i["box"][0]))
    report(100, "Готово")
    if not blocks:
        return {"text": "", "box": region}
    bx0 = min(i["box"][0] for i in blocks)
    by0 = min(i["box"][1] for i in blocks)
    bx1 = max(i["box"][2] for i in blocks)
    by1 = max(i["box"][3] for i in blocks)
    rw, rh = (x1 - x0) / w, (y1 - y0) / h
    box = [x0 / w + bx0 * rw, y0 / h + by0 * rh, x0 / w + bx1 * rw, y0 / h + by1 * rh]
    return {"text": "\n".join(i["text"] for i in blocks), "box": box}


# ---------- процессор или видеокарта ----------
_gpu_failed: set[str] = set()


def _speeds() -> dict:
    from . import hardware
    return dict(hardware._load().get("ocr_speed", {}))


def _note_speed(device: str, value: float) -> None:
    """value — секунд видео в секунду работы (0 — не завелось). Среднее по последним замерам."""
    from . import hardware
    with hardware._lock:
        data = hardware._load()
        stats = data.setdefault("ocr_speed", {})
        old = stats.get(device)
        count = min(int(old[1]), 9) if old and old[0] > 0 and value > 0 else 0
        stats[device] = [round(value if not count else (old[0] * count + value) / (count + 1), 3), count + 1]
        hardware._save(data)


def _gpu_kind() -> str:
    from . import gpu_runtime
    if not gpu_runtime.supported():
        return ""
    if gpu_runtime.cuda_ready() and "cuda" not in _gpu_failed:
        return "cuda"
    if gpu_runtime.dml_ready() and "dml" not in _gpu_failed:
        return "dml"
    return ""


def choose_device() -> str:
    """"cuda", "dml" или "cpu". Незамеренную видеокарту пробуем; потом один раз меряем процессор и берём быстрого."""
    kind = _gpu_kind()
    if not kind:
        return "cpu"
    speeds = _speeds()
    gpu, cpu = speeds.get(kind), speeds.get("cpu")
    if gpu is not None and gpu[0] <= 0:
        return "cpu"                       # видеокарта уже не завелась
    if gpu is None:
        return kind
    if cpu is None:
        return "cpu"
    return kind if gpu[0] >= cpu[0] else "cpu"


def find_best(report: Reporter, jobs: list[tuple], region: list) -> list[dict]:
    """Фоновая задача: find_all на том, что быстрее, — процессоре или видеокарте. Замер запоминается."""
    import time

    from .tasks import Cancelled
    total = sum(max(0, b - a) for _p, a, b, _s in jobs) / 1000.0
    device = choose_device()
    started = time.time()
    if device != "cpu":
        try:
            out = _find_on_gpu(report, device, jobs, region)
            if total >= 20:                                  # короткий отрывок почти весь — загрузка сети, не мерим
                _note_speed(device, total / max(0.1, time.time() - started))
            return out
        except Cancelled:
            raise
        except Exception as exc:  # noqa: BLE001 — видеокарта не справилась: считаем процессором
            _gpu_failed.add(device)
            _note_speed(device, 0)
            from . import gpu_runtime
            try:
                with open(gpu_runtime.LOG, "a", encoding="utf-8") as f:
                    f.write(f"OCR on {device} failed, CPU used: {exc}\n")
            except OSError:
                pass
            started = time.time()
    out = find_all(report, jobs, region)
    if total >= 20 and _gpu_kind():                         # мерим процессор, только если есть с чем сравнивать
        _note_speed("cpu", total / max(0.1, time.time() - started))
    return out


def _find_on_gpu(report: Reporter, kind: str, jobs: list[tuple], region: list) -> list[dict]:
    import json
    import os
    import subprocess
    import sys

    from . import gpu_runtime
    from .paths import APP_DIR
    from .tasks import Cancelled
    env = dict(os.environ)
    env["PYTHONPATH"] = os.pathsep.join([gpu_runtime.CUDA_DIR if kind == "cuda" else gpu_runtime.DML_DIR, APP_DIR,
                                         env.get("PYTHONPATH", "")])
    env["PYTHONIOENCODING"] = "utf-8"
    name = "видеокарта"
    with open(gpu_runtime.LOG, "ab") as log:
        proc = subprocess.Popen([sys.executable, "-m", "lassubbik.ocr_worker", kind], stdin=subprocess.PIPE,
                                stdout=subprocess.PIPE, stderr=log, env=env, cwd=APP_DIR,
                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        try:
            proc.stdin.write(json.dumps({"jobs": [list(j) for j in jobs], "region": region}).encode("utf-8"))
            proc.stdin.close()
            error = "помощник закрылся без ответа"
            for raw in proc.stdout:
                line = raw.decode("utf-8", "replace").rstrip("\r\n")
                try:
                    report.check()
                except Cancelled:
                    proc.kill()
                    raise
                if line.startswith("P "):
                    parts = line.split(" ", 2)
                    report(int(parts[1]), (parts[2] if len(parts) > 2 else "") + " · " + name)
                elif line.startswith("R "):
                    proc.wait(30)
                    items = json.loads(line[2:])
                    for item in items:
                        if item.get("keys"):
                            item["keys"] = [(ms, box) for ms, box in item["keys"]]
                    return items
                elif line.startswith("E "):
                    error = line[2:]
            proc.wait(30)
            raise RuntimeError(error)
        finally:
            if proc.poll() is None:
                proc.kill()
