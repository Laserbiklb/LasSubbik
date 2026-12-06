"""Поиск вшитых в картинку субтитров: находим строки текста в кадре и читаем их (английский). Работает на процессоре."""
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


class Ocr:
    def __init__(self) -> None:
        import onnxruntime as ort
        self.det = ort.InferenceSession(OCR.path(OCR.files[0][0]), providers=["CPUExecutionProvider"])
        self.rec = ort.InferenceSession(OCR.path(OCR.files[1][0]), providers=["CPUExecutionProvider"])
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

    Возвращает [{"start", "end" (мс исходника), "text", "box": [x0, y0, x1, y1] в долях кадра}].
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
                if match:
                    open_.remove(match)
                    match["end"] = ms
                    match["texts"].append(item["text"])
                    b = match["box"]
                    match["box"] = [min(b[0], item["box"][0]), min(b[1], item["box"][1]), max(b[2], item["box"][2]), max(b[3], item["box"][3])]
                    still.append(match)
                else:
                    still.append({"start": ms, "end": ms, "texts": [item["text"]], "box": item["box"]})
            found += open_                                   # эти надписи с экрана пропали
            open_ = still
            report(min(99, (ms - src_from) * 100 // span), f"Поиск вшитых субтитров… найдено: {len(found) + len(open_)}")
    found += open_
    out = []
    for f in sorted(found, key=lambda f: f["start"]):
        if f["end"] - f["start"] + STEP_MS < MIN_MS:
            continue
        text = max(set(f["texts"]), key=f["texts"].count)    # тот вариант, что читался чаще всего
        out.append({"start": max(src_from, f["start"] - STEP_MS // 2), "end": min(src_to, f["end"] + STEP_MS // 2), "text": text, "box": f["box"]})
    report(100, "Готово")
    return out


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
            out.append({**item, "start": item["start"] + shift, "end": item["end"] + shift})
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
