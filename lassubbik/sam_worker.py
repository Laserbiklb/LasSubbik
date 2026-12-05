"""Отдельный процесс для нейросети SAM 2.1: по рамке на кадре находит точную форму объекта.

Запускается так же, как помощник умной заливки (lama_worker.py): с onnxruntime для CUDA, DirectML или обычным.
Протокол (stdin/stdout): запрос — 4 числа float32 (рамка x0, y0, x1, y1 в пикселях картинки 1024×1024) и картинка
1024×1024×3 uint8; ответ — байт 1, маска 256×256 float16 (больше нуля — объект) и float32 «уверенность, что объект
есть». Байт 0 — не получилось.
"""
from __future__ import annotations

import os
import sys

import numpy as np

SIDE = 1024
MASK = 256
MEAN = np.array([0.485, 0.456, 0.406], np.float32)
STD = np.array([0.229, 0.224, 0.225], np.float32)


def main() -> int:
    out = sys.stdout.buffer
    cuda = "--cuda" in sys.argv
    folder = sys.argv[1]
    try:
        if cuda and sys.platform == "win32":
            from lama_worker import cuda_libraries
            cuda_libraries()
        import onnxruntime as ort
        if cuda:
            providers = [("CUDAExecutionProvider", {"cudnn_conv_algo_search": "HEURISTIC"})]
        elif "--cpu" in sys.argv:
            providers = ["CPUExecutionProvider"]
        else:
            providers = [p for p in ("DmlExecutionProvider",) if p in ort.get_available_providers()] or ["CPUExecutionProvider"]
        options = ort.SessionOptions()
        options.add_free_dimension_override_by_name("batch_size", 1)
        if providers[0] == "DmlExecutionProvider":
            options.enable_mem_pattern = False
            options.execution_mode = ort.ExecutionMode.ORT_SEQUENTIAL
        enc = ort.InferenceSession(os.path.join(folder, "onnx", "vision_encoder.onnx"), options, providers=providers)
        dec = ort.InferenceSession(os.path.join(folder, "onnx", "prompt_encoder_mask_decoder.onnx"), options,
                                   providers=providers)
        used = enc.get_providers()[0]
        if cuda and used != "CUDAExecutionProvider":
            raise RuntimeError(f"CUDA did not start, session runs on {used}")
        out.write(f"READY {used}\n".encode())
        out.flush()
    except Exception as exc:  # noqa: BLE001
        out.write(f"FAIL {type(exc).__name__}: {exc}".replace("\n", " ").encode("utf-8", "replace")[:900] + b"\n")
        out.flush()
        return 3
    stdin = sys.stdin.buffer
    size = 16 + SIDE * SIDE * 3
    no_points = np.zeros((1, 1, 0, 2), np.float32)
    no_labels = np.zeros((1, 1, 0), np.int64)
    while True:
        data = stdin.read(size)
        if len(data) < size:
            return 0
        try:
            box = np.frombuffer(data, dtype=np.float32, count=4).reshape(1, 1, 4)
            image = np.frombuffer(data, dtype=np.uint8, offset=16).reshape(SIDE, SIDE, 3)
            pixels = ((image.astype(np.float32) / 255.0 - MEAN) / STD).transpose(2, 0, 1)[None]
            e0, e1, e2 = enc.run(None, {"pixel_values": np.ascontiguousarray(pixels)})
            iou, masks, score = dec.run(None, {"input_points": no_points, "input_labels": no_labels, "input_boxes": box,
                                               "image_embeddings.0": e0, "image_embeddings.1": e1, "image_embeddings.2": e2})
            best = masks[0, 0, int(np.argmax(iou[0, 0]))].astype(np.float16)
            out.write(b"\x01" + best.tobytes() + np.float32(score.ravel()[0]).tobytes())
        except Exception as exc:  # noqa: BLE001
            sys.stderr.write(f"sam error: {exc}\n")
            out.write(b"\x00" + bytes(MASK * MASK * 2 + 4))
        out.flush()


if __name__ == "__main__":
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    sys.exit(main())
