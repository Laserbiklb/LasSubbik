"""Слежение маски за объектом.

Два способа (идеи — как в трекерах монтажных программ, например EffectCraft и After Effects):
  • «объект» — маска едет, растёт/уменьшается и поворачивается вместе с объектом (подобие: сдвиг, масштаб, поворот);
  • «плоскость» — четыре угла маски держатся за плоскую поверхность (вывеска, экран, лист), с перспективой.

Как это работает: внутри маски находятся десятки заметных точек (углы, края букв), каждая ведётся от кадра к кадру
пирамидальным методом Лукаса–Канаде; точка, которая не возвращается назад туда же, откуда пришла, выбрасывается.
По оставшимся точкам с отбором выбросов (RANSAC) находится, как сдвинулась вся маска относительно первого кадра.
Точек стало мало — добавляются новые внутри маски. Если зацепиться не за что (однотонная картинка),
работает прежний способ: поиск того же кусочка картинки по сходству (только сдвиг).

Если точки потерялись (объект быстро скачет, мнётся, смазан — как грудь в анимации), «объект» не останавливается:
дальше его ведёт нейросеть VitTrack (≈0,7 МБ), которая узнаёт сам объект, а не точки. Где не нашла и она —
ключа нет, маска пройдёт между соседними ключами плавно; таких кадров программа сообщает число.
"""
from __future__ import annotations

import math

import numpy as np

from .project import box_from_corners, corners_of
from .tasks import Reporter

ANALYSIS_WIDTH = 480          # ширина копии кадра для прежнего поиска по сходству
FEATURE_WIDTH = 960           # ширина копии кадра для слежения по точкам
LOST_SCORE = 0.30             # ниже этого сходства считаем, что объект не найден
LOST_FRAMES = 4               # столько кадров подряд без объекта — слежение останавливается
MIN_POINTS = 8                # меньше точек — не за что держаться


def _window_sums(a: np.ndarray, h: int, w: int) -> np.ndarray:
    """Суммы по всем окнам h×w."""
    c = np.zeros((a.shape[0] + 1, a.shape[1] + 1), dtype=np.float64)
    c[1:, 1:] = a.cumsum(0).cumsum(1)
    return c[h:, w:] - c[:-h, w:] - c[h:, :-w] + c[:-h, :-w]


def _match(search: np.ndarray, tmpl: np.ndarray) -> tuple[float, float, float]:
    """Где в области search лежит образец tmpl. Возвращает (x, y левого верхнего угла, сходство −1…1)."""
    h, w = tmpl.shape
    t = tmpl - tmpl.mean()
    t_norm = float(np.sqrt((t * t).sum())) or 1.0
    shape = search.shape
    corr = np.fft.irfft2(np.fft.rfft2(search, shape) * np.conj(np.fft.rfft2(t, shape)), shape)
    corr = corr[: shape[0] - h + 1, : shape[1] - w + 1]
    sums, squares = _window_sums(search, h, w), _window_sums(search * search, h, w)
    var = np.maximum(squares - sums * sums / (h * w), 1e-6)
    score = corr / (np.sqrt(var) * t_norm)
    y, x = np.unravel_index(int(np.argmax(score)), score.shape)
    best = float(score[y, x])

    def refine(minus: float, centre: float, plus: float) -> float:      # уточнение до долей пикселя
        d = minus - 2 * centre + plus
        return 0.0 if abs(d) < 1e-9 else float(np.clip(0.5 * (minus - plus) / d, -0.5, 0.5))

    fx = refine(score[y, x - 1], best, score[y, x + 1]) if 0 < x < score.shape[1] - 1 else 0.0
    fy = refine(score[y - 1, x], best, score[y + 1, x]) if 0 < y < score.shape[0] - 1 else 0.0
    return x + fx, y + fy, best


def _frames(path: str, src_from: int, src_to: int, report: Reporter, width: int = ANALYSIS_WIDTH, fmt: str = "gray"):
    """Кадры исходника от src_from до src_to (мс): пары (время в мс, чёрно-белая уменьшенная картинка)."""
    import av
    with av.open(path) as container:
        stream = container.streams.video[0]
        stream.thread_type = "AUTO"
        width = min(width, stream.width // 2 * 2)
        height = max(2, int(round(width * stream.height / max(1, stream.width) / 2)) * 2)
        container.seek(int(max(0, src_from - 50) * 1000), backward=True)
        held = None                                    # кадр, который показывается в момент src_from
        for frame in container.decode(stream):
            report.check()
            ms = int(round((frame.time or 0) * 1000))
            if ms > src_to:
                break
            gray = frame.reformat(width, height, fmt).to_ndarray()
            if fmt == "gray":
                gray = gray.astype(np.float32)
            if ms < src_from:
                held = (src_from, gray)
                continue
            if held is not None:
                if ms > src_from + 1:
                    yield held
                held = None
            yield ms, gray
        if held is not None:
            yield held


def _source(path: str, src_from: int, src_to: int, backward: bool, report: Reporter, width: int, fmt: str = "gray"):
    """Кадры по порядку слежения; назад кадры идти не умеют — отрезок читается целиком и разворачивается."""
    span = max(1, src_to - src_from)
    source = _frames(path, src_from, src_to, report, width, fmt)
    if not backward:
        return source
    frames = []
    for ms, gray in source:
        frames.append((ms, gray.astype(np.uint8)))
        report(min(40, (ms - src_from) * 40 // span), "Чтение кадров…")
    if fmt != "gray":
        return iter(reversed(frames))
    return ((ms, g.astype(np.float32)) for ms, g in reversed(frames))


def track_ncc(report: Reporter, path: str, src_from: int, src_to: int, box: list, backward: bool = False) -> dict:
    """Прежний способ: ищем тот же кусочек картинки по сходству. Маска только сдвигается.

    Возвращает {"points": [(мс исходника, рамка)], "lost": мс | None}."""
    report(0, "Чтение кадров…")
    span = max(1, src_to - src_from)
    source = _source(path, src_from, src_to, backward, report, ANALYSIS_WIDTH)
    points, lost, misses = [], None, 0
    tmpl = None
    cx = cy = 0.0
    for ms, gray in source:
        fh, fw = gray.shape
        if tmpl is None:
            w, h = int(np.clip(round(box[2] * fw), 8, fw)), int(np.clip(round(box[3] * fh), 8, fh))
            margin = int(np.clip(max(w, h) * 0.5, 16, 64))
            pad = margin + max(w, h)
            cx, cy = box[0] * fw, box[1] * fh
            padded = np.pad(gray, pad, mode="edge")
            x0, y0 = int(round(cx - w / 2)) + pad, int(round(cy - h / 2)) + pad
            tmpl = padded[y0:y0 + h, x0:x0 + w].copy()
            points.append((ms, list(box)))
            continue
        padded = np.pad(gray, pad, mode="edge")
        x0, y0 = int(round(cx - w / 2)) + pad - margin, int(round(cy - h / 2)) + pad - margin
        x0, y0 = int(np.clip(x0, 0, padded.shape[1] - w - 2 * margin)), int(np.clip(y0, 0, padded.shape[0] - h - 2 * margin))
        dx, dy, score = _match(padded[y0:y0 + h + 2 * margin, x0:x0 + w + 2 * margin], tmpl)
        if score < LOST_SCORE:
            misses += 1
            if misses >= LOST_FRAMES:
                lost = points[-1][0]
                break
            continue                                    # кадр пропускаем: между соседними точками маска пройдёт плавно
        misses = 0
        cx = float(np.clip(x0 + dx - pad + w / 2, 0, fw))
        cy = float(np.clip(y0 + dy - pad + h / 2, 0, fh))
        points.append((ms, [cx / fw, cy / fh] + list(box[2:])))
        if score > 0.6:                                 # образец понемногу обновляется: объект поворачивается, меняется свет
            xi, yi = int(round(cx - w / 2)) + pad, int(round(cy - h / 2)) + pad
            tmpl = 0.85 * tmpl + 0.15 * padded[yi:yi + h, xi:xi + w]
        done = (src_to - ms) if backward else (ms - src_from)
        report((40 if backward else 0) + done * (60 if backward else 100) // span, "Слежение за объектом…")
    report(100, "Готово")
    return {"points": sorted(points, key=lambda p: p[0]), "lost": lost, "method": "сходство"}


def simplify(points: list[tuple], tolerance: float = 0.0012) -> list[tuple]:
    """Убирает лишние точки пути (мс, рамка): остаются те, без которых какой-нибудь угол маски отклонился бы
    заметнее tolerance (доля кадра). Между оставшимися ключами программа ведёт маску по прямой."""
    if len(points) <= 2:
        return list(points)
    corners = [np.array(corners_of(box), dtype=np.float64) for _ms, box in points]
    keep = [0, len(points) - 1]
    stack = [(0, len(points) - 1)]
    while stack:
        a, b = stack.pop()
        if b - a < 2:
            continue
        ta, tb = points[a][0], points[b][0]
        worst, index = 0.0, -1
        for i in range(a + 1, b):
            k = (points[i][0] - ta) / max(1, tb - ta)
            d = float(np.abs(corners[i] - (corners[a] + (corners[b] - corners[a]) * k)).max())
            if d > worst:
                worst, index = d, i
        if worst > tolerance:
            keep.append(index)
            stack += [(a, index), (index, b)]
    return [points[i] for i in sorted(keep)]


def _region(shape: tuple, quad: np.ndarray, shrink: float = 0.0) -> np.ndarray:
    """Маска «внутри четырёхугольника» для поиска точек; shrink — насколько поджать к центру."""
    import cv2
    centre = quad.mean(axis=0)
    poly = centre + (quad - centre) * (1.0 - shrink)
    out = np.zeros(shape, dtype=np.uint8)
    cv2.fillConvexPoly(out, np.round(poly).astype(np.int32), 255)
    return out


def _features(gray: np.ndarray, quad: np.ndarray, want: int = 160) -> np.ndarray:
    import cv2
    side = max(8.0, math.sqrt(max(1.0, cv2.contourArea(quad.astype(np.float32)))))
    found = cv2.goodFeaturesToTrack(gray, maxCorners=want, qualityLevel=0.01, minDistance=max(3.0, side / 25),
                                    mask=_region(gray.shape, quad, 0.04), blockSize=5)
    return np.empty((0, 2), np.float32) if found is None else found.reshape(-1, 2).astype(np.float32)


def _agree(first: np.ndarray, ref_xy: np.ndarray, gray: np.ndarray, cur_xy: np.ndarray, r: int = 6) -> np.ndarray:
    """Для каждой новой точки: похоже ли место вокруг неё на то же место объекта на первом кадре. Точки, что
    легли на то, что заслонило объект (столб, рука), на объект не похожи — без этой проверки маска «прилипала»
    к заслонившему и отставала от объекта."""
    out = np.zeros(len(cur_xy), dtype=bool)
    h0, w0 = first.shape
    h1, w1 = gray.shape
    for n, ((ax, ay), (bx, by)) in enumerate(zip(ref_xy, cur_xy)):
        ax, ay, bx, by = int(round(ax)), int(round(ay)), int(round(bx)), int(round(by))
        if not (r <= ax < w0 - r and r <= ay < h0 - r and r <= bx < w1 - r and r <= by < h1 - r):
            continue
        a = first[ay - r:ay + r + 1, ax - r:ax + r + 1].astype(np.float32)
        b = gray[by - r:by + r + 1, bx - r:bx + r + 1].astype(np.float32)
        a, b = a - a.mean(), b - b.mean()
        den = math.sqrt(float((a * a).sum()) * float((b * b).sum()))
        out[n] = den > 0 and float((a * b).sum()) / den > 0.6
    return out


def _middle(gray: np.ndarray, quad: np.ndarray):
    """Середина объекта (половина рамки по ширине и высоте) — образец, с которым сверяется место от нейросети.
    Середина, а не вся рамка: по краям рамки обычно фон, а он у движущегося объекта меняется."""
    c = quad.mean(axis=0)
    w = max(4, int((quad[:, 0].max() - quad[:, 0].min()) * 0.25))
    h = max(4, int((quad[:, 1].max() - quad[:, 1].min()) * 0.25))
    x, y = int(round(c[0])), int(round(c[1]))
    if x - w < 0 or y - h < 0 or x + w >= gray.shape[1] or y + h >= gray.shape[0]:
        return None
    return gray[y - h:y + h, x - w:x + w].astype(np.float32)


def _same_middle(ref, gray: np.ndarray, centre) -> bool:
    """Похожа ли середина рамки на этом кадре на образец. Гладкий объект (без узоров) так не проверить — тогда да."""
    if ref is None or float(ref.std()) < 10:
        return True
    h, w = ref.shape[0] // 2, ref.shape[1] // 2
    x, y = int(round(centre[0])), int(round(centre[1]))
    if x - w < 0 or y - h < 0 or x + w > gray.shape[1] or y + h > gray.shape[0]:
        return True                                    # у края кадра сравнить не с чем
    a = ref - ref.mean()
    b = gray[y - h:y - h + ref.shape[0], x - w:x - w + ref.shape[1]].astype(np.float32)
    b = b - b.mean()
    den = math.sqrt(float((a * a).sum()) * float((b * b).sum()))
    return den > 0 and float((a * b).sum()) / den > 0.3


def _sane(quad: np.ndarray, last: np.ndarray, loose: bool = False) -> bool:
    """Похоже ли найденное место на правду: четырёхугольник не вывернут, размер не скакнул, углы не улетели.
    Без этой проверки маска, у которой часть точек «прилипла» к тому, что заслонило объект, выворачивалась
    и разлеталась на полкадра. loose — после потери объекта: размер мог измениться сильнее, место — любое."""
    import cv2
    q = np.asarray(quad, dtype=np.float32).reshape(-1, 1, 2)
    if not np.isfinite(q).all() or not cv2.isContourConvex(q):
        return False
    area, was = abs(cv2.contourArea(q)), abs(cv2.contourArea(np.asarray(last, dtype=np.float32).reshape(-1, 1, 2)))
    if area < 16 or was <= 0:
        return False
    lo, hi = (0.4, 2.5) if loose else (0.75, 1.33)
    if not lo <= area / was <= hi:
        return False
    if not loose:
        jump = float(np.max(np.linalg.norm(q.reshape(-1, 2) - np.asarray(last, dtype=np.float32).reshape(-1, 2), axis=1)))
        if jump > max(40.0, 0.6 * math.sqrt(was)):
            return False
    return True


class _Finder:
    """Узнаёт объект заново, когда точки слежения потерялись (заслонили, ушёл из кадра и вернулся): описания
    заметных точек объекта с первого кадра сравниваются с точками всего нового кадра."""

    def __init__(self, gray8: np.ndarray, quad0: np.ndarray, mode: str) -> None:
        import cv2
        self.mode, self.quad0 = mode, quad0
        orb = cv2.ORB_create(nfeatures=600, fastThreshold=12)
        kp, des = orb.detectAndCompute(gray8, _region(gray8.shape, quad0, 0.02))
        self.ok = des is not None and len(kp) >= 12
        if self.ok:
            self.pts = np.float32([k.pt for k in kp])
            self.des = des
            # образец — сам объект на первом кадре: найденное место сверяется с ним целиком, а не только по точкам
            x0, y0 = np.floor(quad0.min(axis=0)).astype(int)
            x1, y1 = np.ceil(quad0.max(axis=0)).astype(int)
            x0, y0 = max(0, x0), max(0, y0)
            x1, y1 = min(gray8.shape[1], x1), min(gray8.shape[0], y1)
            self.box = (x0, y0, x1, y1)
            self.patch = gray8[y0:y1, x0:x1].astype(np.float32)
            self.inside = _region(gray8.shape, quad0, 0.06)[y0:y1, x0:x1] > 0
            self.orb = cv2.ORB_create(nfeatures=3000, fastThreshold=12)
            self.match = cv2.BFMatcher(cv2.NORM_HAMMING)

    def find(self, gray8: np.ndarray, last_quad: np.ndarray):
        """Матрица «первый кадр → этот кадр» или None, если объекта не видно."""
        import cv2
        if not self.ok:
            return None
        kp, des = self.orb.detectAndCompute(gray8, None)
        if des is None or len(kp) < 10:
            return None
        pairs = self.match.knnMatch(self.des, des, k=2)
        good = [p[0] for p in pairs if len(p) == 2 and p[0].distance < 0.75 * p[1].distance]
        if len(good) < 10:
            return None
        src = self.pts[[m.queryIdx for m in good]]
        dst = np.float32([kp[m.trainIdx].pt for m in good])
        if self.mode == "plane":
            model, inl = cv2.findHomography(src, dst, cv2.RANSAC, 4.0)
        else:
            m, inl = cv2.estimateAffinePartial2D(src, dst, method=cv2.RANSAC, ransacReprojThreshold=4.0)
            model = None if m is None else np.vstack([m, [0, 0, 1]])
        if model is None or inl is None or int(inl.sum()) < max(12, int(len(self.pts) * 0.15)):
            return None
        quad = cv2.perspectiveTransform(self.quad0.reshape(-1, 1, 2), model).reshape(-1, 2)
        if not _sane(quad, last_quad, loose=True):
            return None
        return model if self.looks_like(gray8, model) else None

    def looks_like(self, gray8: np.ndarray, model: np.ndarray) -> bool:
        """Тот ли это объект: кадр «разворачивается» обратно на первый кадр и сравнивается с образцом."""
        import cv2
        x0, y0, x1, y1 = self.box
        if x1 - x0 < 8 or y1 - y0 < 8:
            return False
        shift = np.array([[1, 0, x0], [0, 1, y0], [0, 0, 1]], dtype=np.float64)
        back = cv2.warpPerspective(gray8, model @ shift, (x1 - x0, y1 - y0),
                                   flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP).astype(np.float32)
        a, b = self.patch[self.inside], back[self.inside]
        if a.size < 64:
            return False
        a, b = a - a.mean(), b - b.mean()
        den = math.sqrt(float((a * a).sum()) * float((b * b).sum()))
        return den > 0 and float((a * b).sum()) / den > 0.5


def track(report: Reporter, path: str, src_from: int, src_to: int, box: list, backward: bool = False,
          mode: str = "object") -> dict:
    """Ведёт маску (рамка box в долях кадра, с углами перспективы или без) по кадрам исходника.

    mode: "object" — сдвиг, масштаб, поворот; "plane" — перспектива по четырём углам.
    Возвращает {"points": [(мс исходника, рамка)], "lost": мс | None, "method": как следили}.
    backward=True — от src_to назад к src_from (рамка задана для кадра src_to).

    Объект потерялся (заслонили, ушёл из кадра) — слежение не останавливается: «объект» ведёт нейросеть, а оба
    способа на каждом кадре ищут объект заново по его заметным точкам и, найдя, продолжают от него. На кадрах,
    где объекта не видно, ключей нет — маска проходит между соседними ключами плавно."""
    try:
        import cv2
    except ImportError:                                # библиотека ещё не поставилась — работаем по-старому
        return track_ncc(report, path, src_from, src_to, box, backward)
    report(0, "Чтение кадров…")
    span = max(1, src_to - src_from)
    source = _source(path, src_from, src_to, backward, report, FEATURE_WIDTH, "rgb24")
    lk = dict(winSize=(21, 21), maxLevel=4, criteria=(cv2.TERM_CRITERIA_EPS | cv2.TERM_CRITERIA_COUNT, 30, 0.01))
    plain = len(box) < 12                              # у маски не было своих углов
    points: list = []
    lost, misses, gaps, found_again = None, 0, 0, 0
    prev = ref_pts = cur_pts = quad0 = first_gray = None
    first_count = 0
    model = np.eye(3)
    angles: list = []
    fw = fh = 1
    vit = vit_ref = None                               # нейросеть ведёт объект, пока точки потеряны («объект»)
    used_vit = False
    searching = False                                  # точки потеряны: на каждом кадре ищем объект заново
    finder = None
    good_rgb = good_quad = None                        # последний кадр, где объект точно был, и его место

    def progress(ms: int, text: str) -> None:
        done = (src_to - ms) if backward else (ms - src_from)
        report((40 if backward else 0) + done * (60 if backward else 100) // span, text)

    def emit(ms: int, quad: np.ndarray) -> None:
        corners = [(float(np.clip(x, -fw, 2 * fw)) / fw, float(np.clip(y, -fh, 2 * fh)) / fh) for x, y in quad]
        points.append((ms, box_from_corners(corners)))

    for ms, rgb in source:
        g8 = cv2.cvtColor(rgb, cv2.COLOR_RGB2GRAY)
        if quad0 is None:                              # первый кадр: здесь маска стоит там, где её поставили
            fh, fw = g8.shape
            quad0 = np.array([(x * fw, y * fh) for x, y in corners_of(box)], dtype=np.float32)
            finder = _Finder(g8, quad0, mode)
            first_gray = g8
            vit_ref = _middle(g8, quad0)               # середина объекта, как он выглядит на первом кадре
            ref_pts = _features(g8, quad0)
            good_rgb, good_quad = rgb, quad0.copy()
            points.append((ms, list(box)))
            if len(ref_pts) < MIN_POINTS:              # не за что зацепиться: ведёт нейросеть, а без неё — поиск по сходству
                vit = _vit_start(rgb, quad0) if mode != "plane" else None
                used_vit = vit is not None
                if vit is None:
                    return track_ncc(report, path, src_from, src_to, box, backward)
                continue
            cur_pts, first_count, prev = ref_pts.copy(), len(ref_pts), g8
            continue
        if searching or vit is not None:
            again = finder.find(g8, good_quad) if finder is not None else None
            if again is not None:                      # объект снова виден — дальше снова по точкам
                model = again
                quad = cv2.perspectiveTransform(quad0.reshape(-1, 1, 2), model).reshape(-1, 2)
                emit(ms, quad)
                good_rgb, good_quad = rgb, quad.astype(np.float32)
                cur_pts = _features(g8, good_quad)
                ref_pts = cv2.perspectiveTransform(cur_pts.reshape(-1, 1, 2), np.linalg.inv(model)).reshape(-1, 2) \
                    if len(cur_pts) else cur_pts
                if len(cur_pts):
                    like = _agree(first_gray, ref_pts, g8, cur_pts)
                    cur_pts, ref_pts = cur_pts[like], ref_pts[like].astype(np.float32)
                prev, misses, vit, searching = g8, 0, None, False
                found_again += 1
                if mode != "plane":
                    angles.append(math.degrees(math.atan2(model[1, 0], model[0, 0])))
                progress(ms, "Слежение за объектом… нашёлся снова")
                continue
            if vit is not None:
                centre = _vit_step(vit, rgb)
                if centre is None:
                    gaps += 1
                    continue
                shift = np.array(centre, dtype=np.float32) - good_quad.mean(axis=0)
                quad = good_quad + shift
                if not _same_middle(vit_ref, g8, quad.mean(axis=0)):
                    # нейросеть легко «перепрыгивает» на то, что заслонило объект, и едет с ним. Место, где середина
                    # рамки не похожа на объект, ключом не становится — там маска пройдёт плавно до места, где он
                    # снова виден
                    gaps += 1
                    progress(ms, "Объект не виден — ищу дальше…")
                    continue
                emit(ms, quad)
                progress(ms, "Слежение за объектом… (нейросеть)")
                continue
            gaps += 1                                  # объекта не видно: ключа нет, ищем дальше
            progress(ms, "Объект не виден — ищу дальше…")
            continue
        found = None
        if len(cur_pts) >= 4:
            nxt, st, _err = cv2.calcOpticalFlowPyrLK(prev, g8, cur_pts.reshape(-1, 1, 2), None, **lk)
            back, st2, _err2 = cv2.calcOpticalFlowPyrLK(g8, prev, nxt, None, **lk)
            fb = np.linalg.norm(back.reshape(-1, 2) - cur_pts, axis=1)
            good = (st.ravel() == 1) & (st2.ravel() == 1) & (fb < 1.0)
            ref_ok, cur_ok = ref_pts[good], nxt.reshape(-1, 2)[good]
        else:
            ref_ok, cur_ok = ref_pts, cur_pts
        prev = g8
        if len(cur_ok) >= MIN_POINTS:
            if mode == "plane":
                h, inl = cv2.findHomography(ref_ok, cur_ok, cv2.RANSAC, 2.5)
                if h is not None:
                    found = (h, inl)
            else:
                m, inl = cv2.estimateAffinePartial2D(ref_ok, cur_ok, method=cv2.RANSAC, ransacReprojThreshold=2.5)
                if m is not None:
                    found = (np.vstack([m, [0, 0, 1]]), inl)
        inliers = int(found[1].sum()) if found is not None else 0
        quad = None
        if found is not None and inliers >= max(MIN_POINTS - 2, first_count * 0.12):
            quad = cv2.perspectiveTransform(quad0.reshape(-1, 1, 2), found[0]).reshape(-1, 2)
            if not _sane(quad, good_quad):             # маска вывернулась или скакнула — этому кадру не верим
                quad = None
            elif mode == "plane":
                # плоскость по точкам, сбившимся в один угол (остальное заслонили или оно ушло за край), считается
                # неверно: дальние углы маски улетают. Такому кадру не верим — маска пройдёт его плавно
                hull = cv2.convexHull(cur_ok[found[1].ravel().astype(bool)].reshape(-1, 1, 2).astype(np.float32))
                if abs(cv2.contourArea(hull)) < 0.2 * abs(cv2.contourArea(quad.astype(np.float32))):
                    quad = None
        if quad is None:
            misses += 1
            cur_pts, ref_pts = cur_ok, ref_ok
            if misses >= LOST_FRAMES or len(cur_pts) < 4:
                vit = _vit_start(good_rgb, good_quad) if mode != "plane" else None
                used_vit = used_vit or vit is not None
                searching = vit is None
                if searching and (finder is None or not finder.ok):
                    lost = points[-1][0]               # узнавать заново не по чему — останавливаемся, как раньше
                    break
            continue                                    # кадр пропускаем: между соседними ключами маска пройдёт плавно
        misses = 0
        model, mask_in = found[0], found[1].ravel().astype(bool)
        ref_pts, cur_pts = ref_ok[mask_in], cur_ok[mask_in]
        if mode != "plane":
            angles.append(math.degrees(math.atan2(model[1, 0], model[0, 0])))
        emit(ms, quad)
        good_rgb, good_quad = rgb, quad.astype(np.float32)
        if len(cur_pts) < first_count * 0.5:           # точек осталось мало — добавляем новые внутри маски
            fresh = _features(g8, quad.astype(np.float32), want=max(20, first_count - len(cur_pts)))
            if len(fresh) and len(cur_pts):
                fresh = fresh[np.min(np.linalg.norm(fresh[:, None] - cur_pts[None], axis=2), axis=1) > 4]
            if len(fresh):                             # все новые точки совпали со старыми — добавлять нечего
                back_ref = cv2.perspectiveTransform(fresh.reshape(-1, 1, 2), np.linalg.inv(model)).reshape(-1, 2)
                like = _agree(first_gray, back_ref, g8, fresh)      # только те, что и правда лежат на объекте
                if like.any():
                    ref_pts = np.vstack([ref_pts, back_ref[like].astype(np.float32)])
                    cur_pts = np.vstack([cur_pts, fresh[like]])
        progress(ms, f"Слежение за объектом… точек: {len(cur_pts)}")
    # маска без своих углов и объект не поворачивался — оставляем обычную рамку (меньше данных, проще править)
    if plain and mode != "plane" and (not angles or max(abs(a) for a in angles) < 0.6):
        points = [(ms, _plain(b)) for ms, b in points]
    if lost is None and points and (searching or vit is not None):
        tail = points[-1][0]                           # до конца отрезка объект так и не нашёлся — там и остановились
        if (src_to - tail if not backward else tail - src_from) > 300:
            lost = tail
    report(100, "Готово")
    method = "плоскость" if mode == "plane" else "объект + нейросеть" if used_vit else "объект"
    return {"points": sorted(points, key=lambda p: p[0]), "lost": lost, "gaps": gaps, "found_again": found_again,
            "method": method}


def _vit_start(rgb, quad):
    """Нейросеть VitTrack, запущенная с места объекта на кадре rgb; None — модели нет или OpenCV её не знает."""
    import cv2
    from .models import VIT
    if rgb is None or quad is None or not VIT.ready or not hasattr(cv2, "TrackerVit_create"):
        return None
    try:
        params = cv2.TrackerVit_Params()
        params.net = VIT.path()
        tracker = cv2.TrackerVit_create(params)
        x0, y0 = quad.min(axis=0)
        x1, y1 = quad.max(axis=0)
        tracker.init(np.ascontiguousarray(rgb[..., ::-1]), (int(x0), int(y0), max(4, int(x1 - x0)), max(4, int(y1 - y0))))
        return tracker
    except Exception:  # noqa: BLE001 — нейросеть не завелась: слежение остановится, как раньше
        return None


def _vit_step(tracker, rgb):
    """Где объект на этом кадре: центр в пикселях или None — не нашла."""
    try:
        ok, (x, y, w, h) = tracker.update(np.ascontiguousarray(rgb[..., ::-1]))
    except Exception:  # noqa: BLE001
        return None
    if not ok or w <= 0 or h <= 0:
        return None
    return (x + w / 2, y + h / 2)


def _plain(box: list) -> list:
    return list(box[:4])


SHAPE_WIDTH = 1024            # ширина кадра для нейросети SAM (она всё равно смотрит на картинку 1024×1024)


def track_shape(report: Reporter, path: str, src_from: int, src_to: int, box: list, backward: bool = False) -> dict:
    """Маска по форме объекта: на каждом кадре нейросеть SAM находит контур объекта в рамке, а куда рамка сдвинется
    к следующему кадру, подсказывают точки (как в слежении «объект»). Ключ — на каждом кадре.

    Возвращает {"points": [(мс исходника, рамка с контуром)], "lost": мс | None, "method": "форма", "device": …}."""
    import cv2
    from .sam import Sam, outline
    report(0, "Запуск нейросети…")
    sam = Sam()
    try:
        span = max(1, src_to - src_from)
        lk = dict(winSize=(21, 21), maxLevel=4, criteria=(cv2.TERM_CRITERIA_EPS | cv2.TERM_CRITERIA_COUNT, 30, 0.01))
        points, lost, misses = [], None, 0
        prev = prev_pts = poly = None
        fw = fh = 1
        for ms, rgb in _source(path, src_from, src_to, backward, report, SHAPE_WIDTH, "rgb24"):
            gray = cv2.cvtColor(rgb, cv2.COLOR_RGB2GRAY)
            fh, fw = gray.shape
            if poly is None:                                   # первый кадр: рамку задал человек
                q = np.array([(x * fw, y * fh) for x, y in corners_of(box)])
                prompt = (q[:, 0].min(), q[:, 1].min(), q[:, 0].max(), q[:, 1].max())
            else:                                              # дальше: куда сдвинулись точки, туда и рамка
                guess = poly
                if prev_pts is not None and len(prev_pts) >= 4:
                    nxt, st, _e = cv2.calcOpticalFlowPyrLK(prev, gray, prev_pts.reshape(-1, 1, 2), None, **lk)
                    ok = st.ravel() == 1
                    if ok.sum() >= 4:
                        m, _inl = cv2.estimateAffinePartial2D(prev_pts[ok], nxt.reshape(-1, 2)[ok], method=cv2.RANSAC,
                                                              ransacReprojThreshold=3.0)
                        if m is not None:
                            guess = poly @ m[:, :2].T + m[:, 2]
                pad = 0.06 * max(np.ptp(guess[:, 0]), np.ptp(guess[:, 1]), 8)
                prompt = (guess[:, 0].min() - pad, guess[:, 1].min() - pad, guess[:, 0].max() + pad, guess[:, 1].max() + pad)
            prompt = (max(0.0, prompt[0]), max(0.0, prompt[1]), min(fw - 1.0, prompt[2]), min(fh - 1.0, prompt[3]))
            mask, score = sam.segment(rgb, prompt)
            found = outline(mask, fw, fh) if score > 0 else None
            if found is None:
                misses += 1
                if misses >= LOST_FRAMES or poly is None:
                    lost = points[-1][0] if points else ms
                    break
                prev = gray
                continue
            misses = 0
            poly = found
            x0, y0 = poly[:, 0].min(), poly[:, 1].min()
            w, h = max(np.ptp(poly[:, 0]), 1.0), max(np.ptp(poly[:, 1]), 1.0)
            rel = [round(float(v), 4) for x, y in poly for v in ((x - x0) / w, (y - y0) / h)]
            points.append((ms, [(x0 + w / 2) / fw, (y0 + h / 2) / fh, w / fw, h / fh] + [0.0, 0.0, 1.0, 0.0, 1.0, 1.0, 0.0, 1.0] + rel))
            region = np.zeros_like(gray)
            cv2.fillPoly(region, [np.round(poly).astype(np.int32)], 255)
            found_pts = cv2.goodFeaturesToTrack(gray, maxCorners=120, qualityLevel=0.01, minDistance=4, mask=region, blockSize=5)
            prev_pts = None if found_pts is None else found_pts.reshape(-1, 2).astype(np.float32)
            prev = gray
            done = (src_to - ms) if backward else (ms - src_from)
            report((40 if backward else 0) + done * (60 if backward else 100) // span,
                   f"Форма объекта · кадр {len(points)} · {sam.device}")
        report(100, "Готово")
        return {"points": sorted(points, key=lambda p: p[0]), "lost": lost, "method": "форма", "device": sam.device}
    finally:
        sam.close()
