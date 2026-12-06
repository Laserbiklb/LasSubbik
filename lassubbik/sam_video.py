"""Слежение «Форма»: нейросеть SAM 2 в режиме видео.

В отличие от прежнего способа (на каждом кадре форма искалась заново по подсказке точек), SAM 2 помнит, как объект
выглядел на предыдущих кадрах, и узнаёт его, даже когда он мнётся, поворачивается, смазан или ненадолго закрыт.
Маска на каждом кадре — по точному контуру объекта.

Считает torch: на видеокарте NVIDIA (дополнение torch с CUDA, отдельный процесс) — быстро, на процессоре — около
секунды на кадр. Одинаковые кадры подряд (в мультфильмах рисунок часто держится 2–3 кадра) считаются один раз.
"""
from __future__ import annotations

import time

import numpy as np

from .project import corners_of
from .tasks import Reporter

SIZE = 1024                                    # нейросеть смотрит на картинку 1024×1024
WIDTH = 960                                    # ширина кадра, на которой ищется контур
_MEAN = np.array([0.485, 0.456, 0.406], dtype=np.float32)
_STD = np.array([0.229, 0.224, 0.225], dtype=np.float32)
SAME = 0.6                                     # кадр почти не отличается от прошлого — ответ тот же


def _processor():
    """Обработчик подсказок без обработчика картинок: тот требует torchvision, а картинку мы готовим сами."""
    from transformers.models.sam2_video.processing_sam2_video import Sam2VideoProcessor
    proc = Sam2VideoProcessor.__new__(Sam2VideoProcessor)
    proc.target_size = SIZE
    proc.point_pad_value = -10
    return proc


def track_video(report: Reporter, path: str, src_from: int, src_to: int, box: list, backward: bool = False,
                hints: list | None = None) -> dict:
    """hints — подсказки на первом кадре: [x, y, 1 — «это он» / 0 — «это не он»] в долях кадра.

    Возвращает {"points": [(мс исходника, рамка с контуром)], "lost": мс | None, "method": "форма", "device": …}."""
    import os

    import cv2
    import torch
    from transformers import Sam2VideoModel

    from .models import SAM2V
    from .sam import outline
    from .tracker import LOST_FRAMES, _source
    report(0, "Загружаю нейросеть SAM 2…")
    cuda = torch.cuda.is_available()
    device = "cuda" if cuda else "cpu"
    if not cuda:
        torch.set_num_threads(max(1, os.cpu_count() or 1))
    dtype = torch.bfloat16 if cuda else torch.float32
    model = Sam2VideoModel.from_pretrained(SAM2V.dir, dtype=dtype).to(device).eval()
    proc = _processor()
    session = proc.init_video_session(inference_device=device, dtype=dtype)
    span = max(1, src_to - src_from)
    points, lost, misses = [], None, 0
    last_small = last_poly = None
    started = time.time()
    count = 0
    for ms, rgb in _source(path, src_from, src_to, backward, report, WIDTH, "rgb24"):
        report.check()
        fh, fw = rgb.shape[:2]
        small = cv2.resize(rgb, (96, 54), interpolation=cv2.INTER_AREA).astype(np.int16)
        if last_small is not None and last_poly is not None and float(np.abs(small - last_small).mean()) < SAME:
            poly = last_poly                           # тот же рисунок, что и на прошлом кадре
        else:
            pixels = (cv2.resize(rgb, (SIZE, SIZE), interpolation=cv2.INTER_LINEAR).astype(np.float32) / 255.0 - _MEAN) / _STD
            frame = torch.from_numpy(np.ascontiguousarray(pixels.transpose(2, 0, 1))).to(device, dtype)
            if count == 0:                             # первый кадр: рамку задал человек
                q = np.array([(x * fw, y * fh) for x, y in corners_of(box)])
                prompt = [float(q[:, 0].min()), float(q[:, 1].min()), float(q[:, 0].max()), float(q[:, 1].max())]
                extra = {}
                if hints:                              # точки уточняют, что именно в рамке — объект
                    extra = {"input_points": [[[[float(x) * fw, float(y) * fh] for x, y, _l in hints]]],
                             "input_labels": [[[int(lab) for _x, _y, lab in hints]]]}
                proc.add_inputs_to_inference_session(inference_session=session, frame_idx=0, obj_ids=1,
                                                     input_boxes=[[prompt]], original_size=(fh, fw), **extra)
            with torch.inference_mode():
                out = model(inference_session=session, frame=frame)
            count += 1
            mask = out.pred_masks[0, 0].float().cpu().numpy()
            poly = outline(mask, fw, fh) if float(mask.max()) > 0 else None
        last_small = small
        if poly is None:
            misses += 1
            if misses >= LOST_FRAMES * 3 or not points:    # нейросеть помнит объект — даём ей время найти его снова
                lost = points[-1][0] if points else ms
                break
            continue
        misses = 0
        last_poly = poly
        x0, y0 = poly[:, 0].min(), poly[:, 1].min()
        w, h = max(np.ptp(poly[:, 0]), 1.0), max(np.ptp(poly[:, 1]), 1.0)
        rel = [round(float(v), 4) for x, y in poly for v in ((x - x0) / w, (y - y0) / h)]
        points.append((ms, [(x0 + w / 2) / fw, (y0 + h / 2) / fh, w / fw, h / fh]
                       + [0.0, 0.0, 1.0, 0.0, 1.0, 1.0, 0.0, 1.0] + rel))
        done = (src_to - ms) if backward else (ms - src_from)
        spent = time.time() - started
        left = ""
        if done > 0 and spent > 3:
            rest = spent / done * max(0, span - done)
            left = f" · осталось {int(rest // 60)} мин {int(rest % 60)} с" if rest >= 60 else f" · осталось {int(rest) + 1} с"
        report((40 if backward else 0) + done * (60 if backward else 100) // span,
               f"Форма объекта (SAM 2) · кадр {len(points)} · {'видеокарта' if cuda else 'процессор'}{left}")
    report(100, "Готово")
    return {"points": sorted(points, key=lambda p: p[0]), "lost": lost, "method": "форма",
            "device": "видеокарта" if cuda else "процессор"}


def track_best(report: Reporter, path: str, src_from: int, src_to: int, box: list, backward: bool = False,
               points: list | None = None) -> dict:
    """Фоновая задача: на видеокарте NVIDIA (если скачано дополнение torch с CUDA), иначе на процессоре."""
    from . import torch_cuda
    from .tasks import Cancelled
    if torch_cuda.ready():
        try:
            result = torch_cuda.run(report, "lassubbik.sam_video", "track_video", [path, src_from, src_to, list(box), backward,
                                                                                 points or None])
            result["points"] = [(ms, b) for ms, b in result["points"]]
            return result
        except Cancelled:
            raise
        except Exception as exc:  # noqa: BLE001 — видеокарта не справилась: считаем процессором
            torch_cuda._log(f"SAM 2 video on GPU failed, CPU used: {exc}")
    return track_video(report, path, src_from, src_to, box, backward, points)
