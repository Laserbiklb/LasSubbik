"""Сетка деформации («Деформация» как в Photoshop) с добавленными линиями.

Лист задаёт сетка управляющих точек. Ровная сетка — 4×4 (один кусок поверхности Безье). Alt+щелчок по листу
делит его новой строкой и столбцом через это место: кусок, в который попал щелчок, разрезается ровно там
(алгоритм де Кастельжо), поэтому форма листа при разрезе не меняется, а точек становится больше — ими гнут
мельче. Правый щелчок по точке на добавленной линии убирает эту линию.

Хранение (в стиле текста, у водяного знака и у маски — одинаково):
  * None или пусто — лист ровный;
  * 32 числа — одна сетка 4×4: сдвиги 16 точек от ровного положения в долях листа (так было всегда);
  * [-1, nu, nv, u0…u_nu, v0…v_nv, сдвиги] — сетка из nu×nv кусков: границы кусков по ширине (us) и высоте (vs)
    в долях листа, затем сдвиги (3·nv+1)×(3·nu+1) точек от ровного положения, по строкам.
Сдвиги, а не сами места, — чтобы «есть ли изгиб» по-прежнему значило «есть ли ненулевой сдвиг», а ключи
плавно переходили друг в друга по каждому числу (у всех ключей одна и та же сетка: разрез идёт во все ключи).
"""
from __future__ import annotations

import numpy as np

MAX_PIECES = 8            # не больше стольких кусков по каждой стороне: точек и так становится много
MIN_GAP = 0.04            # новая линия не ближе этого к уже существующей (в долях листа)


def parse(mesh) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """(границы по ширине, границы по высоте, сдвиги точек — массив (строк, столбцов, 2))."""
    data = [float(v) for v in (mesh or [])]
    if data and data[0] == -1 and len(data) >= 3:
        nu, nv = int(data[1]), int(data[2])
        us = np.asarray(data[3:4 + nu], dtype=np.float64)
        vs = np.asarray(data[4 + nu:5 + nu + nv], dtype=np.float64)
        rows, cols = 3 * nv + 1, 3 * nu + 1
        off = np.asarray((data[5 + nu + nv:] + [0.0] * (rows * cols * 2))[:rows * cols * 2], dtype=np.float64)
        return us, vs, off.reshape(rows, cols, 2)
    off = np.asarray((data + [0.0] * 32)[:32], dtype=np.float64).reshape(4, 4, 2)
    return np.array([0.0, 1.0]), np.array([0.0, 1.0]), off


def dump(us: np.ndarray, vs: np.ndarray, off: np.ndarray) -> list:
    """Обратно в список для проекта: одна сетка 4×4 — прежние 32 числа."""
    values = [round(float(v), 5) for v in off.reshape(-1)]
    if len(us) == 2 and len(vs) == 2:
        return values
    return [-1, len(us) - 1, len(vs) - 1] + [round(float(v), 6) for v in us] + [round(float(v), 6) for v in vs] + values


def offsets(mesh) -> list[float]:
    """Только сдвиги точек (без заголовка) — по ним видно, гнётся ли лист и не записан ли он в старых единицах."""
    data = list(mesh or [])
    if data and data[0] == -1 and len(data) >= 3:
        nu, nv = int(data[1]), int(data[2])
        return [float(v) for v in data[5 + nu + nv:]]
    return [float(v) for v in data]


def bent(mesh) -> bool:
    return any(abs(v) > 1e-9 for v in offsets(mesh))


def is_split(mesh) -> bool:
    data = list(mesh or [])
    return bool(data) and data[0] == -1


def _axis(knots: np.ndarray) -> np.ndarray:
    """Ровные места точек вдоль одной стороны: на каждом куске — по третям."""
    out = []
    for a, b in zip(knots[:-1], knots[1:]):
        out += [a, a + (b - a) / 3, a + 2 * (b - a) / 3]
    out.append(knots[-1])
    return np.asarray(out, dtype=np.float64)


def flat(us: np.ndarray, vs: np.ndarray) -> np.ndarray:
    """Ровная сетка: места точек (строк, столбцов, 2) в долях листа."""
    xs, ys = _axis(us), _axis(vs)
    return np.stack(np.meshgrid(xs, ys), axis=-1)


def net(mesh) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """(us, vs, места точек в долях листа)."""
    us, vs, off = parse(mesh)
    return us, vs, flat(us, vs) + off


def dims(mesh) -> tuple[int, int]:
    us, vs, _off = parse(mesh)
    return 3 * (len(vs) - 1) + 1, 3 * (len(us) - 1) + 1


def _bern(t: np.ndarray) -> np.ndarray:
    s = 1 - t
    return np.stack([s ** 3, 3 * s * s * t, 3 * s * t * t, t ** 3], axis=-1)


def _locate(knots: np.ndarray, t: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """Номер куска и место внутри него (0…1) для долей листа t."""
    t = np.clip(np.asarray(t, dtype=np.float64), 0.0, 1.0)
    piece = np.clip(np.searchsorted(knots, t, side="right") - 1, 0, len(knots) - 2)
    a, b = knots[piece], knots[piece + 1]
    return piece, (t - a) / np.maximum(b - a, 1e-12)


def evaluate(points: np.ndarray, us: np.ndarray, vs: np.ndarray, u, v) -> np.ndarray:
    """Куда лист переносит точки (u, v) — пары одинаковой длины; points — места точек сетки (в любых единицах)."""
    pu, tu = _locate(us, u)
    pv, tv = _locate(vs, v)
    bu, bv = _bern(tu), _bern(tv)
    rows = 3 * pv[:, None] + np.arange(4)[None, :]          # (n, 4)
    cols = 3 * pu[:, None] + np.arange(4)[None, :]
    ctrl = points[rows[:, :, None], cols[:, None, :]]         # (n, 4, 4, 2)
    return np.einsum("ni,nj,nijk->nk", bv, bu, ctrl)


def evaluate_grid(points: np.ndarray, us: np.ndarray, vs: np.ndarray, u, v) -> np.ndarray:
    """То же для сетки: все u (по ширине) × все v (по высоте) → массив (len(v), len(u), 2)."""
    pu, tu = _locate(us, u)
    pv, tv = _locate(vs, v)
    bu, bv = _bern(tu), _bern(tv)                             # (W, 4), (H, 4)
    rows = 3 * pv[:, None] + np.arange(4)[None, :]            # (H, 4)
    cols = 3 * pu[:, None] + np.arange(4)[None, :]            # (W, 4)
    ctrl = points[rows[:, :, None, None], cols[None, None, :, :]]       # (H, 4, W, 4, 2)
    return np.einsum("yi,xj,yixjk->yxk", bv, bu, ctrl)


def weights(us: np.ndarray, vs: np.ndarray, u: float, v: float) -> tuple[int, int, np.ndarray]:
    """Какие 16 точек и насколько влияют на место (u, v): (первая строка, первый столбец, веса 4×4)."""
    pu, tu = _locate(us, [u])
    pv, tv = _locate(vs, [v])
    return int(3 * pv[0]), int(3 * pu[0]), np.outer(_bern(tv)[0], _bern(tu)[0])


def _split_axis(knots: np.ndarray, pts: np.ndarray, t: float, axis: int):
    """Разрезает сетку точек pts вдоль оси axis (1 — по ширине, 0 — по высоте) в месте t: форма та же."""
    piece = int(np.clip(np.searchsorted(knots, t, side="right") - 1, 0, len(knots) - 2))
    a, b = knots[piece], knots[piece + 1]
    if t - a < MIN_GAP or b - t < MIN_GAP or len(knots) - 1 >= MAX_PIECES:
        return knots, pts, False
    s = (t - a) / (b - a)
    moved = np.moveaxis(pts, axis, 0)                        # нужная ось — первой
    p0, p1, p2, p3 = (moved[3 * piece + k] for k in range(4))
    q0, q1, q2 = p0 + (p1 - p0) * s, p1 + (p2 - p1) * s, p2 + (p3 - p2) * s       # де Кастельжо
    r0, r1 = q0 + (q1 - q0) * s, q1 + (q2 - q1) * s
    m = r0 + (r1 - r0) * s
    middle = np.stack([p0, q0, r0, m, r1, q2, p3])
    out = np.concatenate([moved[:3 * piece], middle, moved[3 * piece + 4:]], axis=0)
    return np.insert(knots, piece + 1, t), np.moveaxis(out, 0, axis), True


def split(mesh, u: float | None, v: float | None) -> list | None:
    """Новые линии сетки через место (u, v) листа: столбец через u и строка через v (None — не добавлять).
    Форма листа не меняется. None — добавлять некуда (слишком близко к имеющимся линиям или линий уже много)."""
    us, vs, pts = net(mesh)
    changed = False
    if u is not None:
        us, pts, done = _split_axis(us, pts, float(u), 1)
        changed |= done
    if v is not None:
        vs, pts, done = _split_axis(vs, pts, float(v), 0)
        changed |= done
    if not changed:
        return None
    return dump(us, vs, pts - flat(us, vs))


def removable(mesh, row: int, col: int) -> bool:
    """Лежит ли точка на добавленной линии — такую линию можно убрать."""
    us, vs, _off = parse(mesh)
    rows, cols = 3 * (len(vs) - 1) + 1, 3 * (len(us) - 1) + 1
    return (row % 3 == 0 and 0 < row < rows - 1) or (col % 3 == 0 and 0 < col < cols - 1)


def remove(mesh, row: int, col: int) -> list | None:
    """Убирает добавленные линии, на которых лежит точка (row, col): соседние куски снова становятся одним.
    Крайние точки нового куска и их ручки остаются на местах — форма меняется только внутри."""
    us, vs, pts = net(mesh)
    changed = False
    if col % 3 == 0 and 0 < col < pts.shape[1] - 1:
        keep = [i for i in range(pts.shape[1]) if i not in (col - 1, col, col + 1)]
        pts, us = pts[:, keep], np.delete(us, col // 3)
        changed = True
    if row % 3 == 0 and 0 < row < pts.shape[0] - 1:
        keep = [i for i in range(pts.shape[0]) if i not in (row - 1, row, row + 1)]
        pts, vs = pts[keep], np.delete(vs, row // 3)
        changed = True
    if not changed:
        return None
    return dump(us, vs, pts - flat(us, vs))


def moved_with(mesh, index: int) -> list[int]:
    """Какие точки идут вместе с точкой index, когда её тянут: узел сетки (на пересечении линий) — вместе со
    своими ручками, как в Photoshop; ручка — одна."""
    rows, cols = dims(mesh)
    r, c = divmod(index, cols)
    if r % 3 or c % 3:
        return [index]
    out = []
    for dr in (-1, 0, 1):
        for dc in (-1, 0, 1):
            rr, cc = r + dr, c + dc
            if 0 <= rr < rows and 0 <= cc < cols:
                out.append(rr * cols + cc)
    return out


def with_offsets(mesh, off: np.ndarray) -> list:
    us, vs, _old = parse(mesh)
    return dump(us, vs, off)
