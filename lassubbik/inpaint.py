"""Умная заливка: нейросеть LaMa дорисовывает фон на месте закрытого маской объекта. Работает на процессоре."""
from __future__ import annotations

import math
import threading
import time

import numpy as np
from PySide6.QtCore import QObject, Qt, Signal
from PySide6.QtGui import QImage

from . import gpu_runtime, hardware
from .masks import REF_HEIGHT, _placement, blur, shape_alpha, geometry
from .models import LAMA
from .project import Mask

NET = 512                 # сеть принимает картинку только такого размера
STILL = 3.5               # если картинка у маски изменилась в среднем меньше, чем на столько уровней яркости, заливку не пересчитываем
STILL_SPOT = 40           # …и при этом ни в одном месте не изменилась сильнее этого (в кадр ничего не въехало)
_YUV = {
    True: np.array([[0.18259, 0.61423, 0.06201], [-0.10064, -0.33857, 0.43922], [0.43922, -0.39894, -0.04027]], dtype=np.float32),
    False: np.array([[0.25679, 0.50413, 0.09791], [-0.14822, -0.29099, 0.43922], [0.43922, -0.36779, -0.07143]], dtype=np.float32),
}
_RGB = {hd: np.linalg.inv(m).astype(np.float32) for hd, m in _YUV.items()}
_OFFSET = np.array([16, 128, 128], dtype=np.float32)


def _resize(a: np.ndarray, w: int, h: int) -> np.ndarray:
    """Плавно меняет размер картинки (высота, ширина, 3) или (высота, ширина)."""
    a = np.ascontiguousarray(a)
    colour = a.ndim == 3
    fmt = QImage.Format.Format_RGB888 if colour else QImage.Format.Format_Grayscale8
    image = QImage(a.data, a.shape[1], a.shape[0], a.strides[0], fmt)
    image = image.scaled(w, h, Qt.AspectRatioMode.IgnoreAspectRatio, Qt.TransformationMode.SmoothTransformation)
    image = image.convertToFormat(fmt)
    rows = np.frombuffer(image.constBits(), dtype=np.uint8).reshape(h, image.bytesPerLine())
    return rows[:, : w * 3].reshape(h, w, 3).copy() if colour else rows[:, :w].copy()


def _planes_to_rgb(y: np.ndarray, u: np.ndarray, v: np.ndarray, hd: bool) -> np.ndarray:
    yuv = np.empty((*y.shape, 3), dtype=np.float32)
    yuv[..., 0], yuv[..., 1], yuv[..., 2] = y, u, v
    yuv -= _OFFSET
    return np.clip(np.rint(yuv @ _RGB[hd].T), 0, 255).astype(np.uint8)


def yuv_to_rgb(planes: list[np.ndarray], hd: bool, half: bool = False) -> np.ndarray:
    """Кадр yuv420p → RGB. half=True — сразу вдвое меньше по каждой стороне (для 4K: сети столько деталей не нужно)."""
    y, u, v = planes
    h, w = y.shape
    if half:
        small = y[:h // 2 * 2, :w // 2 * 2].reshape(h // 2, 2, w // 2, 2).mean(axis=(1, 3), dtype=np.float32)
        return _planes_to_rgb(small, u[:h // 2, :w // 2], v[:h // 2, :w // 2], hd)
    return _planes_to_rgb(y, u.repeat(2, 0).repeat(2, 1)[:h, :w], v.repeat(2, 0).repeat(2, 1)[:h, :w], hd)


def rgb_to_yuv(rgb: np.ndarray, hd: bool) -> np.ndarray:
    return rgb.astype(np.float32) @ _YUV[hd].T + _OFFSET


_cpu = None
_cpu_lock = threading.Lock()
_cpu_free = threading.Lock()   # процессор считает одну картинку за раз: две сразу только мешали бы друг другу


def _cpu_session():
    """Нейросеть на процессоре — тоже одна на всю программу: загрузка модели занимает пару секунд на каждый запуск."""
    global _cpu
    with _cpu_lock:
        if _cpu is None:
            import onnxruntime as ort
            session = ort.InferenceSession(LAMA.path(), providers=["CPUExecutionProvider"])
            _cpu = (session, [i.name for i in session.get_inputs()])
        return _cpu


class Inpainter:
    """Держит загруженную сеть и помнит последнюю заливку каждой маски, чтобы не считать неподвижные сцены заново."""

    def __init__(self, cpu_help: bool = True) -> None:
        self.cpu_help = cpu_help                  # можно ли считать процессором, пока видеокарта занята
        self.session = None
        self.gpu = None                           # None — ещё не пробовали, False — не получилось, иначе процесс-помощник
        self.memo: dict[str, tuple] = {}          # id маски → (ключ положения, отпечаток окружения, заплатка)
        self.runs = 0
        self.reused = 0                           # сколько раз заплатка взята с прошлого кадра без пересчёта
        self.net_time = 0.0                       # сколько секунд ушло на саму нейросеть
        self.net_calls = 0
        self.used: dict[str, int] = {}            # сколько запусков посчитало каждое устройство

    @property
    def device(self) -> str:
        if self.used.get("gpu") and self.used.get("cpu"):
            return "видеокарта + процессор"
        if self.used.get("gpu") or (self.gpu and not self.used.get("cpu")):
            return "видеокарта"
        return "процессор"

    def close(self) -> None:
        self.gpu = None                           # общий помощник на видеокарте не закрываем: им пользуются и другие
        hardware.flush_smart()

    def _lama(self, rgb: np.ndarray, hole: np.ndarray) -> np.ndarray:
        return self._lama_batch([(rgb, hole)])[0]

    def _gpu_key(self) -> str:
        return f"видеокарта ({self.gpu.kind})"

    def _cpu_run(self, items: list) -> list[np.ndarray]:
        if self.session is None:
            self.session, self.inputs = _cpu_session()
        out = []
        for rgb, hole in items:
            image = (rgb.astype(np.float32) / 255.0).transpose(2, 0, 1)[None]
            mask = hole.astype(np.float32)[None, None]
            result = self.session.run(None, {self.inputs[0]: image, self.inputs[1]: mask})[0][0]
            out.append(np.clip(np.rint(result.transpose(1, 2, 0)), 0, 255).astype(np.uint8))
        return out

    def _timed(self, key: str, run, items: list):
        started = time.perf_counter()
        result = run(items)
        if result is not None:
            # видеокарта сама меряет время внутри очереди: ожидание, пока она занята другим, в скорость не входит
            spent = getattr(getattr(run, "__self__", None), "last_seconds", None)
            spent = spent if spent is not None else time.perf_counter() - started
            self.net_time += spent                # чистое время сети, без ожидания в очереди к видеокарте
            hardware.note_smart(key, spent / len(items))
        return result

    def _lama_batch(self, items: list[tuple[np.ndarray, np.ndarray]]) -> list[np.ndarray]:
        """Прогоняет через сеть сразу несколько картинок 512×512.

        Устройство выбирается по замерам: быстрее то, что быстрее. Если оно сейчас занято (например, рендер идёт
        в два потока), а другое медленнее не больше чем в 2,5 раза — считает другое, и оба работают одновременно."""
        if self.gpu is None:
            self.gpu = gpu_runtime.shared() or False  # общий помощник: нейросеть загружается в видеокарту один раз
        self.runs += len(items)
        if self.gpu:
            gpu_key = self._gpu_key()
            gpu_t, cpu_t = hardware.smart_speed(gpu_key), hardware.smart_speed("cpu")
            cpu_first = self.cpu_help and gpu_t is not None and cpu_t is not None and cpu_t < gpu_t * 0.85
            # процессор как запасной: пока его скорость не знаем — пробуем; знаем — только если не слишком медленный
            cpu_helps = self.cpu_help and (cpu_t is None or gpu_t is None or cpu_t <= gpu_t * 2.5)
            try:
                if cpu_first and _cpu_free.acquire(blocking=False):
                    try:
                        return self._count("cpu", self._timed("cpu", self._cpu_run, items))
                    finally:
                        _cpu_free.release()
                result = self._timed(gpu_key, self.gpu.try_run_batch, items)
                if result is not None:
                    return self._count("gpu", result)
                if cpu_helps and _cpu_free.acquire(blocking=False):
                    try:
                        return self._count("cpu", self._timed("cpu", self._cpu_run, items))
                    finally:
                        _cpu_free.release()
                return self._count("gpu", self._timed(gpu_key, self.gpu.run_batch, items))
            except Exception as exc:  # noqa: BLE001
                gpu_runtime.drop_shared(str(exc) or "видеокарта перестала отвечать")
                self.gpu = False
        with _cpu_free:
            return self._count("cpu", self._timed("cpu", self._cpu_run, items))

    def _count(self, device: str, result: list) -> list:
        self.used[device] = self.used.get(device, 0) + 1
        return result

    def fill(self, frame: np.ndarray, rect: tuple[int, int, int, int], hole: np.ndarray, check=None) -> np.ndarray:
        """Дорисовывает в кадре frame (RGB) область rect там, где hole истинно. Возвращает готовый кусок rect."""
        x0, y0, x1, y1 = rect
        fh, fw = frame.shape[:2]
        todo = np.zeros((fh, fw), dtype=bool)
        todo[y0:y1, x0:x1] = hole
        rw, rh = x1 - x0, y1 - y0
        wide = rw >= rh
        long = rw if wide else rh
        count = min(4, max(1, math.ceil(long / 400)))                     # длинную полосу (строку субтитров) делим на части
        lap = min(48, long // (count * 3)) if count > 1 else 0            # части перекрываются и плавно переходят одна в другую
        tiles, items = [], []
        for i in range(count):
            a, b = long * i // count, long * (i + 1) // count
            a, b = max(0, a - lap // 2), min(long, b + (lap + 1) // 2)
            tx0, tx1, ty0, ty1 = (x0 + a, x0 + b, y0, y1) if wide else (x0, x1, y0 + a, y0 + b)
            if not todo[ty0:ty1, tx0:tx1].any():
                continue
            side = max(tx1 - tx0, ty1 - ty0)
            ctx = int(max(side * 1.6, side + 96))                         # сеть должна видеть фон вокруг дыры
            cw, ch = min(fw, ctx), min(fh, ctx)
            cx0 = int(np.clip((tx0 + tx1 - cw) // 2, 0, fw - cw))
            cy0 = int(np.clip((ty0 + ty1 - ch) // 2, 0, fh - ch))
            small = _resize(frame[cy0:cy0 + ch, cx0:cx0 + cw], NET, NET)
            small_hole = _resize(todo[cy0:cy0 + ch, cx0:cx0 + cw].astype(np.uint8) * 255, NET, NET) > 8
            tiles.append((a, b, tx0, ty0, tx1, ty1, cx0, cy0, cw, ch, small, small_hole))
            items.append((small, small_hole))
        out = frame[y0:y1, x0:x1].copy()
        if not items:
            return out
        if check:
            check()
        results = self._lama_batch(items)
        self.net_calls += 1
        total = np.zeros((rh, rw, 3), dtype=np.float32)
        weights = np.zeros((rh, rw), dtype=np.float32)
        for (a, b, tx0, ty0, tx1, ty1, cx0, cy0, cw, ch, small, small_hole), filled in zip(tiles, results):
            filled = filled.astype(np.float32)
            # сеть слегка сдвигает оттенок, и заплатка была бы заметна: смотрим, насколько она ошиблась вокруг дыры,
            # и плавно протягиваем эту поправку внутрь
            known = (~small_hole).astype(np.float32)
            weight = np.maximum(blur(known, 48), 1e-4)
            for c in range(3):
                filled[..., c] += blur((small[..., c] - filled[..., c]) * known, 48) / weight
            result = _resize(np.clip(np.rint(filled), 0, 255).astype(np.uint8), cw, ch)
            part = result[ty0 - cy0:ty1 - cy0, tx0 - cx0:tx1 - cx0].astype(np.float32)
            ramp = np.ones(b - a, dtype=np.float32)                       # вес части: к перекрытию с соседкой он плавно спадает
            if lap and a > 0:
                ramp[:lap] = (np.arange(lap, dtype=np.float32) + 0.5) / lap
            if lap and b < long:
                ramp[-lap:] = np.minimum(ramp[-lap:], (np.arange(lap, dtype=np.float32)[::-1] + 0.5) / lap)
            w2 = np.broadcast_to(ramp[None, :] if wide else ramp[:, None], part.shape[:2])
            total[ty0 - y0:ty1 - y0, tx0 - x0:tx1 - x0] += part * w2[..., None]
            weights[ty0 - y0:ty1 - y0, tx0 - x0:tx1 - x0] += w2
        ok = hole & (weights > 0)
        out[ok] = np.clip(np.rint(total[ok] / weights[ok][:, None]), 0, 255).astype(np.uint8)
        return out

    def patch(self, mask: Mask, frame: np.ndarray, rect: tuple[int, int, int, int], alpha: np.ndarray, check=None) -> np.ndarray:
        """Заплатка для маски в этом кадре. Если маска и картинка вокруг неё не изменились — берётся прошлая."""
        x0, y0, x1, y1 = rect
        fh, fw = frame.shape[:2]
        hole = alpha > 0.01
        # смотрим узкую рамку вплотную к маске: в мультфильмах рисунок часто держится 2–3 кадра, а движение
        # где-то в стороне на заплатку не влияет
        pad = max(12, min(x1 - x0, y1 - y0) // 3)
        ax0, ay0, ax1, ay1 = max(0, x0 - pad), max(0, y0 - pad), min(fw, x1 + pad), min(fh, y1 + pad)
        around = frame[ay0:ay1, ax0:ax1].copy()
        around[y0 - ay0:y1 - ay0, x0 - ax0:x1 - ax0][hole] = 0
        print_ = _resize(around, 32, 32).astype(np.int16)
        key = (rect, fw, fh, mask.shape, int(mask.feather), repr(mask.points), int(hole.sum()))   # форма дырки тоже
        old = self.memo.get(mask.id)
        if old and old[0] == key:
            change = np.abs(old[1] - print_)
            if float(change.mean()) < STILL and int(change.max()) < STILL_SPOT:
                self.reused += 1
                return old[2]
        patch = self.fill(frame, rect, hole, check)
        self.memo[mask.id] = (key, print_, patch)
        return patch


def apply_smart_yuv(planes: list[np.ndarray], masks: list[tuple[Mask, list]], width: int, height: int, hd: bool,
                    inpainter: Inpainter, check=None) -> None:
    """Рендер: умная заливка прямо в кадре yuv420p.

    Кадры крупнее 1440p сеть получает уменьшенными вдвое: сама она работает с картинкой 512×512, так что деталей
    не теряется, а подготовка кадра идёт вчетверо быстрее.
    """
    scale = height / REF_HEIGHT
    y, u, v = planes
    half = height >= 1600 and width % 2 == 0 and height % 2 == 0
    places = []
    for mask, box in masks:
        place = _placement(box, width, height, even=True)
        if place[6] - place[4] >= 2 and place[7] - place[5] >= 2:
            places.append((mask, place, geometry(box)))
    if not places:
        return
    # в цвета переводим не весь кадр, а только место вокруг масок, которое увидит сеть: на 4K это в разы быстрее
    k = 2 if half else 1
    rx0, ry0, rx1, ry1 = width, height, 0, 0
    for _mask, (_bw, _bh, _l, _t, x0, y0, x1, y1), _warp in places:
        side = max(x1 - x0, y1 - y0)
        margin = int(max(side * 0.8, side / 2 + 48 * k)) + 8 * k
        rx0, ry0 = min(rx0, x0 - margin), min(ry0, y0 - margin)
        rx1, ry1 = max(rx1, x1 + margin), max(ry1, y1 + margin)
    step = 2 * k                                   # границы кратны размеру цветовой клетки
    rx0, ry0 = max(0, rx0) // step * step, max(0, ry0) // step * step
    rx1 = min(width // step * step, -(-rx1 // step) * step)
    ry1 = min(height // step * step, -(-ry1 // step) * step)
    rgb = yuv_to_rgb([y[ry0:ry1, rx0:rx1], u[ry0 // 2:ry1 // 2, rx0 // 2:rx1 // 2], v[ry0 // 2:ry1 // 2, rx0 // 2:rx1 // 2]], hd, half)
    for mask, (bw, bh, left, top, x0, y0, x1, y1), geo in places:
        alpha = shape_alpha(mask, bw, bh, int(round(mask.feather * scale)), geo)[y0 - top:y1 - top, x0 - left:x1 - left]
        ph, pw = alpha.shape
        alpha_c = alpha.reshape(ph // 2, 2, pw // 2, 2).mean(axis=(1, 3))
        if half:
            sx0, sy0, sx1, sy1 = (x0 - rx0) // 2, (y0 - ry0) // 2, (x1 - rx0) // 2, (y1 - ry0) // 2
            small = inpainter.patch(mask, rgb, (sx0, sy0, sx1, sy1), alpha_c, check)
            a3 = alpha_c[..., None]
            rgb[sy0:sy1, sx0:sx1] = np.rint(rgb[sy0:sy1, sx0:sx1] * (1 - a3) + small * a3).astype(np.uint8)
            patch = _resize(small, pw, ph)
        else:
            cx0, cy0, cx1, cy1 = x0 - rx0, y0 - ry0, x1 - rx0, y1 - ry0
            patch = inpainter.patch(mask, rgb, (cx0, cy0, cx1, cy1), alpha, check)
            a3 = alpha[..., None]
            rgb[cy0:cy1, cx0:cx1] = np.rint(rgb[cy0:cy1, cx0:cx1] * (1 - a3) + patch * a3).astype(np.uint8)   # следующая маска увидит уже очищенный кадр
        yuv = rgb_to_yuv(patch, hd)
        chroma = yuv[..., 1:].reshape(ph // 2, 2, pw // 2, 2, 2).mean(axis=(1, 3))
        for plane, value, a, (r0, r1, c0, c1) in ((y, yuv[..., 0], alpha, (y0, y1, x0, x1)),
                                                  (u, chroma[..., 0], alpha_c, (y0 // 2, y1 // 2, x0 // 2, x1 // 2)),
                                                  (v, chroma[..., 1], alpha_c, (y0 // 2, y1 // 2, x0 // 2, x1 // 2))):
            part = plane[r0:r1, c0:c1]
            part[:] = np.clip(np.rint(part * (1 - a) + value * a), 0, 255).astype(np.uint8)


def preview_key(mask: Mask, box: list, t: int) -> tuple:
    return (t, tuple(round(float(b), 4) for b in box), mask.shape, int(mask.feather), repr(mask.points),
            repr(getattr(mask, "mesh", None)), repr(getattr(mask, "paint", None)))


class SmartPreview(QObject):
    """Считает умную заливку для окна просмотра в отдельном потоке: только последний запрошенный кадр."""
    ready = Signal(object)       # список (id маски, ключ, картинка RGBA, рамка в долях кадра)

    def __init__(self) -> None:
        super().__init__()
        self.job = None
        self.wake = threading.Condition()
        self.thread: threading.Thread | None = None
        self.busy = False
        self.retry_device = False     # дополнение для видеокарты только что поставили — попробовать её заново

    def request(self, frame: np.ndarray, items: list[tuple[Mask, list, tuple]]) -> None:
        with self.wake:
            self.job = (frame, items)
            self.wake.notify()
        if self.thread is None:
            self.thread = threading.Thread(target=self._loop, daemon=True)
            self.thread.start()

    def _loop(self) -> None:
        inpainter = Inpainter()
        while True:
            with self.wake:
                while self.job is None:
                    self.busy = False
                    self.wake.wait()
                (frame, items), self.job = self.job, None
                self.busy = True
                if self.retry_device:
                    self.retry_device = False
                    inpainter.close()                 # прошлое «видеокарта не получилась» забываем
            out = []
            try:
                height, width = frame.shape[:2]
                frame = frame.copy()
                for mask, box, key in items:
                    bw, bh, left, top, x0, y0, x1, y1 = _placement(box, width, height, even=False)
                    if x1 - x0 < 2 or y1 - y0 < 2:
                        continue
                    alpha = shape_alpha(mask, bw, bh, int(round(mask.feather * height / REF_HEIGHT)), geometry(box))[y0 - top:y1 - top, x0 - left:x1 - left]
                    inpainter.memo.clear()
                    patch = inpainter.patch(mask, frame, (x0, y0, x1, y1), alpha)
                    a3 = alpha[..., None]
                    frame[y0:y1, x0:x1] = np.rint(frame[y0:y1, x0:x1] * (1 - a3) + patch * a3).astype(np.uint8)
                    rgba = np.empty((y1 - y0, x1 - x0, 4), dtype=np.uint8)
                    rgba[..., :3] = patch
                    rgba[..., 3] = np.rint(alpha * 255)
                    image = QImage(rgba.data, x1 - x0, y1 - y0, (x1 - x0) * 4, QImage.Format.Format_RGBA8888).copy()
                    out.append((mask.id, key, image, [(x0 + x1) / 2 / width, (y0 + y1) / 2 / height, (x1 - x0) / width, (y1 - y0) / height]))
            except Exception:  # noqa: BLE001 — предпросмотр не должен ронять программу
                import traceback
                traceback.print_exc()
            self.ready.emit(out)
