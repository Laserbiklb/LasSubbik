"""Звук быстрее или медленнее без изменения тона — для предпросмотра на скорости 0,25×…2×.

Способ WSOLA: звук режется на короткие перекрывающиеся куски (≈23 мс), и куски берутся из исходника реже или
чаще, чем выводятся, — так меняется скорость. Чтобы на стыках не было щелчков и «бульканья», каждый следующий
кусок чуть сдвигается (до ±6 мс) туда, где он лучше всего продолжает предыдущий. Высота звука при этом та же:
внутри каждого куска звук не растягивается.
"""
from __future__ import annotations

import numpy as np

FRAME = 1024                  # длина куска (при 44,1 кГц ≈ 23 мс)
HOP = FRAME // 2              # шаг вывода
SEEK = 256                    # насколько можно сдвинуть кусок в поисках лучшего стыка
DECIM = 4                     # стык ищем по каждой четвёртой точке — в 16 раз быстрее, на слух так же
_WINDOW = (0.5 - 0.5 * np.cos(2 * np.pi * np.arange(FRAME) / FRAME)).astype(np.float32)[:, None]   # сумма при шаге FRAME/2 — ровно 1


class Stretcher:
    """Отдаёт звук с нужной скоростью. source(начало, сколько) → отсчёты (сколько, 2) int16 исходного звука
    (сведённого с таймлайна); позиции — в отсчётах таймлайна."""

    def __init__(self, source) -> None:
        self.source = source
        self.reset(0)

    def reset(self, pos: float) -> None:
        self.pos = float(pos)                 # откуда в исходнике брать следующий кусок
        self.prev: int | None = None          # где начался предыдущий кусок
        self.acc = np.zeros((FRAME, 2), dtype=np.float32)
        self.queue = np.zeros((0, 2), dtype=np.float32)

    def queued(self) -> int:
        return len(self.queue)

    def _step(self, rate: float) -> None:
        ideal = int(round(self.pos))
        if self.prev is None:
            start = ideal
            frame = self.source(start, FRAME).astype(np.float32)
        else:
            natural = self.prev + HOP                         # как звук шёл бы дальше без ускорения
            lo = min(natural, ideal - SEEK)
            hi = max(natural, ideal + SEEK) + FRAME
            lo = max(0, lo)
            chunk = self.source(lo, hi - lo).astype(np.float32)
            mono = chunk.sum(axis=1)
            want = mono[natural - lo: natural - lo + FRAME][::DECIM]
            a = max(0, ideal - SEEK - lo)
            b = min(len(mono) - FRAME, ideal + SEEK - lo)
            if b > a and len(want) == FRAME // DECIM and np.any(want):
                region = mono[a: b + FRAME][::DECIM]
                score = np.correlate(region, want, mode="valid")
                # похожесть без учёта громкости — иначе выбирался бы просто самый громкий кусок
                energy = np.sqrt(np.convolve(region * region, np.ones(len(want)), mode="valid")) + 1e-6
                k = int(np.argmax(score / energy)) * DECIM
                start = lo + a + k
            else:
                start = ideal
            frame = chunk[start - lo: start - lo + FRAME]
            if len(frame) < FRAME:
                frame = np.vstack([frame, np.zeros((FRAME - len(frame), 2), dtype=np.float32)])
        self.acc += frame * _WINDOW
        self.queue = np.vstack([self.queue, self.acc[:HOP]])
        self.acc = np.vstack([self.acc[HOP:], np.zeros((HOP, 2), dtype=np.float32)])
        self.prev = start
        self.pos += HOP * rate

    def read(self, count: int, rate: float) -> np.ndarray:
        """Следующие count отсчётов звука на скорости rate (int16, стерео)."""
        while len(self.queue) < count:
            self._step(rate)
        out, self.queue = self.queue[:count], self.queue[count:]
        return np.clip(np.round(out), -32768, 32767).astype(np.int16)
