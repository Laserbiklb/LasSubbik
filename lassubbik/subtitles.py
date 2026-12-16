"""Отрисовка субтитров. Одна функция рисует и в окне просмотра, и (позже) при экспорте."""
from __future__ import annotations

import math
import time
import os
import re
import threading

import numpy as np

from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QBrush, QColor, QFont, QFontMetricsF, QImage, QLinearGradient, QPainter, QPainterPath, QPainterPathStroker, QPen, QPolygonF, QTransform
from PySide6.QtWidgets import QGraphicsItem

from . import meshwarp
from .colors import qcolor
from .project import Picture, Project, animate

REF_HEIGHT = 1080.0     # размеры в стиле заданы для кадра высотой 1080
MAX_WIDTH = 0.86        # доля ширины кадра, которую может занять строка
# эмодзи целиком: сам значок, модификаторы цвета кожи, вариант «цветной», склейки вроде 👨‍👩‍👧
EMOJI = re.compile("(?:[\U0001F000-\U0001FAFF\u2600-\u27BF\u2B00-\u2BFF\u2300-\u23FF]"
                   "[\U0001F3FB-\U0001F3FF\uFE0F]*(?:\u200D[\U0001F000-\U0001FAFF\u2600-\u27BF][\U0001F3FB-\U0001F3FF\uFE0F]*)*)")


def make_font(style: dict, scale: float) -> QFont:
    font = QFont(style["font"])
    font.setPixelSize(max(4, int(round(style["size"] * scale))))
    font.setBold(bool(style["bold"]))
    font.setItalic(bool(style["italic"]))
    if style.get("letter_spacing", 0):
        font.setLetterSpacing(QFont.SpacingType.AbsoluteSpacing, style["letter_spacing"] * scale)
    return font


def _greedy(words: list, width_of, max_width: float) -> list[list]:
    """Обычный перенос: слова в строку, пока влезают."""
    current = [words[0]]
    rows: list[list] = [current]
    for word in words[1:]:
        if width_of(current + [word]) <= max_width:
            current.append(word)
        else:
            current = [word]
            rows.append(current)
    return rows


def _wrap_rows(words: list, width_of, max_width: float, last_char) -> list[list]:
    """Переносит слова по строкам, а строки делает примерно равными по ширине — как в плеерах (libass, перенос
    по умолчанию): вместо «длинная строка и одно слово под ней» получаются две-три ровные строки. Число строк
    от этого не растёт. width_of(слова) — ширина строки из этих слов, last_char(слово) — его последняя буква."""
    rows = _greedy(words, width_of, max_width)
    if len(rows) >= 2:
        # самая узкая ширина, при которой строк столько же: ищем делением пополам
        longest = max(width_of([w]) for w in words)
        lo, hi = longest, max_width
        for _ in range(14):
            mid = (lo + hi) / 2
            if len(_greedy(words, width_of, mid)) <= len(rows):
                hi = mid
            else:
                lo = mid
        balanced = _greedy(words, width_of, hi)
        if len(balanced) == len(rows):
            rows = balanced
        if len(rows) == 2:                      # две строки: если рядом есть место после запятой или точки — рвём там
            widest = max(width_of(r) for r in rows)
            options = []
            for k in range(1, len(words)):
                left, right = width_of(words[:k]), width_of(words[k:])
                if max(left, right) <= min(max_width, widest * 1.15) and last_char(words[k - 1]) in ",.!?:;…—":
                    options.append((max(left, right), k))
            if options:
                k = min(options)[1]
                rows = [words[:k], words[k:]]
    return rows


def _break_word(units: list, width_of, max_width: float) -> list[list]:
    """Слово шире строки (длинное слово без пробелов) делится по буквам на куски, каждый — не шире строки.
    units — буквы слова (как удобно вызывающему), width_of(буквы) — ширина куска."""
    pieces: list[list] = [[]]
    for unit in units:
        if pieces[-1] and width_of(pieces[-1] + [unit]) > max_width:
            pieces.append([])
        pieces[-1].append(unit)
    return [p for p in pieces if p]


def wrap_text(text: str, fm: QFontMetricsF, max_width: float) -> list[str]:
    """Перенос обычного текста по словам (см. _wrap_rows). Слово шире строки переносится по буквам."""
    lines: list[str] = []
    for paragraph in text.split("\n"):
        words = []
        for word in paragraph.split():
            if len(word) > 1 and fm.horizontalAdvance(word) > max_width > 0:
                words += ["".join(p) for p in _break_word(list(word), lambda cs: fm.horizontalAdvance("".join(cs)),
                                                           max_width)]
            else:
                words.append(word)
        if not words:
            continue
        rows = _wrap_rows(words, lambda ws: fm.horizontalAdvance(" ".join(ws)), max_width, lambda w: w[-1])
        lines += [" ".join(r) for r in rows]
    return lines


def _fmt_font(font: QFont, fmt: dict) -> QFont:
    """Шрифт куска строки: курсив, жирный, свой шрифт и размер слов поверх шрифта стиля."""
    if not (fmt.get("i") or fmt.get("b") or fmt.get("face") or fmt.get("size")):
        return font
    f = QFont(font)
    if fmt.get("face"):
        f.setFamilies([str(fmt["face"])])
    if fmt.get("size"):
        k = max(0.3, min(3.0, int(fmt["size"]) / 100.0))
        if font.pixelSize() > 0:
            f.setPixelSize(max(2, int(round(font.pixelSize() * k))))
        else:
            f.setPointSizeF(max(1.0, font.pointSizeF() * k))
        spacing = font.letterSpacing()
        if spacing:
            f.setLetterSpacing(QFont.SpacingType.AbsoluteSpacing, spacing * k)
    if fmt.get("b"):
        f.setBold(True)
    if fmt.get("i"):
        f.setItalic(True)
    return f


def _fmt_key(fmt: dict) -> tuple:
    return (bool(fmt.get("b")), bool(fmt.get("i")), fmt.get("face") or "", int(fmt.get("size") or 0))


def _line_extras(lines: list, font: QFont, fm: QFontMetricsF) -> list[tuple[float, float]]:
    """Сколько строке нужно места сверх обычного (над и под строкой): слова, увеличенные «Размером слов», выше
    обычной строки. У строк без увеличенных слов — ноль, и всё стоит ровно там же, где раньше."""
    out = []
    for line in lines:
        above = below = 0.0
        if not isinstance(line, str):
            for _chunk, fmt in line:
                if fmt.get("size") and int(fmt["size"]) > 100:
                    m = QFontMetricsF(_fmt_font(font, fmt))
                    above = max(above, m.ascent() - fm.ascent())
                    below = max(below, m.descent() - fm.descent())
        out.append((above, below))
    return out


def baselines(lines: list, font: QFont, fm: QFontMetricsF, line_h: float, top: float) -> list[float]:
    """Где у каждой строки проходит линия, на которой стоят буквы."""
    out, extra = [], 0.0
    for i, (above, below) in enumerate(_line_extras(lines, font, fm)):
        extra += above
        out.append(top + i * line_h + fm.ascent() + extra)
        extra += below
    return out


def wrap_rich(text: str, font: QFont, max_width: float) -> list[list[tuple[str, dict]]]:
    """Перенос текста с оформлением части строки: строки из кусков (текст, оформление)."""
    from .richtext import runs
    metrics: dict = {}

    def advance(chunk: str, fmt: dict) -> float:
        key = _fmt_key(fmt)
        if key not in metrics:
            metrics[key] = QFontMetricsF(_fmt_font(font, fmt))
        return metrics[key].horizontalAdvance(chunk)

    def line_of(ws: list) -> list[tuple[str, dict]]:
        out: list[tuple[str, dict]] = []
        for word in ws:
            if out:                                   # пробел внутри подчёркнутой или цветной фразы — с её оформлением
                left, right = out[-1][1], word[0][1]
                out.append((" ", {k: v for k, v in left.items() if right.get(k) == v}))
            out += word
        merged: list[list] = []
        for chunk, fmt in out:
            if merged and merged[-1][1] == fmt:
                merged[-1][0] += chunk
            else:
                merged.append([chunk, fmt])
        return [(c, f) for c, f in merged]

    def width_of(ws: list) -> float:
        return sum(advance(c, f) for c, f in line_of(ws))

    paragraphs: list[list[tuple[str, dict]]] = [[]]
    for chunk, fmt in runs(text):
        for i, piece in enumerate(chunk.split("\n")):
            if i:
                paragraphs.append([])
            if piece:
                paragraphs[-1].append((piece, fmt))
    lines = []
    for para in paragraphs:
        words: list[list[tuple[str, dict]]] = []
        current: list[tuple[str, dict]] = []
        for chunk, fmt in para:
            for piece in re.split(r"(\s+)", chunk):
                if not piece:
                    continue
                if piece.isspace():
                    if current:
                        words.append(current)
                        current = []
                else:
                    current.append((piece, fmt))
        if current:
            words.append(current)
        if not words:
            continue
        split: list[list[tuple[str, dict]]] = []
        for word in words:                       # слово шире строки — по буквам, каждая со своим оформлением
            if max_width > 0 and sum(len(c) for c, _f in word) > 1 and width_of([word]) > max_width:
                letters = [(ch, f) for c, f in word for ch in c]
                for piece in _break_word(letters, lambda ls: width_of([ls]), max_width):
                    merged: list[list] = []
                    for ch, f in piece:
                        if merged and merged[-1][1] == f:
                            merged[-1][0] += ch
                        else:
                            merged.append([ch, f])
                    split.append([(c, f) for c, f in merged])
            else:
                split.append(word)
        words = split
        rows = _wrap_rows(words, width_of, max_width, lambda w: w[-1][0][-1])
        lines += [line_of(r) for r in rows]
    return lines


def _marker_rect(x: float, base: float, advance: float, m: QFontMetricsF) -> QRectF:
    """Плашка маркера за куском строки: от верха заглавных букв до низа хвостов, чуть шире самих слов."""
    pad = m.height() * 0.08
    return QRectF(x - pad, base - m.ascent() * 0.92, advance + 2 * pad, m.ascent() * 0.92 + m.descent() * 1.1)


def line_width(line, font: QFont, fm: QFontMetricsF) -> float:
    """Ширина строки: обычной или собранной из кусков с разным оформлением."""
    if isinstance(line, str):
        return fm.horizontalAdvance(line)
    return sum(QFontMetricsF(_fmt_font(font, f)).horizontalAdvance(c) for c, f in line)


def _blur_once(alpha: np.ndarray, radius: int) -> np.ndarray:
    """Один проход размытия силуэта (для сияния и мягкой тени): OpenCV, а без него — по-старому."""
    try:
        import cv2
        side = 2 * radius + 1
        return cv2.blur(alpha, (side, side), borderType=cv2.BORDER_CONSTANT)       # за краем — пусто, как и раньше
    except Exception:
        return _box_blur(_box_blur(alpha, radius, 0), radius, 1)


def _box_blur(a: np.ndarray, radius: int, axis: int) -> np.ndarray:
    pad = [(0, 0), (0, 0)]
    pad[axis] = (radius + 1, radius)
    c = np.cumsum(np.pad(a, pad), axis=axis, dtype=np.float32)
    n = a.shape[axis]
    window = 2 * radius + 1
    if axis == 0:
        return (c[window:window + n] - c[:n]) / window
    return (c[:, window:window + n] - c[:, :n]) / window


def _grow(alpha: np.ndarray, r: float) -> np.ndarray:
    """Силуэт, расширенный на r точек во все стороны (круглые углы) — как обводка толщиной r.
    Считается по картинке за миллисекунды; «честная» линия Qt толщиной в сотни точек рисуется секундами."""
    if r <= 0:
        return alpha
    try:
        import cv2
    except Exception:
        return alpha
    far = cv2.distanceTransform((alpha < 0.5).astype(np.uint8), cv2.DIST_L2, cv2.DIST_MASK_PRECISE)
    return np.maximum(np.clip(r + 1.0 - far, 0.0, 1.0), alpha).astype(np.float32)


def _glow(path: QPainterPath, reach: float, outline: float, color: QColor, strength: float) -> tuple[QImage, QRectF]:
    """Сияние: силуэт букв рисуется в уменьшенном виде, размывается и растягивается обратно.

    Размытие маленькой картинки занимает миллисекунды, а после растяжения выглядит так же мягко.
    """
    margin = reach * 2.2 + outline + 2
    rect = path.boundingRect().adjusted(-margin, -margin, margin, margin)
    k = max(1.0, reach / 5.0, outline / 30.0)       # во сколько раз уменьшаем (толстой обводке — сильнее)
    w, h = max(4, math.ceil(rect.width() / k)), max(4, math.ceil(rect.height() / k))
    mask = QImage(w, h, QImage.Format.Format_ARGB32_Premultiplied)
    mask.fill(0)
    mp = QPainter(mask)
    mp.setRenderHint(QPainter.RenderHint.Antialiasing)
    mp.scale(w / rect.width(), h / rect.height())
    mp.translate(-rect.topLeft())
    mp.fillPath(path, QColor("#ffffff"))
    mp.end()
    alpha = np.frombuffer(mask.constBits(), dtype=np.uint8).reshape(h, mask.bytesPerLine())[:, 3:w * 4:4].astype(np.float32) / 255.0
    alpha = _grow(alpha, outline / k)               # обводка — тем же расширением силуэта, что и у самой обводки
    radius = max(1, int(round(reach / k * 0.55)))
    for _ in range(3):                              # три прохода простого размытия дают мягкое пятно
        alpha = _blur_once(alpha, radius)
    alpha = np.clip(alpha * (0.6 + strength * 2.6), 0.0, 1.0) * min(1.0, 0.25 + strength) * color.alphaF()
    out = np.empty((h, w, 4), dtype=np.uint8)       # порядок B, G, R, A; цвет умножен на A
    out[..., 0] = np.round(color.blue() * alpha)
    out[..., 1] = np.round(color.green() * alpha)
    out[..., 2] = np.round(color.red() * alpha)
    out[..., 3] = np.round(255 * alpha)
    image = QImage(out.data, w, h, w * 4, QImage.Format.Format_ARGB32_Premultiplied).copy()
    return image, rect


def _soft_shadow(path: QPainterPath, blur: float, outline: float, color: QColor) -> tuple[QImage, QRectF]:
    """Размытая тень: силуэт букв (с обводкой) в уменьшенном виде, размытый и растянутый обратно — как сияние."""
    margin = blur * 2.5 + outline + 2
    rect = path.boundingRect().adjusted(-margin, -margin, margin, margin)
    k = max(1.0, blur / 4.0, outline / 30.0)
    w, h = max(4, math.ceil(rect.width() / k)), max(4, math.ceil(rect.height() / k))
    mask = QImage(w, h, QImage.Format.Format_ARGB32_Premultiplied)
    mask.fill(0)
    mp = QPainter(mask)
    mp.setRenderHint(QPainter.RenderHint.Antialiasing)
    mp.scale(w / rect.width(), h / rect.height())
    mp.translate(-rect.topLeft())
    mp.fillPath(path, QColor("#ffffff"))
    mp.end()
    alpha = np.frombuffer(mask.constBits(), dtype=np.uint8).reshape(h, mask.bytesPerLine())[:, 3:w * 4:4].astype(np.float32) / 255.0
    alpha = _grow(alpha, outline / k)               # обводка — тем же расширением силуэта, что и у самой обводки
    radius = max(1, int(round(blur / k * 0.5)))
    for _ in range(3):
        alpha = _blur_once(alpha, radius)
    alpha = np.clip(alpha, 0.0, 1.0) * color.alphaF()
    out = np.empty((h, w, 4), dtype=np.uint8)
    out[..., 0] = np.round(color.blue() * alpha)
    out[..., 1] = np.round(color.green() * alpha)
    out[..., 2] = np.round(color.red() * alpha)
    out[..., 3] = np.round(255 * alpha)
    return QImage(out.data, w, h, w * 4, QImage.Format.Format_ARGB32_Premultiplied).copy(), rect


def _outline_cover(cover: np.ndarray, r: float, steps: tuple = (4, 2, 1)) -> np.ndarray:
    """Покрытие «буква + обводка толщиной r» с точностью до доли точки — без лесенки на изгибах.

    Буква нарисована со сглаживанием: по закраске точки края видно, где внутри неё на самом деле проходит граница
    (способ Gustavson, anti-aliased EDT). Раньше расстояние мерилось до целых точек буквы, и внешний край обводки
    повторял их ступеньки. Точный расчёт идёт только в узком кольце у края обводки — глубже она закрашена целиком."""
    import cv2
    c = cover.astype(np.float32) / 255.0
    h, w = c.shape
    seed = (cover > 0) & (cv2.dilate((cover < 255).astype(np.uint8), np.ones((3, 3), np.uint8)) > 0)
    if not seed.any():
        return c
    outside = (~seed).astype(np.uint8)
    far, lab = cv2.distanceTransformWithLabels(outside, cv2.DIST_L2, 5, labelType=cv2.DIST_LABEL_PIXEL)
    if r > 40:      # быстрое расстояние врёт на 1–2 %: на толстой обводке это больше запаса кольца — нужно точное
        far = cv2.distanceTransform(outside, cv2.DIST_L2, cv2.DIST_MASK_PRECISE)
    ids = np.flatnonzero(seed.ravel())
    sy, sx = np.divmod(ids, w)
    pad = np.pad(c, 1)                               # перепад закраски (Собель) — только в точках края
    g = lambda dy, dx: pad[sy + 1 + dy, sx + 1 + dx]
    gx = (g(-1, 1) + 2 * g(0, 1) + g(1, 1)) - (g(-1, -1) + 2 * g(0, -1) + g(1, -1))
    gy = (g(1, -1) + 2 * g(1, 0) + g(1, 1)) - (g(-1, -1) + 2 * g(-1, 0) + g(-1, 1))
    n = np.hypot(gx, gy)
    has = n > 1e-6
    nx = np.where(has, -gx / np.maximum(n, 1e-12), 0.0)          # наружу из буквы
    ny = np.where(has, -gy / np.maximum(n, 1e-12), 0.0)
    a = c.ravel()[ids]
    g1, g2 = np.maximum(np.abs(nx), np.abs(ny)), np.minimum(np.abs(nx), np.abs(ny))
    a1 = np.where(g1 > 0, 0.5 * g2 / np.maximum(g1, 1e-12), 0.0)
    # насколько граница отстоит от середины точки — по её закраске и наклону края
    df = np.where(a < a1, 0.5 * (g1 + g2) - np.sqrt(np.maximum(0.0, 2 * g1 * g2 * a)),
                  np.where(a < 1 - a1, (0.5 - a) * g1, -0.5 * (g1 + g2) + np.sqrt(np.maximum(0.0, 2 * g1 * g2 * (1 - a)))))
    bx = sx - nx * df
    by = sy - ny * df
    off = np.where(has, 0.0, 0.5)                    # точка без наклона (ровный угол) — граница на её краю
    ring = cv2.inRange(far, max(0.0, r - 2.0), r + 2.0)
    ring[cover == 255] = 0                           # внутри буквы и так закрашено целиком
    ys, xs = np.nonzero(ring)
    near = lab[ys, xs] - 1

    def dist(k):
        return np.hypot(xs - bx[k], ys - by[k]) - off[k]
    d = dist(near)
    m = max(steps)
    labels = np.full((h + 2 * m, w + 2 * m), -1, np.int32)
    labels[m:-m, m:-m] = lab - 1
    # Быстрый поиск даёт точку буквы «почти» ближайшую. Каждая точка кольца смотрит, что нашли соседи через
    # 4, 2 и 1 точку, и берёт ближайшую границу (так уточняет jump flooding).
    for step in steps:
        for dy in (-step, 0, step):
            for dx in (-step, 0, step):
                if dx or dy:
                    cand = labels[ys + m + dy, xs + m + dx]
                    ok = cand >= 0
                    cd = np.where(ok, dist(np.where(ok, cand, 0)), np.inf)
                    better = cd < d
                    d = np.where(better, cd, d)
                    near = np.where(better, cand, near)
        labels[ys + m, xs + m] = near
    edge = (far < r - 2.0).astype(np.float32)
    edge[ys, xs] = np.clip(r + 0.5 - d, 0.0, 1.0)
    return np.maximum(edge, c)


def _edge_mask(p: QPainter, path: QPainterPath, outline: float):
    """Силуэт букв вместе с обводкой — картинкой в точках экрана: (место, покрытие с обводкой, покрытие самих букв).

    Обводку и тень Qt рисует «честной» линией вокруг каждой буквы — на большом окне и в 4K это десятки миллисекунд
    на одну надпись. Здесь то же самое считается по картинке: буквы заливаются один раз, а обводка — это все точки
    не дальше её толщины от буквы (расстояние считает OpenCV). Форма та же — круглые углы, — а выходит в разы быстрее.
    None — считать так нельзя (перспектива, растянутые буквы, экран с масштабом): тогда рисуем по-старому."""
    device = p.device()
    if device is None:
        return None
    t = _device_transform(p)                 # экран с масштабом (125 %, 150 %): считаем в настоящих точках экрана
    if not t.isAffine() or abs(t.m11() - t.m22()) > 1e-6 or abs(t.m12() + t.m21()) > 1e-6:
        return None                             # обводка должна тянуться вместе с буквами — это умеет только линия
    k = math.hypot(t.m11(), t.m12())
    r = outline * k
    if r < 0.75 or r > 2000:
        return None
    try:
        import cv2
    except Exception:
        return None
    pad = int(math.ceil(r)) + 3
    rect = t.mapRect(path.boundingRect()).toAlignedRect().adjusted(-pad, -pad, pad, pad)
    dev_w, dev_h = _device_size(p)
    rect = rect.intersected(QRectF(0, 0, dev_w, dev_h).toAlignedRect().adjusted(-pad, -pad, pad, pad))
    w, h = rect.width(), rect.height()
    if w < 2 or h < 2 or w * h > 40_000_000:
        return None
    mask = QImage(w, h, QImage.Format.Format_Grayscale8)
    mask.fill(0)
    q = QPainter(mask)
    q.setRenderHint(QPainter.RenderHint.Antialiasing)
    q.translate(-rect.left(), -rect.top())
    q.setTransform(t, True)
    q.fillPath(path, QColor("#ffffff"))
    q.end()
    cover = np.frombuffer(mask.constBits(), dtype=np.uint8).reshape(h, mask.bytesPerLine())[:, :w]
    edge = _outline_cover(cover, r)
    return rect, edge, cover.astype(np.float32) / 255.0


def _tinted(alpha: np.ndarray, color: QColor, brush: QBrush | None = None, rect=None, t=None, area: QRectF | None = None) -> QImage:
    """Картинка «цвет × покрытие»: сплошной цвет или кисть-градиент (ей нужны место картинки и преобразование)."""
    h, w = alpha.shape
    if brush is not None:
        image = QImage(w, h, QImage.Format.Format_ARGB32_Premultiplied)
        image.fill(0)
        q = QPainter(image)
        q.translate(-rect.left(), -rect.top())
        q.setTransform(t, True)
        q.fillRect(area, brush)
        q.end()
        px = np.frombuffer(image.bits(), dtype=np.uint8).reshape(h, image.bytesPerLine())[:, : w * 4].reshape(h, w, 4)
        px[:] = (px * alpha[..., None] + 0.5).astype(np.uint8)
        return image
    alpha = alpha * color.alphaF()
    out = np.empty((h, w, 4), dtype=np.uint8)
    out[..., 0] = color.blue() * alpha + 0.5
    out[..., 1] = color.green() * alpha + 0.5
    out[..., 2] = color.red() * alpha + 0.5
    out[..., 3] = 255 * alpha + 0.5
    return QImage(out.data, w, h, w * 4, QImage.Format.Format_ARGB32_Premultiplied).copy()


def _device_transform(p: QPainter) -> QTransform:
    """Преобразование художника в настоящие точки экрана — с учётом масштаба Windows (125 %, 150 %)."""
    return p.deviceTransform()


def _device_size(p: QPainter) -> tuple[int, int]:
    """Размер холста в настоящих точках: у картинки он уже в точках, у окна — в «логических», умножаем на масштаб."""
    device = p.device()
    if isinstance(device, QImage):
        return device.width(), device.height()
    dpr = device.devicePixelRatioF() or 1.0
    return int(device.width() * dpr), int(device.height() * dpr)


def _stamp(p: QPainter, image: QImage, x: float, y: float) -> None:
    """Кладёт картинку, посчитанную в настоящих точках экрана, как есть — мимо поворота и масштаба художника."""
    p.save()
    p.resetTransform()
    k = p.deviceTransform().m11()            # масштаб экрана, который остаётся и без преобразований художника
    if abs(k - 1.0) > 1e-6 and k > 0:
        image.setDevicePixelRatio(k)
        p.drawImage(QPointF(x / k, y / k), image)
    else:
        p.drawImage(QPointF(x, y), image)
    p.restore()


CORNER_INSET = 34      # отступ водяного знака от краёв кадра (в размерах для высоты 1080)


def corner_position(text: str, style: dict, width: float, height: float, corner: int) -> dict:
    """Положение надписи в углу кадра. corner: 0 — справа внизу, 1 — слева внизу, 2 — слева вверху, 3 — справа вверху."""
    from .richtext import plain
    fm = QFontMetricsF(make_font(style, 1.0))
    text = plain(text)
    if style.get("vertical"):
        from .richtext import vertical
        text = vertical(text)
    lines = wrap_text(text, fm, wrap_width(style, width, height) * REF_HEIGHT / height) or [text]
    text_w = max(fm.horizontalAdvance(line) for line in lines)
    text_h = fm.lineSpacing() * len(lines)
    half = width / height * REF_HEIGHT / 2 - CORNER_INSET - text_w / 2
    right = corner in (0, 3)
    bottom = corner in (0, 1)
    return {"offset_x": int(round(half if right else -half)),
            "margin": int(round(CORNER_INSET if bottom else REF_HEIGHT - CORNER_INSET - text_h))}


SHAPES = ("rect", "ellipse", "line", "arrow")


def shape_strokes(kind: str, a: tuple, b: tuple, aspect: float, size: float, fill: bool = False, even: bool = False) -> list:
    """Фигура пером: прямоугольник, овал, линия или стрелка от точки a до b (доли кадра).

    Фигура сразу становится обычными штрихами-ломаными — поэтому её так же двигают, растягивают, стирают
    ластиком и рисуют в рендере. even (Shift) — квадрат, круг или линия под углом, кратным 45°.
    aspect — ширина кадра к высоте, size — толщина пера в единицах кадра 1080."""
    (x0, y0), (x1, y1) = a, b
    dx, dy = (x1 - x0) * aspect, y1 - y0               # в одних единицах (доли высоты), чтобы круг был кругом
    if even:
        if kind in ("rect", "ellipse"):
            side = max(abs(dx), abs(dy))
            dx, dy = math.copysign(side, dx or 1), math.copysign(side, dy or 1)
        else:
            angle = round(math.atan2(dy, dx) / (math.pi / 4)) * (math.pi / 4)
            length = math.hypot(dx, dy)
            dx, dy = length * math.cos(angle), length * math.sin(angle)
    x1, y1 = x0 + dx / aspect, y0 + dy

    def pt(x: float, y: float) -> list:
        return [round(x, 5), round(y, 5), 1.0]

    if kind == "rect":
        corners = [pt(x0, y0), pt(x1, y0), pt(x1, y1), pt(x0, y1), pt(x0, y0)]
        return [{"points": corners, "sharp": True, **({"fill": True} if fill else {})}]
    if kind == "ellipse":
        cx, cy, rx, ry = (x0 + x1) / 2, (y0 + y1) / 2, abs(x1 - x0) / 2, abs(y1 - y0) / 2
        n = 72
        ring = [pt(cx + rx * math.cos(2 * math.pi * k / n), cy + ry * math.sin(2 * math.pi * k / n)) for k in range(n + 1)]
        return [{"points": ring, **({"fill": True} if fill else {})}]
    line = {"points": [pt(x0, y0), pt(x1, y1)]}
    if kind != "arrow":
        return [line]
    length = math.hypot(dx, dy)
    if length < 1e-4:
        return [line]
    head = min(length * 0.45, max(0.03, size / 1080.0 * 4.5))     # наконечник растёт с толщиной, но не длиннее половины
    ux, uy = dx / length, dy / length
    wings = []
    for turn in (-1, 1):
        ang = math.radians(28) * turn
        wx = -(ux * math.cos(ang) - uy * math.sin(ang)) * head
        wy = -(ux * math.sin(ang) + uy * math.cos(ang)) * head
        wings.append(pt(x1 + wx / aspect, y1 + wy))
    return [line, {"points": [wings[0], pt(x1, y1), wings[1]]}]


def gradient_brush(rect: QRectF, first: str, second: str, angle: float) -> QBrush:
    """Линейный градиент по прямоугольнику текста: от first к second под углом angle (0° — слева направо, 90° — сверху вниз)."""
    a = math.radians(angle)
    dx, dy = math.cos(a), math.sin(a)
    half = (abs(rect.width() * dx) + abs(rect.height() * dy)) / 2 or 1.0
    c = rect.center()
    grad = QLinearGradient(QPointF(c.x() - dx * half, c.y() - dy * half), QPointF(c.x() + dx * half, c.y() + dy * half))
    grad.setColorAt(0.0, qcolor(first))
    grad.setColorAt(1.0, qcolor(second))
    return QBrush(grad)


def draw_strokes(p: QPainter, strokes: list, width: float, height: float) -> QRectF:
    """Рисунок от руки: штрихи с толщиной по нажиму пера. Возвращает занятый прямоугольник."""
    unit = height / REF_HEIGHT
    p.save()
    p.setRenderHint(QPainter.RenderHint.Antialiasing)
    bounds = QRectF()
    for stroke in strokes:
        pts = stroke.get("points") or []
        if not pts:
            continue
        colour = qcolor(stroke.get("color", "#000000"))
        size = max(0.5, float(stroke.get("size", 8)) * unit)

        def thick(pressure: float) -> float:
            return max(0.6, size * (0.25 + 0.75 * max(0.0, min(1.0, pressure))))

        def pen(w: float) -> QPen:
            return QPen(colour, w, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)

        if stroke.get("fill") and len(pts) >= 3:         # залитая фигура
            p.setPen(pen(thick(1.0)))
            p.setBrush(colour)
            p.drawPolygon(QPolygonF([QPointF(q[0] * width, q[1] * height) for q in pts]))
            p.setBrush(Qt.BrushStyle.NoBrush)
        if stroke.get("sharp") and len(pts) >= 2:         # прямоугольник — с острыми углами
            p.setPen(QPen(colour, thick(1.0), Qt.PenStyle.SolidLine, Qt.PenCapStyle.SquareCap, Qt.PenJoinStyle.MiterJoin))
            p.drawPolyline(QPolygonF([QPointF(q[0] * width, q[1] * height) for q in pts]))
            pts = []
        if len(pts) == 1:
            p.setPen(pen(thick(pts[0][2])))
            p.drawPoint(QPointF(pts[0][0] * width, pts[0][1] * height))
        for a, b in zip(pts, pts[1:]):
            p.setPen(pen(thick((a[2] + b[2]) / 2)))
            p.drawLine(QPointF(a[0] * width, a[1] * height), QPointF(b[0] * width, b[1] * height))
        xs, ys = [q[0] * width for q in stroke["points"]], [q[1] * height for q in stroke["points"]]
        bounds = bounds.united(QRectF(min(xs) - size, min(ys) - size, max(xs) - min(xs) + 2 * size, max(ys) - min(ys) + 2 * size))
    p.restore()
    return bounds


_IMAGES: dict = {}                     # открытые картинки: (путь, время изменения файла) → QImage
_IMAGES_LOCK = threading.Lock()        # рендер рисует кадры в нескольких потоках
MAX_IMAGE_SIDE = 8192                  # больше незачем: кадр 4K меньше, а память кончается быстро


def _read_qt(path: str) -> QImage:
    from PySide6.QtGui import QImageReader
    QImageReader.setAllocationLimit(2048)      # по умолчанию Qt не открывает картинки больше 256 МБ в памяти
    reader = QImageReader(path)
    reader.setDecideFormatFromContent(True)    # .png, который на самом деле JPG или WEBP, тоже откроется
    reader.setAutoTransform(True)              # фото с телефона — с правильным поворотом
    image = reader.read()
    return image


def _from_rgba(raw) -> QImage:
    raw = np.ascontiguousarray(raw)
    return QImage(raw.data, raw.shape[1], raw.shape[0], raw.shape[1] * 4, QImage.Format.Format_RGBA8888).copy()


def _read_cv(path: str) -> QImage:
    import cv2
    raw = cv2.imdecode(np.fromfile(path, dtype=np.uint8), cv2.IMREAD_UNCHANGED)
    if raw is None:
        return QImage()
    if raw.dtype != np.uint8:                  # 16-битные PNG
        raw = (raw / 257).astype(np.uint8)
    if raw.ndim == 2:
        raw = cv2.cvtColor(raw, cv2.COLOR_GRAY2RGBA)
    elif raw.shape[2] == 3:
        raw = cv2.cvtColor(raw, cv2.COLOR_BGR2RGBA)
    else:
        raw = cv2.cvtColor(raw, cv2.COLOR_BGRA2RGBA)
    return _from_rgba(raw)


def _read_av(path: str) -> QImage:
    """Последняя попытка — через FFmpeg: он читает почти всё (AVIF, странные PNG и WEBP)."""
    import av
    with av.open(path) as box:
        for frame in box.decode(video=0):
            return _from_rgba(frame.to_ndarray(format="rgba"))
    return QImage()


last_image_error = ""                  # почему не открылась последняя картинка — для сообщения


def load_image(path: str) -> QImage | None:
    """Картинка с диска (PNG, JPG, WEBP) с прозрачностью. None — файла нет или его не прочитать."""
    global last_image_error
    try:
        stamp = os.path.getmtime(path)
    except (OSError, TypeError):
        last_image_error = "файл не найден"
        return None
    key = (os.path.normcase(os.path.abspath(path)), stamp)
    with _IMAGES_LOCK:
        image = _IMAGES.get(key)
    if image is not None:
        return image
    image, errors = QImage(), []
    for read in (_read_qt, _read_cv, _read_av):
        try:
            image = read(path)
        except Exception as error:  # noqa: BLE001
            errors.append(str(error))
            image = QImage()
        if not image.isNull():
            break
    if image.isNull():                 # неудачу не запоминаем: файл могли докачать или пересохранить
        last_image_error = "формат не распознан" + (f" ({errors[-1][:80]})" if errors else "")
        return None
    if max(image.width(), image.height()) > MAX_IMAGE_SIDE:
        image = image.scaled(MAX_IMAGE_SIDE, MAX_IMAGE_SIDE, Qt.AspectRatioMode.KeepAspectRatio,
                             Qt.TransformationMode.SmoothTransformation)
    image = image.convertToFormat(QImage.Format.Format_ARGB32_Premultiplied)
    with _IMAGES_LOCK:
        _IMAGES[key] = image
        while len(_IMAGES) > 24:
            _IMAGES.pop(next(iter(_IMAGES)))
    return image


_SMALLER: dict = {}                    # уменьшенные копии картинок: (cacheKey, ширина) → QImage


def _image_for(image: QImage, need_w: float) -> QImage:
    """Копия картинки не меньше нужной ширины в пикселях экрана (степенями двойки).

    Огромную картинку, которая на экране занимает сотню пикселей, сжимать каждый раз заново дорого:
    ползунки и перетаскивание тормозили бы. Уменьшенные копии делаются один раз и запоминаются."""
    width = image.width()
    while width >= 2 * max(64.0, need_w) and width > 64:
        width //= 2
    if width >= image.width():
        return image
    key = (image.cacheKey(), width)
    with _IMAGES_LOCK:
        small = _SMALLER.get(key)
    if small is None:
        small = image.scaledToWidth(width, Qt.TransformationMode.SmoothTransformation)
        with _IMAGES_LOCK:
            _SMALLER[key] = small
            while len(_SMALLER) > 32:
                _SMALLER.pop(next(iter(_SMALLER)))
    return small


def _image_bounds(style: dict, width: float, height: float) -> QRectF | None:
    """Где на кадре стоит картинка: "size" — её высота, "margin" — отступ низа, "offset_x" — сдвиг от центра."""
    image = load_image(style["image"])
    if image is None or image.height() < 1:
        return None
    scale = height / REF_HEIGHT
    h = max(1.0, float(style.get("size", 300)) * scale)
    w = h * image.width() / image.height()
    return QRectF((width - w) / 2 + style.get("offset_x", 0) * scale, height - style.get("margin", 0) * scale - h, w, h)


def wrap_width(style: dict, width: float, height: float) -> float:
    """Ширина поля текста в точках кадра: по ней переносятся длинные строки. box_w — своя ширина поля
    (в единицах кадра 1080), её задают, растягивая боковую сторону рамки; нет — 86 % ширины кадра."""
    own = style.get("box_w")
    if own:
        return max(8.0, float(own) * height / REF_HEIGHT)
    return width * MAX_WIDTH


_FIT: dict = {}          # подобранный размер шрифта для рамки фиксированной высоты: (текст, стиль, кадр) → размер


def _lines_for(text: str, style: dict, scale: float, limit: float, size: float):
    """Шрифт, строки и высота блока при данном размере шрифта (в единицах кадра 1080)."""
    font = make_font({**style, "size": size}, scale)
    fm = QFontMetricsF(font)
    from .richtext import is_rich
    lines = wrap_rich(text, font, limit) if is_rich(text) else wrap_text(text, fm, limit)
    if not lines:
        return font, fm, lines, 0.0, 0.0
    line_h = fm.lineSpacing() * max(10, style.get("line_spacing", 100)) / 100.0
    block_h = line_h * (len(lines) - 1) + fm.lineSpacing() + sum(a + b for a, b in _line_extras(lines, font, fm))
    return font, fm, lines, line_h, block_h


def _layout(text: str, style: dict, width: float, height: float):
    """Раскладка текста по строкам: шрифт, строки, их ширины и место на кадре. None, если рисовать нечего.

    Рамка текста (box_w, box_h — растянуты сторонами рамки, в единицах кадра 1080) не зависит от длины текста:
    короткий текст стоит посередине большой рамки, длинный переносится по её ширине, а если не влезает по высоте —
    шрифт уменьшается, пока не влезет."""
    if style.get("image"):                     # картинка: вместо строк — один прямоугольник
        bounds = _image_bounds(style, width, height)
        return None if bounds is None else (None, None, [], [], 0.0, bounds.top(), 0.0, bounds)
    scale = height / REF_HEIGHT
    from .richtext import vertical
    if style.get("vertical"):                  # вертикальный текст: буквы стоят прямо, столбиком
        text = vertical(text)
    limit = wrap_width(style, width, height)
    size = float(style["size"])
    box_h = float(style.get("box_h") or 0) * scale
    font, fm, lines, line_h, block_h = _lines_for(text, style, scale, limit, size)
    if not lines:
        return None
    if box_h > 0 and block_h > box_h:          # не влезает по высоте рамки — подбираем шрифт меньше
        key = (text, size, style.get("font"), style.get("bold"), style.get("italic"), style.get("letter_spacing"),
               style.get("line_spacing"), style.get("box_w"), style.get("box_h"), style.get("vertical"), width, height)
        fit = _FIT.get(key)
        if fit is None:
            lo, hi = 2.0, size
            for _ in range(12):
                mid = (lo + hi) / 2
                if _lines_for(text, style, scale, limit, mid)[4] <= box_h:
                    lo = mid
                else:
                    hi = mid
            fit = lo
            _FIT[key] = fit
            while len(_FIT) > 400:
                _FIT.pop(next(iter(_FIT)))
        font, fm, lines, line_h, block_h = _lines_for(text, style, scale, limit, fit)
        if not lines:
            return None
    widths = [line_width(line, font, fm) for line in lines]
    shift = style.get("offset_x", 0) * scale
    box_w = limit if style.get("box_w") else max(widths)
    bottom = height - style["margin"] * scale
    if box_h > 0:                              # рамка своей высоты: текст посередине неё
        top = bottom - box_h + (box_h - block_h) / 2
        bounds = QRectF((width - box_w) / 2 + shift, bottom - box_h, box_w, box_h)
    else:
        top = bottom - block_h
        bounds = QRectF((width - box_w) / 2 + shift, top, box_w, block_h)
    return font, fm, lines, widths, line_h, top, shift, bounds


def _stretch(style: dict) -> tuple[float, float]:
    """Ширина и высота букв (в разах): 100 % — как есть."""
    return (max(0.05, float(style.get("scale_x", 100) or 100) / 100.0),
            max(0.05, float(style.get("scale_y", 100) or 100) / 100.0))


def stretch_transform(rect: QRectF, style: dict) -> QTransform:
    sx, sy = _stretch(style)
    ax, ay = rect.center().x(), rect.bottom()
    return QTransform().translate(ax, ay).scale(sx, sy).translate(-ax, -ay)


def post_transform(style: dict) -> QTransform | None:
    """Перспектива трекера (матрица 3×3 по строкам, в пикселях кадра) как преобразование Qt."""
    h = style.get("_post")
    if not h:
        return None
    return QTransform(h[0], h[3], h[6], h[1], h[4], h[7], h[2], h[5], h[8])


def scale_warp(warp, old_size, new_size) -> list | None:
    """Углы перспективы для текста другого размера. Сдвиги углов записаны в точках кадра, а не в долях надписи:
    без этого при уменьшении текста перспектива оставалась прежней величины и надпись сильно перекашивало
    (казалось, что она странно поворачивается), а при увеличении — почти выпрямлялась."""
    try:
        ratio = float(new_size) / float(old_size)
    except (TypeError, ValueError, ZeroDivisionError):
        return None
    if not warp or not any(warp) or ratio <= 0 or abs(ratio - 1) < 1e-9:
        return None
    return [round(float(v) * ratio, 3) for v in warp]


def warp_quad(rect: QRectF, warp, scale: float) -> QPolygonF:
    """Углы текста с перспективой: левый верхний, правый верхний, правый нижний, левый нижний (сдвиги — в единицах кадра 1080)."""
    corners = (rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft())
    w = list(warp or []) + [0.0] * 8
    return QPolygonF([QPointF(c.x() + w[2 * i] * scale, c.y() + w[2 * i + 1] * scale) for i, c in enumerate(corners)])


def warp_transform(rect: QRectF, warp, scale: float) -> QTransform | None:
    if not warp or not any(warp) or rect.width() < 1 or rect.height() < 1:
        return None
    t = QTransform()
    src = QPolygonF([rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft()])
    return t if QTransform.quadToQuad(src, warp_quad(rect, warp, scale), t) else None


# ---------- деформация сеткой (как «Деформация» в Photoshop) ----------
# Надпись или картинка лежит на «резиновом листе». Лист задают 16 точек — сетка 4×4: углы, по две точки на каждой
# стороне и четыре внутри. В стиле хранятся сдвиги этих точек от ровного положения — 32 числа в долях ширины и
# высоты самой надписи. Поэтому форма принадлежит надписи: меняют размер или текст — изгиб растёт и тянется вместе
# с ней, а не остаётся прежнего размера на новом тексте.

def _grow_quad(pts: list, pad: float) -> list[QPointF]:
    """Четырёхугольник, раздвинутый на pad наружу: каждый угол отходит вдоль своих двух сторон. Угол зависит
    только от себя и соседей, поэтому сдвиг одного угла почти не трогает остальные."""
    out = []
    n = len(pts)
    for i in range(n):
        c, prev, nxt = pts[i], pts[i - 1], pts[(i + 1) % n]
        shift = QPointF()
        for other in (prev, nxt):
            dx, dy = c.x() - other.x(), c.y() - other.y()
            length = math.hypot(dx, dy)
            if length > 1e-6:
                shift += QPointF(dx / length, dy / length) * pad
        out.append(c + shift)
    return out


def has_mesh(style: dict) -> bool:
    return meshwarp.bent(style.get("mesh"))


SHARP_MAX = 6.0          # во сколько раз крупнее экрана можно готовить картинку надписи (дальше — предел по точкам)


def magnification(style: dict, bounds: QRectF, scale: float) -> float:
    """Во сколько раз деформация, перспектива и растяжение букв увеличивают надпись в самом растянутом месте.
    Надпись рисуется ровной в картинку и потом тянется — картинку нужно готовить во столько же раз крупнее,
    иначе буквы мылятся. Раньше учитывались только стороны рамки и не больше чем вдвое: при «Высоте букв» 300 %
    или сильно вытянутой сетке картинка растягивалась втрое и больше — особенно заметно на пиксельных шрифтах."""
    if bounds.width() < 1 or bounds.height() < 1:
        return 1.0
    n = 9
    xs = [bounds.left() + bounds.width() * i / (n - 1) for i in range(n)]
    ys = [bounds.top() + bounds.height() * j / (n - 1) for j in range(n)]
    if has_mesh(style):
        grid = _mesh_grid(mesh_geom(bounds, style["mesh"], scale), bounds, xs, ys)     # (n, n, 2)
    else:
        grid = np.array([[[x, y] for x in xs] for y in ys], dtype=np.float64)
    sx, sy = _stretch(style)
    k = float(style.get("_scale", 1) or 1)
    chain = QTransform().scale(sx * k, sy * k)
    warp = warp_transform(bounds, style.get("warp"), scale)
    if warp is not None:
        chain = warp * chain
    m = np.array([[chain.m11(), chain.m12(), chain.m13()], [chain.m21(), chain.m22(), chain.m23()],
                  [chain.m31(), chain.m32(), chain.m33()]])
    flat = np.concatenate([grid.reshape(-1, 2), np.ones((n * n, 1))], axis=1) @ m
    w = np.where(np.abs(flat[:, 2:3]) < 1e-9, 1e-9, flat[:, 2:3])
    pts = (flat[:, :2] / w).reshape(n, n, 2)
    dx, dy = bounds.width() / (n - 1), bounds.height() / (n - 1)
    along_x = np.hypot(*np.moveaxis(pts[:, 1:] - pts[:, :-1], -1, 0)).max() / dx
    along_y = np.hypot(*np.moveaxis(pts[1:, :] - pts[:-1, :], -1, 0)).max() / dy
    grown = float(max(along_x, along_y, 1.0))
    return grown if math.isfinite(grown) else 1.0


class MeshGeom:
    """Сетка деформации на месте: границы кусков (us, vs) и места всех точек сетки в координатах кадра."""
    __slots__ = ("us", "vs", "points", "rect")

    def __init__(self, rect: QRectF, mesh, scale: float) -> None:
        us, vs, pts = meshwarp.net(mesh_shares(mesh, rect, scale))
        self.us, self.vs, self.rect = us, vs, rect
        self.points = pts * (rect.width(), rect.height()) + (rect.left(), rect.top())

    def qpoints(self) -> list[QPointF]:
        return [QPointF(float(x), float(y)) for x, y in self.points.reshape(-1, 2)]


def mesh_geom(rect: QRectF, mesh, scale: float) -> MeshGeom:
    return MeshGeom(rect, mesh, scale)


def mesh_points(rect: QRectF, mesh, scale: float) -> list[QPointF]:
    """Все точки сетки (по строкам, слева направо, сверху вниз) в координатах кадра. Ровная сетка — 16 точек;
    после добавленных линий (Alt+щелчок) их больше."""
    return MeshGeom(rect, mesh, scale).qpoints()


def mesh_shares(mesh, rect: QRectF, scale: float) -> list:
    """Сетка в долях ширины и высоты надписи. Первые сборки хранили сдвиги в единицах кадра — такие
    значения (они заметно больше единицы) переводятся в доли на лету."""
    if meshwarp.is_split(mesh):
        return list(mesh)                     # сетка с добавленными линиями появилась позже — она всегда в долях
    m = [float(v) for v in (list(mesh or []) + [0.0] * 32)[:32]]
    if any(abs(v) > 8 for v in m) and rect.width() > 0 and rect.height() > 0:
        m = [v * scale / (rect.width() if n % 2 == 0 else rect.height()) for n, v in enumerate(m)]
    return m


def _bern(t: float) -> tuple[float, float, float, float]:
    s = 1 - t
    return s * s * s, 3 * s * s * t, 3 * s * t * t, t * t * t


def mesh_at(geom, u: float, v: float) -> QPointF:
    """Куда лист переносит точку с долями (u, v) — поверхность Безье, как в Photoshop. geom — сетка на месте
    (MeshGeom) или, как раньше, список 16 точек ровной сетки 4×4."""
    if not isinstance(geom, MeshGeom):
        pts = np.array([[q.x(), q.y()] for q in geom], dtype=np.float64).reshape(4, 4, 2)
        x, y = meshwarp.evaluate(pts, np.array([0.0, 1.0]), np.array([0.0, 1.0]), [u], [v])[0]
        return QPointF(float(x), float(y))
    x, y = meshwarp.evaluate(geom.points, geom.us, geom.vs, [u], [v])[0]
    return QPointF(float(x), float(y))


def _mesh_grid(geom: MeshGeom, bounds: QRectF, xs, ys):
    """Куда лист переносит узлы сетки клеток (xs × ys) — сразу все, массивом (высота, ширина, 2)."""
    u = (np.asarray(xs, dtype=np.float64) - bounds.left()) / bounds.width()
    v = (np.asarray(ys, dtype=np.float64) - bounds.top()) / bounds.height()
    uc, vc = np.clip(u, 0.0, 1.0), np.clip(v, 0.0, 1.0)
    out = meshwarp.evaluate_grid(geom.points, geom.us, geom.vs, uc, vc)
    # поля картинки (обводка, тень) выходят за рамку сетки: там лист не гнём дальше, а продолжаем ровно от края —
    # иначе кубическая поверхность за своими пределами «улетает», и поля растягивает на полкадра
    out[..., 0] += ((u - uc) * bounds.width())[None, :]
    out[..., 1] += ((v - vc) * bounds.height())[:, None]
    return out


MESH_TOLERANCE = 3.0             # насколько клетка может быть не параллелограммом, в точках экрана


_EXACT_MAPS: dict = {}


def _mesh_forward(geom: MeshGeom, bounds: QRectF, t: QTransform, sx: np.ndarray, sy: np.ndarray):
    """Куда в точках устройства попадают места картинки (sx, sy) — через сетку и всё, что стоит после неё."""
    bw, bh = bounds.width(), bounds.height()
    u = (sx - bounds.left()) / bw
    v = (sy - bounds.top()) / bh
    uc, vc = np.clip(u, 0.0, 1.0), np.clip(v, 0.0, 1.0)
    out = np.empty((len(sx), 2))
    step = 65536                                 # кусками: иначе промежуточные массивы занимают сотни мегабайт
    for a in range(0, len(sx), step):
        out[a:a + step] = meshwarp.evaluate(geom.points, geom.us, geom.vs, uc[a:a + step], vc[a:a + step])
    x = out[:, 0] + (u - uc) * bw
    y = out[:, 1] + (v - vc) * bh
    w = t.m13() * x + t.m23() * y + t.m33()
    w = np.where(np.abs(w) < 1e-9, 1e-9, w)
    return (t.m11() * x + t.m21() * y + t.dx()) / w, (t.m12() * x + t.m22() * y + t.dy()) / w


def draw_meshed_exact(p: QPainter, image: QImage, target: QRectF, bounds: QRectF, geom: MeshGeom) -> bool:
    """Деформация без швов — для готового видео и для готовой согнутой картинки в окне. Для каждой точки результата
    находится, откуда в ровной картинке она берётся (обратная задача решается методом Ньютона на редкой сетке,
    между узлами — плавно), и картинка переносится одним разом (cv2.remap). Раньше она клалась кусками-клетками,
    и на сильно растянутой надписи были видны ступеньки на краях и тонкая сетка швов по обводке.
    False — не получилось (тогда выводим по-старому)."""
    try:
        import cv2
    except ImportError:
        return False
    device = p.device()
    if device is None or image.isNull():
        return False
    t = p.deviceTransform()
    dw, dh = device.width(), device.height()
    key = (image.cacheKey(), image.width(), image.height(), target.getRect(), bounds.getRect(),
           geom.points.tobytes(), geom.us.tobytes(), geom.vs.tobytes(),
           tuple(round(v, 6) for v in (t.m11(), t.m12(), t.m13(), t.m21(), t.m22(), t.m23(), t.dx(), t.dy(), t.m33())),
           dw, dh)
    ready = _EXACT_MAPS.pop(key, None)
    if ready is None:
        # редкая сетка: где лежат места картинки — для первого приближения и границ результата
        nx, ny = 48, 24
        gx = np.linspace(target.left(), target.right(), nx + 1)
        gy = np.linspace(target.top(), target.bottom(), ny + 1)
        X, Y = np.meshgrid(gx, gy)
        DX, DY = _mesh_forward(geom, bounds, t, X.ravel(), Y.ravel())
        DX, DY = DX.reshape(X.shape), DY.reshape(X.shape)
        if not (np.isfinite(DX).all() and np.isfinite(DY).all()):
            return False
        x0, y0 = int(math.floor(max(0.0, DX.min() - 2))), int(math.floor(max(0.0, DY.min() - 2)))
        x1, y1 = int(math.ceil(min(float(dw), DX.max() + 2))), int(math.ceil(min(float(dh), DY.max() + 2)))
        ow, oh = x1 - x0, y1 - y0
        if ow < 1 or oh < 1 or ow * oh > 40_000_000:
            return False
        step = 4                                 # обратное отображение — в каждой 4-й точке, между ними плавно
        lw, lh = ow // step + 2, oh // step + 2
        # в какую клетку попадает каждая точка редкой сетки результата
        cell = np.full((lh, lw), -1, dtype=np.int32)
        sub = 4                                  # дробные координаты для cv2.fillConvexPoly (shift)
        for j in range(ny):
            for i in range(nx):
                quad = np.array([[DX[j, i], DY[j, i]], [DX[j, i + 1], DY[j, i + 1]],
                                 [DX[j + 1, i + 1], DY[j + 1, i + 1]], [DX[j + 1, i], DY[j + 1, i]]])
                pts = np.round(((quad - (x0, y0)) / step) * (1 << sub)).astype(np.int32)
                cv2.fillConvexPoly(cell, pts, int(j * nx + i), lineType=cv2.LINE_8, shift=sub)
        for _ in range(2):                       # края: точке у самой границы достаётся соседняя клетка
            grown = cv2.dilate(cell.astype(np.float32), np.ones((3, 3), np.uint8))
            cell = np.where(cell < 0, grown.astype(np.int32), cell)
        jj, ii = np.nonzero(cell >= 0)
        if len(jj) == 0:
            return False
        k = cell[jj, ii]
        cj, ci = k // nx, k % nx
        px, py = x0 + ii * step, y0 + jj * step
        # первое приближение: клетка как параллелограмм по трём углам
        ax, ay = DX[cj, ci + 1] - DX[cj, ci], DY[cj, ci + 1] - DY[cj, ci]
        bx, by = DX[cj + 1, ci] - DX[cj, ci], DY[cj + 1, ci] - DY[cj, ci]
        det = ax * by - ay * bx
        det = np.where(np.abs(det) < 1e-12, 1e-12, det)
        rx, ry = px - DX[cj, ci], py - DY[cj, ci]
        fu, fv = (rx * by - ry * bx) / det, (ax * ry - ay * rx) / det
        cw, ch = (target.right() - target.left()) / nx, (target.bottom() - target.top()) / ny
        sx, sy = gx[ci] + fu * cw, gy[cj] + fv * ch
        h = max(1e-3, min(cw, ch) * 0.05)
        for _ in range(3):                       # метод Ньютона: точнее долей точки
            fx, fy = _mesh_forward(geom, bounds, t, sx, sy)
            ex, ey = fx - px, fy - py
            fxu, fyu = _mesh_forward(geom, bounds, t, sx + h, sy)
            fxv, fyv = _mesh_forward(geom, bounds, t, sx, sy + h)
            j11, j21, j12, j22 = (fxu - fx) / h, (fyu - fy) / h, (fxv - fx) / h, (fyv - fy) / h
            dj = j11 * j22 - j12 * j21
            dj = np.where(np.abs(dj) < 1e-12, 1e-12, dj)
            sx = sx - (j22 * ex - j12 * ey) / dj
            sy = sy - (-j21 * ex + j11 * ey) / dj
        fx, fy = _mesh_forward(geom, bounds, t, sx, sy)
        # не сошлось (там, где лист сложился или за краем картинки) — эта точка пустая, а не случайный кусок букв
        good = np.hypot(fx - px, fy - py) < 0.75
        kx, ky = image.width() / target.width(), image.height() / target.height()
        low_x = np.full((lh, lw), -10.0, dtype=np.float32)
        low_y = np.full((lh, lw), -10.0, dtype=np.float32)
        low_x[jj[good], ii[good]] = ((sx[good] - target.left()) * kx - 0.5).astype(np.float32)   # центр точки картинки
        low_y[jj[good], ii[good]] = ((sy[good] - target.top()) * ky - 0.5).astype(np.float32)
        # все точки результата: координаты в редкой сетке (центры точек экрана)
        fx_ = ((np.arange(ow, dtype=np.float32) + 0.5) / step)[None, :].repeat(oh, 0)
        fy_ = ((np.arange(oh, dtype=np.float32) + 0.5) / step)[:, None].repeat(ow, 1)
        map_x = cv2.remap(low_x, fx_, fy_, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
        map_y = cv2.remap(low_y, fx_, fy_, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
        # между найденной и пустой точкой плавный переход дал бы случайное место картинки — там пусто
        valid = np.zeros((lh, lw), dtype=np.float32)
        valid[jj[good], ii[good]] = 1.0
        full = cv2.remap(valid, fx_, fy_, cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT, borderValue=0)
        map_x[full < 0.999] = -10.0
        map_y[full < 0.999] = -10.0
        ready = (x0, y0, map_x, map_y)
    _EXACT_MAPS[key] = ready
    while len(_EXACT_MAPS) > 4:
        _EXACT_MAPS.pop(next(iter(_EXACT_MAPS)))
    x0, y0, map_x, map_y = ready
    src = image.convertToFormat(QImage.Format.Format_ARGB32_Premultiplied)
    arr = np.frombuffer(src.constBits(), np.uint8).reshape(src.height(), src.bytesPerLine())[:, :src.width() * 4]
    arr = arr.reshape(src.height(), src.width(), 4)
    out = cv2.remap(arr, map_x, map_y, cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT, borderValue=(0, 0, 0, 0))
    out = np.ascontiguousarray(out)
    result = QImage(out.data, out.shape[1], out.shape[0], out.shape[1] * 4, QImage.Format.Format_ARGB32_Premultiplied).copy()
    p.save()
    p.setWorldMatrixEnabled(True)
    p.resetTransform()
    ratio = device.devicePixelRatioF() if hasattr(device, "devicePixelRatioF") else 1.0
    p.scale(1.0 / ratio, 1.0 / ratio)            # картинка — в точках устройства
    p.drawImage(QPointF(x0, y0), result)
    p.restore()
    return True


def draw_meshed(p: QPainter, image: QImage, target: QRectF, bounds: QRectF, points: MeshGeom) -> None:
    """Выводит картинку (она занимает target) через деформацию. bounds — прямоугольник, по углам которого стоит
    ровная сетка. Картинка режется на клетки, каждая кладётся на своё место простым сдвигом и наклоном — без
    перспективы (у перекошенной клетки перспектива «улетает за горизонт» и заливает кадр).

    Клетки берутся настолько крупными, насколько позволяет изгиб: сначала около 40 точек экрана, и мельче только
    если лист в клетке заметно гнётся. Раньше клетки были всегда мелкие, а их места считались по одной точке —
    на 4K один шаг мыши стоил около 50 мс."""
    import numpy as np
    TOLERANCE = MESH_TOLERANCE
    if bounds.width() < 1 or bounds.height() < 1 or image.isNull() or target.width() <= 0 or target.height() <= 0:
        return
    # в картинку (готовое видео, согнутая надпись, которая замерла в окне) — без швов и ступенек; прямо на экран,
    # пока сетку тянут мышью, — быстрыми клетками
    if isinstance(p.device(), QImage) and draw_meshed_exact(p, image, target, bounds, points):
        return
    t = p.deviceTransform()
    device = p.device()
    dev = max(0.02, math.hypot(t.m11(), t.m12()) * (device.devicePixelRatioF() if device is not None else 1.0))
    kx, ky = image.width() / target.width(), image.height() / target.height()
    lap = 0.6 / max(1e-6, min(kx, ky))           # клетки чуть внахлёст — иначе между ними видны волосяные щели
    nx = max(2, min(24, int(math.ceil(target.width() * dev / 40))))
    ny = max(2, min(16, int(math.ceil(target.height() * dev / 40))))
    for _try in range(4):
        # границы клеток проходят и по краям рамки, чтобы поля и сама надпись не попадали в одну клетку
        xs = sorted({target.left() + target.width() * a / nx for a in range(nx + 1)}
                    | {max(target.left(), min(target.right(), bounds.left())), max(target.left(), min(target.right(), bounds.right()))})
        ys = sorted({target.top() + target.height() * b / ny for b in range(ny + 1)}
                    | {max(target.top(), min(target.bottom(), bounds.top())), max(target.top(), min(target.bottom(), bounds.bottom()))})
        grid = _mesh_grid(points, bounds, xs, ys)
        # насколько клетка не параллелограмм (в точках экрана): столько ошибки даёт укладка без перспективы
        skew = np.hypot(*np.moveaxis(grid[:-1, :-1] + grid[1:, 1:] - grid[:-1, 1:] - grid[1:, :-1], -1, 0)) * dev
        # Клетка кладётся так, чтобы ошибка делилась поровну на четыре угла (см. ниже) — в углу она вчетверо меньше
        # «непараллелограммности». Порог 3 точки экрана — это до ¾ точки ошибки в углу клетки: глазом не видно.
        if skew.max() <= TOLERANCE or nx >= 96 or _try == 3:
            break
        nx, ny = min(96, nx * 2), min(48, ny * 2)
    base = p.transform()
    p.save()
    p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
    left, top = target.left(), target.top()
    right, bottom = target.right(), target.bottom()
    # Куда ложится каждая клетка, считаем сразу для всех — массивом: наклон клетки средний по двум противоположным
    # сторонам, середина клетки — в середину её места (так расхождение делится поровну на все четыре угла).
    # Раньше это считалось в цикле по одной клетке, и на сотнях клеток сам счёт стоил заметную долю отрисовки.
    xa, ya = np.asarray(xs, dtype=np.float64), np.asarray(ys, dtype=np.float64)
    d0, d1, d3, d2 = grid[:-1, :-1], grid[:-1, 1:], grid[1:, :-1], grid[1:, 1:]
    w_ = np.maximum(2 * (xa[1:] - xa[:-1]), 1e-12)[None, :]
    h_ = np.maximum(2 * (ya[1:] - ya[:-1]), 1e-12)[:, None]
    ux, uy = (d1[..., 0] - d0[..., 0] + d2[..., 0] - d3[..., 0]) / w_, (d1[..., 1] - d0[..., 1] + d2[..., 1] - d3[..., 1]) / w_
    vx, vy = (d3[..., 0] - d0[..., 0] + d2[..., 0] - d1[..., 0]) / h_, (d3[..., 1] - d0[..., 1] + d2[..., 1] - d1[..., 1]) / h_
    mx, my = ((xa[1:] + xa[:-1]) / 2)[None, :], ((ya[1:] + ya[:-1]) / 2)[:, None]
    tx = (d0[..., 0] + d1[..., 0] + d2[..., 0] + d3[..., 0]) / 4 - ux * mx - vx * my
    ty = (d0[..., 1] + d1[..., 1] + d2[..., 1] + d3[..., 1]) / 4 - uy * mx - vy * my
    plain = base.isAffine()
    if plain:                                    # художник стоит без перспективы — его место сразу входит в счёт
        A, B, C, D, E, F = base.m11(), base.m12(), base.m21(), base.m22(), base.dx(), base.dy()
        ux, uy, vx, vy, tx, ty = (A * ux + C * uy, B * ux + D * uy, A * vx + C * vy, B * vx + D * vy,
                                  A * tx + C * ty + E, B * tx + D * ty + F)
    place = np.stack([ux, uy, vx, vy, tx, ty], axis=-1).tolist()
    easy = (skew <= TOLERANCE).tolist()
    wxs = [(max(left, x0 - lap), min(right, x1 + lap)) for x0, x1 in zip(xs, xs[1:])]
    for b in range(len(ys) - 1):
        y0, y1 = ys[b], ys[b + 1]
        if y1 - y0 < 1e-6:
            continue
        row0, row1 = grid[b], grid[b + 1]
        wy0, wy1 = max(top, y0 - lap), min(bottom, y1 + lap)
        row_place, row_easy = place[b], easy[b]
        sy, sh, wh = (wy0 - top) * ky, (wy1 - wy0) * ky, wy1 - wy0
        for a in range(len(xs) - 1):
            x0, x1 = xs[a], xs[a + 1]
            if x1 - x0 < 1e-6:
                continue
            wx0, wx1 = wxs[a]
            wide = QRectF(wx0, wy0, wx1 - wx0, wh)
            src = QRectF((wx0 - left) * kx, sy, (wx1 - wx0) * kx, sh)
            if row_easy[a]:                      # клетка почти параллелограмм — одним куском
                m = row_place[a]
                if plain:
                    p.setTransform(QTransform(m[0], m[1], m[2], m[3], m[4], m[5]))
                else:
                    p.setTransform(QTransform(m[0], m[1], m[2], m[3], m[4], m[5]) * base)
                p.drawImage(wide, image, src)
                continue
            d0_, d1_, d3_, d2_ = row0[a], row0[a + 1], row1[a], row1[a + 1]
            # лист в клетке всё ещё гнётся (сетка уже самая мелкая): кладём двумя треугольниками
            corners = ((x0, y0), (x1, y0), (x1, y1), (x0, y1))
            dst = (d0_, d1_, d2_, d3_)
            for i0, i1, i2 in ((0, 1, 2), (0, 2, 3)):
                (sx0, sy0), (sx1, sy1), (sx2, sy2) = corners[i0], corners[i1], corners[i2]
                e0, e1, e2 = dst[i0], dst[i1], dst[i2]
                ax, ay, bx, by = sx1 - sx0, sy1 - sy0, sx2 - sx0, sy2 - sy0
                det = ax * by - ay * bx
                if abs(det) < 1e-9:
                    continue
                ux, uy, vx, vy = e1[0] - e0[0], e1[1] - e0[1], e2[0] - e0[0], e2[1] - e0[1]
                m11, m21 = (ux * by - vx * ay) / det, (vx * ax - ux * bx) / det
                m12, m22 = (uy * by - vy * ay) / det, (vy * ax - uy * bx) / det
                # треугольник чуть шире себя — чтобы между соседями не оставалось волосяных щелей
                cx, cy = (sx0 + sx1 + sx2) / 3, (sy0 + sy1 + sy2) / 3
                grown = []
                for qx, qy in ((sx0, sy0), (sx1, sy1), (sx2, sy2)):
                    away = math.hypot(qx - cx, qy - cy) or 1.0
                    grown.append(QPointF(qx + (qx - cx) / away * lap * 2, qy + (qy - cy) / away * lap * 2))
                clip = QPainterPath()
                clip.addPolygon(QPolygonF(grown + grown[:1]))
                p.save()                         # обрезка треугольником — только на этот кусок, внешняя остаётся
                p.setTransform(QTransform(m11, m12, m21, m22, e0[0] - m11 * sx0 - m21 * sy0, e0[1] - m12 * sx0 - m22 * sy0) * base)
                p.setClipPath(clip, Qt.ClipOperation.IntersectClip)
                p.drawImage(wide, image, src)
                p.restore()
    p.restore()


def _draw_mesh_subtitle(p: QPainter, text: str, style: dict, width: float, height: float) -> QRectF:
    """Надпись или картинка с деформацией: рисуется ровной в картинку, картинка выводится через сетку, а поверх —
    всё остальное, что двигает надпись (перспектива, растяжение, поворот, анимация)."""
    flat = {k: v for k, v in style.items() if k not in PaintCache.LATER}
    scale = height / REF_HEIGHT
    device = p.device()
    zoom = abs(p.deviceTransform().m11()) * (device.devicePixelRatioF() if device is not None else 1.0)
    placed0 = _layout(text, flat, width, height)
    grown = magnification(style, placed0[-1], scale) if placed0 is not None else 1.0
    sharp = round(max(0.1, min(SHARP_MAX, zoom * 1.3 * grown)), 3)
    # Ровная картинка надписи запоминается: когда деформация идёт по ключам, от кадра к кадру меняется только
    # сетка, а буквы с обводкой и тенью те же — рисовать их заново на каждом кадре рендера незачем.
    key = (text, repr(sorted((k, repr(v)) for k, v in flat.items() if k not in PaintCache.PLACE)), width, height, sharp)
    known = _MESH_FLAT.pop(key, None)
    placed = _layout(text, flat, width, height)
    if placed is None:
        return QRectF()
    bounds = placed[-1]
    if known is None:
        ink = ink_rect(text, flat, width, height)
        if ink is None:
            return QRectF()
        iw, ih = int(math.ceil(ink.width() * sharp)) + 2, int(math.ceil(ink.height() * sharp)) + 2
        if iw * ih > 36_000_000:
            sharp = sharp * math.sqrt(36_000_000 / (iw * ih))
            iw, ih = int(math.ceil(ink.width() * sharp)) + 2, int(math.ceil(ink.height() * sharp)) + 2
        image = QImage(iw, ih, QImage.Format.Format_ARGB32_Premultiplied)
        image.fill(Qt.GlobalColor.transparent)
        q = QPainter(image)
        q.scale(sharp, sharp)
        q.translate(-ink.left(), -ink.top())
        draw_subtitle(q, text, {**flat, "opacity": 100, "blend": "normal"}, width, height)
        q.end()
        # место картинки храним относительно угла надписи: саму надпись могут двигать, картинка от этого та же
        known = (image, QRectF(ink.left() - bounds.left(), ink.top() - bounds.top(), iw / sharp, ih / sharp))
    _MESH_FLAT[key] = known
    while len(_MESH_FLAT) > 6:
        _MESH_FLAT.pop(next(iter(_MESH_FLAT)))
    image, rel = known
    p.save()
    _place(p, style, bounds, scale)
    if blend_of(style) != "normal":
        p.setCompositionMode(COMPOSITION[blend_of(style)])
    p.setOpacity(p.opacity() * max(0, min(100, style.get("opacity", 100))) / 100.0)
    draw_meshed(p, image, rel.translated(bounds.topLeft()), bounds, mesh_geom(bounds, style["mesh"], scale))
    p.restore()
    return bounds


_MESH_FLAT: dict = {}            # ровные картинки деформированных надписей (последние несколько), см. _draw_mesh_subtitle


def filled_box(pixels: np.ndarray) -> tuple[int, int, int, int] | None:
    """Прямоугольник (x0, y0, x1, y1), в котором на картинке что-то нарисовано, — или None, если она пустая.
    pixels — точки картинки (высота, ширина, 4), последний байт — непрозрачность.

    Раньше занятые строки и столбцы искали по всему кадру через каждый четвёртый байт — на 4K это 17 мс на кадр
    рендера. Теперь пустые строки отсеиваются по целым точкам (это в разы быстрее), а точно проверяется уже
    только полоса, где надпись есть. Ответ тот же."""
    if not pixels.flags.c_contiguous:
        pixels = np.ascontiguousarray(pixels)
    rows = np.flatnonzero(pixels.view(np.uint32)[..., 0].any(axis=1))
    if not len(rows):
        return None
    top = int(rows[0])
    alpha = pixels[top:int(rows[-1]) + 1, :, 3]
    rows, cols = np.flatnonzero(alpha.any(axis=1)), np.flatnonzero(alpha.any(axis=0))
    if not len(rows):
        return None
    return int(cols[0]), top + int(rows[0]), int(cols[-1]) + 1, top + int(rows[-1]) + 1


COMPOSITION = {"multiply": QPainter.CompositionMode.CompositionMode_Multiply,
               "overlay": QPainter.CompositionMode.CompositionMode_Overlay,
               "soft_light": QPainter.CompositionMode.CompositionMode_SoftLight,
               "screen": QPainter.CompositionMode.CompositionMode_Screen}


def blend_of(style: dict) -> str:
    mode = style.get("blend", "normal")
    return mode if mode in COMPOSITION else "normal"


def _lattice(ix: np.ndarray, iy: np.ndarray, seed: int) -> np.ndarray:
    """Случайное, но всегда одинаковое число 0…1 для каждого узла сетки (узор не зависит от того, какой кусок считаем)."""
    h = (ix.astype(np.int64) * 374761393 + iy.astype(np.int64) * 668265263 + int(seed) * 2147483647) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFF).astype(np.float32) / 65535.0


def value_noise(w: int, h: int, cell: float, seed: int, ox: float, oy: float) -> np.ndarray:
    """Плавный шум (h, w) с ячейкой cell пикселей; ox, oy — где начало картинки на узоре."""
    xs = (np.arange(w, dtype=np.float32) + ox) / cell
    ys = (np.arange(h, dtype=np.float32) + oy) / cell
    x0, y0 = np.floor(xs), np.floor(ys)
    fx, fy = xs - x0, ys - y0
    fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    gx0, gy0 = x0[None, :], y0[:, None]
    a = _lattice(gx0, gy0, seed)
    b = _lattice(gx0 + 1, gy0, seed)
    c = _lattice(gx0, gy0 + 1, seed)
    d = _lattice(gx0 + 1, gy0 + 1, seed)
    top = a + (b - a) * fx[None, :]
    bottom = c + (d - c) * fx[None, :]
    return top + (bottom - top) * fy[:, None]


_NOISE: dict = {}                      # узор стёртости зависит от места и размера, но не от силы — его считаем один раз


def wear_mask(w: int, h: int, size_px: float, amount: float, seed: int, ox: float, oy: float) -> np.ndarray:
    """Сколько краски осталось (0…1): крупные пятна стёртости и мелкая зернистость, привязанные к началу текста."""
    key = (w, h, round(size_px, 2), seed, round(ox, 2), round(oy, 2))
    with _IMAGES_LOCK:
        n = _NOISE.get(key)
    if n is None:
        big = value_noise(w, h, max(2.0, size_px * 0.55), seed, ox, oy)
        mid = value_noise(w, h, max(1.5, size_px * 0.16), seed + 7, ox, oy)
        fine = value_noise(w, h, max(1.0, size_px * 0.045), seed + 13, ox, oy)
        n = big * 0.5 + mid * 0.3 + fine * 0.2
        with _IMAGES_LOCK:
            _NOISE[key] = n
            while len(_NOISE) > 6:
                _NOISE.pop(next(iter(_NOISE)))
    t = -0.15 + max(0.0, min(100.0, amount)) / 100.0 * 0.75
    return np.clip((n - t) / 0.12, 0.0, 1.0)


def ink_rect(text: str, style: dict, width: float, height: float) -> QRectF | None:
    """Область кадра, которую надпись может закрасить: текст с обводкой, тенью, сиянием, фоном, поворотом и анимацией."""
    if "strokes" in style:
        # рисунок от руки занимает только место своих штрихов. Раньше под него бралась картинка больше всего кадра —
        # на 4K это десятки мегабайт, которые перекладывались при каждой перерисовке окна
        xs = [q[0] * width for stroke in style["strokes"] for q in stroke.get("points") or []]
        ys = [q[1] * height for stroke in style["strokes"] for q in stroke.get("points") or []]
        if not xs:
            return None
        pad = max(float(stroke.get("size", 8)) for stroke in style["strokes"]) * height / REF_HEIGHT * 1.5 + 6
        tight = QRectF(min(xs) - pad, min(ys) - pad, max(xs) - min(xs) + 2 * pad, max(ys) - min(ys) + 2 * pad)
        return tight.intersected(QRectF(-0.1 * width, -0.1 * height, 1.2 * width, 1.2 * height))
    if "mask" in style or "cut" in style:
        return QRectF(-0.1 * width, -0.1 * height, 1.2 * width, 1.2 * height)
    if not text.strip() and not style.get("image"):
        return None
    post = post_transform(style)
    if post is not None:                        # перспектива трекера: прямоугольник надписи, пропущенный через неё
        inner = ink_rect(text, {k: v for k, v in style.items() if k != "_post"}, width, height)
        if inner is None:
            return None
        return post.map(QPolygonF(inner)).boundingRect()
    placed = _layout(text, style, width, height)
    if placed is None:
        return None
    scale = height / REF_HEIGHT
    bounds = placed[-1]
    if style.get("warp") and any(style["warp"]):     # углы текста растянуты — берём описанный прямоугольник
        bounds = warp_quad(bounds, style["warp"], scale).boundingRect().united(bounds)
    if _stretch(style) != (1.0, 1.0):                 # растянутые буквы занимают больше (или меньше) места
        bounds = stretch_transform(placed[-1], style).mapRect(bounds).united(bounds)
    pad = 6 * scale + style.get("outline", 0) * scale
    # буквы выступают за свою «клетку»: у курсива сильно (хвост f, наклон последней буквы), у рукописных шрифтов
    # и без него. Место под выступ берём с запасом — иначе край буквы срезается.
    slanted = style.get("italic") or "<i" in text or "\\i1" in text
    pad += float(style.get("size", 56)) * scale * (0.4 if slanted else 0.15)
    if style.get("shadow"):
        pad += style.get("shadow_offset", 0) * scale + style.get("shadow_blur", 0) * scale * 2.6
    if style.get("glow"):
        pad += style.get("glow_size", 0) * scale * 3
    box_pad = style.get("box_pad", 20) * scale if style.get("box") else 0
    rect = bounds.adjusted(-pad - box_pad, -pad - box_pad, pad + box_pad, pad + box_pad)
    if style.get("_letters"):                   # буквы анимации выпрыгивают из строки
        kind, value = style["_letters"][0], style["_letters"][1]
        reach = {"drop": 1.5, "fall": 2.4, "lift": 2.4}.get(str(kind), 0.7)
        if kind == "scatter":                   # разлёт: чем ближе буквы к местам, тем меньше нужно места вокруг
            k = max(0.0, min(1.0, (float(value) - 0.3) / 0.7))
            reach = max(0.7, 2.5 * (1 - k) ** 3 + 0.3)
        jump = float(style.get("size", 56)) * scale * reach
        rect = rect.adjusted(-jump, -jump, jump, jump)
    if style.get("_blur"):
        soft = float(style["_blur"]) * scale * 3
        rect = rect.adjusted(-soft, -soft, soft, soft)
    grow = max(1.0, float(style.get("_scale", 1)))
    angle = float(style.get("rotation", 0) or 0) + float(style.get("_rot", 0) or 0)
    if angle or grow != 1:
        # поворот и увеличение — вокруг середины надписи: берём прямоугольник, в который она попадает именно под этим
        # углом. Раньше брали квадрат «на любой угол» — у длинной строки он в несколько раз больше, чем нужно,
        # и картинка повёрнутой надписи рисовалась и хранилась зря огромной.
        c = bounds.center()
        turn = QTransform().translate(c.x(), c.y()).rotate(angle).scale(grow, grow).translate(-c.x(), -c.y())
        rect = turn.mapRect(rect).adjusted(-2, -2, 2, 2)
    if style.get("_dy") or style.get("_dx"):
        rect = rect.translated(style.get("_dx", 0) * scale, style.get("_dy", 0) * scale).united(rect)
    return rect


def _place(p: QPainter, style: dict, bounds: QRectF, scale: float) -> None:
    """Ставит художника так, как стоит надпись: сдвиг и масштаб анимации, поворот, растяжение букв, перспектива."""
    if style.get("_dy") or style.get("_dx"):    # анимация: выезд, тряска, прыжки
        p.translate(style.get("_dx", 0) * scale, style.get("_dy", 0) * scale)
    if style.get("_scale", 1) != 1:             # анимация: увеличение от середины надписи
        center = bounds.center()
        p.translate(center)
        p.scale(style["_scale"], style["_scale"])
        p.translate(-center)
    angle = style.get("rotation", 0) + style.get("_rot", 0)     # _rot — добавка анимации (поворот, покачивание)
    if angle:
        center = bounds.center()
        p.translate(center)
        p.rotate(angle)
        p.translate(-center)
    sx, sy = _stretch(style)
    if sx != 1 or sy != 1:                      # высота и ширина букв: тянем от нижней середины надписи
        anchor = QPointF(bounds.center().x(), bounds.bottom())
        p.translate(anchor)
        p.scale(sx, sy)
        p.translate(-anchor)
    warp = warp_transform(bounds, style.get("warp"), scale)
    if warp is not None:                        # перспектива: углы текста растянуты мышью
        p.setTransform(warp, True)
    wipe = style.get("_wipe")
    if wipe is not None and wipe < 1:           # анимация «Шторка»: видна только открытая полосой часть надписи
        # запас под обводку, тень и выступы букв — небольшой, иначе полоса долго шла бы по пустому месту
        pad = (float(style.get("size", 56)) * 0.25 + float(style.get("outline", 0) or 0)
               + (float(style.get("shadow_offset", 0) or 0) if style.get("shadow") else 0)) * scale
        k = float(wipe)
        full = bounds.adjusted(-pad, -pad, pad, pad)        # с запасом под обводку, тень и сияние
        far = full.adjusted(-4 * full.height(), -4 * full.height(), 4 * full.height(), 4 * full.height())
        way = style.get("_wipe_dir", "wipe")
        if way == "wipe_left":                  # справа налево
            seen = QRectF(full.right() - full.width() * k, far.top(), far.right() - full.right() + full.width() * k, far.height())
        elif way == "wipe_up":                  # снизу вверх
            seen = QRectF(far.left(), full.bottom() - full.height() * k, far.width(), far.bottom() - full.bottom() + full.height() * k)
        elif way == "wipe_down":                # сверху вниз
            seen = QRectF(far.left(), far.top(), far.width(), full.top() - far.top() + full.height() * k)
        elif way == "wipe_mid":                 # из середины в стороны
            half = full.width() * k / 2
            seen = QRectF(full.center().x() - half, far.top(), 2 * half, far.height())
        else:                                   # слева направо
            seen = QRectF(far.left(), far.top(), full.left() - far.left() + full.width() * k, far.height())
        p.setClipRect(seen, Qt.ClipOperation.IntersectClip)


class PaintCache:
    """Нарисованные надписи, сохранённые картинками.

    Окно просмотра перерисовывается постоянно — при каждом движении мыши, кадре, сдвиге соседнего объекта.
    Пока текст и стиль те же, заново рисовать буквы с обводкой и тенью незачем: выводится готовая картинка.
    Положение надписи в отпечаток не входит: когда текст двигают мышью или ползунком, та же картинка
    просто выводится в новом месте."""

    KEEP = 8                                     # столько последних надписей помним (ходим мышью по таймлайну туда-сюда)
    PLACE = ("margin", "offset_x")

    def __init__(self) -> None:
        self.items: dict = {}

    # что не входит в «ровную» картинку надписи с перспективой: это накладывается потом, при выводе
    LATER = ("warp", "mesh", "_post", "rotation", "_rot", "scale_x", "scale_y", "_scale", "_dx", "_dy", "opacity", "blend", "_anim",
             "_wipe", "_wipe_dir")

    def _draw_warped(self, painter: QPainter, text: str, style: dict, width: float, height: float, zoom: float) -> QRectF:
        """Надпись с перспективой (своей или от трекера). Раньше она при каждой перерисовке окна рисовалась заново,
        буква за буквой, — на 4K это десятки миллисекунд на любое движение мыши. Теперь надпись один раз рисуется
        ровной в картинку, а перспектива, поворот и растяжение накладываются на готовую картинку: тянуть углы,
        двигать и анимировать такую надпись стало так же дёшево, как обычную."""
        flat = {k: v for k, v in style.items() if k not in self.LATER}
        placed = _layout(text, flat, width, height)
        if placed is None:
            return QRectF()
        bounds = placed[-1]
        scale = height / REF_HEIGHT
        # насколько перспектива и растяжение увеличивают надпись: картинку готовим с запасом, чтобы не мылилась
        turn = QTransform()
        sx, sy = _stretch(style)
        turn.scale(sx * float(style.get("_scale", 1) or 1), sy * float(style.get("_scale", 1) or 1))
        warp = warp_transform(bounds, style.get("warp"), scale)
        post = post_transform(style)
        chain = (warp or QTransform()) * turn * (post or QTransform())
        corners = [bounds.topLeft(), bounds.topRight(), bounds.bottomRight(), bounds.bottomLeft()]
        grown = magnification(style, bounds, scale)
        if post is not None:                     # перспектива трекера — по сторонам рамки
            for a, b in zip(corners, corners[1:] + corners[:1]):
                was = math.hypot(b.x() - a.x(), b.y() - a.y())
                ma, mb = chain.map(a), chain.map(b)
                if was > 1:
                    grown = max(grown, math.hypot(mb.x() - ma.x(), mb.y() - ma.y()) / was)
        # картинка — во столько раз крупнее экрана, во сколько надпись растянута (не больше SHARP_MAX и предела
        # по точкам ниже): раньше не больше чем вдвое, и при сильном растяжении буквы мылились
        need = max(0.05, min(SHARP_MAX, zoom * grown))
        look = repr(sorted((k, v) for k, v in flat.items() if k not in self.PLACE))
        key = ("warped", text, look, width, height)
        entry = self.items.pop(key, None)
        # Пока угол тянут, нужная чёткость плавно меняется. Перерисовывать картинку на каждый шаг мыши нельзя —
        # это и был рывок в начале: готовая годится, пока она не мельче нужной на четверть и не крупнее вдвое.
        # надпись в этот момент стоит ровно (ни перспективы, ни поворота, ни растяжения): картинка нужна точно
        # в размер экрана и ляжет по его точкам — иначе буквы слегка размылись бы
        level = (post is None and warp is None and (sx, sy) == (1.0, 1.0) and float(style.get("_scale", 1) or 1) == 1
                 and not style.get("rotation", 0) and not style.get("_rot", 0) and not has_mesh(style))
        if level:
            need = zoom
        if entry is not None and (entry[2] != zoom if level else not (need * 0.78 <= entry[2] <= need * 2.2)):
            entry = None
        if entry is None:
            sharp = zoom if level else round(min(SHARP_MAX, need * 1.15), 3)   # с запасом — чтобы не перерисовывать сразу же
            ink = ink_rect(text, flat, width, height)
            if ink is None:
                return QRectF()
            iw, ih = int(math.ceil(ink.width() * sharp)) + 2, int(math.ceil(ink.height() * sharp)) + 2
            if iw < 1 or ih < 1 or iw * ih > 36_000_000:
                return draw_subtitle(painter, text, style, width, height)
            image = QImage(iw, ih, QImage.Format.Format_ARGB32_Premultiplied)
            image.fill(Qt.GlobalColor.transparent)
            if level:
                # начало картинки — на целой точке экрана, как у обычной надписи: буквы растрируются на тех же
                # долях пикселя. Иначе в момент, когда анимация кончается, надпись сдвигалась на долю точки —
                # это и был «рывок на один кадр» в конце ввода
                ink.moveTo(math.floor(ink.left() * sharp) / sharp, math.floor(ink.top() * sharp) / sharp)
            q = QPainter(image)
            q.scale(sharp, sharp)
            q.translate(-ink.left(), -ink.top())
            draw_subtitle(q, text, {**flat, "opacity": 100, "blend": "normal"}, width, height)
            q.end()
            entry = (image, QRectF(ink.left() - bounds.left(), ink.top() - bounds.top(), iw / sharp, ih / sharp), sharp)
        self.items[key] = entry
        while len(self.items) > self.KEEP:
            self.items.pop(next(iter(self.items)))
        image, rel, _sharp = entry
        painter.save()
        if post is not None:
            painter.setTransform(post, True)
        _place(painter, style, bounds, scale)
        if blend_of(style) != "normal":
            painter.setCompositionMode(COMPOSITION[blend_of(style)])
        painter.setOpacity(painter.opacity() * max(0, min(100, style.get("opacity", 100))) / 100.0)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        target = rel.translated(bounds.topLeft())
        if level:                                # ровно по точкам экрана, как обычная надпись
            device = painter.device()
            t = painter.deviceTransform()
            ratio = device.devicePixelRatioF() if device is not None else 1.0
            kx, ky = t.m11() * ratio, t.m22() * ratio
            if kx > 0 and ky > 0 and not t.m12() and not t.m21():
                px, py = round(target.left() * kx + t.dx() * ratio), round(target.top() * ky + t.dy() * ratio)
                target.moveTo((px - t.dx() * ratio) / kx, (py - t.dy() * ratio) / ky)
        if has_mesh(style):                      # деформация: готовая картинка выводится через сетку
            self._draw_bent(painter, image, target, bounds, style, scale, key, _sharp)
        else:
            painter.drawImage(target, image)
        painter.restore()
        return bounds

    def _draw_bent(self, painter: QPainter, image: QImage, target: QRectF, bounds: QRectF, style: dict, scale: float,
                   flat_key: tuple, sharp: float) -> None:
        """Деформированная надпись. Пока сетку тянут мышью или она идёт по ключам, форма новая на каждом кадре —
        картинка гнётся прямо при выводе. Но стоит форме замереть (та же сетка дольше десятой доли секунды), как
        согнутая надпись запоминается готовой картинкой: дальше она просто выводится — при проигрывании, при
        движении, повороте и прозрачности по анимации, при наведении мыши. Раньше гнулась заново каждый кадр."""
        points = mesh_geom(bounds, style["mesh"], scale)
        shape = (flat_key, tuple(style["mesh"]), round(bounds.width(), 2), round(bounds.height(), 2), sharp,
                 round(target.left() - bounds.left(), 2), round(target.top() - bounds.top(), 2))
        ready = self.__dict__.get("_bent")
        if ready is not None and ready[0] == shape:
            box = ready[2].translated(bounds.topLeft())
            painter.drawImage(box, ready[1])
            return
        seen, now = self.__dict__.get("_bent_seen"), time.monotonic()
        if seen is None or seen[0] != shape:     # форма только что поменялась — гнём при выводе
            self._bent, self._bent_seen = None, (shape, now)
            draw_meshed(painter, image, target, bounds, points)
            return
        if now - seen[1] < 0.12:                 # форма та же, но совсем недавно: её, возможно, ещё тянут мышью —
            draw_meshed(painter, image, target, bounds, points)      # запоминать готовую картинку рано
            return
        # место согнутой надписи: точки сетки (лист лежит внутри них) плюс поля картинки вокруг рамки
        xs, ys = points.points[..., 0].reshape(-1).tolist(), points.points[..., 1].reshape(-1).tolist()
        pad_x = max(bounds.left() - target.left(), target.right() - bounds.right(), 0.0) + 2
        pad_y = max(bounds.top() - target.top(), target.bottom() - bounds.bottom(), 0.0) + 2
        box = QRectF(min(xs) - pad_x, min(ys) - pad_y, max(xs) - min(xs) + 2 * pad_x, max(ys) - min(ys) + 2 * pad_y)
        iw, ih = int(math.ceil(box.width() * sharp)) + 2, int(math.ceil(box.height() * sharp)) + 2
        if iw < 1 or ih < 1 or iw * ih > 30_000_000:
            draw_meshed(painter, image, target, bounds, points)
            return
        bent = QImage(iw, ih, QImage.Format.Format_ARGB32_Premultiplied)
        bent.fill(Qt.GlobalColor.transparent)
        q = QPainter(bent)
        q.scale(sharp, sharp)
        q.translate(-box.left(), -box.top())
        draw_meshed(q, image, target, bounds, points)
        q.end()
        self._bent = (shape, bent, QRectF(box.left() - bounds.left(), box.top() - bounds.top(), iw / sharp, ih / sharp))
        painter.drawImage(self._bent[2].translated(bounds.topLeft()), bent)

    def draw(self, painter: QPainter, text: str, style: dict, width: float, height: float, extra=None) -> QRectF:
        device = painter.device()
        zoom = abs(painter.deviceTransform().m11()) * (device.devicePixelRatioF() if device is not None else 1.0)
        zoom = round(max(0.05, min(2.0, zoom)), 6)         # картинка хранится в размере экрана, а не кадра 4K
        fixed = extra is not None                           # рисунок от руки: место задано самими штрихами
        # перспектива, а ещё любой кадр анимации или движения по ключам: надпись двигается, вертится, растёт и
        # гаснет каждый кадр — рисовать её заново незачем, достаточно по-новому положить готовую картинку
        if not fixed and (style.get("_post") or style.get("_anim") or any(style.get("warp") or ()) or has_mesh(style)):
            worn = float(style.get("wear", 0) or 0) > 0
            # картинка и потёртость — по-старому. Исключение — картинка с деформацией: её тоже держим готовой
            # и гнём готовую, иначе большая картинка перерисовывалась бы с диска на каждый шаг мыши
            if worn or (style.get("image") and not has_mesh(style)) or (not text.strip() and not style.get("image")):
                return draw_subtitle(painter, text, style, width, height)
            return self._draw_warped(painter, text, style, width, height, zoom)
        if fixed:
            key, bounds = (extra, width, height, zoom), QRectF()
        else:
            if not text.strip() and not style.get("image"):
                return QRectF()
            placed = _layout(text, style, width, height)
            if placed is None:
                return QRectF()
            bounds = placed[-1]
            frame = QRectF(-2, -2, width + 4, height + 4)
            # картинку за краем кадра храним только видимым куском — иначе огромная картинка в памяти и тормоза
            cut = bool(style.get("image")) and not frame.contains(bounds)
            # прозрачность не перерисовывает надпись: готовая картинка просто ложится бледнее. Это то же самое,
            # что рисует draw_subtitle (он тоже сначала рисует сплошную надпись, а потом кладёт её с прозрачностью)
            fade = True
            look = repr(sorted((k, v) for k, v in style.items()
                               if (cut or k not in self.PLACE) and not (fade and k == "opacity")))
            key = (text, look, width, height, zoom)
        entry = self.items.pop(key, None)
        if entry is None:
            ink = ink_rect(text, style, width, height)
            if ink is None:
                return QRectF()
            if not fixed and cut:
                ink = ink.intersected(frame)
                if ink.isEmpty():               # картинка целиком за кадром: рисовать нечего, но ручки работают
                    return bounds
            iw, ih = int(math.ceil(ink.width() * zoom)) + 2, int(math.ceil(ink.height() * zoom)) + 2
            if iw < 1 or ih < 1 or iw * ih > 36_000_000:    # слишком большая картинка — рисуем напрямую, без запоминания
                return draw_subtitle(painter, text, style, width, height)
            image = QImage(iw, ih, QImage.Format.Format_ARGB32_Premultiplied)
            image.fill(Qt.GlobalColor.transparent)
            ink.moveTo(math.floor(ink.left() * zoom) / zoom, math.floor(ink.top() * zoom) / zoom)     # начало — на целом пикселе
            q = QPainter(image)
            q.scale(zoom, zoom)
            q.translate(-ink.left(), -ink.top())
            raster = style if fixed else {**style, "blend": "normal", **({"opacity": 100} if fade else {})}
            drawn = draw_subtitle(q, text, raster, width, height)
            q.end()
            origin = QPointF(0, 0) if fixed else bounds.topLeft()
            # запоминаем картинку и её место относительно левого верхнего угла текста
            entry = (image, QRectF(ink.left() - origin.x(), ink.top() - origin.y(), iw / zoom, ih / zoom), drawn if fixed else None)
        self.items[key] = entry                             # свежая запись — в конец; лишние старые выбрасываем
        while len(self.items) > self.KEEP:
            self.items.pop(next(iter(self.items)))
        image, rel, drawn = entry
        painter.save()
        if not fixed and blend_of(style) != "normal":       # смешивание с кадром: картинка ложится выбранным способом
            painter.setCompositionMode(COMPOSITION[blend_of(style)])
        if not fixed and fade:
            painter.setOpacity(painter.opacity() * max(0, min(100, style.get("opacity", 100))) / 100.0)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        target = rel if fixed else rel.translated(bounds.topLeft())
        # ставим картинку ровно по пикселям экрана: при дробном сдвиге буквы слегка размывались бы
        t = painter.deviceTransform()
        ratio = device.devicePixelRatioF() if device is not None else 1.0
        sx, sy = t.m11() * ratio, t.m22() * ratio
        if sx > 0 and sy > 0 and not t.m12() and not t.m21():
            px, py = round(target.left() * sx + t.dx() * ratio), round(target.top() * sy + t.dy() * ratio)
            target.moveTo((px - t.dx() * ratio) / sx, (py - t.dy() * ratio) / sy)
        painter.drawImage(target, image)
        painter.restore()
        return drawn if fixed else bounds


def _fill_together(p: QPainter, paths: list, colour) -> None:
    """Заливает несколько контуров как один: полупрозрачный цвет не темнеет там, где они перекрываются.

    Раньше контуры склеивались (QPainterPath.united) — с толстой обводкой это занимало до секунды на каждый шаг
    ползунка. Теперь непрозрачный цвет просто льётся по очереди, а полупрозрачный — сплошным на слое, который
    потом ложится с нужной прозрачностью. Результат тот же."""
    colour = QColor(colour)
    if colour.alpha() >= 255 or len(paths) == 1:
        for path in paths:
            p.fillPath(path, colour)
        return
    if colour.alpha() == 0:
        return
    t = p.combinedTransform()
    area = QRectF()
    for path in paths:
        area = area.united(t.mapRect(path.boundingRect()))
    device = p.device()
    if device is not None:
        area = area.intersected(QRectF(0, 0, device.width(), device.height()))
    rect = area.toAlignedRect().adjusted(-1, -1, 1, 1)
    if rect.width() < 1 or rect.height() < 1:
        return
    layer = QImage(rect.width(), rect.height(), QImage.Format.Format_ARGB32_Premultiplied)
    layer.fill(Qt.GlobalColor.transparent)
    q = QPainter(layer)
    q.setRenderHints(p.renderHints())
    q.translate(-rect.left(), -rect.top())
    q.setTransform(t, True)
    solid = QColor(colour)
    solid.setAlpha(255)
    for path in paths:
        q.fillPath(path, solid)
    q.end()
    p.save()
    p.resetTransform()
    p.setOpacity(p.opacity() * colour.alphaF())
    p.drawImage(rect.topLeft(), layer)
    p.restore()


def _bounce(t: float) -> float:
    """Падение с отскоком: 0 — наверху, 1 — стоит на месте, по дороге дважды подпрыгивает."""
    if t < 1 / 2.75:
        return 7.5625 * t * t
    if t < 2 / 2.75:
        t -= 1.5 / 2.75
        return 7.5625 * t * t + 0.75
    if t < 2.5 / 2.75:
        t -= 2.25 / 2.75
        return 7.5625 * t * t + 0.9375
    t -= 2.625 / 2.75
    return 7.5625 * t * t + 0.984375


class _Letters:
    """Анимация по буквам: для каждой буквы — её контур со сдвигом, размером и поворотом (или None — буквы ещё нет)."""

    def __init__(self, spec: tuple, lines: list, unit: float) -> None:
        self.kind, self.value = spec
        self.unit = unit                         # размер шрифта в пикселях: от него считаются сдвиги
        text = ["".join(c for c, _f in line) if not isinstance(line, str) else line for line in lines]
        clean = [EMOJI.sub("", line) for line in text]
        self.total = sum(1 for line in clean for ch in line if not ch.isspace())
        self.words = sum(len(line.split()) for line in clean)
        self.i = self.word = 0
        self.order: dict | None = None           # порядок появления букв для «Вразнобой»
        self.gap = True                          # перед буквой был пробел (или начало строки) — начинается новое слово

    def line_end(self) -> None:
        self.gap = True

    def glyph(self, ch: str, pos: QPointF, font: QFont, metrics: QFontMetricsF):
        if ch.isspace():
            self.gap = True
            return None
        if self.gap and self.i:
            self.word += 1
        self.gap = False
        i, self.i = self.i, self.i + 1
        kind, v, unit = self.kind, self.value, self.unit
        dx = dy = rot = 0.0
        size, tint = 1.0, None
        cursor = False
        if kind in ("type", "cursor"):
            shown = math.ceil(v * self.total - 1e-6)
            if i >= shown:
                return None
            cursor = kind == "cursor" and i == shown - 1     # курсор стоит сразу за последней напечатанной буквой
        elif kind == "shuffle":
            # «Вразнобой»: буквы появляются по одной, но в случайном (и всегда одном и том же) порядке
            if self.order is None:
                from .project import _noise
                ranked = sorted(range(self.total), key=lambda n: _noise(n * 6.13 + 0.7))
                self.order = {n: r for r, n in enumerate(ranked)}
            if self.order.get(i, 0) >= math.ceil(v * self.total - 1e-6):
                return None
        elif kind == "lift":
            # «Улёт вверх» (вывод): буквы по очереди, начиная с первой, уезжают вверх и уменьшаются
            j = self.total - 1 - i
            k = max(0.0, min(1.0, (v * (self.total + 4) - j) / 4))
            if k <= 0:
                return None
            dy, size = -(1 - k) ** 2 * unit * 2.2, 0.5 + 0.5 * k
        elif kind == "colors":
            # «Цветные буквы»: у каждой буквы свой яркий цвет, время от времени он меняется
            from .project import _noise
            tint = QColor.fromHsvF((_noise(i * 2.9 + v * 7.3) + 0.5) % 1.0, 0.8, 1.0).name()
        elif kind in ("drop", "fall"):
            # «Падение»: буквы по очереди падают сверху и подпрыгивают на месте; на выводе — падают вниз, первая первой
            j = i if kind == "drop" else self.total - 1 - i
            k = max(0.0, min(1.0, (v * (self.total + 4) - j) / 4))
            if k <= 0:
                return None
            if kind == "drop":
                dy = -(1 - _bounce(k)) * unit * 1.2
            else:
                from .project import _noise
                dy, rot = (1 - k) ** 2 * unit * 2.2, _noise(i * 4.3) * 40 * (1 - k)
        elif kind == "scatter":
            # «Разброс»: каждая буква летит из своей точки (одной и той же у этой буквы), чуть вразнобой
            from .project import _noise
            k = max(0.0, min(1.0, (v - 0.3 * (_noise(i * 9.7) + 0.5)) / 0.7))
            ease = 1 - (1 - k) ** 3
            dx, dy = (1 - ease) * _noise(i * 3.1) * unit * 4.4, (1 - ease) * _noise(i * 7.7) * unit * 2.8
            rot, size = (1 - ease) * _noise(i * 2.3) * 220, 0.6 + 0.4 * ease
        elif kind in ("rise", "words"):
            k = (v * (self.total + 3) - i) / 3 if kind == "rise" else v * (self.words + 0.5) - self.word
            k = max(0.0, min(1.0, k))
            if k <= 0:
                return None
            ease = 1 - (1 - k) ** 3
            dy, size = (1 - ease) * unit * 0.5, 0.4 + 0.6 * ease
        elif kind == "wave":
            dy = -0.16 * unit * math.sin(2 * math.pi * (v - i * 0.09))
        elif kind == "jit":
            from .project import _noise
            dx, dy = _noise(i * 7.1 + v) * unit * 0.09, _noise(i * 3.7 + v + 0.3) * unit * 0.09
            rot = _noise(i * 5.3 + v + 0.6) * 9
        elif kind == "rainbow":
            tint = QColor.fromHsvF((v + i * 0.07) % 1.0, 0.85, 1.0).name()
        shape = QPainterPath()
        shape.setFillRule(Qt.FillRule.WindingFill)
        shape.addText(pos, font, ch)
        if cursor:
            # тонкая палочка той же высоты, что заглавные буквы, с той же обводкой и тенью, что у текста
            shape.addRect(QRectF(pos.x() + metrics.horizontalAdvance(ch) + unit * 0.06, pos.y() - metrics.ascent() * 0.82,
                                 max(1.0, unit * 0.07), metrics.ascent() * 0.82 + metrics.descent() * 0.35))
        if dx or dy or rot or size != 1:
            c = QPointF(pos.x() + metrics.horizontalAdvance(ch) / 2, pos.y() - metrics.ascent() * 0.35)
            turn = QTransform().translate(c.x() + dx, c.y() + dy).rotate(rot).scale(size, size).translate(-c.x(), -c.y())
            shape = turn.map(shape)
        return shape, tint


def draw_subtitle(p: QPainter, text: str, style: dict, width: float, height: float) -> QRectF:
    """Рисует субтитр и возвращает прямоугольник, который он занял (пустой, если рисовать нечего)."""
    if "strokes" in style:               # это не текст, а рисунок от руки
        return draw_strokes(p, style["strokes"], width, height)
    if "mask" in style:                  # маска с заливкой цветом
        from .masks import paint_color_mask
        return paint_color_mask(p, style["mask"], width, height)
    if "cut" in style:                   # трекер над надписями: в его области всё нарисованное до него стирается
        from .masks import paint_cut
        return paint_cut(p, style["cut"], width, height)
    if not text.strip() and not style.get("image"):
        return QRectF()
    post = post_transform(style)
    if post is not None:                 # надпись едет за трекером: вся она проходит через его перспективу
        p.save()
        p.setTransform(post, True)
        bounds = draw_subtitle(p, text, {k: v for k, v in style.items() if k != "_post"}, width, height)
        p.restore()
        return bounds
    if has_mesh(style):                  # деформация сеткой
        return _draw_mesh_subtitle(p, text, style, width, height)
    opacity = max(0, min(100, style.get("opacity", 100)))
    wear, blend = float(style.get("wear", 0) or 0), blend_of(style)
    soft = float(style.get("_blur", 0) or 0)          # анимация «Размытие»
    if style.get("image") and wear <= 0 and soft <= 0 and (opacity < 100 or blend != "normal"):
        # картинка без потёртости — один слой сама по себе: прозрачность и смешивание сразу, без лишнего слоя
        p.save()
        if blend != "normal":
            p.setCompositionMode(COMPOSITION[blend])
        p.setOpacity(p.opacity() * opacity / 100.0)
        bounds = draw_subtitle(p, text, {**style, "opacity": 100, "blend": "normal"}, width, height)
        p.restore()
        return bounds
    if opacity < 100 or wear > 0 or blend != "normal" or soft > 0:
        # рисуем субтитр целиком на отдельном слое и накладываем слой с прозрачностью (иначе обводка просвечивала бы
        # сквозь буквы), со стёртостью и нужным способом смешивания с кадром
        solid = {**style, "opacity": 100, "wear": 0, "blend": "normal", "_blur": 0}
        ink = ink_rect(text, {**solid, "_blur": soft}, width, height)   # слой нужен только под самой надписью: на 4K весь кадр — это 33 МБ
        if ink is None:
            return QRectF()
        ink = ink.intersected(QRectF(-width, -height, 3 * width, 3 * height)).toAlignedRect()
        if ink.width() < 1 or ink.height() < 1:
            return QRectF()
        # слой — в пикселях экрана, а не кадра: в окне просмотра 4K-кадр уменьшен в 3–4 раза, и слой во столько же меньше
        t = p.transform()
        k = min(1.0, max(0.05, math.hypot(t.m11(), t.m12())))
        lw, lh = max(1, int(math.ceil(ink.width() * k))), max(1, int(math.ceil(ink.height() * k)))
        layer = QImage(lw, lh, QImage.Format.Format_ARGB32_Premultiplied)
        layer.fill(Qt.GlobalColor.transparent)
        layer_painter = QPainter(layer)
        layer_painter.scale(k, k)
        layer_painter.translate(-ink.left(), -ink.top())
        bounds = draw_subtitle(layer_painter, text, solid, width, height)
        layer_painter.end()
        if wear > 0 and not bounds.isEmpty():
            px = np.frombuffer(layer.bits(), dtype=np.uint8).reshape(layer.height(), layer.bytesPerLine())
            px = px[:, : layer.width() * 4].reshape(layer.height(), layer.width(), 4)
            # у картинки «размер» — её высота: пятна по ней были бы огромными квадратами, берём зерно как у текста
            grain = 80.0 if style.get("image") else float(style.get("size", 56))
            size_px = grain * height / REF_HEIGHT * k
            keep = wear_mask(layer.width(), layer.height(), size_px, wear, int(style.get("wear_seed", 1)),
                             (ink.left() - bounds.left()) * k, (ink.top() - bounds.top()) * k)
            px[:] = (px * keep[..., None] + 0.5).astype(np.uint8)       # цвета умножены на прозрачность — режем всё
        if soft > 0 and not bounds.isEmpty():
            import cv2
            px = np.frombuffer(layer.bits(), dtype=np.uint8).reshape(layer.height(), layer.bytesPerLine())
            px = px[:, : layer.width() * 4].reshape(layer.height(), layer.width(), 4)
            px[:] = cv2.GaussianBlur(np.ascontiguousarray(px), (0, 0), max(0.3, soft * height / REF_HEIGHT * k))
        p.save()
        if blend != "normal":
            p.setCompositionMode(COMPOSITION[blend])
        p.setOpacity(p.opacity() * opacity / 100.0)
        p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        p.drawImage(QRectF(ink), layer)
        p.restore()
        return bounds
    scale = height / REF_HEIGHT
    placed = _layout(text, style, width, height)
    if placed is None:
        return QRectF()
    font, fm, lines, widths, line_h, top, shift, bounds = placed

    p.save()
    p.setRenderHint(QPainter.RenderHint.Antialiasing)
    _place(p, style, bounds, scale)
    if style.get("image"):                      # картинка: кладём её в свой прямоугольник, прозрачность сохраняется
        image = load_image(style["image"])
        if image is not None:
            t = p.transform()
            screen_w = bounds.width() * max(math.hypot(t.m11(), t.m12()), 1e-3)
            p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
            p.drawImage(bounds, _image_for(image, screen_w * 1.2))
        p.restore()
        return bounds

    if style["box"]:
        pad_x = style.get("box_pad", 20) * scale
        pad_y = pad_x * 0.45
        radius = style.get("box_radius", 8) * scale
        box = bounds.adjusted(-pad_x, -pad_y, pad_x, pad_y)
        color = qcolor(style["box_color"])
        color.setAlphaF(max(0.0, min(1.0, style["box_opacity"] / 100.0 * color.alphaF())))
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(color)
        p.drawRoundedRect(box, radius, radius)

    path = QPainterPath()
    plain_part = QPainterPath()              # куски без своего цвета (заливаются цветом стиля)
    colored: dict[str, QPainterPath] = {}    # куски своего цвета
    emojis: list[tuple[float, float, str, QFont]] = []
    rich = any(not isinstance(line, str) for line in lines)
    letters = _Letters(style["_letters"], lines, float(style.get("size", 56)) * scale) if style.get("_letters") else None
    bases = baselines(lines, font, fm, line_h, top)
    markers: list[tuple[str, QRectF]] = []   # маркер за выделенными словами: (цвет, место)
    if rich or letters:
        path.setFillRule(Qt.FillRule.WindingFill)        # подчёркивание поверх букв не должно вырезать в них дырки
        plain_part.setFillRule(Qt.FillRule.WindingFill)
    if letters:                              # анимация по буквам: каждая буква — отдельным контуром со своим сдвигом
        rich = True
        for i, line in enumerate(lines):
            x, base = (width - widths[i]) / 2 + shift, bases[i]
            for chunk, fmt in ([(line, {})] if isinstance(line, str) else line):
                f = _fmt_font(font, fmt) if fmt else font
                m = QFontMetricsF(f)
                if fmt.get("bg"):
                    markers.append((fmt["bg"], _marker_rect(x, base, m.horizontalAdvance(chunk), m)))
                marks = {em.start(): em for em in EMOJI.finditer(chunk)}
                j = 0
                while j < len(chunk):
                    em = marks.get(j)
                    if em:                   # эмодзи рисуются отдельно, цветными, и в анимации букв не участвуют
                        if fmt:
                            emojis.append((x + m.horizontalAdvance(chunk[:j]), base, em.group(), f))
                        j = em.end()
                        continue
                    # место буквы — как в цельной строке: с учётом сближения с предыдущей буквой (кернинг),
                    # иначе в конце анимации, когда буквы сменяются цельной строкой, они чуть сдвигались бы
                    at = m.horizontalAdvance(chunk[:j + 1]) - m.horizontalAdvance(chunk[j])
                    glyph = letters.glyph(chunk[j], QPointF(x + at, base), f, m)
                    if glyph is not None:
                        shape, tint = glyph
                        path.addPath(shape)
                        colour = tint or fmt.get("color")
                        if colour:
                            colored.setdefault(colour, QPainterPath()).addPath(shape)
                        else:
                            plain_part.addPath(shape)
                    j += 1
                advance = m.horizontalAdvance(chunk)
                thick = max(1.0, m.lineWidth())
                for on, y in ((fmt.get("u"), base + m.underlinePos()), (fmt.get("s"), base - m.strikeOutPos() - thick / 2)):
                    if on:
                        line_path = QPainterPath()
                        line_path.addRect(QRectF(x, y, advance, thick))
                        path.addPath(line_path)
                        plain_part.addPath(line_path)
                x += advance
            letters.line_end()
    for i, line in enumerate([] if letters else lines):
        x0, base = (width - widths[i]) / 2 + shift, bases[i]
        if not isinstance(line, str):
            x = x0
            for chunk, fmt in line:
                f = _fmt_font(font, fmt)
                m = QFontMetricsF(f)
                if fmt.get("bg"):
                    markers.append((fmt["bg"], _marker_rect(x, base, m.horizontalAdvance(chunk), m)))
                piece = QPainterPath()
                piece.setFillRule(Qt.FillRule.WindingFill)
                last = 0
                for em in list(EMOJI.finditer(chunk)) + [None]:
                    end = em.start() if em else len(chunk)
                    if chunk[last:end]:
                        piece.addText(QPointF(x + m.horizontalAdvance(chunk[:last]), base), f, chunk[last:end])
                    if em:
                        emojis.append((x + m.horizontalAdvance(chunk[:em.start()]), base, em.group(), f))
                    last = em.end() if em else last
                advance = m.horizontalAdvance(chunk)
                thick = max(1.0, m.lineWidth())
                if fmt.get("u"):
                    piece.addRect(QRectF(x, base + m.underlinePos(), advance, thick))
                if fmt.get("s"):
                    piece.addRect(QRectF(x, base - m.strikeOutPos() - thick / 2, advance, thick))
                path.addPath(piece)
                if fmt.get("color"):
                    colored.setdefault(fmt["color"], QPainterPath()).addPath(piece)
                else:
                    plain_part.addPath(piece)
                x += advance
            continue
        if not EMOJI.search(line):
            path.addText(QPointF(x0, base), font, line)
            continue
        # эмодзи в контур не попадают (их рисуем отдельно, цветными), остальной текст — кусками на своих местах
        last = 0
        for m in list(EMOJI.finditer(line)) + [None]:
            end = m.start() if m else len(line)
            if line[last:end]:
                path.addText(QPointF(x0 + fm.horizontalAdvance(line[:last]), base), font, line[last:end])
            last = m.end() if m else last

    for colour, rect in markers:                 # маркер — под буквами, обводкой, тенью и сиянием
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(qcolor(colour))
        p.drawRoundedRect(rect, rect.height() * 0.12, rect.height() * 0.12)
    outline = style["outline"] * scale if style.get("outline_on", True) else 0.0
    if style.get("glow") and style.get("glow_strength", 0) > 0 and style.get("glow_size", 0) > 0:
        glow_image, glow_rect = _glow(path, style["glow_size"] * scale, outline,
                                      qcolor(style.get("glow_color", "#ffffff")), style["glow_strength"] / 100.0)
        p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        p.drawImage(glow_rect, glow_image)
    pen = QPen(qcolor(style["outline_color"]), outline * 2, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
    if style.get("outline_grad_on") and outline > 0:        # обводка градиентом
        pen.setBrush(gradient_brush(path.boundingRect().adjusted(-outline, -outline, outline, outline),
                                    style["outline_color"], style.get("outline_grad_color", "#ffffff"),
                                    style.get("outline_grad_angle", 90)))
    edge = _edge_mask(p, path, outline) if outline > 0 else None       # буквы с обводкой — картинкой (быстро)
    blur = style.get("shadow_blur", 0) * scale
    if style["shadow"] and (style["shadow_offset"] > 0 or blur > 0):
        offset = style["shadow_offset"] * scale
        shadow = qcolor(style["shadow_color"])
        if len(str(style["shadow_color"])) <= 7:     # цвет без своей прозрачности — тень, как раньше, на 75 %
            shadow.setAlphaF(0.75)
        p.save()
        p.translate(offset, offset)
        if blur > 0:                                 # мягкая тень
            shadow_image, shadow_rect = _soft_shadow(path, blur, outline, shadow)
            p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
            p.drawImage(shadow_rect, shadow_image)
        elif edge is not None:                       # чёткая тень — тот же силуэт, сдвинутый и закрашенный
            t = _device_transform(p)
            _stamp(p, _tinted(edge[1], shadow), edge[0].left() + (t.m11() + t.m21()) * offset,
                   edge[0].top() + (t.m12() + t.m22()) * offset)       # сдвиг тени — в точках экрана
        else:
            # тень одним куском: обводка и буквы вместе, чтобы полупрозрачная тень не темнела там, где они перекрываются
            parts = [path]
            if outline > 0:
                stroker = QPainterPathStroker()
                stroker.setWidth(outline * 2)
                stroker.setCapStyle(Qt.PenCapStyle.RoundCap)
                stroker.setJoinStyle(Qt.PenJoinStyle.RoundJoin)
                parts.insert(0, stroker.createStroke(path))
            _fill_together(p, parts, shadow)
        p.restore()
    fill = qcolor(style["color"])
    fill_brush = QBrush(fill)
    if style.get("grad_on"):                                  # буквы градиентом
        second = qcolor(style.get("grad_color", "#ffffff"))
        fill_brush = gradient_brush(path.boundingRect(), style["color"], style.get("grad_color", "#ffffff"),
                                    style.get("grad_angle", 90))
        if second.alpha() < fill.alpha():
            fill = second                                     # для решения «обводка только снаружи» важна самая прозрачная точка
    if outline > 0 and edge is not None:
        rect, around, cover = edge
        # буквы полупрозрачные — обводка только снаружи, иначе её внутренняя половина просвечивала бы сквозь буквы
        coat = around * (1.0 - cover) if fill.alpha() < 255 else around
        if style.get("outline_grad_on"):
            image = _tinted(coat, QColor(), pen.brush(), rect, _device_transform(p),
                            path.boundingRect().adjusted(-outline * 2, -outline * 2, outline * 2, outline * 2))
        else:
            image = _tinted(coat, qcolor(style["outline_color"]))
        _stamp(p, image, rect.left(), rect.top())
    elif outline > 0:
        if fill.alpha() < 255:
            # буквы полупрозрачные: обводка только снаружи, иначе её внутренняя половина просвечивала бы сквозь буквы
            p.save()
            outside = QPainterPath()
            outside.addRect(path.boundingRect().adjusted(-outline * 3, -outline * 3, outline * 3, outline * 3))
            p.setClipPath(outside.subtracted(path), Qt.ClipOperation.IntersectClip)
            p.strokePath(path, pen)
            p.restore()
        else:
            p.strokePath(path, pen)
    if rich:
        p.fillPath(plain_part, fill_brush)
        for name, piece in colored.items():
            colour = qcolor(name if len(name) > 7 else name + str(style["color"])[7:9])
            p.fillPath(piece, colour)
    else:
        p.fillPath(path, fill_brush)
    for x, y, emoji, f in emojis:                   # цветные эмодзи из кусков с оформлением
        p.setFont(f)
        p.setPen(fill)
        p.drawText(QPointF(x, y), emoji)
    # Буквы, которых нет в выбранном шрифте (кириллица в латинском шрифте), Qt сам берёт из другого шрифта.
    # Цветные эмодзи контуром не нарисовать — их кладём поверх обычным текстом, тогда они остаются цветными.
    for i, line in enumerate(lines):
        if not isinstance(line, str):
            continue
        for m in EMOJI.finditer(line):
            x = (width - widths[i]) / 2 + shift + fm.horizontalAdvance(line[:m.start()])
            p.setFont(font)
            p.setPen(fill)
            p.drawText(QPointF(x, bases[i]), m.group())
    p.restore()
    return bounds


class SubtitleItem(QGraphicsItem):
    """Слой субтитров поверх видео. Текст можно тащить мышью, за углы — менять размер, за кружок сверху — вращать."""

    def __init__(self, project: Project) -> None:
        super().__init__()
        self.project = project
        self.text = ""
        self.style: dict | None = None        # стиль показанной строки (общий или её собственный)
        self.text_rect = QRectF()
        self.on_press = self.on_edit = self.on_release = None   # обработчики задаёт главное окно
        self._mode: str | None = None
        self._hover = False
        self._press = QPointF()
        self._orig: dict = {}
        self.setZValue(100)
        self.setAcceptedMouseButtons(Qt.MouseButton.LeftButton)
        self.setAcceptHoverEvents(True)

    # ---------- геометрия ----------
    key_values: dict | None = None      # значения ключевых кадров для текущего момента (поверх стиля)

    def _style(self) -> dict:
        style = {**self.project.style, **self.style} if self.style else self.project.style    # недостающее — из общего стиля
        if isinstance(getattr(self, "sub", None), Picture):
            style = {**style, "image": self.sub.path}
        return {**style, **self.key_values} if self.key_values else style

    def _unit(self) -> float:
        return self.project.height / REF_HEIGHT

    def _ui(self) -> float:
        """Одна точка экрана в координатах надписи. Рамка, ручки и кружок поворота — постоянного размера на экране,
        тонкие и небольшие: раньше они росли вместе с кадром и при приближении становились огромными."""
        scene = self.scene()
        views = scene.views() if scene is not None else []
        zoom = abs(views[0].transform().m11()) if views else 0.0
        px = 1.0 / zoom if zoom > 1e-6 else self.project.height / 1080.0 / 0.55
        v = self._rotation()
        k = math.sqrt(abs(v.m11() * v.m22() - v.m12() * v.m21())) or 1.0    # растяжение букв: в точки надписи
        return px / k

    def _frame(self) -> QRectF:
        # поле вокруг текста — 5 точек экрана по каждой оси, даже если буквы сильно растянуты в одну сторону
        scene = self.scene()
        views = scene.views() if scene is not None else []
        zoom = abs(views[0].transform().m11()) if views else 0.0
        px = 1.0 / zoom if zoom > 1e-6 else self.project.height / 1080.0 / 0.55
        sx, sy = _stretch(self._style())
        px_x, px_y = 5 * px / sx, 5 * px / sy
        return self.text_rect.adjusted(-px_x, -px_y, px_x, px_y)

    def _rotation(self) -> QTransform:
        """Растяжение букв, затем поворот — так же, как надпись нарисована."""
        c = self.text_rect.center()
        turn = QTransform().translate(c.x(), c.y()).rotate(self._style().get("rotation", 0)).translate(-c.x(), -c.y())
        return stretch_transform(self.text_rect, self._style()) * turn

    def _post(self) -> QTransform:
        return post_transform(self._style()) or QTransform()

    def _view(self) -> QTransform:
        """Из координат самой надписи — в кадр: её поворот, затем перспектива трекера."""
        return self._rotation() * self._post()

    def _warp(self) -> QTransform:
        return warp_transform(self.text_rect, self._style().get("warp"), self._unit()) or QTransform()

    def _pins(self) -> list[QPointF]:
        """Четыре угла текста, которые тянут в режиме перспективы (в координатах надписи до поворота)."""
        return list(warp_quad(self.text_rect, self._style().get("warp"), self._unit()))

    def _local(self, pos: QPointF) -> QPointF:
        inverse, ok = self._view().inverted()
        return inverse.map(pos) if ok else pos

    def _own(self, pos: QPointF) -> QPointF:
        """Точка кадра → в координаты, где надпись стоит без трекера (там считаются сдвиг, размер и поворот)."""
        inverse, ok = self._post().inverted()
        return inverse.map(pos) if ok else pos

    persp_edit = False                  # режим перспективы: вместо рамки — четыре угла, их тянут по одному
    # Выделен другой объект на видео (маска, другой текст, картинка): у этого при наведении нет рамки и ручек,
    # его можно только взять целиком — щелчок выделяет. Иначе текст над выделенной маской мешал тянуть её углы.
    quiet = False
    picked = False                      # выделено несколько объектов, и этот среди них — рамка видна всегда
    yield_area = None                   # место выделенного объекта (с его ручками): там мышь достаётся ему, а не этому
    mesh_edit = False                   # режим деформации: сетка 4×4 точек, как «Деформация» в Photoshop
    on_mesh_struct = None               # главное окно: поменять устройство сетки (разрез, удаление линии) во всех ключах

    def _mesh_edge(self) -> QPolygonF:
        """Край изогнутого листа (в координатах надписи до поворота)."""
        style, rect = self._style(), self.text_rect
        key = (tuple(style.get("mesh") or ()), tuple(style.get("warp") or ()), rect.left(), rect.top(), rect.width(), rect.height())
        if getattr(self, "_edge_memo", (None,))[0] == key:      # рамку спрашивают по нескольку раз за одну перерисовку
            return self._edge_memo[1]
        self._edge_memo = (key, self._mesh_edge_now())
        return self._edge_memo[1]

    def _mesh_edge_now(self) -> QPolygonF:
        warp = self._warp()
        pts = mesh_geom(self.text_rect, self._style().get("mesh"), self._unit())
        n = 16
        return QPolygonF([warp.map(mesh_at(pts, k / n, 0)) for k in range(n)] + [warp.map(mesh_at(pts, 1, k / n)) for k in range(n)]
                         + [warp.map(mesh_at(pts, 1 - k / n, 1)) for k in range(n)] + [warp.map(mesh_at(pts, 0, 1 - k / n)) for k in range(n)])

    def _outline(self) -> tuple[QPolygonF, list[QPointF], QPointF]:
        """Рамка выделения: (контур, четыре угла, середина верхнего края) — там, где надпись на самом деле.
        Без деформации это прямоугольник с перспективой. У деформированной надписи — обычный прямоугольник вокруг
        всей её изогнутой формы: за его углы удобно менять размер, а кривая рамка по краю листа только мешала."""
        frame, warp = self._frame(), self._warp()
        if not has_mesh(self._style()):
            if not warp.isIdentity():
                # Перспектива: рамка — сами углы текста, раздвинутые на поле наружу. Раньше поле считалось до
                # перспективы и проходило через неё: стоило сдвинуть один угол, как перспектива менялась целиком
                # и остальные ручки рамки тоже уезжали — казалось, что углы двигаются вместе
                pins = self._pins()
                pad = max(0.0, frame.left() - self.text_rect.left())
                quad = QPolygonF(_grow_quad(pins, pad))
                corners = list(quad)[:4]
                top = QPointF((corners[0].x() + corners[1].x()) / 2, (corners[0].y() + corners[1].y()) / 2)
                return quad, corners, top
            quad = warp.map(QPolygonF(frame))
            return quad, list(quad)[:4], warp.map(QPointF(frame.center().x(), frame.top()))
        pad = frame.left() - self.text_rect.left()
        box = self._mesh_edge().boundingRect().adjusted(pad, pad, -pad, -pad)
        corners = [box.topLeft(), box.topRight(), box.bottomRight(), box.bottomLeft()]
        return QPolygonF(corners), corners, QPointF(box.center().x(), box.top())

    def _mesh_uv(self, spot: QPointF) -> tuple[float, float]:
        """Какой точке листа (доли u, v) соответствует место spot (в координатах надписи до перспективы)."""
        pts = mesh_geom(self.text_rect, self._style().get("mesh"), self._unit())
        best, lo_u, hi_u, lo_v, hi_v = (0.5, 0.5), 0.0, 1.0, 0.0, 1.0
        for _round in range(4):                  # сетка 9×9, потом всё мельче вокруг лучшей точки
            found = None
            for a in range(9):
                for b in range(9):
                    u, v = lo_u + (hi_u - lo_u) * a / 8, lo_v + (hi_v - lo_v) * b / 8
                    q = mesh_at(pts, u, v)
                    d = (q.x() - spot.x()) ** 2 + (q.y() - spot.y()) ** 2
                    if found is None or d < found[0]:
                        found = (d, u, v)
            best = (found[1], found[2])
            su, sv = (hi_u - lo_u) / 8, (hi_v - lo_v) / 8
            lo_u, hi_u = max(0.0, best[0] - su), min(1.0, best[0] + su)
            lo_v, hi_v = max(0.0, best[1] - sv), min(1.0, best[1] + sv)
        return best

    def _mesh_pins(self) -> list[QPointF]:
        """Точки сетки деформации в тех же координатах, что и углы перспективы."""
        warp = self._warp()
        return [warp.map(q) for q in mesh_points(self.text_rect, self._style().get("mesh"), self._unit())]

    def mesh_pin_at(self, pos: QPointF) -> int | None:
        """Номер точки сетки под мышью (pos — в координатах сцены), если сетка открыта."""
        if not self.mesh_edit or self.text_rect.isEmpty():
            return None
        local, grab = self._local(pos), 9 * self._ui()
        for i, pin in enumerate(self._mesh_pins()):
            if abs(local.x() - pin.x()) <= grab and abs(local.y() - pin.y()) <= grab:
                return i
        return None

    def _toggle_mesh(self, on: bool) -> None:
        self.mesh_edit = on
        if on:
            self.persp_edit = False
        self.prepareGeometryChange()
        self.update()

    def _clear_mesh(self) -> None:
        if self.on_press:
            self.on_press()
        self.on_edit({"mesh": [0.0] * 32})
        if self.on_release:
            self.on_release()
        self.prepareGeometryChange()
        self.update()

    def _hit(self, pos: QPointF) -> str | None:
        """Что под мышью: угол (размер или перспектива), кружок (поворот) или сам текст (перенос)."""
        if self.text_rect.isEmpty():
            return None
        local = self._local(pos)
        frame, grab = self._frame(), 9 * self._ui()
        if self.mesh_edit:
            pins = self._mesh_pins()
            near = min(range(len(pins)), key=lambda i: abs(local.x() - pins[i].x()) + abs(local.y() - pins[i].y()))
            if abs(local.x() - pins[near].x()) <= grab and abs(local.y() - pins[near].y()) <= grab:
                return f"g{near}"
            # внутри сетки, но не на точке: лист тянут прямо за это место, как в Photoshop
            return "gf" if self._mesh_edge().containsPoint(local, Qt.FillRule.WindingFill) else None
        if self.persp_edit:
            for i, pin in enumerate(self._pins()):
                if abs(local.x() - pin.x()) <= grab and abs(local.y() - pin.y()) <= grab:
                    return f"c{i}"
            return "move" if self._outline()[0].containsPoint(local, Qt.FillRule.WindingFill) else None
        if self.quiet:                          # выделен другой объект: ручек нет, текст можно только взять целиком
            return "move" if self._outline()[0].containsPoint(local, Qt.FillRule.WindingFill) else None
        knob = self._knob()
        if abs(local.x() - knob.x()) <= grab and abs(local.y() - knob.y()) <= grab:
            return "rotate"
        outline, corners, _top = self._outline()
        for corner in corners:
            if abs(local.x() - corner.x()) <= grab and abs(local.y() - corner.y()) <= grab:
                return "scale"
        # стороны рамки: верх и низ тянут высоту букв, лево и право — ширину (противоположная сторона стоит)
        near = grab * 0.6
        for side in range(4):
            a, b = corners[side], corners[(side + 1) % 4]
            dx, dy = b.x() - a.x(), b.y() - a.y()
            length = dx * dx + dy * dy
            k = 0.0 if length <= 1e-12 else max(0.0, min(1.0, ((local.x() - a.x()) * dx + (local.y() - a.y()) * dy) / length))
            if math.hypot(local.x() - (a.x() + k * dx), local.y() - (a.y() + k * dy)) <= near:
                return f"b{side}"
        return "move" if outline.containsPoint(local, Qt.FillRule.WindingFill) else None

    def _corner_at(self, pos: QPointF) -> int | None:
        """Какой угол рамки под мышью: 0 — левый верхний, дальше по часовой."""
        local, grab = self._local(pos), 9 * self._ui()
        for i, corner in enumerate(self._outline()[1]):
            if abs(local.x() - corner.x()) <= grab and abs(local.y() - corner.y()) <= grab:
                return i
        return None

    def _knob(self) -> QPointF:
        frame = self._frame()
        top = self._outline()[2]
        return QPointF(top.x(), top.y() - 22 * self._ui())

    def boundingRect(self) -> QRectF:
        # с запасом за кадром: рамка и ручки текста или картинки, вытащенных за край, не оставляют следов
        w, h = self.project.width, self.project.height
        return QRectF(-w, -h, 3 * w, 3 * h)

    def shape(self) -> QPainterPath:
        """Мышь «видит» только текст с рамкой и ручками, остальной кадр прозрачен для щелчков."""
        # форму спрашивают на каждое движение мыши над окном просмотра; пока надпись та же — отдаём готовую
        r = self.text_rect
        area = self.yield_area
        key = (r.left(), r.top(), r.width(), r.height(), repr(self._style()), self.mesh_edit, self.persp_edit,
               self.project.width, self.project.height, self.quiet, round(self._ui(), 4),
               None if area is None else (area.boundingRect().getRect(), area.elementCount()))
        memo = getattr(self, "_shape_memo", None)
        if memo is not None and memo[0] == key:
            return QPainterPath(memo[1])
        path = self._shape_now()
        self._shape_memo = (key, QPainterPath(path))
        return path

    def _shape_now(self) -> QPainterPath:
        path = QPainterPath()
        if not self.text_rect.isEmpty():
            grab = 9 * self._ui()
            frame, knob = self._frame(), self._knob()
            quad, corners, _top = self._outline()
            path.addPolygon(quad)
            if not self.quiet:                   # полоса вдоль сторон рамки — за них тянут (см. _hit)
                edge = QPainterPath()
                edge.addPolygon(QPolygonF(list(quad)[:4] + [quad[0]]))
                stroker = QPainterPathStroker()
                stroker.setWidth(grab * 1.2)
                path.addPath(stroker.createStroke(edge))
            for corner in corners + self._pins() + (self._mesh_pins() if self.mesh_edit else []):
                path.addRect(QRectF(corner.x() - grab, corner.y() - grab, grab * 2, grab * 2))
            if self.mesh_edit:
                path.addRect(QPolygonF(self._mesh_pins()).boundingRect())
            if not self.persp_edit:
                # кружок поворота и дорожка к нему от верхнего края. Край берём там, где он под кружком, а не
                # самый верх рамки: при перспективе один угол задран, и между рамкой и кружком оставалась дыра —
                # мышь на ней «теряла» надпись, ручки гасли, и до кружка было не дотянуться
                top = self._outline()[2]
                path.addRect(QRectF(knob.x() - grab, knob.y() - grab, grab * 2, top.y() - knob.y() + grab * 2))
            path.setFillRule(Qt.FillRule.WindingFill)
            path = self._view().map(path)
            if self.quiet and not (self.persp_edit or self.mesh_edit):     # без ручек: мышь ловит только сам текст
                only = QPainterPath()
                only.addPolygon(self._outline()[0])
                path = self._view().map(only)
            if self.yield_area is not None and not (self.persp_edit or self.mesh_edit):
                path = path.subtracted(self.yield_area)
        return path

    anim: tuple | None = None           # (мс от начала субтитра, его длительность) — для анимации появления и исчезновения
    anim_override: dict | None = None   # показ анимации из панели: какую и с какой длительностью, не меняя стиль

    def set_text(self, text: str, style: dict | None = None) -> None:
        self.text, self.style = text, style
        if not text and not self.text_rect.isEmpty():
            self.prepareGeometryChange()
            self.text_rect = QRectF()
        if not text:
            self.persp_edit = False
            self.mesh_edit = False
        self.update()

    def _pose_settled(self) -> None:
        try:
            if time.monotonic() - getattr(self, "_pose_at", -10.0) >= 0.25:
                self.update()
        except RuntimeError:                     # надпись уже убрали со сцены
            pass

    def paint(self, painter: QPainter, _option, _widget=None) -> None:
        style = self._style()
        if self.anim and not self._mode:       # анимация видна всегда; пока текст тянут мышью — целиком
            style = animate({**style, **self.anim_override} if self.anim_override else style, *self.anim)
        if self.key_values and not style.get("_anim"):
            style = {**style, "_anim": True}   # движение по ключам: поворот и прозрачность — на готовой картинке
        # Поворот и растяжение прямо сейчас крутят мышью или ползунком: пока значение меняется, вертим готовую
        # картинку (быстро), а когда оно замрёт — через мгновение рисуем надпись начисто, чёткой.
        pose = (style.get("rotation", 0), style.get("scale_x", 100), style.get("scale_y", 100))
        if pose[0] and not style.get("_anim"):
            # повёрнутая надпись дорога в отрисовке (её картинка намного больше самой строки), поэтому и любую
            # другую её правку — размер, обводку, цвет — сначала показываем быстро, а начисто рисуем, когда замрёт
            pose = (*pose, self.text, repr(sorted((k, v) for k, v in style.items() if k not in PaintCache.PLACE)))
        now = time.monotonic()
        if pose != getattr(self, "_pose", pose):
            self._pose_at = now
            from PySide6.QtCore import QTimer
            QTimer.singleShot(260, self._pose_settled)
        self._pose = pose
        if now - getattr(self, "_pose_at", -10.0) < 0.25 and not style.get("_anim"):
            style = {**style, "_anim": True}
        if getattr(self, "_cache", None) is None:
            self._cache = PaintCache()
        painter.save()
        frame = QRectF(0, 0, self.project.width, self.project.height)
        cut = getattr(self, "cut", None)
        if cut is None:
            painter.setClipRect(frame)             # за кадром — не видно, как в готовом видео
        else:                                      # над надписью стоит трекер: в его области её не видно
            seen = QPainterPath()
            seen.addRect(frame)
            painter.setClipPath(seen.subtracted(cut))
        rect = self._cache.draw(painter, self.text, style, self.project.width, self.project.height)
        painter.restore()
        if rect != self.text_rect:
            self.prepareGeometryChange()
            self.text_rect = rect
        if rect.isEmpty() or not ((self._hover and not self.quiet) or self.picked or self._mode or self.persp_edit
                                  or self.mesh_edit):
            return
        unit = self._ui() * 0.75                  # толщины и ручки — в точках экрана (см. _ui)
        painter.save()
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setTransform(self._view(), True)
        frame, knob = self._frame(), self._knob()
        quad, corners, top = self._outline()
        size = 4 * unit
        if self.mesh_edit:                      # деформация: сетка 3×3 клетки и её точки — углы квадратами, остальные кружками
            mesh = self._style().get("mesh")
            pts = mesh_geom(self.text_rect, mesh, unit)
            warp = self._warp()
            painter.setBrush(Qt.BrushStyle.NoBrush)
            rect = self.text_rect
            fine = [rect.left() + rect.width() * n / 48 for n in range(49)], [rect.top() + rect.height() * n / 48 for n in range(49)]
            # линии — через ровные места точек: у ровной сетки это трети, у разрезанной — и добавленные линии
            ax_u, ax_v = meshwarp._axis(pts.us), meshwarp._axis(pts.vs)
            rough = [rect.left() + rect.width() * a for a in ax_u], [rect.top() + rect.height() * b for b in ax_v]
            rows = _mesh_grid(pts, rect, fine[0], rough[1])         # линии вдоль
            cols = _mesh_grid(pts, rect, rough[0], fine[1])         # линии поперёк
            lines = [QPolygonF([warp.map(QPointF(x, y)) for x, y in rows[k]]) for k in range(len(rough[1]))] \
                + [QPolygonF([warp.map(QPointF(x, y)) for x, y in cols[:, k]]) for k in range(len(rough[0]))]
            for pen in (QPen(QColor(0, 0, 0, 140), 3 * unit), QPen(QColor("#6fe3e1"), 1.4 * unit)):
                painter.setPen(pen)
                for line in lines:
                    painter.drawPolyline(line)
            painter.setPen(QPen(QColor("#1b1b20"), 1.5 * unit))
            painter.setBrush(QColor("#6fe3e1"))
            ncols = meshwarp.dims(mesh)[1]
            for i, pin in enumerate(self._mesh_pins()):
                if (i // ncols) % 3 == 0 and (i % ncols) % 3 == 0:     # узлы (пересечения линий) — квадратами
                    painter.drawRect(QRectF(pin.x() - size, pin.y() - size, size * 2, size * 2))
                else:
                    painter.drawEllipse(pin, size * 0.9, size * 0.9)
            painter.restore()
            return
        if self.persp_edit:                     # перспектива: тонкая рамка и круглые оранжевые ручки на углах текста
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.setPen(QPen(QColor("#ffb347"), 1.5 * unit, Qt.PenStyle.DashLine))
            painter.drawPolygon(QPolygonF(self._pins()))
            painter.setPen(QPen(QColor("#ffb347"), 2 * unit))
            painter.setBrush(QColor("#ffffff"))
            for pin in self._pins():
                painter.drawEllipse(pin, size * 1.2, size * 1.2)
            painter.restore()
            return
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.setPen(QPen(QColor("#5b8be0"), 1.5 * unit))
        painter.drawPolygon(quad)
        painter.drawLine(top, knob)
        painter.setBrush(QColor("#ffffff"))
        for corner in corners:
            painter.drawRect(QRectF(corner.x() - size, corner.y() - size, size * 2, size * 2))
        painter.drawEllipse(knob, size * 1.1, size * 1.1)
        painter.restore()

    # ---------- мышь ----------
    def hoverEnterEvent(self, _e) -> None:
        self._hover = True
        self.update()

    on_double = None                    # двойной щелчок по тексту: правка прямо на видео

    def mouseDoubleClickEvent(self, e) -> None:
        self._mode = None
        hit = self._hit(e.pos())
        field = {"b1": "box_w", "b3": "box_w", "b0": "box_h", "b2": "box_h"}.get(hit or "")
        if field and self._style().get(field) and self.on_edit:
            # двойной щелчок по стороне рамки — её ширина (бок) или высота (верх, низ) снова по тексту
            if self.on_press:
                self.on_press()
            self.on_edit({field: None})
            if self.on_release:
                self.on_release()
            e.accept()
            return
        if self.on_double:
            self.on_double()
        e.accept()

    def hoverMoveEvent(self, e) -> None:
        hit = self._hit(e.pos())
        if hit and hit.startswith("c"):
            self.setCursor(Qt.CursorShape.CrossCursor)
            return
        if hit == "scale":
            ctrl = bool(e.modifiers() & Qt.KeyboardModifier.ControlModifier)      # с Ctrl угол тянет перспективу
            self.setCursor(Qt.CursorShape.CrossCursor if ctrl else self._scale_cursor(e.pos()))
            return
        if hit == "rotate":
            from .icons import rotate_cursor
            self.setCursor(rotate_cursor())
            return
        if hit and hit.startswith("b"):         # сторона рамки: стрелка поперёк неё, с поворотом надписи
            corners = self._outline()[1]
            side = int(hit[1])
            view = self._view()
            a, b = view.map(corners[side]), view.map(corners[(side + 1) % 4])
            angle = (math.degrees(math.atan2(b.y() - a.y(), b.x() - a.x())) + 90) % 180
            self.setCursor((Qt.CursorShape.SizeHorCursor, Qt.CursorShape.SizeFDiagCursor, Qt.CursorShape.SizeVerCursor,
                            Qt.CursorShape.SizeBDiagCursor)[int((angle + 22.5) // 45) % 4])
            return
        self.setCursor(Qt.CursorShape.SizeAllCursor)

    def _scale_cursor(self, pos: QPointF) -> Qt.CursorShape:
        """Стрелка размера смотрит от центра надписи к углу под мышью: у правого верхнего — в другую сторону,
        чем у левого верхнего, а у повёрнутой надписи поворачивается вместе с ней."""
        view, c, local = self._view(), self.text_rect.center(), self._local(pos)
        # не сама линия «центр — угол» (у длинной строки она почти лежит), а диагональ угла: ±45° плюс поворот надписи
        step = QPointF(100.0 if local.x() >= c.x() else -100.0, 100.0 if local.y() >= c.y() else -100.0)
        a, b = view.map(c), view.map(c + step)
        angle = math.degrees(math.atan2(b.y() - a.y(), b.x() - a.x())) % 180
        return (Qt.CursorShape.SizeHorCursor, Qt.CursorShape.SizeFDiagCursor, Qt.CursorShape.SizeVerCursor,
                Qt.CursorShape.SizeBDiagCursor)[int((angle + 22.5) // 45) % 4]

    def hoverLeaveEvent(self, _e) -> None:
        self._hover = False
        self.update()

    def _toggle_persp(self, on: bool) -> None:
        self.persp_edit = on
        self.prepareGeometryChange()
        self.update()

    def _clear_persp(self) -> None:
        if self.on_press:
            self.on_press()
        self.on_edit({"warp": [0.0] * 8})
        if self.on_release:
            self.on_release()
        self.prepareGeometryChange()
        self.update()

    def mousePressEvent(self, e) -> None:
        if e.button() != Qt.MouseButton.LeftButton:
            e.ignore()
            return
        self._mode = self._hit(e.pos()) or "move"
        self._press = e.scenePos()
        self._grab = QPointF()
        if self._mode == "scale" and e.modifiers() & Qt.KeyboardModifier.ControlModifier:
            corner = self._corner_at(e.pos())           # как в Photoshop: Ctrl и угол рамки — перспектива без входа в её режим
            if corner is not None:
                self._mode = f"c{corner}"
        elif self._mode == "scale" and e.modifiers() & Qt.KeyboardModifier.ShiftModifier:
            corner = self._corner_at(e.pos())           # Shift и угол — ширина и высота отдельно, без пропорций
            if corner is not None:
                self._mode = f"w{corner}"
        if self._mode.startswith("b"):                  # сторона рамки
            side = int(self._mode[1])
            if not e.modifiers() & Qt.KeyboardModifier.ShiftModifier:
                # без Shift: сторона — размер рамки текста (бок — ширина, по ней переносятся строки; верх и низ —
                # высота, не влезает — шрифт меньше). С Shift — растяжение самих букв
                self._mode = f"r{side}"
        if self._mode.startswith("c"):                  # угол не прыгает под мышь: держим его за то место, где взяли
            self._grab = self._pins()[int(self._mode[1])] - self._local(e.pos())
        if self.mesh_edit and e.modifiers() & Qt.KeyboardModifier.AltModifier and self._mode.startswith("g") \
                and self.on_mesh_struct is not None:
            # Alt+щелчок по листу — новые линии сетки через это место (как «Разделить» в Photoshop)
            inverse, ok = self._warp().inverted()
            spot = inverse.map(self._local(e.pos())) if ok else self._local(e.pos())
            u, v = self._mesh_uv(spot)
            self._mode = ""
            self.on_mesh_struct(lambda mesh, u=u, v=v: meshwarp.split(mesh, u, v))
            e.accept()
            return
        if self._mode == "gf":                          # лист взяли за произвольное место: запоминаем, за какое
            inverse, ok = self._warp().inverted()
            spot = inverse.map(self._local(e.pos())) if ok else self._local(e.pos())
            self._mesh_grab = (spot, *self._mesh_uv(spot))
        elif self._mode.startswith("g"):                # точка сетки деформации — так же
            self._grab = self._mesh_pins()[int(self._mode[1:])] - self._local(e.pos())
        style = self._style()
        self._orig = {"offset_x": style.get("offset_x", 0), "margin": style["margin"], "size": style["size"],
                      "rotation": style.get("rotation", 0), "center": self.text_rect.center(),
                      "warp": list(style.get("warp") or [0.0] * 8),
                      "mesh": mesh_shares(style.get("mesh"), self.text_rect, self._unit()),
                      "scale_x": float(style.get("scale_x", 100) or 100), "scale_y": float(style.get("scale_y", 100) or 100),
                      "anchor": QPointF(self.text_rect.center().x(), self.text_rect.bottom()),
                      # у деформированной надписи размер меняется от середины её рамки (прямоугольника вокруг формы)
                      "box_center": self._view().map(self._outline()[0].boundingRect().center()) if has_mesh(style) else None,
                      "height": self.text_rect.height(), "width": self.text_rect.width()}
        if self.on_press:
            self.on_press()
        e.accept()

    def mouseMoveEvent(self, e) -> None:
        if not self._mode or not self.on_edit:
            return
        o, unit = self._orig, self._unit()
        pos, press = self._own(e.scenePos()), self._own(self._press)     # всё считаем там, где надпись без трекера
        shift = bool(e.modifiers() & Qt.KeyboardModifier.ShiftModifier)
        if self._mode.startswith("c"):          # угол перспективы: где он сейчас в координатах самой надписи
            i = int(self._mode[1])
            local = self._local(e.scenePos()) + self._grab
            rect = self.text_rect
            base = (rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft())[i]
            warp = list(o["warp"])
            x, y = round((local.x() - base.x()) / unit, 2), round((local.y() - base.y()) / unit, 2)
            mods = e.modifiers()
            if shift and mods & Qt.KeyboardModifier.ControlModifier and mods & Qt.KeyboardModifier.AltModifier:
                # Ctrl+Alt+Shift — ровная перспектива, как в Photoshop: угол идёт вдоль одной стороны,
                # а сосед по этой стороне — зеркально навстречу
                dx, dy = x - warp[2 * i], y - warp[2 * i + 1]
                if abs(dx) >= abs(dy):
                    j = i ^ 1                           # сосед по горизонтальной стороне
                    warp[2 * i], warp[2 * j] = warp[2 * i] + dx, round(warp[2 * j] - dx, 2)
                else:
                    j = 3 - i                           # сосед по вертикальной стороне
                    warp[2 * i + 1], warp[2 * j + 1] = warp[2 * i + 1] + dy, round(warp[2 * j + 1] - dy, 2)
            else:
                warp[2 * i], warp[2 * i + 1] = x, y
            self.on_edit({"warp": warp})
        elif self._mode == "gf":                # лист тянут за произвольное место: оно идёт за мышью, а точки сетки
            # сдвигаются тем сильнее, чем больше каждая влияет на это место (как в Photoshop)
            start, u, v = self._mesh_grab
            inverse, ok = self._warp().inverted()
            spot = inverse.map(self._local(e.scenePos())) if ok else self._local(e.scenePos())
            dx = (spot.x() - start.x()) / max(1.0, self.text_rect.width())
            dy = (spot.y() - start.y()) / max(1.0, self.text_rect.height())
            us, vs, off = meshwarp.parse(o["mesh"])
            r0, c0, weights = meshwarp.weights(us, vs, u, v)
            total = float((weights ** 2).sum()) or 1.0
            off = off.copy()
            off[r0:r0 + 4, c0:c0 + 4, 0] += dx * weights / total
            off[r0:r0 + 4, c0:c0 + 4, 1] += dy * weights / total
            self.on_edit({"mesh": meshwarp.dump(us, vs, off)})
        elif self._mode.startswith("g"):        # точка сетки деформации идёт за мышью
            i = int(self._mode[1:])
            local = self._local(e.scenePos()) + self._grab
            inverse, ok = self._warp().inverted()
            spot = inverse.map(local) if ok else local             # туда, где сетка до перспективы
            rect = self.text_rect
            us, vs, off = meshwarp.parse(o["mesh"])
            ncols = off.shape[1]
            row, col = divmod(i, ncols)
            flat = meshwarp.flat(us, vs)
            dx = (spot.x() - rect.left()) / max(1.0, rect.width()) - flat[row, col, 0] - off[row, col, 0]
            dy = (spot.y() - rect.top()) / max(1.0, rect.height()) - flat[row, col, 1] - off[row, col, 1]
            off = off.copy()
            # узел сетки тянет за собой свои ручки (как в Photoshop), ручка идёт одна
            for j in meshwarp.moved_with(o["mesh"], i):
                r, c = divmod(j, ncols)
                off[r, c, 0] += dx
                off[r, c, 1] += dy
            self.on_edit({"mesh": meshwarp.dump(us, vs, off)})
        elif self._mode.startswith("w"):        # растяжение без пропорций: угол идёт за мышью по ширине и по высоте
            self._stretch_drag(int(self._mode[1]), e.scenePos())
        elif self._mode.startswith("b"):        # сторона рамки с Shift: растяжение букв по одной оси
            self._side_drag(int(self._mode[1]), e.scenePos())
        elif self._mode.startswith("r"):        # сторона без Shift: размер рамки текста
            side = int(self._mode[1])
            if side in (1, 3):
                self._wrap_drag(side, e.scenePos())
            else:
                self._height_drag(side, e.scenePos())
        elif self._mode == "move":
            delta = pos - press
            dx, dy = delta.x(), delta.y()
            if shift:                                   # с Shift — только по одной оси, той, куда тянут сильнее
                dx, dy = (dx, 0.0) if abs(dx) >= abs(dy) else (0.0, dy)
            self.on_edit({"offset_x": int(round(o["offset_x"] + dx / unit)),
                          "margin": int(round(o["margin"] - dy / unit))})
        elif self._mode == "scale" and o.get("box_center") is not None:
            # деформированная надпись: тянем угол прямоугольной рамки, надпись растёт и уменьшается от середины рамки
            scene = e.scenePos()
            c = o["box_center"]
            before = math.hypot(self._press.x() - c.x(), self._press.y() - c.y()) or 1.0
            ratio = math.hypot(scene.x() - c.x(), scene.y() - c.y()) / before
            limit = 6000 if self._style().get("image") else 2000
            size = int(max(8, min(limit, round(o["size"] * ratio))))
            ratio = size / max(1, o["size"])
            centre = self._view().map(o["center"])                  # середина ровной надписи — на экране
            want = QPointF(c.x() + (centre.x() - c.x()) * ratio, c.y() + (centre.y() - c.y()) * ratio)
            grown = o["height"] * (ratio - 1) / 2                   # при том же отступе снизу середина уходит вверх на столько
            if self._style().get("image"):
                grown = 0.0                                         # картинка и так растёт от своей середины
            values = {"size": size,
                      "offset_x": int(round(o["offset_x"] + (want.x() - centre.x()) / unit)),
                      "margin": int(round(o["margin"] - (want.y() - centre.y() + grown) / unit))}
            if self._style().get("image"):
                values["margin"] = int(round(o["margin"] - (size - o["size"]) / 2 - (want.y() - centre.y()) / unit))
            warp = scale_warp(o.get("warp"), o["size"], size)
            if warp is not None:
                values["warp"] = warp
            self.on_edit(values)
        elif self._mode == "scale":
            c = o["center"]
            before = math.hypot(press.x() - c.x(), press.y() - c.y()) or 1.0
            now = math.hypot(pos.x() - c.x(), pos.y() - c.y())
            if self._style().get("image"):      # картинка растёт от своего центра — угол идёт за мышью
                size = int(max(8, min(6000, round(o["size"] * now / before))))
                values = {"size": size, "margin": int(round(o["margin"] - (size - o["size"]) / 2))}
            else:
                size = int(max(8, min(2000, round(o["size"] * now / before))))   # предел тот же, что у поля «Размер»
                values = {"size": size}
            warp = scale_warp(o.get("warp"), o["size"], size)    # перспектива — в том же масштабе, что и текст
            if warp is not None:
                values["warp"] = warp
            self.on_edit(values)
        else:
            c = o["center"]
            start = math.degrees(math.atan2(press.y() - c.y(), press.x() - c.x()))
            angle = math.degrees(math.atan2(pos.y() - c.y(), pos.x() - c.x()))
            value = (o["rotation"] + angle - start + 180) % 360 - 180
            if shift:                           # с Shift — шагами по 15°, как в графических редакторах
                value = round(value / 15) * 15
            elif abs(value) < 3:                # рядом с нулём прилипает к ровному положению
                value = 0
            self.on_edit({"rotation": int(round(value))})

    def _wrap_drag(self, side: int, scene_pos: QPointF) -> None:
        """Тянут боковую сторону рамки без Shift: меняется ширина поля текста — длинная строка переносится по ней,
        буквы не тянутся. Противоположная сторона стоит, пока строки не перенеслись по-новому."""
        o, unit = self._orig, self._unit()
        c = o["center"]
        rot = QTransform().rotate(o["rotation"])
        turn = QTransform().translate(c.x(), c.y()).rotate(o["rotation"]).translate(-c.x(), -c.y()) * self._post()
        inverse, ok = turn.inverted()
        if not ok:
            return
        pos, press = inverse.map(scene_pos), inverse.map(self._press)
        sgn = 1 if side == 1 else -1
        k = max(0.05, o["scale_x"] / 100.0)
        wide = max(1.0, o["width"] * k)               # ширина надписи на экране в момент нажатия
        new = max(30 * unit * k, wide + sgn * (pos.x() - press.x()))
        shift = rot.map(QPointF(sgn * (new - wide) / 2, 0))
        self.on_edit({"box_w": int(round(new / k / unit)), "offset_x": int(round(o["offset_x"] + shift.x() / unit)),
                      "margin": int(round(o["margin"] - shift.y() / unit))})

    def _height_drag(self, side: int, scene_pos: QPointF) -> None:
        """Тянут верх или низ рамки без Shift: высота рамки текста (box_h). Противоположная сторона стоит на месте;
        текст стоит посередине рамки, а если не влезает — шрифт уменьшается."""
        o, unit = self._orig, self._unit()
        c = o["center"]
        rot = QTransform().rotate(o["rotation"])
        turn = QTransform().translate(c.x(), c.y()).rotate(o["rotation"]).translate(-c.x(), -c.y()) * self._post()
        inverse, ok = turn.inverted()
        if not ok:
            return
        pos, press = inverse.map(scene_pos), inverse.map(self._press)
        ky = max(0.05, o["scale_y"] / 100.0)
        old_h = max(1.0, o["height"])
        sgn = 1 if side == 2 else -1
        new_tall = max(20 * unit * ky, old_h * ky + sgn * (pos.y() - press.y()))
        new_h = new_tall / ky
        bottom = c.y() + old_h / 2
        # точка, которая стоит на месте: середина противоположной стороны (буквы тянутся от низа, поворот — вокруг
        # середины рамки), — считаем, где она в кадре, и ставим новую рамку так, чтобы она там и осталась
        if side == 2:
            fixed, offset = QPointF(c.x(), bottom - old_h * ky), QPointF(0, new_h / 2 - new_h * ky)
        else:
            fixed, offset = QPointF(c.x(), bottom), QPointF(0, new_h / 2)
        spot = c + rot.map(fixed - c)
        center = spot - rot.map(offset)
        new_bottom = center.y() + new_h / 2
        self.on_edit({"box_h": max(1, int(round(new_h / unit))),
                      "offset_x": int(round(o["offset_x"] + (center.x() - c.x()) / unit)),
                      "margin": int(round(o["margin"] - (new_bottom - bottom) / unit))})

    def _side_drag(self, side: int, scene_pos: QPointF) -> None:
        """Тянут сторону рамки (0 — верх, 1 — право, 2 — низ, 3 — лево): буквы растягиваются по этой оси, как в
        Photoshop, а противоположная сторона остаётся на месте (надпись заодно сдвигается на половину прироста)."""
        o, unit = self._orig, self._unit()
        c = o["center"]
        rot = QTransform().rotate(o["rotation"])
        turn = QTransform().translate(c.x(), c.y()).rotate(o["rotation"]).translate(-c.x(), -c.y()) * self._post()
        inverse, ok = turn.inverted()                   # считаем там, где надпись стоит ровно
        if not ok:
            return
        pos, press = inverse.map(scene_pos), inverse.map(self._press)
        edit = {}
        if side in (1, 3):
            sgn = 1 if side == 1 else -1
            wide = max(1.0, o["width"] * o["scale_x"] / 100.0)
            new = max(1.0, wide + sgn * (pos.x() - press.x()))
            value = max(5, min(1000, round(o["scale_x"] * new / wide)))
            grown = wide * (value / o["scale_x"] - 1)
            shift = rot.map(QPointF(sgn * grown / 2, 0))          # середина уходит на половину прироста
            edit = {"scale_x": int(value), "offset_x": int(round(o["offset_x"] + shift.x() / unit)),
                    "margin": int(round(o["margin"] - shift.y() / unit))}
        else:
            tall = max(1.0, o["height"] * o["scale_y"] / 100.0)
            new = max(1.0, tall + ((press.y() - pos.y()) if side == 0 else (pos.y() - press.y())))
            value = max(5, min(1000, round(o["scale_y"] * new / tall)))
            edit = {"scale_y": int(value)}
            if side == 2:                               # низ идёт за мышью, верх стоит: надпись опускается
                grown = tall * (value / o["scale_y"] - 1)
                shift = rot.map(QPointF(0, grown))
                edit.update({"offset_x": int(round(o["offset_x"] + shift.x() / unit)),
                             "margin": int(round(o["margin"] - shift.y() / unit))})
        self.on_edit(edit)

    def _stretch_drag(self, corner: int, scene_pos: QPointF) -> None:
        """Тянут угол с Shift. Буквы растягиваются от нижней середины надписи, поэтому ширина растёт в обе стороны,
        верхний угол тянет высоту вверх, а нижний — вниз: тогда надпись заодно опускается, чтобы верх стоял на месте."""
        o, unit = self._orig, self._unit()
        c = o["center"]
        turn = QTransform().translate(c.x(), c.y()).rotate(o["rotation"]).translate(-c.x(), -c.y()) * self._post()
        inverse, ok = turn.inverted()                   # считаем там, где надпись стоит ровно
        if not ok:
            return
        pos, press, anchor = inverse.map(scene_pos), inverse.map(self._press), o["anchor"]
        edit = {}
        reach = abs(press.x() - anchor.x())
        if reach > 1:
            side = 1 if press.x() >= anchor.x() else -1
            edit["scale_x"] = int(max(5, min(1000, round(o["scale_x"] * max(0.0, (pos.x() - anchor.x()) * side) / reach))))
        tall = o["height"] * o["scale_y"] / 100.0       # высота надписи на экране в момент нажатия
        if tall > 1:
            dy = pos.y() - press.y()
            if corner in (0, 1):                        # верхние углы: низ стоит, верх идёт за мышью
                rise = anchor.y() - press.y()
                edit["scale_y"] = int(max(5, min(1000, round(o["scale_y"] * max(0.0, anchor.y() - pos.y()) / rise)))) \
                    if rise > 1 else int(o["scale_y"])
            else:
                value = int(max(5, min(1000, round(o["scale_y"] * (tall + dy) / tall))))
                edit["scale_y"] = value
                if abs(o["rotation"]) < 1:              # у ровной надписи низ уезжает за мышью, верх остаётся
                    grown = o["height"] * (value - o["scale_y"]) / 100.0
                    edit["margin"] = int(round(o["margin"] - grown / unit))
        if edit:
            self.on_edit(edit)

    def mouseReleaseEvent(self, _e) -> None:
        self._mode = None
        if self.on_release:
            self.on_release()
        self.update()


def to_srt(subs) -> str:
    def stamp(ms: int) -> str:
        s, ms = divmod(int(ms), 1000)
        m, s = divmod(s, 60)
        h, m = divmod(m, 60)
        return f"{h:02d}:{m:02d}:{s:02d},{ms:03d}"

    from .richtext import for_srt
    return "\n".join(f"{i}\n{stamp(s.start)} --> {stamp(s.end)}\n{for_srt(s.text)}\n" for i, s in enumerate(subs, 1))
