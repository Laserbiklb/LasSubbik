"""Маски: расчёт формы и заливки. Один и тот же код закрывает область и в окне просмотра, и при рендере."""
from __future__ import annotations

import numpy as np
from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QImage, QPainter, QPainterPath, QPolygonF, QTransform

from .colors import alpha as color_alpha, qcolor
from .project import NO_WARP, Mask


def geometry(box: list) -> tuple | None:
    """Своя форма маски из её рамки: (углы перспективы или None, контур или None); None — обычная маска."""
    warp, poly = warp_of(box), poly_of(box)
    return (warp, poly) if warp or poly else None


def poly_of(box: list) -> tuple | None:
    """Контур маски, найденный нейросетью на этом кадре: точки в долях рамки (после углов в рамке лежат пары x, y)."""
    if len(box) < 18:
        return None
    return tuple((round(float(box[i]), 4), round(float(box[i + 1]), 4)) for i in range(12, len(box) - 1, 2))


def warp_of(box: list) -> tuple | None:
    """Углы перспективы из рамки маски (None — перспективы нет)."""
    if len(box) < 12:
        return None
    warp = tuple(round(float(v), 4) for v in box[4:12])
    return None if all(abs(a - b) < 1e-4 for a, b in zip(warp, NO_WARP)) else warp

REF_HEIGHT = 1080.0
_alpha_cache: dict[tuple, np.ndarray] = {}


def box_blur(a: np.ndarray, radius: int, axis: int) -> np.ndarray:
    """Простое размытие вдоль одной оси; края повторяются, чтобы картинка у границ не темнела."""
    if radius < 1:
        return a
    pad = [(0, 0)] * a.ndim
    pad[axis] = (radius + 1, radius)
    c = np.cumsum(np.pad(a, pad, mode="edge"), axis=axis, dtype=np.float32)
    n, window = a.shape[axis], 2 * radius + 1
    if axis == 0:
        return (c[window:window + n] - c[:n]) / window
    return (c[:, window:window + n] - c[:, :n]) / window


def blur(a: np.ndarray, radius: int) -> np.ndarray:
    """Мягкое размытие: три прохода простого дают результат, близкий к гауссову."""
    out = a.astype(np.float32)
    if radius < 1:
        return out
    try:                                 # то же размытие средствами OpenCV — результат тот же, а считается в разы быстрее
        import cv2
        side = 2 * radius + 1
        for _ in range(3):
            out = cv2.blur(out, (side, side), borderType=cv2.BORDER_REPLICATE)
        return out
    except Exception:
        out = a.astype(np.float32)
    for _ in range(3):
        out = box_blur(box_blur(out, radius, 0), radius, 1)
    return out


def quick_blur(a: np.ndarray, radius: int) -> np.ndarray:
    """Размытие для окна просмотра: сильное размытие считается на уменьшенной картинке и растягивается обратно.

    На глаз результат тот же, а работы в десятки раз меньше — ползунок силы размытия не отстаёт от мыши.
    В готовом ролике используется точное размытие, это только предпросмотр."""
    k = radius // 4
    h, w = a.shape[:2]
    if k < 4 or h < k * 4 or w < k * 4:
        return blur(a, radius)
    hh, ww = h // k, w // k
    try:                                 # усреднение блоками средствами OpenCV — то же, но в разы быстрее
        import cv2
        small = cv2.resize(np.ascontiguousarray(a[:hh * k, :ww * k], dtype=np.float32), (ww, hh), interpolation=cv2.INTER_AREA)
    except Exception:
        small = a[:hh * k, :ww * k].reshape(hh, k, ww, k, 3).mean(axis=(1, 3), dtype=np.float32)
    small = np.ascontiguousarray(np.clip(np.round(blur(small, max(1, round(radius / k)))), 0, 255).astype(np.uint8))
    image = QImage(small.data, ww, hh, ww * 3, QImage.Format.Format_RGB888)
    image = image.scaled(w, h, Qt.AspectRatioMode.IgnoreAspectRatio, Qt.TransformationMode.SmoothTransformation)
    image = image.convertToFormat(QImage.Format.Format_RGB888)
    data = np.frombuffer(image.constBits(), dtype=np.uint8).reshape(h, image.bytesPerLine())
    return data[:, :w * 3].reshape(h, w, 3).astype(np.float32)


def shape_path(mask: Mask, rect: QRectF, warp: tuple | None = None, poly: tuple | None = None) -> QPainterPath:
    """Контур маски внутри прямоугольника rect; warp — углы перспективы в долях rect, poly — свой контур кадра."""
    if poly:
        path = QPainterPath()
        path.addPolygon(QPolygonF([QPointF(rect.left() + u * rect.width(), rect.top() + v * rect.height()) for u, v in poly]))
        path.closeSubpath()
    else:
        path = _plain_path(mask, rect)
    if warp:
        square = QPolygonF([rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft()])
        quad = QPolygonF([QPointF(rect.left() + warp[2 * i] * rect.width(), rect.top() + warp[2 * i + 1] * rect.height())
                          for i in range(4)])
        transform = QTransform()
        if QTransform.quadToQuad(square, quad, transform):
            path = transform.map(path)
    return path


def _plain_path(mask: Mask, rect: QRectF) -> QPainterPath:
    path = QPainterPath()
    if mask.shape == "ellipse":
        path.addEllipse(rect)
    elif mask.shape == "poly" and len(mask.points) >= 3:
        path.addPolygon(QPolygonF([QPointF(rect.left() + u * rect.width(), rect.top() + v * rect.height())
                                   for u, v in mask.points]))
        path.closeSubpath()
    else:
        path.addRect(rect)
    return path


def shape_alpha(mask: Mask, w: int, h: int, feather: int, geo: tuple | None = None) -> np.ndarray:
    """Насколько маска закрывает каждый пиксель своей рамки w×h: 0 — не трогает, 1 — закрывает полностью.

    geo — своя форма маски на этом кадре (из рамки маски, см. geometry)."""
    key = (mask.shape, tuple(round(v, 4) for p in mask.points for v in p), w, h, feather, geo)
    warp, poly = geo if geo else (None, None)
    cached = _alpha_cache.get(key)
    if cached is not None:
        return cached
    image = QImage(w, h, QImage.Format.Format_Grayscale8)
    image.fill(0)
    painter = QPainter(image)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    inset = min(feather, max(0, min(w, h) // 2 - 1))        # мягкий край уходит внутрь, наружу маска не расползается
    painter.fillPath(shape_path(mask, QRectF(inset, inset, max(1, w - 2 * inset), max(1, h - 2 * inset)), warp, poly), QColor("#ffffff"))
    painter.end()
    alpha = np.frombuffer(image.constBits(), dtype=np.uint8).reshape(h, image.bytesPerLine())[:, :w].astype(np.float32) / 255.0
    if feather > 0:
        alpha = np.clip(blur(alpha, max(1, feather // 2)), 0.0, 1.0)
    if len(_alpha_cache) > 64:
        _alpha_cache.clear()
    _alpha_cache[key] = alpha
    return alpha


def _placement(box: list, width: int, height: int, even: bool):
    """Рамка маски в пикселях кадра и та её часть, что попадает в кадр."""
    cx, cy, w, h = box[:4]
    bw, bh = max(2, int(round(w * width))), max(2, int(round(h * height)))
    left, top = int(round(cx * width - bw / 2)), int(round(cy * height - bh / 2))
    x0, y0, x1, y1 = max(0, left), max(0, top), min(width, left + bw), min(height, top + bh)
    if even:                                    # в видео цвет хранится с шагом в два пикселя
        x0, y0 = x0 + (x0 & 1), y0 + (y0 & 1)
        x1, y1 = x1 - ((x1 - x0) & 1), y1 - ((y1 - y0) & 1)
    return bw, bh, left, top, x0, y0, x1, y1


def _blurred(plane: np.ndarray, x0: int, y0: int, x1: int, y1: int, radius: int) -> np.ndarray:
    """Размытая область [y0:y1, x0:x1]. Берём с запасом вокруг, чтобы размытие «видело» соседние пиксели."""
    pad = radius * 2
    ya, yb = max(0, y0 - pad), min(plane.shape[0], y1 + pad)
    xa, xb = max(0, x0 - pad), min(plane.shape[1], x1 + pad)
    return blur(plane[ya:yb, xa:xb], radius)[y0 - ya:y1 - ya, x0 - xa:x1 - xa]


def yuv_of(color: str, hd: bool) -> tuple[float, float, float]:
    c = qcolor(color)
    r, g, b = c.red(), c.green(), c.blue()
    if hd:
        return (16 + 0.18259 * r + 0.61423 * g + 0.06201 * b, 128 - 0.10064 * r - 0.33857 * g + 0.43922 * b,
                128 + 0.43922 * r - 0.39894 * g - 0.04027 * b)
    return (16 + 0.25679 * r + 0.50413 * g + 0.09791 * b, 128 - 0.14822 * r - 0.29099 * g + 0.43922 * b,
            128 + 0.43922 * r - 0.36779 * g - 0.07143 * b)


def apply_yuv(planes: list[np.ndarray], masks: list[tuple[Mask, list]], width: int, height: int, hd: bool) -> None:
    """Рендер: закрывает области масок прямо в кадре формата yuv420p. masks — пары (маска, её рамка сейчас)."""
    scale = height / REF_HEIGHT
    y, u, v = planes
    for mask, box in masks:
        bw, bh, left, top, x0, y0, x1, y1 = _placement(box, width, height, even=True)
        if x1 - x0 < 2 or y1 - y0 < 2 or mask.fill == "smart":      # умную заливку делает inpaint.py
            continue
        alpha = shape_alpha(mask, bw, bh, int(round(mask.feather * scale)), geometry(box))[y0 - top:y1 - top, x0 - left:x1 - left]
        alpha_c = alpha.reshape(alpha.shape[0] // 2, 2, alpha.shape[1] // 2, 2).mean(axis=(1, 3))
        cx0, cy0, cx1, cy1 = x0 // 2, y0 // 2, x1 // 2, y1 // 2
        if mask.fill == "color":
            fy, fu, fv = yuv_of(mask.color, hd)
            see = color_alpha(mask.color)            # полупрозрачный цвет: кадр немного просвечивает
            if see < 1:
                alpha, alpha_c = alpha * see, alpha_c * see
            targets = ((y, fy, alpha, (y0, y1, x0, x1)), (u, fu, alpha_c, (cy0, cy1, cx0, cx1)), (v, fv, alpha_c, (cy0, cy1, cx0, cx1)))
            for plane, value, a, (r0, r1, c0, c1) in targets:
                part = plane[r0:r1, c0:c1]
                part[:] = np.round(part * (1 - a) + value * a).astype(np.uint8)
        else:
            radius = max(1, int(round(mask.strength * scale)))
            for plane, a, (r0, r1, c0, c1), rad in ((y, alpha, (y0, y1, x0, x1), radius),
                                                    (u, alpha_c, (cy0, cy1, cx0, cx1), max(1, radius // 2)),
                                                    (v, alpha_c, (cy0, cy1, cx0, cx1), max(1, radius // 2))):
                part = plane[r0:r1, c0:c1]
                soft = _blurred(plane, c0, r0, c1, r1, rad)
                part[:] = np.clip(np.round(part * (1 - a) + soft * a), 0, 255).astype(np.uint8)


_FRAME_BLURS: list = []                  # [(кадр, сила, размытый кадр)] — последние размытые кадры окна просмотра


def _frame_blur(frame: np.ndarray, radius: int) -> np.ndarray:
    """Весь кадр окна просмотра, размытый с этой силой. Пока кадр тот же (маску тянут мышью, меняют форму или
    края), размытие не считается заново: каждая маска берёт из готового кадра свой кусок. Раньше на каждое
    движение мыши размытие считалось отдельно для каждой маски — при десятке масок это сотни миллисекунд."""
    for i, (was, r, done) in enumerate(_FRAME_BLURS):
        if was is frame and r == radius:
            if i:
                _FRAME_BLURS.insert(0, _FRAME_BLURS.pop(i))
            return done
    done = quick_blur(frame, radius)
    _FRAME_BLURS.insert(0, (frame, radius, done))
    del _FRAME_BLURS[4:]                     # кадр один, сил размытия у масок обычно одна-две
    return done


def preview_patches(frame: np.ndarray | None, masks: list[tuple[Mask, list]]) -> list[tuple[QImage, list]]:
    """Окно просмотра: картинки-заплатки для каждой маски. frame — текущий кадр (высота, ширина, 3) в RGB или None.

    Возвращает пары (картинка с прозрачностью, рамка маски в долях кадра).
    """
    out = []
    for mask, box in masks:
        if frame is None or mask.fill == "color":
            w = h = 0
            if frame is not None:
                h, w = frame.shape[:2]
            bw, bh = max(8, int(round(box[2] * (w or 960)))), max(8, int(round(box[3] * (h or 540))))
            scale = (h or 540) / REF_HEIGHT
            alpha = shape_alpha(mask, bw, bh, int(round(mask.feather * scale)), geometry(box))
            c = qcolor(mask.color) if mask.fill == "color" else QColor(128, 128, 128)
            rgba = np.empty((bh, bw, 4), dtype=np.uint8)
            rgba[..., 0], rgba[..., 1], rgba[..., 2] = c.red(), c.green(), c.blue()
            rgba[..., 3] = np.round(alpha * (c.alpha() if mask.fill == "color" else 150))
            out.append((QImage(rgba.data, bw, bh, bw * 4, QImage.Format.Format_RGBA8888).copy(), list(box)))
            continue
        height, width = frame.shape[:2]
        scale = height / REF_HEIGHT
        bw, bh, left, top, x0, y0, x1, y1 = _placement(box, width, height, even=False)
        if x1 - x0 < 2 or y1 - y0 < 2:
            continue
        alpha = shape_alpha(mask, bw, bh, int(round(mask.feather * scale)), geometry(box))[y0 - top:y1 - top, x0 - left:x1 - left]
        # умная заливка, пока не посчитана, показывается сильным размытием
        radius = max(1, int(round((45 if mask.fill == "smart" else mask.strength) * scale)))
        soft = _frame_blur(frame, radius)[y0:y1, x0:x1]
        rgba = np.empty((y1 - y0, x1 - x0, 4), dtype=np.uint8)
        rgba[..., :3] = np.clip(np.round(soft), 0, 255)
        rgba[..., 3] = np.round(alpha * 255)
        visible = [(x0 + x1) / 2 / width, (y0 + y1) / 2 / height, (x1 - x0) / width, (y1 - y0) / height]
        out.append((QImage(rgba.data, x1 - x0, y1 - y0, (x1 - x0) * 4, QImage.Format.Format_RGBA8888).copy(), visible))
    return out


def paint_color_mask(p, data: dict, width: float, height: float) -> QRectF:
    """Рисует маску с заливкой цветом как обычную картинку поверх кадра (для быстрого рендера)."""
    width, height = int(width), int(height)
    mask = Mask(0, 1, shape=data["shape"], points=data["points"], color=data["color"], feather=data["feather"], box=data["box"])
    bw, bh, left, top, _x0, _y0, _x1, _y1 = _placement(data["box"], width, height, even=False)
    alpha = shape_alpha(mask, bw, bh, int(round(mask.feather * height / REF_HEIGHT)), geometry(data["box"]))
    c = qcolor(mask.color)
    alpha = alpha * c.alphaF()                                       # полупрозрачный цвет маски
    rgba = np.empty((bh, bw, 4), dtype=np.uint8)                      # порядок байтов B, G, R, A; цвет умножен на прозрачность
    rgba[..., 0], rgba[..., 1], rgba[..., 2] = np.rint(alpha * c.blue()), np.rint(alpha * c.green()), np.rint(alpha * c.red())
    rgba[..., 3] = np.rint(alpha * 255)
    image = QImage(rgba.data, bw, bh, bw * 4, QImage.Format.Format_ARGB32_Premultiplied)
    p.drawImage(left, top, image)
    return QRectF(left, top, bw, bh)


def paint_cut(p, data: dict, width: float, height: float) -> QRectF:
    """Стирает уже нарисованное в области трекера (надпись «уходит за предмет»). Рисуется на прозрачном слое
    надписей, поэтому в этом месте снова видно видео."""
    from PySide6.QtGui import QPainter
    width, height = int(width), int(height)
    mask = Mask(0, 1, shape=data["shape"], points=data["points"], box=data["box"])
    bw, bh, left, top, _x0, _y0, _x1, _y1 = _placement(data["box"], width, height, even=False)
    alpha = shape_alpha(mask, bw, bh, 0, geometry(data["box"]))
    rgba = np.zeros((bh, bw, 4), dtype=np.uint8)
    rgba[..., 3] = np.rint(alpha * 255)
    image = QImage(rgba.data, bw, bh, bw * 4, QImage.Format.Format_ARGB32_Premultiplied)
    p.save()
    p.setCompositionMode(QPainter.CompositionMode.CompositionMode_DestinationOut)
    p.drawImage(left, top, image)
    p.restore()
    return QRectF(left, top, bw, bh)


def blur_groups(masks: list[Mask]) -> dict[int, list[Mask]]:
    """Маски размытия, собранные по силе: у каждой группы в быстром рендере своя размытая копия кадра."""
    groups: dict[int, list[Mask]] = {}
    for mask in masks:
        if mask.fill == "blur":
            groups.setdefault(int(mask.strength), []).append(mask)
    return groups


def group_alpha(masks_now: list[tuple[Mask, list]], width: int, height: int, region: tuple[int, int, int, int]) -> np.ndarray:
    """Общая «дырка» группы масок в области region = (x0, y0, x1, y1): 0…255, где 255 — полностью закрыто."""
    x0, y0, x1, y1 = region
    out = np.zeros((y1 - y0, x1 - x0), dtype=np.float32)
    scale = height / REF_HEIGHT
    for mask, box in masks_now:
        bw, bh, left, top, mx0, my0, mx1, my1 = _placement(box, width, height, even=False)
        ax0, ay0, ax1, ay1 = max(mx0, x0), max(my0, y0), min(mx1, x1), min(my1, y1)
        if ax1 <= ax0 or ay1 <= ay0:
            continue
        alpha = shape_alpha(mask, bw, bh, int(round(mask.feather * scale)), geometry(box))[ay0 - top:ay1 - top, ax0 - left:ax1 - left]
        part = out[ay0 - y0:ay1 - y0, ax0 - x0:ax1 - x0]
        np.maximum(part, alpha, out=part)
    return np.rint(out * 255).astype(np.uint8)
