"""Маска по форме объекта: нейросеть SAM 2.1 (tiny) по рамке находит, где именно объект на кадре.

Считает отдельный процесс sam_worker.py: на NVIDIA через CUDA (если дополнение скачано), иначе DirectML,
иначе процессор. На процессоре это примерно секунда на кадр, на видеокарте — в десятки раз быстрее.
"""
from __future__ import annotations

import os
import subprocess
import sys

import numpy as np

from . import gpu_runtime
from .models import SAM2

SIDE = 1024
MASK = 256
MAX_POINTS = 90               # столько точек самое большее у контура маски


class Sam:
    """Запущенный помощник SAM. Создание бросает исключение, если не запустился ни на чём."""

    def __init__(self) -> None:
        tried = []
        kinds = (["cuda"] if gpu_runtime.cuda_ready() else []) + (["dml"] if gpu_runtime.dml_ready() else []) + ["cpu"]
        for kind in kinds:
            try:
                self._start(kind)
                self.kind = kind
                return
            except Exception as exc:  # noqa: BLE001
                tried.append(f"{kind}: {exc}")
        raise RuntimeError("; ".join(tried))

    def _start(self, kind: str) -> None:
        env = dict(os.environ)
        path = {"cuda": gpu_runtime.CUDA_DIR, "dml": gpu_runtime.DML_DIR}.get(kind)
        if path:
            env["PYTHONPATH"] = path + os.pathsep + env.get("PYTHONPATH", "")
        args = {"cuda": ("--cuda",), "cpu": ("--cpu",)}.get(kind, ())
        worker = os.path.join(os.path.dirname(os.path.abspath(__file__)), "sam_worker.py")
        self.log = open(gpu_runtime.LOG, "ab")
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        self.proc = subprocess.Popen([sys.executable, worker, SAM2.dir, *args], stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=self.log, env=env, creationflags=flags)
        line = self.proc.stdout.readline().decode("utf-8", "replace").strip()
        if not line.startswith("READY"):
            self.close()
            raise RuntimeError(line or "процесс не запустился")
        self.provider = line.split(" ", 1)[1] if " " in line else ""

    @property
    def device(self) -> str:
        return {"cuda": "видеокарта (CUDA)", "dml": "видеокарта (DirectML)"}.get(self.kind, "процессор")

    def segment(self, rgb: np.ndarray, box: tuple[float, float, float, float]) -> tuple[np.ndarray, float]:
        """Маска объекта в рамке box (x0, y0, x1, y1 в пикселях rgb). Возвращает (маска 256×256 в долях кадра —
        больше нуля там, где объект; уверенность, что объект на кадре есть: больше нуля — есть)."""
        import cv2
        h, w = rgb.shape[:2]
        image = cv2.resize(rgb, (SIDE, SIDE), interpolation=cv2.INTER_LINEAR)
        sx, sy = SIDE / w, SIDE / h
        prompt = np.array([box[0] * sx, box[1] * sy, box[2] * sx, box[3] * sy], np.float32)
        self.proc.stdin.write(prompt.tobytes() + np.ascontiguousarray(image, dtype=np.uint8).tobytes())
        self.proc.stdin.flush()
        need = 1 + MASK * MASK * 2 + 4
        data = self.proc.stdout.read(need)
        if len(data) < need or data[0] != 1:
            raise RuntimeError("нейросеть не вернула маску")
        mask = np.frombuffer(data, dtype=np.float16, count=MASK * MASK, offset=1).reshape(MASK, MASK).astype(np.float32)
        score = float(np.frombuffer(data, dtype=np.float32, count=1, offset=1 + MASK * MASK * 2)[0])
        return mask, score

    def close(self) -> None:
        try:
            if self.proc.stdin:
                self.proc.stdin.close()
            self.proc.wait(timeout=5)
        except Exception:  # noqa: BLE001
            self.proc.kill()
        try:
            self.log.close()
        except Exception:  # noqa: BLE001
            pass


def outline(mask: np.ndarray, width: int, height: int) -> np.ndarray | None:
    """Контур объекта по маске 256×256 (доли кадра): самая большая часть, упрощённая до MAX_POINTS точек.
    Возвращает точки (N, 2) в пикселях кадра width×height или None — объекта нет."""
    import cv2
    big = cv2.resize(mask, (width, height), interpolation=cv2.INTER_LINEAR) > 0
    found, _h = cv2.findContours(big.astype(np.uint8), cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_SIMPLE)
    if not found:
        return None
    contour = max(found, key=cv2.contourArea)
    if cv2.contourArea(contour) < 16:
        return None
    eps = 0.002 * cv2.arcLength(contour, True)
    poly = cv2.approxPolyDP(contour, eps, True)
    while len(poly) > MAX_POINTS:
        eps *= 1.4
        poly = cv2.approxPolyDP(contour, eps, True)
    return poly.reshape(-1, 2).astype(np.float64) if len(poly) >= 3 else None
