"""Быстрый рендер через FFmpeg: видео распаковывается, получает субтитры и сжимается, не заходя в Python.

Что делает программа сама:
  • рисует каждую реплику один раз в картинку PNG (тем же кодом, что и окно просмотра);
  • сводит звук всех дорожек в один файл WAV.
Дальше FFmpeg накладывает картинки на видео и кодирует. Три способа, от быстрого к надёжному:
  A. всё на видеокарте (распаковка, наложение, сжатие) — когда таймлайн это одно видео без склеек;
  B. распаковка и сжатие видеокартой, наложение процессором — для склеек, разных размеров, смены FPS;
  C. всё процессором.
Если способ не запустился, пробуется следующий. Если не вышел ни один, рендер делает запасной
(медленный, но независимый) код из render.py.
"""
from __future__ import annotations

import math
import os
import shutil
import subprocess
import tempfile
import time
import wave
import zipfile

from PySide6.QtGui import QImage, QPainter

from . import hardware
from .audio import RATE, AudioCache, mix, ms_to_samples
from .models import _fetch
from .paths import APP_DIR, TOOLS_DIR
from .project import FrameGrid, Project
from .subtitles import draw_subtitle, filled_box

FFMPEG_URLS = ["https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl.zip"]
FFMPEG_SIZE = 206 * 2**20
FFMPEG_DIR = os.path.join(TOOLS_DIR, "ffmpeg")
class MissingSource(RuntimeError):
    """Исходного видео нет на диске (перенесли, удалили, проект с другого компьютера)."""


_FAILED: dict[str, int] = {}      # способы рендера, которые на этом компьютере не срабатывают: сколько раз подряд
CUVID = {"h264": "h264_cuvid", "hevc": "hevc_cuvid", "av1": "av1_cuvid", "vp9": "vp9_cuvid", "vp8": "vp8_cuvid", "mpeg4": "mpeg4_cuvid"}
RENDER_LOG = os.path.join(APP_DIR, "lassubbik-render.log")


_FOUND_FFMPEG: list = []         # [путь, когда искали] — найденный FFmpeg (или None и время последнего поиска)


def find_ffmpeg() -> str | None:
    """Где FFmpeg: своя копия в папке программы, иначе — из PATH Windows. Поиск по PATH проверяет каждую папку
    из длинного списка (у кого-то это сетевые диски) — до секунды и дольше, а спрашивают его после каждой
    правки. Поэтому найденное запоминается; если FFmpeg не нашёлся, ищем снова не чаще раза в полминуты."""
    local = os.path.join(FFMPEG_DIR, "ffmpeg.exe" if os.name == "nt" else "ffmpeg")
    if _FOUND_FFMPEG:
        path, when = _FOUND_FFMPEG
        if path is not None and os.path.exists(path):      # одна проверка файла — быстро
            return path
        if path is None and time.monotonic() - when < 30 and not os.path.exists(local):
            return None
    if os.path.exists(local):
        found = local
    else:
        found = shutil.which("ffmpeg")
    _FOUND_FFMPEG[:] = [found, time.monotonic()]
    return found


def download_ffmpeg(report) -> bool:
    """Фоновая задача: скачивает FFmpeg и достаёт из архива один файл ffmpeg.exe."""
    os.makedirs(FFMPEG_DIR, exist_ok=True)
    archive = os.path.join(FFMPEG_DIR, "ffmpeg.zip")
    done = 0

    def progress(n: int, resumed: bool = False) -> None:
        nonlocal done
        done += n
        report(min(97, int(done / FFMPEG_SIZE * 100)), f"FFmpeg · {max(0, done) // 2**20} из {FFMPEG_SIZE // 2**20} МБ")

    _fetch(FFMPEG_URLS, archive, progress, report.check)
    report(98, "Распаковываю")
    with zipfile.ZipFile(archive) as z:
        name = next((n for n in z.namelist() if n.endswith("/bin/ffmpeg.exe") or n == "ffmpeg.exe"), None)
        if not name:
            raise RuntimeError("В архиве FFmpeg нет файла ffmpeg.exe.")
        with z.open(name) as src, open(os.path.join(FFMPEG_DIR, "ffmpeg.exe.tmp"), "wb") as dst:
            shutil.copyfileobj(src, dst, 1 << 20)
    os.replace(os.path.join(FFMPEG_DIR, "ffmpeg.exe.tmp"), os.path.join(FFMPEG_DIR, "ffmpeg.exe"))
    os.remove(archive)
    report(100, "Готово")
    return True


# ---------- подготовка: отрезки видео, картинки субтитров, звук ----------
def video_segments(project: Project, duration: int) -> list[tuple[object, int, int]]:
    """Делит таймлайн на отрезки, где видно одно и то же: (клип или None для чёрного, начало, конец)."""
    points = {0, duration}
    for clip in project.video_clips:
        points.update(p for p in (clip.start, clip.end) if 0 < p < duration)
    cuts = sorted(points)
    out: list[list] = []
    for a, b in zip(cuts, cuts[1:]):
        clip = project.top_clip_at(a)
        prev = out[-1][0] if out else None
        if out and prev is clip:
            out[-1][2] = b
        elif (out and clip is not None and prev is not None and clip.path == prev.path
              and abs((clip.src_in - clip.start) - (prev.src_in - prev.start)) <= 1):
            # видео разрезано, но куски стоят подряд и идут без пропуска: для рендера это один отрезок,
            # а не склейка — иначе простой ролик уходил бы на медленный путь
            out[-1][2] = b
        else:
            out.append([clip, a, b])
    return [tuple(seg) for seg in out]


def _grid(project: Project, fps: float = 0.0) -> FrameGrid:
    return FrameGrid(fps or project.fps, getattr(project, "time_shift", 0))


def _on_grid(points, grid: FrameGrid, duration: int) -> list[int]:
    """Моменты смены картинки, перенесённые на кадры — как их показывает окно просмотра."""
    snapped = {grid.snap(p) for p in points}
    return sorted({0, duration} | {p for p in snapped if 0 < p < duration})


# Картинки в списке читаются демуксером изображений, у которого время по умолчанию идёт шагами 1/25 с:
# при 60 кадр/с смена субтитра или маски уезжала на кадр. С этой строкой время — в миллисекундах.
_PRECISE = "option framerate 1000\n"
# Качество 100 у PNG в Qt — это «без сжатия»: картинка надписи 4K весила 17 МБ, маски — гигабайты в кэше.
# 80 — лёгкое сжатие: файл в сотни раз меньше, а сохраняется даже быстрее. Картинка та же, PNG сжимает без потерь.
PNG_QUALITY = 80
# Размытая заплатка маски получается из того же кадра и несёт ровно его время. Наложение (overlay) при равном времени
# берёт ПРЕДЫДУЩУЮ заплатку — размытие опаздывало на кадр. Сдвигаем заплатку на микросекунду раньше кадра.
EARLIER = "settb=1/1000000,setpts=PTS-1"


def _seconds(grid: FrameGrid, a: int, b: int) -> str:
    """Длительность картинки в списке для FFmpeg: от середины между кадрами до середины между кадрами.
    Считается от сетки кадров, а не складывается из округлённых кусков — ошибка не копится."""
    return f"{max(0.0, grid.switch(grid.frame(b)) - grid.switch(grid.frame(a))):.6f}"


def _every_frame(points: set[int], a: int, b: int, fps: float, duration: int) -> None:
    step = 1000.0 / max(1.0, fps)
    k = math.ceil(max(0, a) / step)
    while k * step <= b:
        if 0 < k * step < duration:
            points.add(int(math.ceil(k * step - 1e-6)))
        k += 1


def _attached_points(project, owner_attach, a: int, b: int, fps: float, duration: int, points: set[int]) -> None:
    """Объект прицеплен к трекеру: пока трекер едет, картинка меняется каждый кадр."""
    if not owner_attach:
        return
    found = project.find(owner_attach.get("to", ""))
    if found and len(found[1].keys) > 1:
        _every_frame(points, max(a, found[1].start + found[1].keys[0]["t"]),
                     min(b, found[1].start + found[1].keys[-1]["t"]), fps, duration)


def _mask_points(masks, fps: float, duration: int, project=None) -> set[int]:
    """Моменты, когда картинка масок меняется: начало, конец и каждый кадр, пока маска едет между ключами."""
    points: set[int] = set()
    step = 1000.0 / max(1.0, fps)
    for mask in masks:
        points.update(p for p in (mask.start, mask.end) if 0 < p < duration)
        if len(mask.keys) > 1:
            a, b = mask.start + mask.keys[0]["t"], min(mask.end, mask.start + mask.keys[-1]["t"])
            k = math.ceil(max(a, mask.start) / step)
            while k * step <= b:
                if 0 < k * step < duration:
                    points.add(int(round(k * step)))
                k += 1
        if project is not None:
            _attached_points(project, mask.attach, mask.start, mask.end, fps, duration, points)
    return points


def build_mask_layers(report, project: Project, duration: int, width: int, height: int, folder: str, lead_ms: float = 0.0,
                      fps: float = 0.0) -> list[dict]:
    """Маски размытия для FFmpeg: на каждую силу размытия — область кадра и поток чёрно-белых картинок-«дырок».

    Возвращает [{"list": файл списка, "x", "y", "w", "h": область, "radius": радиус размытия в пикселях}].
    """
    import numpy as np
    from .masks import REF_HEIGHT, _placement, blur_groups, group_alpha

    layers = []
    grid = _grid(project, fps)
    scale = height / REF_HEIGHT
    for g, (strength, masks) in enumerate(sorted(blur_groups(project.visible_masks).items())):
        radius = max(1, int(round(strength * scale)))
        cuts = _on_grid(_mask_points(masks, fps or project.fps, duration, project), grid, duration)
        states = []
        for a, b in zip(cuts, cuts[1:]):
            now = [(m, project.mask_box(m, a)) for m in masks if m.start <= a < m.end]
            states.append((a, b, now))
        boxes = [_placement(box, width, height, even=False)[4:] for _a, _b, now in states for _m, box in now]
        boxes = [b for b in boxes if b[2] > b[0] and b[3] > b[1]]
        if not boxes:
            continue
        pad = radius * 2                                    # размытию нужно видеть соседние пиксели
        x0 = max(0, min(b[0] for b in boxes) - pad) & ~1
        y0 = max(0, min(b[1] for b in boxes) - pad) & ~1
        x1 = min(width - width % 2, (max(b[2] for b in boxes) + pad + 1) & ~1)
        y1 = min(height - height % 2, (max(b[3] for b in boxes) + pad + 1) & ~1)
        w, h = x1 - x0, y1 - y0
        files: dict[tuple, str] = {}
        merged: list[list] = []
        for n, (a, b, now) in enumerate(states):
            if n % 20 == 0:
                report(int(n / len(states) * 100), f"Готовлю маски · {n + 1} из {len(states)}")
            key = tuple((m.id, tuple(round(v, 5) for v in box)) for m, box in now)
            if key not in files:
                alpha = group_alpha(now, width, height, (x0, y0, x1, y1)) if now else np.zeros((h, w), dtype=np.uint8)
                files[key] = os.path.join(folder, f"mask_{g}_{len(files):05d}.png")
                QImage(alpha.data, w, h, w, QImage.Format.Format_Grayscale8).save(files[key], "PNG", PNG_QUALITY)
            if merged and merged[-1][2] == key:
                merged[-1][1] = b
            else:
                merged.append([a, b, key])
        listing = os.path.join(folder, f"masks_{g}.txt")
        with open(listing, "w", encoding="utf-8") as f:
            f.write("ffconcat version 1.0\n")
            if lead_ms > 0:                                 # кадр обложки маски не трогают
                if () not in files:
                    files[()] = os.path.join(folder, f"mask_{g}_empty.png")
                    QImage(np.zeros((h, w), dtype=np.uint8).data, w, h, w, QImage.Format.Format_Grayscale8).save(files[()], "PNG", PNG_QUALITY)
                f.write(f"file '{_quote(files[()])}'\n{_PRECISE}duration {lead_ms / 1000.0:.6f}\n")
            for a, b, key in merged:
                f.write(f"file '{_quote(files[key])}'\n{_PRECISE}duration {_seconds(grid, a, b)}\n")
            f.write(f"file '{_quote(files[merged[-1][2]])}'\n{_PRECISE}")
        layers.append({"list": listing, "x": x0, "y": y0, "w": w, "h": h, "radius": radius})
    return layers


def build_smart_layer(report, project: Project, duration: int, width: int, height: int, fps: float, folder: str,
                      lead_ms: float = 0.0, background: bool = False) -> dict | None:
    """Умная заливка для быстрого рендера: нейросеть обрабатывает только кадры под масками, результат — видео-заплатка
    с прозрачностью, которое FFmpeg накладывает на ролик так же, как субтитры.

    Возвращает {"path", "x", "y", "frames", "note"} или None, если таких масок нет.
    """
    from fractions import Fraction

    import av
    import numpy as np

    from . import gpu_runtime
    from .inpaint import Inpainter, apply_smart_yuv
    from .masks import _placement, group_alpha
    from .models import LAMA
    from .render import _planes, compose_frame

    smart = [m for m in project.visible_masks if m.fill == "smart"]
    if not smart or not LAMA.ready:
        return None
    frame_ms = 1000.0 / fps
    total = max(1, int(math.ceil(duration / frame_ms)))
    grid = _grid(project, fps)
    jobs = []                                  # (номер кадра, время, маски в этот момент)
    for i in range(total):
        t = grid.time(i)                       # то же время кадра, что в окне просмотра
        now = [(m, project.mask_box(m, t)) for m in project.masks_at(t) if m.fill == "smart"]
        if now:
            jobs.append((i, t, now))
    boxes = [_placement(box, width, height, even=True)[4:] for _i, _t, now in jobs for _m, box in now]
    boxes = [b for b in boxes if b[2] - b[0] >= 2 and b[3] - b[1] >= 2]
    if not boxes:
        return None
    x0, y0 = min(b[0] for b in boxes) & ~1, min(b[1] for b in boxes) & ~1
    x1, y1 = (max(b[2] for b in boxes) + 1) & ~1, (max(b[3] for b in boxes) + 1) & ~1
    x1, y1 = min(x1, width - width % 2), min(y1, height - height % 2)
    w, h = x1 - x0, y1 - y0
    hd = height >= 720
    path = os.path.join(folder, "smart.nut")
    started = time.time()
    import queue
    import threading

    def stamp(index: int) -> int:               # чуть раньше своего кадра: так заплатка точно попадёт на него, а не на следующий
        return max(0, int(index * frame_ms + lead_ms - frame_ms * 0.3))

    # Если есть видеокарта, кадры делим на две половины и считаем одновременно: пока видеокарта занята одной,
    # другая идёт процессором (если он не намного медленнее — это решают замеры) или ждёт видеокарту, зато
    # чтение кадров и подготовка не простаивают. Без видеокарты процессор и так занят целиком.
    parts = 2 if gpu_runtime.ready() and len(jobs) >= 24 else 1
    cut = len(jobs) // 2
    if parts == 2:                              # режем по разрыву между масками, если он есть рядом с серединой
        gaps = [n for n in range(len(jobs) // 3, len(jobs) * 2 // 3) if jobs[n][0] != jobs[n - 1][0] + 1]
        if gaps:
            cut = min(gaps, key=lambda n: abs(n - len(jobs) // 2))
    ranges = [(0, len(jobs))] if parts == 1 else [(0, cut), (cut, len(jobs))]
    stop = threading.Event()
    done = [0] * len(ranges)
    errors: list[BaseException] = []
    helpers = [Inpainter(cpu_help=not background) for _ in ranges]
    waited = [0.0] * len(ranges)

    def check() -> None:
        if stop.is_set():
            raise RuntimeError("остановлено")

    def open_out(file: str):
        out = av.open(file, "w", format="nut")
        stream = out.add_stream("ffv1", rate=Fraction(fps).limit_denominator(1001))
        stream.width, stream.height, stream.pix_fmt = w, h, "yuva420p"
        stream.time_base = stream.codec_context.time_base = Fraction(1, 1000)
        return out, stream

    def make_put(out, stream):
        def put(index: int, planes: list | None, pts: int | None = None) -> None:
            frame = av.VideoFrame(w, h, "yuva420p")
            for n, plane in enumerate(frame.planes):
                ph, pw = (h, w) if n in (0, 3) else (h // 2, w // 2)
                rows = np.frombuffer(plane, dtype=np.uint8).reshape(-1, plane.line_size)
                rows[:ph, :pw] = planes[n] if planes is not None else (128 if n in (1, 2) else 0)
            frame.pts, frame.time_base = stamp(index) if pts is None else pts, Fraction(1, 1000)
            out.mux(stream.encode(frame))
        return put

    def work(part: int, put) -> None:
        first, last = ranges[part]
        mine = jobs[first:last]
        inpainter = helpers[part]
        readers: dict = {}
        ahead: queue.Queue = queue.Queue(maxsize=4)
        quit_ = threading.Event()

        def reader_loop() -> None:                 # кадры читаются заранее, пока нейросеть занята предыдущим
            try:
                for _index, t, _now in mine:
                    if quit_.is_set():
                        return
                    item = ("ok", compose_frame(project, readers, t, width, height))
                    while not quit_.is_set():
                        try:
                            ahead.put(item, timeout=0.2)
                            break
                        except queue.Full:
                            continue
            except Exception as exc:  # noqa: BLE001
                while not quit_.is_set():
                    try:
                        ahead.put(("error", exc), timeout=0.2)
                        break
                    except queue.Full:
                        continue

        loader = threading.Thread(target=reader_loop, daemon=True)
        loader.start()
        try:
            for n in range(first, last):
                index, _t, now = jobs[n]
                check()
                w0 = time.time()
                while True:
                    try:
                        kind, frame = ahead.get(timeout=0.2)
                        break
                    except queue.Empty:
                        check()
                waited[part] += time.time() - w0
                if kind == "error":
                    raise frame
                if frame is not None:
                    planes = _planes(frame)
                    apply_smart_yuv(planes, now, width, height, hd, inpainter, check)
                    alpha = group_alpha(now, width, height, (x0, y0, x1, y1))
                    put(index, [planes[0][y0:y1, x0:x1], planes[1][y0 // 2:y1 // 2, x0 // 2:x1 // 2],
                                planes[2][y0 // 2:y1 // 2, x0 // 2:x1 // 2], alpha])
                else:
                    put(index, None)
                if n + 1 == len(jobs) or jobs[n + 1][0] != index + 1:      # маска кончилась — заплатку убираем
                    put(index + 1, None)
                done[part] += 1
        finally:
            quit_.set()
            loader.join(timeout=5)
            for reader in readers.values():
                reader.close()

    def runner(part: int, put) -> None:
        try:
            work(part, put)
        except BaseException as exc:  # noqa: BLE001
            errors.append(exc)
            stop.set()

    out, stream = open_out(path)
    extra = []
    try:
        put_main = make_put(out, stream)
        if jobs[0][0] > 0 or lead_ms > 0:
            put_main(0, None, pts=0)                # до первой маски заплатка пустая
        threads = []
        for part in range(len(ranges)):
            if part == 0:
                target_put = put_main
            else:
                file = os.path.join(folder, f"smart_{part}.nut")
                extra.append((file, *open_out(file)))
                target_put = make_put(extra[-1][1], extra[-1][2])
            thread = threading.Thread(target=runner, args=(part, target_put), daemon=True)
            thread.start()
            threads.append(thread)
        try:
            while any(t.is_alive() for t in threads):
                report.check()
                total = sum(done)
                spent = time.time() - started
                text = f"Умная заливка · кадр {min(total + 1, len(jobs))} из {len(jobs)} · " + " + ".join(
                    dict.fromkeys(hp.device for hp in helpers if hp.runs or hp.reused)) if total else \
                    f"Умная заливка · кадр 1 из {len(jobs)}"
                if total >= 3 and spent > 1:
                    left = (len(jobs) - total) * spent / total
                    text += " · осталось " + (f"{int(left // 60)} мин {int(left % 60)} с" if left >= 60 else f"{int(left) + 1} с")
                report(total * 100 // len(jobs), text)
                for t in threads:
                    t.join(timeout=0.25)
        except BaseException:
            stop.set()
            for t in threads:
                t.join(timeout=10)
            raise
        if errors:
            raise errors[0]
        for file, part_out, part_stream in extra:   # вторая половина дописывается в общий файл следом за первой
            part_out.mux(part_stream.encode(None))
            part_out.close()
            with av.open(file) as source:
                for frame in source.decode(video=0):
                    # время кадра — в единицах файла-половины (у nut они свои), переводим в миллисекунды.
                    # Раньше число переписывалось как есть: вторая половина уезжала далеко за конец маски,
                    # и последняя заплатка первой половины висела на видео до самого конца ролика.
                    ms = int(round(float(frame.pts * frame.time_base) * 1000)) if frame.time_base else int(frame.pts)
                    frame.pts, frame.time_base = ms, Fraction(1, 1000)
                    out.mux(stream.encode(frame))
        out.mux(stream.encode(None))
    finally:
        for _file, part_out, _part_stream in extra:
            try:
                part_out.close()
            except Exception:  # noqa: BLE001
                pass
        out.close()
        for file, _o, _s in extra:
            try:
                os.remove(file)
            except OSError:
                pass
        runs = sum(hp.runs for hp in helpers)
        reused = sum(hp.reused for hp in helpers)
        net_time = sum(hp.net_time for hp in helpers)
        net_calls = sum(hp.net_calls for hp in helpers)
        used: dict = {}
        for hp in helpers:
            for k, v in hp.used.items():
                used[k] = used.get(k, 0) + v
        device = ("видеокарта + процессор" if used.get("gpu") and used.get("cpu") else "видеокарта" if used.get("gpu")
                  else "процессор" if used.get("cpu") else helpers[0].device)
        if runs == 0 and reused == 0:
            # нейросеть ни разу не запускалась: под маской не было видео (пустое место на таймлайне)
            note = f"умная заливка: {len(jobs)} кадр., нейросеть не понадобилась — под маской нет видео"
        else:
            note = (f"умная заливка: {len(jobs)} кадр. (из них без пересчёта: {reused}), "
                    f"считалась на: {device}, {time.time() - started:.0f} с")
            if net_calls:
                split = f", видеокарта {used.get('gpu', 0)} / процессор {used.get('cpu', 0)}" if len(used) > 1 else ""
                note += (f" [нейросеть {net_time:.0f} с за {net_calls} запуск., "
                         f"{net_time / net_calls:.2f} с на запуск{split}; потоков {len(ranges)}; "
                         f"ожидание кадров {sum(waited):.0f} с]")
        if runs and not used.get("gpu") and gpu_runtime.last_note:
            note += f" (видеокарта не завелась: {gpu_runtime.last_note})"
        for hp in helpers:
            hp.close()
    return {"path": path, "x": x0, "y": y0, "frames": len(jobs), "note": note}


def _stamped(style: dict) -> dict:
    """Картинка поверх кадра: в отпечаток надписи входит и время изменения файла — заменили файл, рисуем заново."""
    if not style.get("image"):
        return style
    try:
        stamp = os.path.getmtime(style["image"])
    except OSError:
        stamp = 0
    return {**style, "_image_stamp": stamp}


def subtitle_states(project: Project, duration: int, subs: bool = True, color_masks: bool = False,
                    fps: float = 0.0) -> list[tuple[int, int, list]]:
    """Отрезки времени, на которых набор надписей поверх кадра (субтитры, водяной знак) не меняется."""
    points = {0, duration}
    if color_masks:
        points |= _mask_points([m for m in project.visible_masks if m.fill == "color"], fps or project.fps, duration, project)
    step = 1000.0 / max(1.0, fps or project.fps)
    pictures = [c for t in project.tracks if t.kind == "images" and not t.hidden for c in t.clips]   # картинки вшиваются всегда
    if subs or pictures:
        for sub in (project.subs if subs else []) + pictures:
            points.update(p for p in (sub.start, sub.end) if 0 < p < duration)
            style = project.style_for(sub)
            _attached_points(project, sub.attach, sub.start, sub.end, fps or project.fps, duration, points)
            if len(sub.keys) > 1:                             # текст едет между ключами — картинка меняется каждый кадр
                a, b = max(sub.start, sub.start + sub.keys[0]["t"]), min(sub.end, sub.start + sub.keys[-1]["t"])
                k = math.ceil(a / step)
                while k * step <= b:
                    if 0 < k * step < duration:
                        points.add(int(math.ceil(k * step - 1e-6)))
                    k += 1
            if True:                                          # пока идёт анимация, картинка меняется каждый кадр
                from .project import anim_windows
                for a, b in anim_windows(style, sub.start, sub.duration):
                    k = math.ceil(a / step)
                    while k * step < b:
                        if 0 < k * step < duration:
                            points.add(int(round(k * step)))
                        k += 1
    for drawing in project.drawings:                      # рисунки от руки вшиваются всегда
        points.update(p for p in (drawing.start, drawing.end) if 0 < p < duration)
        _attached_points(project, drawing.attach, drawing.start, drawing.end, fps or project.fps, duration, points)
    wm = project.watermark
    if project.watermark_visible:
        _attached_points(project, wm.get("attach"), 0, duration, fps or project.fps, duration, points)
    if project.watermark_visible and wm["corners"]:       # знак меняет угол — это тоже смена картинки
        every, shift = wm["every"] * 1000, project.time_shift       # углы меняются по времени всего ролика, а не куска
        points.update(p for p in range(every - shift % every, duration, every) if 0 < p < duration)
    # порядок дорожек: трекер над надписями прячет их в своей области — картинка меняется, пока он едет;
    # видео над надписями закрывает их — картинка меняется на краях его клипов
    kinds = [t.kind for t in project.tracks]
    lowest = max((i for i, k in enumerate(kinds) if k in ("subs", "images", "draw", "masks")), default=-1)
    over = [m for i, t in enumerate(project.tracks) if t.kind == "masks" and not t.hidden
            and any(k in ("subs", "images", "draw") for k in kinds[i + 1:]) for m in t.clips
            if m.cuts]
    if over:
        points |= _mask_points(over, fps or project.fps, duration, project)
    for i, t in enumerate(project.tracks):
        if t.kind == "video" and not t.hidden and i < lowest:
            for c in t.clips:
                points.update(p for p in (c.start, c.end) if 0 < p < duration)
    cuts = _on_grid(points, _grid(project, fps), duration)
    return [(a, b, project.draw_items(a, subs, color_masks)) for a, b in zip(cuts, cuts[1:])]


def build_overlays(report, project: Project, duration: int, width: int, height: int, folder: str,
                   subs: bool = True, lead_ms: float = 0.0, color_masks: bool = False, fps: float = 0.0, cache: bool = False):
    """Рисует картинки надписей и список для FFmpeg. Возвращает (файл списка, x, y) или None, если рисовать нечего.

    lead_ms — на сколько всё сдвинуто вперёд (перед роликом стоит кадр обложки).
    """
    states = subtitle_states(project, duration, subs, color_masks, fps)
    grid = _grid(project, fps)
    if not any(items for _a, _b, items in states):
        return None
    return _draw_overlays(report, states, grid, width, height, folder, lead_ms, cache)


def _draw_overlays(report, states: list, grid, width: int, height: int, folder: str, lead_ms: float, cache: bool = False):
    """cache=True — картинки каждой надписи хранятся в cache/prep/subs и рисуются заново, только если надпись новая
    или изменилась. После правки одной реплики перерисовывается одна картинка, а не все."""
    import json

    import numpy as np

    from . import prep_cache
    prep_cache.check_version()
    store = os.path.join(prep_cache.ROOT, "subs")
    if cache:
        os.makedirs(store, exist_ok=True)
    images: dict[tuple, QImage] = {}
    bboxes: dict[tuple, tuple | None] = {}
    names: dict[tuple, str] = {}

    def draw(key: tuple, items: list) -> QImage:
        image = QImage(width, height, QImage.Format.Format_ARGB32_Premultiplied)
        image.fill(0)
        painter = QPainter(image)
        for text, style in items:
            draw_subtitle(painter, text, style, width, height)
        painter.end()
        return image

    def keep(key: tuple, image: QImage) -> None:
        """В памяти держим только саму надпись, а не весь кадр: на 4K кадр — 33 МБ."""
        box = bboxes.get(key)
        if box:
            images[key] = image.copy(box[0], box[1], box[2] - box[0], box[3] - box[1])

    order = []
    items_of: dict[tuple, list] = {}
    for n, (a, b, items) in enumerate(states):
        if n % 10 == 0:
            report(int(n / len(states) * 100), f"Рисую субтитры · {n + 1} из {len(states)}")
        key = tuple((text, json.dumps(_stamped(style), sort_keys=True, default=str)) for text, style in items)
        if key and key not in bboxes:
            items_of[key] = items
            names[key] = prep_cache.fingerprint([width, height, key])
            known = os.path.join(store, names[key] + ".json")
            bbox = None
            if cache and os.path.exists(known):
                try:
                    with open(known, encoding="utf-8") as f:
                        bbox = json.load(f)["bbox"]
                    bboxes[key] = tuple(bbox) if bbox else None
                    os.utime(known)
                except (OSError, ValueError, KeyError):
                    pass
            if key not in bboxes:
                image = draw(key, items)
                pixels = np.frombuffer(image.constBits(), dtype=np.uint8).reshape(height, image.bytesPerLine())
                bboxes[key] = filled_box(pixels[:, :width * 4].reshape(height, width, 4))
                keep(key, image)
                if cache:
                    with open(known + ".tmp", "w", encoding="utf-8") as f:
                        json.dump({"bbox": bboxes[key]}, f)
                    os.replace(known + ".tmp", known)
        order.append((a, b, key if key and bboxes.get(key) else ()))

    boxes = [box for box in bboxes.values() if box]
    if not boxes:
        return None
    # все картинки одного размера — по общей области, которую занимают субтитры (обычно полоса внизу кадра)
    x0 = min(b[0] for b in boxes) & ~1
    y0 = min(b[1] for b in boxes) & ~1
    x1 = min(width - width % 2, (max(b[2] for b in boxes) + 1) & ~1)
    y1 = min(height - height % 2, (max(b[3] for b in boxes) + 1) & ~1)
    w, h = max(2, x1 - x0), max(2, y1 - y0)
    files: dict[tuple, str] = {}
    blank = QImage(w, h, QImage.Format.Format_ARGB32)
    blank.fill(0)
    files[()] = os.path.join(folder, "blank.png")
    blank.save(files[()], "PNG", PNG_QUALITY)
    for i, (key, box) in enumerate(bboxes.items()):
        if not box:
            continue
        if cache:
            files[key] = os.path.join(store, f"{names[key]}_{x0}_{y0}_{w}_{h}.png")
            if os.path.exists(files[key]):
                os.utime(files[key])
                images.pop(key, None)
                continue
        else:
            files[key] = os.path.join(folder, f"sub_{i:05d}.png")
        own = os.path.join(store, names[key] + ".png")
        if key not in images and cache and os.path.exists(own):
            loaded = QImage(own)                     # сама надпись уже нарисована раньше — только переносим на новый холст
            if not loaded.isNull():
                images[key] = loaded.convertToFormat(QImage.Format.Format_ARGB32_Premultiplied)
        if key not in images:
            keep(key, draw(key, items_of[key]))
        if cache and not os.path.exists(own):
            images[key].convertToFormat(QImage.Format.Format_ARGB32).save(own + ".tmp.png", "PNG", PNG_QUALITY)
            os.replace(own + ".tmp.png", own)
        canvas = QImage(w, h, QImage.Format.Format_ARGB32_Premultiplied)
        canvas.fill(0)
        painter = QPainter(canvas)
        painter.drawImage(box[0] - x0, box[1] - y0, images.pop(key))
        painter.end()
        part = files[key] + ".tmp.png"
        canvas.convertToFormat(QImage.Format.Format_ARGB32).save(part, "PNG", PNG_QUALITY)
        os.replace(part, files[key])
    if cache:
        _trim_store(store)
    listing = os.path.join(folder, "subs.txt")
    with open(listing, "w", encoding="utf-8") as f:
        f.write("ffconcat version 1.0\n")
        merged: list[list] = []
        if lead_ms > 0:                         # на кадре обложки надписей нет
            f.write(f"file '{_quote(files[()])}'\n{_PRECISE}duration {lead_ms / 1000.0:.6f}\n")
        for a, b, key in order:                 # соседние одинаковые отрезки склеиваем
            if merged and merged[-1][2] == key:
                merged[-1][1] = b
            else:
                merged.append([a, b, key])
        for a, b, key in merged:
            f.write(f"file '{_quote(files[key])}'\n{_PRECISE}duration {_seconds(grid, a, b)}\n")
        f.write(f"file '{_quote(files[merged[-1][2]])}'\n{_PRECISE}")     # последний кадр повторяется: так требует формат списка
    return [listing, x0, y0]


SUBS_STORE_LIMIT = 600 * 2**20     # картинки надписей: столько байт держим, лишнее — самое давнее — удаляем


def _trim_store(store: str) -> None:
    try:
        entries = [(e.stat().st_mtime, e.stat().st_size, e.path) for e in os.scandir(store) if e.is_file()]
    except OSError:
        return
    total = sum(size for _t, size, _p in entries)
    for _t, size, path in sorted(entries):
        if total <= SUBS_STORE_LIMIT:
            break
        try:
            os.remove(path)
            total -= size
        except OSError:
            pass


_HAS_ASS: dict[str, bool] = {}


def ffmpeg_has_ass(ffmpeg: str) -> bool:
    """Есть ли в этом FFmpeg фильтр ass (собран с libass)."""
    if ffmpeg not in _HAS_ASS:
        try:
            flags = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0
            out = subprocess.run([ffmpeg, "-hide_banner", "-filters"], capture_output=True, text=True, timeout=20,
                                 creationflags=flags).stdout
            _HAS_ASS[ffmpeg] = any(line.split()[1:2] == ["ass"] for line in out.splitlines() if len(line.split()) > 1)
        except Exception:  # noqa: BLE001
            _HAS_ASS[ffmpeg] = False
    return _HAS_ASS[ffmpeg]


def build_ass_overlay(report, project: Project, duration: int, width: int, height: int, folder: str,
                      lead_ms: float = 0.0, fps: float = 0.0):
    """Режим ASS, «точно как в просмотре»: кадры субтитров рисует та же libass, что и окно просмотра.
    Картинка сохраняется только когда она меняется; список для FFmpeg — по той же сетке кадров, что и остальное."""
    import numpy as np
    from . import ass_mode, libass
    grid = _grid(project, fps)
    r = libass.AssRenderer()
    r.set_script(ass_mode.build_script(project, offset=project.time_shift))
    total = max(1, int(math.ceil(duration / 1000.0 * (fps or project.fps) - 1e-6)))
    states: list[list] = []                     # [первый кадр, имя файла или "" для пустого]
    blank = os.path.join(folder, "ass_blank.png")
    empty = QImage(2, 2, QImage.Format.Format_ARGB32)
    empty.fill(0)
    previous = None
    count = 0
    for n in range(total):
        if n % 25 == 0:
            report(int(n / total * 100), f"Рисую субтитры ASS · кадр {n + 1} из {total}")
        res = r.render(grid.time(n) + project.time_shift, width, height, (width, height))
        if res is previous and states:
            continue
        previous = res
        if res is None:
            states.append([n, ""])
            continue
        arr, x, y = res
        frame = np.zeros((height, width, 4), dtype=np.uint8)
        frame[y:y + arr.shape[0], x:x + arr.shape[1]] = arr
        image = QImage(frame.data, width, height, width * 4, QImage.Format.Format_ARGB32_Premultiplied)
        name = os.path.join(folder, f"ass_{count:06d}.png")
        image.convertToFormat(QImage.Format.Format_ARGB32).save(name, "PNG", 30)
        count += 1
        states.append([n, name])
    r.close()
    if not any(name for _n, name in states):
        return None
    full = QImage(width, height, QImage.Format.Format_ARGB32)
    full.fill(0)
    full.save(blank, "PNG")
    listing = os.path.join(folder, "ass.txt")
    with open(listing, "w", encoding="utf-8") as f:
        f.write("ffconcat version 1.0\n")
        if lead_ms > 0:
            f.write(f"file '{_quote(blank)}'\n{_PRECISE}duration {lead_ms / 1000.0:.6f}\n")
        ends = [s[0] for s in states[1:]] + [total]
        for (first, name), last in zip(states, ends):
            seconds = grid.switch(last) - grid.switch(first)
            f.write(f"file '{_quote(name or blank)}'\n{_PRECISE}duration {max(0.0, seconds):.6f}\n")
        f.write(f"file '{_quote(states[-1][1] or blank)}'\n{_PRECISE}")
    return listing, 0, 0


def _quote(path: str) -> str:
    return path.replace("\\", "/").replace("'", "'\\''")


def mix_to_wav(report, project: Project, cache: AudioCache, duration: int, path: str, lead_ms: float = 0.0) -> None:
    total = ms_to_samples(duration)
    step = RATE * 20
    with wave.open(path, "wb") as out:
        out.setnchannels(2)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(bytes(int(round(lead_ms / 1000.0 * RATE)) * 4))    # тишина под кадром обложки
        for pos in range(0, total, step):
            report(int(pos / max(1, total) * 100), "Свожу звук")
            out.writeframes(mix(project, cache, pos, min(step, total - pos)).tobytes())


# ---------- запуск FFmpeg ----------
def _run(report, cmd: list[str], duration: int, label: str, cwd: str | None = None) -> None:
    """Запускает FFmpeg, показывает прогресс, поддерживает отмену. При ошибке бросает RuntimeError с её текстом."""
    log = tempfile.NamedTemporaryFile("w+", suffix=".log", delete=False, encoding="utf-8", errors="replace")
    flags = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=log, stdin=subprocess.DEVNULL, text=True,
                            encoding="utf-8", errors="replace", creationflags=flags, cwd=cwd)
    fps = ""
    began = time.time()
    try:
        for line in proc.stdout:
            key, _, value = line.strip().partition("=")
            if key == "fps":
                fps = value
            elif key in ("out_time_us", "out_time_ms") and value.lstrip("-").isdigit():
                done_ms = int(value) / 1000.0
                percent = max(0, min(99, int(done_ms / max(1, duration) * 100)))
                text = label
                try:
                    speed = float(fps)
                except ValueError:
                    speed = 0.0
                if speed > 0:
                    text += f" · {speed:.0f} кадр/с"
                spent = time.time() - began
                if done_ms > 500 and spent > 1.0:
                    left = spent * (duration - done_ms) / done_ms
                    text += f" · прошло {_clock(spent)} · осталось {_clock(max(0.0, left))}"
                report(percent, text)
        code = proc.wait()
    except BaseException:
        proc.kill()
        proc.wait()
        raise
    finally:
        log.close()
        try:
            with open(log.name, encoding="utf-8", errors="replace") as f:
                tail = [ln.strip() for ln in f.read().splitlines() if ln.strip()][-16:]
            os.remove(log.name)
        except OSError:
            tail = []
    if code != 0:
        raise RuntimeError(" | ".join(tail)[-2400:] or f"FFmpeg завершился с кодом {code}")


def _clock(seconds: float) -> str:
    seconds = int(seconds)
    return f"{seconds // 60} мин {seconds % 60} с" if seconds >= 60 else f"{seconds} с"


def _source_info(path: str) -> dict:
    import av
    try:
        with av.open(path) as c:
            v = c.streams.video[0]
            return {"width": v.codec_context.width, "height": v.codec_context.height,
                    "fps": float(v.average_rate or 0), "codec": v.codec_context.name, "pix_fmt": v.codec_context.pix_fmt}
    except Exception as exc:  # noqa: BLE001
        return {"error": str(exc)}


def _log(text: str) -> None:
    """Дописывает строку в журнал рендера рядом с программой — его можно переслать, если что-то не так."""
    try:
        with open(RENDER_LOG, "a", encoding="utf-8") as f:
            f.write(text.rstrip() + "\n")
    except OSError:
        pass


def _blur_size(n: int) -> int:
    """Размер уменьшенной копии для размытия: кратный 32 (у цвета тогда кратный 16).

    В FFmpeg 8 размытие gblur на некоторых процессорах портит последние столбцы цвета, если ширина картинки
    некратная, — у края маски вылезала зелёная полоса. На кратных размерах этого нет, а размытию всё равно."""
    return max(32, (n + 31) // 32 * 32)


def _encoder_args(settings, gpu: bool) -> list[str]:
    from .render import CODECS, card_encoder, encoder_options
    software = CODECS[settings.codec][0]
    if gpu:
        on_card = card_encoder(settings.codec) or CODECS[settings.codec][1]
        options = encoder_options(on_card, settings.crf, getattr(settings, "quick", False))[0]
        args = ["-c:v", on_card] + [v for k, val in options.items() for v in (f"-{'b:v' if k == 'b' else k}", val)]
    else:
        args = ["-c:v", software, "-preset", "superfast" if getattr(settings, "quick", False) else "veryfast", "-crf", str(settings.crf)]
        if software == "libx265":
            args += ["-x265-params", "log-level=error"]
    if "265" in software:
        args += ["-tag:v", "hvc1"]
    if getattr(settings, "frames", 0):          # кусок для склейки: без B-кадров, чтобы куски стыковались без пересчёта времени
        args += ["-bf", "0"]
    return args


def _starts_on_keyframe(path: str, seconds: float) -> bool:
    """Начинается ли в этом месте исходника опорный кадр: только с него видео можно взять без пересжатия."""
    if seconds <= 0.001:
        return True
    try:
        import av
        with av.open(path) as container:
            stream = container.streams.video[0]
            base = float(stream.time_base)
            container.seek(int(round(seconds / base)), stream=stream, backward=True)
            for packet in container.demux(stream):
                if packet.pts is None:
                    continue
                return bool(packet.is_keyframe) and abs(packet.pts * base - seconds) < 0.002
    except Exception:  # noqa: BLE001 — не смогли проверить: считаем, что нельзя
        pass
    return False


def passthrough(report, ffmpeg: str, project: Project, settings, width: int, height: int, fps: float) -> dict | None:
    """Если картинка ролика не меняется, видео берётся из исходника как есть, без пересжатия: секунды и без потери качества.

    Возвращает None, когда так нельзя: есть что накладывать, меняется размер, частота кадров или кодек,
    видео склеено из кусков либо начинается не с опорного кадра, или выбрано сжатое качество (тогда цель — уменьшить файл)."""
    from .render import CODECS, QUALITY

    duration = project.duration
    if project.cover_path or project.watermark_visible or project.visible_masks or project.drawings:
        return None
    if settings.burn_subs and any(s.text.strip() for s in project.subs):
        return None
    if settings.crf >= QUALITY["Сжатое (маленький файл)"]:
        return None
    segments = video_segments(project, duration)
    if len(segments) != 1 or segments[0][0] is None:
        return None
    clip = segments[0][0]
    info = _source_info(clip.path)
    software = CODECS[settings.codec][0]
    wanted = "hevc" if "265" in software else "h264"
    if (info.get("codec") != wanted or (info.get("width"), info.get("height")) != (width, height)
            or abs(info.get("fps", 0) - fps) >= 0.02 or info.get("pix_fmt") not in ("yuv420p", "yuvj420p")):
        return None
    start = (clip.src_in - clip.start) / 1000.0
    if start < 0 or not _starts_on_keyframe(clip.path, start):
        return None
    started = time.time()
    folder = tempfile.mkdtemp(prefix="lassubbik_copy_")
    ext = os.path.splitext(settings.path)[1]
    tmp = settings.path + ".part" + ext
    try:
        wav = os.path.join(folder, "audio.wav")
        mix_to_wav(lambda p, t="": report(p * 30 // 100, t), project, AudioCache(), duration, wav, 0.0)
        cmd = [ffmpeg, "-y", "-hide_banner", "-loglevel", "error", "-nostats", "-progress", "pipe:1",
               "-ss", f"{start:.4f}", "-i", clip.path, "-i", wav, "-map", "0:v:0", "-map", "1:a",
               "-c:v", "copy", "-c:a", "aac", "-b:a", "192k", "-t", f"{duration / 1000.0:.3f}"]
        if wanted == "hevc":
            cmd += ["-tag:v", "hvc1"]
        if ext in (".mp4", ".mov"):
            cmd += ["-movflags", "+faststart"]
        _log(f"\n=== {time.strftime('%Y-%m-%d %H:%M:%S')} · картинка не менялась — видео берётся из исходника без пересжатия")
        _log("без пересжатия: " + subprocess.list2cmdline(cmd + [tmp]))

        def copy_report(p: int, text: str = "") -> None:
            report(30 + p * 70 // 100, "Копирую видео без пересжатия…")
        copy_report.check = report.check
        _run(copy_report, cmd + [tmp], duration, "Копирование")
        os.replace(tmp, settings.path)
        took = time.time() - started
        _log(f"без пересжатия: готово за {took:.1f} с, {os.path.getsize(settings.path) / 2**20:.1f} МБ")
        return {"path": settings.path, "size": os.path.getsize(settings.path), "encoder": "исходное видео", "width": width,
                "height": height, "fps": fps, "seconds": took, "method": "Без пересжатия: картинка не менялась, видео взято из исходника",
                "gpu_note": "", "notes": [], "smart": ""}
    finally:
        shutil.rmtree(folder, ignore_errors=True)
        if os.path.exists(tmp):
            try:
                os.remove(tmp)
            except OSError:
                pass


def prepare_parts(report, project: Project, settings, width: int, height: int, fps: float, folder: str, lead_ms: float,
                  video_only: bool = False, use_cache: bool = False) -> dict:
    """Всё, что готовится до запуска FFmpeg: картинки надписей, маски размытия, умная заливка, звук.

    use_cache — брать готовое из prep_cache и класть туда новое (полный рендер и фоновая подготовка к нему)."""
    from . import prep_cache
    duration = project.duration
    data = project.to_dict() if use_cache else None
    common = [width, height, round(fps, 6), round(lead_ms, 3), duration]

    def cached(kind: str, key, build):
        if not use_cache:
            return build(folder)
        result, _hit = prep_cache.get_or_build(kind, [kind, common, key], build)
        return result

    overlay = build_overlays(lambda p, t="": report(p * 5 // 100, t), project, duration, width, height, folder,
                             settings.burn_subs, lead_ms, color_masks=True, fps=fps, cache=use_cache)
    report.check()
    layers = cached("masks", data and prep_cache.part_of(data, ("masks",)),
                    lambda d: build_mask_layers(lambda p, t="": report(5 + p // 100, t), project, duration, width, height, d,
                                                lead_ms, fps=fps))
    report.check()

    def smart_report(p: int, t: str = "") -> None:
        report(10 + p * 60 // 100, t)
    smart_report.check = report.check
    smart = None
    if any(m.fill == "smart" for m in project.visible_masks) and not getattr(settings, "no_smart", False):
        from .models import LAMA
        build = lambda d: build_smart_layer(smart_report, project, duration, width, height, fps, d, lead_ms,  # noqa: E731
                                            background=getattr(settings, "background", False))
        if not LAMA.ready:
            smart = None
        elif use_cache:
            smart, hit = prep_cache.get_or_build("smart", ["smart", common, prep_cache.part_of(data, ("masks", "video"), True)], build)
            if hit and smart:
                smart["note"] = f"умная заливка: {smart.get('frames', 0)} кадр., готова заранее"
        else:
            smart = build(folder)
    wav = ""
    if not video_only:
        def make_wav(d: str) -> str:
            path = os.path.join(d, "audio.wav")
            mix_to_wav(lambda p, t="": report(6 + p * 4 // 100, t), project, AudioCache(), duration, path, lead_ms)
            return path
        wav = cached("wav", data and prep_cache.part_of(data, ("video", "audio"), True), make_wav)
    return {"overlay": overlay, "layers": layers, "smart": smart, "wav": wav}


def prepare(report, project_data: dict, settings, width: int, height: int, fps: float) -> None:
    """Фон: заранее готовит части полного рендера (см. prepare_parts), чтобы кнопка «Рендер» их не ждала."""
    project = Project()
    project.load_dict(project_data)
    if project.duration <= 0:
        return
    lead_ms = 1000.0 / fps if project.cover_path else 0.0
    folder = tempfile.mkdtemp(prefix="lassubbik_prep_")
    try:
        import copy
        piece = copy.copy(settings)
        piece.background = True             # процессор нейросети не отдаём: человек в это время работает в программе
        prepare_parts(report, project, piece, width, height, fps, folder, lead_ms, use_cache=True)
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def fast_render(report, ffmpeg: str, project: Project, settings, width: int, height: int, fps: float) -> dict:
    """Рендер через FFmpeg. Бросает RuntimeError, если ни один из способов не сработал."""
    from .tasks import Cancelled

    duration = project.duration
    # Нет исходного файла — это не вина способа рендера: сразу говорим об этом, ничего не пробуем и ничего не запоминаем.
    lost = sorted({os.path.basename(c.path) for c in project.video_clips if not os.path.exists(c.path)})
    if lost:
        raise MissingSource("Не найден исходный файл: " + ", ".join(lost))
    quiet = getattr(settings, "quiet", False)             # куски фонового рендера в журнал не пишутся: их слишком много
    video_only = getattr(settings, "video_only", False)   # кусок без звука: звук добавляется при склейке
    only_frames = getattr(settings, "frames", 0)          # ровно столько кадров (для кусков)

    def log(text: str) -> None:
        if not quiet:
            _log(text)

    def seek(clip, a: int) -> str:
        # Чтение начинается на 0,4 кадра раньше нужного места: время хранится в целых миллисекундах, и без запаса
        # нужный кадр иногда отбрасывался бы как «чуть более ранний» — картинка после склейки съезжала на кадр.
        back = 0.4 / max(1.0, infos.get(clip.path, {}).get("fps") or fps)
        return f"{max(0.0, (clip.src_in + a - clip.start) / 1000.0 - back):.4f}"
    cache = AudioCache()
    folder = tempfile.mkdtemp(prefix="lassubbik_render_")
    ext = os.path.splitext(settings.path)[1]
    tmp = settings.path + ".part" + ext
    started = time.time()
    errors: list[str] = []
    try:
        cover = project.cover_path
        lead_ms = 1000.0 / fps if cover else 0.0
        use_cache = getattr(settings, "prep_cache", not quiet)     # куски фона кэш не засоряют: у них свои отпечатки
        parts = prepare_parts(report, project, settings, width, height, fps, folder, lead_ms, video_only, use_cache)
        overlay, layers, smart, wav = parts["overlay"], parts["layers"], parts["smart"], parts["wav"]
        # режим ASS: субтитры вшивает libass — фильтром ass в FFmpeg или (точно как в просмотре) нашей libass картинками
        ass_script = ass_overlay = None
        if project.subs_mode == "ass" and settings.burn_subs and project.subs:
            exact = getattr(settings, "ass_exact", False) or not ffmpeg_has_ass(ffmpeg) or bool((project.ass or {}).get("extra"))
            if exact:
                ass_overlay = build_ass_overlay(lambda p, t="": report(p * 5 // 100, t), project, duration, width, height,
                                                folder, lead_ms, fps)
            else:
                from .ass_mode import build_script
                ass_script = os.path.join(folder, "subs.ass")
                with open(ass_script, "w", encoding="utf-8") as f:
                    f.write(build_script(project, offset=project.time_shift))
        has_smart = any(m.fill == "smart" for m in project.visible_masks)
        ff_from = 70 if has_smart else 10        # с умной заливкой основное время уходит на неё, а не на сам рендер
        prepared = time.time()
        # Каждому отрезку — точное число кадров: тогда склейка и стыки кусков сходятся кадр в кадр.
        total_frames = only_frames or max(1, int(math.ceil(duration / 1000.0 * fps - 1e-6)))
        segments = []
        grid = _grid(project, fps)
        for clip, a, b in video_segments(project, duration):
            # склейка — на том же кадре, что в окне просмотра; читать клип — с того места, что показано на этом кадре
            first = min(total_frames, max(0, grid.frame(a)))
            last = total_frames if b >= duration else min(total_frames, grid.frame(b))
            a = grid.time(first) if a > 0 else a
            if (clip is None and b >= duration and (b - a) < 1000.0 / fps and segments
                    and segments[-1][0] is not None):          # хвост короче кадра — это ещё кадр предыдущего клипа, а не чёрный
                clip0, a0, _b0, n0 = segments[-1]
                segments[-1] = (clip0, a0, b, n0 + last - first)
            elif last > first:
                segments.append((clip, a, b, last - first))
        seconds = f"{(duration + lead_ms) / 1000.0:.3f}"
        rate = f"{fps:.6g}"

        infos = {clip.path: _source_info(clip.path) for clip, _a, _b, _n in segments if clip is not None}
        log(f"\n=== {time.strftime('%Y-%m-%d %H:%M:%S')} · рендер {width}x{height} {fps:g} кадр/с, {duration / 1000:.1f} с, "
             f"отрезков {len(segments)}, надписи {'есть' if overlay else 'нет'}, масок размытия {len(layers)}, {smart['note'] if smart else 'умной заливки нет'}, обложка {'есть' if cover else 'нет'}, "
             f"видеокарта {'да' if settings.use_gpu else 'нет'}, быстрый режим кодировщика {'да' if getattr(settings, 'quick', False) else 'нет'}")
        for path, info in infos.items():
            log(f"исходник {os.path.basename(path)}: {info}")

        def simple() -> str:
            """Годится ли таймлайн для способа A: один клип на всю длину, та же частота кадров, те же пропорции.

            Возвращает "same" (размер совпадает), "scale" (нужно только уменьшить или увеличить) или "".
            """
            if cover or len(segments) != 1 or segments[0][0] is None:   # склейку делает способ B
                return ""
            info = infos.get(segments[0][0].path, {})
            sw, sh = info.get("width", 0), info.get("height", 0)
            if not sw or not sh or abs(info.get("fps", 0) - fps) >= 0.02:
                return ""
            if (sw, sh) == (width, height):
                # размытие на видеокарте: область маски вырезает и уменьшает сам декодер видеокарты (он есть не для всех кодеков)
                if layers and (info.get("codec") not in CUVID or info.get("pix_fmt") not in ("yuv420p", "yuvj420p", "nv12")):
                    return ""
                return "same"
            if layers:
                return ""
            return "scale" if abs(sw * height - sh * width) <= max(width, height) else ""

        fit_a = simple()

        def command(mode: str) -> list[str]:
            gpu = mode in ("A", "B")
            cmd = [ffmpeg, "-y", "-hide_banner", "-loglevel", "error", "-nostats", "-progress", "pipe:1"]
            if mode == "A":
                # одно общее устройство: и кадры видео, и картинки субтитров должны лежать в одной памяти видеокарты
                cmd += ["-init_hw_device", "cuda=gpu", "-filter_hw_device", "gpu"]
            if cover:                           # обложка — отдельный вход длиной в один кадр, первым в склейке
                cmd += ["-loop", "1", "-framerate", rate, "-t", f"{lead_ms / 1000.0:.6f}", "-i", cover]
            for clip, a, b, count in segments:
                length = f"{(b - a) / 1000.0 + (0.0 if mode == 'A' else 0.5):.3f}"      # с запасом: лишнее отрежет счётчик кадров
                if clip is None:
                    cmd += ["-f", "lavfi", "-t", length, "-i", f"color=c=black:s={width}x{height}:r={rate}"]
                    continue
                if mode == "A":
                    cmd += ["-hwaccel", "cuda", "-hwaccel_device", "gpu", "-hwaccel_output_format", "cuda"]
                elif gpu:
                    # CUDA есть только у NVIDIA. На AMD и Intel её нет (нет nvcuda.dll), и способ B раньше всегда падал —
                    # рендер уходил на процессор. Там FFmpeg сам выбирает, чем читать видео, а если нечем — читает процессором.
                    cmd += ["-hwaccel", "cuda" if (on_card or "").endswith("_nvenc") else "auto"]
                cmd += ["-ss", seek(clip, a), "-t", length, "-i", clip.path]
            n = len(segments) + (1 if cover else 0)
            if overlay:
                cmd += ["-f", "concat", "-safe", "0", "-i", overlay[0]]
            first_layer = n + (1 if overlay else 0)
            ass_index = first_layer
            if ass_overlay:
                cmd += ["-f", "concat", "-safe", "0", "-i", ass_overlay[0]]
                first_layer += 1
            for layer in layers:
                cmd += ["-f", "concat", "-safe", "0", "-i", layer["list"]]
            first_patch = first_layer + len(layers)
            patches = []
            if mode == "A" and layers:
                # Для каждой маски размытия исходник читается ещё раз, но декодер видеокарты сразу отдаёт только
                # нужную область в уменьшенном виде. Процессору остаётся размыть маленькую картинку, а не весь кадр 4K.
                clip, a, b, _count = segments[0]
                decoder = CUVID[infos[clip.path]["codec"]]
                for layer in layers:
                    k = max(1, min(8, layer["radius"] // 3))
                    sw, sh = _blur_size(layer["w"] // k), _blur_size(layer["h"] // k)
                    crop = f"{layer['y']}x{height - layer['y'] - layer['h']}x{layer['x']}x{width - layer['x'] - layer['w']}"
                    cmd += ["-hwaccel", "cuda", "-hwaccel_device", "gpu", "-c:v", decoder, "-crop", crop, "-resize", f"{sw}x{sh}",
                            "-ss", seek(clip, a), "-t", f"{(b - a) / 1000.0:.3f}", "-i", clip.path]
                    patches.append(max(0.6, layer["radius"] / k * 0.85))
            smart_index = first_patch + len(patches)
            if smart:
                cmd += ["-i", smart["path"]]
            if not video_only:
                cmd += ["-i", wav]
            audio_index = smart_index + (1 if smart else 0)
            graph = []
            if mode == "A":
                last = "0:v"
                # Декодер видеокарты отдаёт кадры в формате nv12, а накладывать картинку с прозрачностью (надписи, маски)
                # на видеокарте можно только на yuv420p — иначе «Can't overlay yuva420p on nv12». Переводим прямо на карте.
                layered = bool(layers or overlay or smart)
                if fit_a == "scale":            # меняем размер прямо на видеокарте
                    graph.append(f"[0:v]scale_cuda={width}:{height}" + (":format=yuv420p" if layered else "") + "[m]")
                    last = "[m]"
                elif layered:
                    graph.append("[0:v]scale_cuda=format=yuv420p[m]")
                    last = "[m]"
                for i, (layer, sigma) in enumerate(zip(layers, patches)):
                    main = "[0:v]" if last == "0:v" else last
                    graph.append(f"[{first_patch + i}:v]format=yuv420p,gblur=sigma={sigma:.2f}:steps=2,"
                                 f"scale={layer['w']}:{layer['h']}:flags=bilinear[b{i}]")
                    graph.append(f"[{first_layer + i}:v]format=gray[g{i}]")
                    graph.append(f"[b{i}][g{i}]alphamerge,{EARLIER},format=yuva420p,hwupload[m{i}]")
                    graph.append(f"{main}[m{i}]overlay_cuda=x={layer['x']}:y={layer['y']}:eof_action=pass[l{i}]")
                    last = f"[l{i}]"
                if smart:
                    main = "[0:v]" if last == "0:v" else last
                    graph.append(f"[{smart_index}:v]format=yuva420p,hwupload[sp]")
                    graph.append(f"{main}[sp]overlay_cuda=x={smart['x']}:y={smart['y']}:eof_action=pass[sm]")
                    last = "[sm]"
                if overlay:
                    main = "[0:v]" if last == "0:v" else last
                    graph.append(f"[{n}:v]format=yuva420p,hwupload[ov]")
                    graph.append(f"{main}[ov]overlay_cuda=x={overlay[1]}:y={overlay[2]}:eof_action=pass[v]")
                    last = "[v]"
                if ass_overlay:
                    main = "[0:v]" if last == "0:v" else last
                    graph.append(f"[{ass_index}:v]format=yuva420p,hwupload[ao]")
                    graph.append(f"{main}[ao]overlay_cuda=x=0:y=0:eof_action=pass[va]")
                    last = "[va]"
            else:
                parts = ([("cover", 0, 0, 0)] if cover else []) + list(segments)
                for i, (clip, _a, _b, count) in enumerate(parts):
                    if clip == "cover":
                        info = {}
                    else:
                        info = infos.get(clip.path, {}) if clip is not None else {"width": width, "height": height, "fps": fps}
                    steps = []
                    if abs(info.get("fps", 0) - fps) >= 0.02:
                        steps.append(f"fps={rate}")
                    if (info.get("width"), info.get("height")) != (width, height):     # лишнюю работу не делаем
                        steps += [f"scale={width}:{height}:force_original_aspect_ratio=decrease",
                                  f"pad={width}:{height}:(ow-iw)/2:(oh-ih)/2:black", "setsar=1"]
                    steps.append("format=yuv420p")
                    if count:                       # ровно столько кадров, отсчёт времени с нуля
                        steps += [f"trim=end_frame={count}", "setpts=PTS-STARTPTS"]
                    graph.append(f"[{i}:v]{','.join(steps)}[s{i}]")
                joined = "".join(f"[s{i}]" for i in range(n))
                # Кадры сдвигаются на 0,4 кадра вперёд: надпись, назначенная на начало кадра, гарантированно попадает
                # именно на него, а не на следующий (времена надписей округлены до миллисекунд).
                # Шкала времени — микросекунды: у некоторых исходников шаг времени равен кадру, и сдвиг на 0,4 кадра
                # там округлился бы до нуля.
                nudge = f"settb=1/1000000,setpts=PTS+{0.4 / fps:.6f}/TB"
                graph.append(f"{joined}concat=n={n}:v=1:a=0,{nudge}[base]" if n > 1 else f"[s0]{nudge}[base]")
                last = "[base]"
                for i, layer in enumerate(layers):      # размытие: уменьшенная размытая копия области, наложенная через «дырку» маски
                    k = max(1, min(8, layer["radius"] // 3))
                    sw, sh = _blur_size(layer["w"] // k), _blur_size(layer["h"] // k)
                    sigma = max(0.6, layer["radius"] / k * 0.85)
                    graph.append(f"{last}split[k{i}][c{i}]")
                    graph.append(f"[c{i}]crop={layer['w']}:{layer['h']}:{layer['x']}:{layer['y']},scale={sw}:{sh}:flags=bilinear,"
                                 f"gblur=sigma={sigma:.2f}:steps=2,scale={layer['w']}:{layer['h']}:flags=bilinear,format=yuv420p[b{i}]")
                    graph.append(f"[{first_layer + i}:v]format=gray[g{i}]")
                    graph.append(f"[b{i}][g{i}]alphamerge,{EARLIER}[m{i}]")
                    graph.append(f"[k{i}][m{i}]overlay=x={layer['x']}:y={layer['y']}:format=auto:eof_action=pass[l{i}]")
                    last = f"[l{i}]"
                if smart:                           # заплатки умной заливки: те же цвета, что у кадра, без пересчёта
                    graph.append(f"{last}[{smart_index}:v]overlay=x={smart['x']}:y={smart['y']}:format=yuv420:eof_action=pass[sm]")
                    last = "[sm]"
                if overlay:
                    graph.append(f"{last}[{n}:v]overlay=x={overlay[1]}:y={overlay[2]}:format=auto:eof_action=pass[v]")
                    last = "[v]"
                if ass_overlay:
                    graph.append(f"{last}[{ass_index}:v]overlay=x=0:y=0:format=auto:eof_action=pass[va]")
                    last = "[va]"
                if ass_script:
                    # libass в FFmpeg берёт время кадра в целых мс с отбрасыванием дробной части; кадр n у нас — это
                    # ceil(n·1000/fps) мс (как в окне просмотра). Сдвиг на 0,999 мс даёт ровно то же число.
                    back = f"{0.4 / fps - (project.time_shift + 0.999) / 1000.0:.6f}"
                    there = f"{(project.time_shift + 0.999) / 1000.0 - 0.4 / fps:.6f}"
                    graph.append(f"{last}settb=1/1000000,setpts=PTS+{there}/TB,ass=filename=subs.ass,setpts=PTS+{back}/TB[vs]")
                    last = "[vs]"
            if graph:
                cmd += ["-filter_complex_threads", "0", "-filter_complex", ";".join(graph)]
            cmd += ["-map", last if last != "0:v" else "0:v"]
            if not video_only:
                cmd += ["-map", f"{audio_index}:a"]
            cmd += _encoder_args(settings, gpu)
            if mode != "A":
                cmd += ["-pix_fmt", "yuv420p"]
            cmd += ["-r", rate]
            if only_frames:
                cmd += ["-frames:v", str(only_frames)]
            if not video_only:
                cmd += ["-c:a", "aac", "-b:a", "192k"]
            cmd += ["-t", seconds]
            if ext in (".mp4", ".mov"):
                cmd += ["-movflags", "+faststart"]
            return cmd + [tmp]

        from .render import card_encoder
        on_card = card_encoder(settings.codec) if settings.use_gpu else None
        # «всё на видеокарте» (A) умеет только NVIDIA: декодер и наложение через CUDA; у AMD и Intel — способ B
        modes = (["A"] if fit_a and (on_card or "").endswith("_nvenc") and not ass_script else []) + ["B"] if on_card else []
        modes.append("C")
        # Порядок способов — по тому, что программа уже знает об этом компьютере: что здесь запускается и что быстрее.
        content = "+".join(name for name, on in (("размытие", layers), ("надписи", overlay), ("умная заливка", smart)) if on)
        mkey = hardware.mode_key(settings.use_gpu, height, settings.codec, content)
        modes = hardware.order_modes(mkey, modes, explore=bool(only_frames))
        names = {"A": "Рендер на видеокарте", "B": "Рендер (видеокарта + процессор)", "C": "Рендер процессором"}
        used = ""
        for mode in modes:
            tag = mode + ("+маски" if layers and mode == "A" else "")
            if mode != "C" and _FAILED.get(tag, 0) >= 2:     # дважды подряд не сработал — до перезапуска не пробуем
                continue
            cmd = command(mode)
            began = time.time()
            log(f"способ {mode}: {subprocess.list2cmdline(cmd)}")
            try:
                _run(lambda p, t="": report(ff_from + p * (100 - ff_from) // 100, t), cmd, duration, names[mode], cwd=folder)
                used = mode
                _FAILED[tag] = 0
                frames = duration / 1000.0 * fps
                if not smart:                              # с умной заливкой время уходит на нейросеть, а не на способ рендера
                    hardware.note_mode(mkey, mode, frames / max(0.05, time.time() - began))
                log(f"способ {mode}: готово за {time.time() - began:.1f} с, {frames / max(0.1, time.time() - began):.0f} кадр/с")
                break
            except Cancelled:
                log(f"способ {mode}: отменено")
                raise
            except RuntimeError as exc:
                log(f"способ {mode}: ОШИБКА через {time.time() - began:.1f} с: {exc}")
                _FAILED[tag] = _FAILED.get(tag, 0) + 1
                hardware.note_mode(mkey, mode, 0.0, str(exc))
                if _FAILED[tag] == 2 and mode != "C":
                    _log(f"\n=== {time.strftime('%Y-%m-%d %H:%M:%S')} · способ {tag} дважды не сработал и отключён до перезапуска программы. "
                         f"Причина: {str(exc)[:500]}")
                errors.append(f"{names[mode]}: {exc}")
        if not used:
            raise RuntimeError("\n".join(errors))
        os.replace(tmp, settings.path)
        log(f"итог: {os.path.getsize(settings.path) / 2**20:.1f} МБ, всего {time.time() - started:.1f} с "
             f"(подготовка субтитров и звука заняла {prepared - started:.1f} с)")
        report(100, "Готово")
        from .render import CODECS
        software = CODECS[settings.codec][0]
        on_card = on_card or CODECS[settings.codec][1]
        return {"path": settings.path, "size": os.path.getsize(settings.path),
                "encoder": on_card if used in ("A", "B") else software, "width": width, "height": height, "fps": fps,
                "seconds": time.time() - started, "method": names[used],
                "gpu_note": "\n".join(errors) if settings.use_gpu and used == "C" else "",
                "notes": errors, "smart": smart["note"] if smart else ""}
    finally:
        shutil.rmtree(folder, ignore_errors=True)
        if os.path.exists(tmp):
            try:
                os.remove(tmp)
            except OSError:
                pass
