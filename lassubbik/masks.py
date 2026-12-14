"""Маски: расчёт формы и заливки. Один и тот же код закрывает область и в окне просмотра, и при рендере."""
from __future__ import annotations

import math

import numpy as np
from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QImage, QPainter, QPainterPath, QPainterPathStroker, QPolygonF, QTransform

from . import meshwarp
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


def _warp_transform(rect: QRectF, warp: tuple | None) -> QTransform | None:
    if not warp:
        return None
    square = QPolygonF([rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft()])
    quad = QPolygonF([QPointF(rect.left() + warp[2 * i] * rect.width(), rect.top() + warp[2 * i + 1] * rect.height())
                      for i in range(4)])
    transform = QTransform()
    return transform if QTransform.quadToQuad(square, quad, transform) else None


def stroke_path(stroke: dict, rect: QRectF) -> QPainterPath:
    """Штрих карандаша или ластика маски внутри рамки rect: круглая кисть, вытянутая вместе с рамкой."""
    rx, ry = max(1e-5, float(stroke["rx"])), max(1e-5, float(stroke["ry"]))
    pts = [QPointF(u / rx, v / ry) for u, v in stroke["pts"]]         # здесь кисть — круг радиуса 1
    path = QPainterPath()
    if not pts:
        return path
    if len(pts) == 1:
        path.addEllipse(pts[0], 1.0, 1.0)
    else:
        line = QPainterPath(pts[0])
        for p in pts[1:]:
            line.lineTo(p)
        stroker = QPainterPathStroker()
        stroker.setWidth(2.0)
        stroker.setCapStyle(Qt.PenCapStyle.RoundCap)
        stroker.setJoinStyle(Qt.PenJoinStyle.RoundJoin)
        path = stroker.createStroke(line)
    tf = QTransform(rx * rect.width(), 0, 0, ry * rect.height(), rect.left(), rect.top())
    return tf.map(path).simplified()


def _stroke_parts(mask: Mask, rect: QRectF) -> list[tuple[str, QPainterPath]]:
    """Штрихи маски по порядку (как есть, без перспективы): ("add" или "cut", место)."""
    parts = []
    mesh = getattr(mask, "mesh", None)
    for stroke in getattr(mask, "paint", None) or []:
        path = stroke_path(stroke, rect)
        if meshwarp.bent(mesh):
            path = mesh_path(path, rect, mesh)
        parts.append((stroke.get("op", "add"), path))
    return parts


def shape_path(mask: Mask, rect: QRectF, warp: tuple | None = None, poly: tuple | None = None,
               strokes: bool = True) -> QPainterPath:
    """Контур маски внутри прямоугольника rect; warp — углы перспективы в долях rect, poly — свой контур кадра.
    Деформация сеткой (mask.mesh) гнёт контур внутри рамки, перспектива накладывается после неё.
    Штрихи карандаша и ластика (mask.paint) добавляют и стирают место по порядку (strokes=False — без них)."""
    if poly:
        path = QPainterPath()
        path.addPolygon(QPolygonF([QPointF(rect.left() + u * rect.width(), rect.top() + v * rect.height()) for u, v in poly]))
        path.closeSubpath()
    else:
        path = _plain_path(mask, rect)
    mesh = getattr(mask, "mesh", None)
    if meshwarp.bent(mesh):
        path = mesh_path(path, rect, mesh)
    if strokes:
        for op, part in _stroke_parts(mask, rect):
            path = path.subtracted(part) if op == "cut" else path.united(part)
    transform = _warp_transform(rect, warp)
    if transform is not None:
        path = transform.map(path)
    return path


def mesh_grid(mesh) -> np.ndarray:
    """Все точки сетки (строк, столбцов, 2) в долях рамки маски: ровное положение плюс сдвиги. Ровная сетка —
    4×4; после добавленных линий (Alt+щелчок) точек больше."""
    return meshwarp.net(mesh)[2]


def mesh_map(uv: np.ndarray, mesh) -> np.ndarray:
    """Куда сетка переносит точки (u, v) в долях рамки — та же поверхность Безье, что у текста."""
    us, vs, pts = meshwarp.net(mesh)
    return meshwarp.evaluate(pts, us, vs, uv[:, 0], uv[:, 1])


def mesh_path(path: QPainterPath, rect: QRectF, mesh) -> QPainterPath:
    """Контур маски, согнутый сеткой. Прямые стороны (у прямоугольника всего четыре точки) сначала делятся
    на короткие отрезки — иначе они бы не гнулись."""
    w, h = rect.width(), rect.height()
    if w <= 0 or h <= 0:
        return path
    step = max(w, h) / 64.0
    out = QPainterPath()
    out.setFillRule(path.fillRule())
    for poly in path.toFillPolygons():
        pts = [(p.x(), p.y()) for p in poly]
        if len(pts) < 3:
            continue
        dense = []
        for (x0, y0), (x1, y1) in zip(pts, pts[1:] + pts[:1]):
            n = max(1, int(math.ceil(math.hypot(x1 - x0, y1 - y0) / step)))
            for k in range(n):
                dense.append((x0 + (x1 - x0) * k / n, y0 + (y1 - y0) * k / n))
        uv = (np.asarray(dense, dtype=np.float64) - (rect.left(), rect.top())) / (w, h)
        xy = mesh_map(uv, mesh) * (w, h) + (rect.left(), rect.top())
        out.addPolygon(QPolygonF([QPointF(float(x), float(y)) for x, y in xy]))
        out.closeSubpath()
    return out


def _net_ok(grid: np.ndarray, gap: float = 0.0015) -> bool:
    """Сетка не вывернута: каждая клетка — выпуклый четырёхугольник, обойдённый в ту же сторону, что и ровная
    сетка, и не сплющенный в полоску. Тогда лист нигде не складывается сам в себя."""
    a, b = grid[:-1, :-1], grid[:-1, 1:]
    c, d = grid[1:, 1:], grid[1:, :-1]
    quad = (a, b, c, d)
    for k in range(4):
        p, q, r = quad[k], quad[(k + 1) % 4], quad[(k + 2) % 4]
        cross = (q[..., 0] - p[..., 0]) * (r[..., 1] - q[..., 1]) - (q[..., 1] - p[..., 1]) * (r[..., 0] - q[..., 0])
        if (cross < gap / max(1, (grid.shape[0] - 1) * (grid.shape[1] - 1) / 9)).any():
            return False
    return True


def limit_mesh(mesh: list, index: int, u: float, v: float) -> list:
    """Точку index сетки ставят в (u, v) — в долях рамки (узел сетки едет вместе со своими ручками). Ограничение,
    чтобы маска не сломалась: точки остаются внутри рамки, а клетки сетки — выпуклыми (лист не выворачивается
    и не складывается). Если точку тянут дальше, она останавливается на последнем месте, где сетка ещё цела."""
    us, vs, off = meshwarp.parse(mesh)
    flat = meshwarp.flat(us, vs)
    grid = flat + off
    cols = grid.shape[1]
    i, j = divmod(index, cols)
    group = [divmod(n, cols) for n in meshwarp.moved_with(mesh, index)]
    start = grid.copy()
    goal = np.array([min(max(u, 0.0), 1.0), min(max(v, 0.0), 1.0)]) - grid[i, j]

    def place(k: float) -> np.ndarray:
        out = start.copy()
        for r, c in group:
            out[r, c] = np.clip(start[r, c] + goal * k, 0.0, 1.0)
        return out
    grid = place(1.0)
    if not _net_ok(grid):
        lo, hi = 0.0, 1.0                     # ищем, докуда по пути к мыши сетка остаётся целой
        for _ in range(18):
            mid = (lo + hi) / 2
            if _net_ok(place(mid)):
                lo = mid
            else:
                hi = mid
        grid = place(lo)
    return meshwarp.dump(us, vs, grid - flat)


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
    mesh = getattr(mask, "mesh", None)
    paint = getattr(mask, "paint", None)
    key = (mask.shape, tuple(round(v, 4) for p in mask.points for v in p), w, h, feather, geo,
           tuple(round(float(v), 5) for v in mesh) if meshwarp.bent(mesh) else None,
           repr(paint) if paint else None)
    warp, poly = geo if geo else (None, None)
    cached = _alpha_cache.get(key)
    if cached is not None:
        return cached
    image = QImage(w, h, QImage.Format.Format_Grayscale8)
    image.fill(0)
    painter = QPainter(image)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    inset = min(feather, max(0, min(w, h) // 2 - 1))        # мягкий край уходит внутрь, наружу маска не расползается
    rect = QRectF(inset, inset, max(1, w - 2 * inset), max(1, h - 2 * inset))
    painter.fillPath(shape_path(mask, rect, warp, poly, strokes=False), QColor("#ffffff"))
    parts = _stroke_parts(mask, rect)
    if parts:                                   # карандаш и ластик — по порядку, прямо по картинке: быстрее, чем
        transform = _warp_transform(rect, warp)  # складывать и вычитать контуры
        for op, part in parts:
            if transform is not None:
                part = transform.map(part)
            painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_Source)
            painter.fillPath(part, QColor("#000000") if op == "cut" else QColor("#ffffff"))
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
    mask = Mask(0, 1, shape=data["shape"], points=data["points"], color=data["color"], feather=data["feather"], box=data["box"],
                mesh=data.get("mesh"))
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
    mask = Mask(0, 1, shape=data["shape"], points=data["points"], box=data["box"], mesh=data.get("mesh"))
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
