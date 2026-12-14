"""Рендер кусками с запоминанием — основа фонового рендера.

Ролик делится на куски по несколько секунд. Каждый кусок рендерится отдельным маленьким файлом без звука и
хранится на диске под «отпечатком» всего, что влияет на его картинку. Пока в куске ничего не меняли, файл
годится снова. Готовый ролик — это склейка кусков без пересжатия плюс звук: секунды вместо полного рендера.
"""
from __future__ import annotations

import copy
import dataclasses
import hashlib
import json
import math
import os
import shutil
import subprocess
import tempfile
import time
import uuid

from . import hardware
from .paths import APP_DIR

CHUNK_SECONDS = 5.0
CACHE_DIR = os.path.join(APP_DIR, "cache", "chunks")
CACHE_LIMIT = 12 * 2**30            # больше этого на диске не держим: самые давние куски удаляются
MIN_READY = 0.5                     # склейка выгодна, когда готова хотя бы половина кусков; иначе быстрее отрендерить целиком
ENGINE = 5                          # меняется, когда меняется сам рендер: старые куски становятся негодными


@dataclasses.dataclass
class Chunk:
    index: int
    start: int                      # мс от начала ролика
    end: int
    frames: int
    key: str

    @property
    def path(self) -> str:
        return os.path.join(CACHE_DIR, self.key + ".mp4")

    @property
    def meta(self) -> str:
        return os.path.join(CACHE_DIR, self.key + ".json")

    @property
    def ready(self) -> bool:
        return os.path.exists(self.path) and os.path.exists(self.meta)


_seen_ready: dict = {}            # отпечаток куска → (когда смотрели, готов ли)


def ready_lately(chunk: Chunk) -> bool:
    """Готов ли кусок — для полоски над таймлайном и выбора следующего куска.

    Точная проверка (Chunk.ready) — это два обращения к диску на кусок, а спрашивает окно часто и про все куски
    сразу; с антивирусом это выходило в десятые доли секунды заминки. Поэтому ответ помним: «готов» — 5 секунд,
    «не готов» — секунду. Когда кусок дорендерился, фон зовёт forget_ready — и ответ обновляется сразу.
    Настоящий рендер по-прежнему проверяет диск точно."""
    now = time.monotonic()
    seen = _seen_ready.get(chunk.key)
    if seen and now - seen[0] < (5.0 if seen[1] else 1.0):
        return seen[1]
    if len(_seen_ready) > 4000:
        _seen_ready.clear()
    value = chunk.ready
    _seen_ready[chunk.key] = (now, value)
    return value


def forget_ready(key: str = "") -> None:
    if key:
        _seen_ready.pop(key, None)
    else:
        _seen_ready.clear()


def _file_stamp(path: str, memo: dict) -> list:
    if path not in memo:
        try:
            st = os.stat(path)
            memo[path] = [path, st.st_size, int(st.st_mtime)]
        except OSError:
            memo[path] = [path, 0, 0]
    return memo[path]


def window_dict(data: dict, start: int, end: int, burn_subs: bool) -> dict:
    """Снимок проекта, в котором остался только кусок [start, end), сдвинутый к нулю.

    Клипы не обрезаются — только сдвигаются (могут начинаться раньше нуля): так анимации и ключи считаются
    от настоящего начала субтитра или маски. Звук и то, что на картинку не влияет, выбрасывается: правка
    громкости не должна заставлять перерендеривать видео."""
    tracks = []
    has_subs = False
    for track in data["tracks"]:
        kind = track.get("kind", "video")
        hidden = bool(track.get("hidden"))
        if kind == "audio" or (hidden and kind != "masks") or (kind == "subs" and not burn_subs):
            continue
        clips = []
        for clip in track["clips"]:
            tracker = kind == "masks" and (clip.get("fill") == "tracker" or bool(clip.get("tracker")))
            # трекеры нужны куску целиком (даже со скрытой дорожки): за ними ездят прицепленные объекты
            if tracker or (not hidden and clip["start"] < end and clip["start"] + clip["duration"] > start):
                moved = dict(clip)
                moved["start"] = clip["start"] - start
                moved.pop("link", None)               # связь с аудиоклипом на картинку не влияет
                clips.append(moved)
        if clips:
            has_subs = has_subs or kind in ("subs", "images")
            tracks.append({"kind": kind, "name": "", "clips": clips, "hidden": hidden, "locked": False})
    out = {"version": data.get("version", 1), "width": data["width"], "height": data["height"], "fps": data["fps"],
           "tracks": tracks, "_shift": start, "_duration": end - start, "cover": {"on": False, "path": ""}}
    if has_subs:
        out["style"] = data.get("style", {})          # общий стиль важен только куску, где есть субтитры
        if data.get("subs_mode") == "ass":            # режим ASS: стили и прочее скрипта
            out["subs_mode"], out["ass"] = "ass", data.get("ass")
    watermark = data.get("watermark", {})
    if watermark.get("on") and watermark.get("text"):
        out["watermark"] = watermark
    return out


def _key(window: dict, settings, files: dict) -> str:
    # Отпечаток тот же, что и раньше, но без глубокой копии куска: копировать сотни тысяч чисел масок ради того,
    # чтобы убрать у клипа «id» и подменить путь, — это и была секундная заминка окна после каждой правки.
    stamp = dict(window)
    watermark = stamp.get("watermark")
    if not (watermark and watermark.get("corners")):
        stamp["_shift"] = 0                           # время всего ролика важно только знаку, который ходит по углам
    tracks = []
    for track in stamp["tracks"]:
        clips = []
        for clip in track["clips"]:
            light = {k: v for k, v in clip.items() if k != "id" and not (k in ("mesh", "paint") and v is None) and not (k == "group")
                     and not (k == "hides" and v is True)}   # маски без деформации и с обычным трекером — как раньше
            if light.get("path"):
                light["path"] = _file_stamp(light["path"], files)
            keys = light.get("keys")
            if isinstance(keys, list) and len(keys) > 40:
                # ключи трекера (после слежения — на каждом кадре) входят в каждый кусок целиком: их текст считается
                # один раз на всё планирование, а в отпечаток куска вставляется готовым. Отпечаток тот же самый
                memo = files.setdefault("\0keys", {})
                found = memo.get(id(keys))
                if found is None or found[0] is not keys:
                    found = (keys, f"\0K{len(memo)}\0", json.dumps(keys, ensure_ascii=False, sort_keys=True))
                    memo[id(keys)] = found
                light["keys"] = found[1]
            clips.append(light)
        tracks.append({**track, "clips": clips})
    stamp["tracks"] = tracks
    render = [ENGINE, settings.height, round(float(settings.fps), 4), settings.codec, settings.crf,
              bool(settings.use_gpu), bool(getattr(settings, "quick", False))]
    text = json.dumps([render, stamp], ensure_ascii=False, sort_keys=True)
    for _keys, mark, dumped in (files.get("\0keys") or {}).values():
        quoted = json.dumps(mark, ensure_ascii=False)
        if quoted in text:
            text = text.replace(quoted, dumped)
    return hashlib.sha1(text.encode("utf-8")).hexdigest()[:24]


def usable(data: dict) -> bool:
    """Кусками рендерится всё, кроме проектов с обложкой: её кадр сдвигает весь ролик."""
    cover = data.get("cover", {})
    from .project import blend_used
    return not (cover.get("on") and cover.get("path")) and not blend_used(data)


def plan(data: dict, settings, duration: int, fps: float) -> list[Chunk]:
    """Делит ролик на куски и считает отпечаток каждого."""
    total = max(1, int(math.ceil(duration / 1000.0 * fps - 1e-6)))     # кадр, начавшийся до конца ролика, тоже входит
    per = max(1, int(round(CHUNK_SECONDS * fps)))
    files: dict = {}
    out = []
    for index, first in enumerate(range(0, total, per)):
        frames = min(per, total - first)
        start, end = int(round(first * 1000.0 / fps)), int(round((first + frames) * 1000.0 / fps))
        window = window_dict(data, start, end, settings.burn_subs)
        out.append(Chunk(index, start, end, frames, _key(window, settings, files)))
    return out


def tuning_key(data: dict, settings) -> str:
    return hardware.tuning_key(settings.use_gpu, settings.height or data.get("height", 1080), settings.codec)


def workers_for(data: dict, settings) -> int:
    """Сколько кусков рендерить одновременно — программа решает сама по этому компьютеру.

    Верхнюю границу дают свободная память видеокарты и число ядер, а точное число подбирается по замерам:
    программа пробует соседние значения и оставляет самое быстрое (см. hardware.py).
    С умной заливкой — по одному: нейросеть одна, и памяти она берёт много."""
    for track in data["tracks"]:
        if track.get("kind") == "masks" and not track.get("hidden"):
            if any(clip.get("fill") == "smart" for clip in track["clips"]):
                return 1
    height = settings.height or data.get("height", 1080)
    width = int(round(data.get("width", 1920) * height / max(1, data.get("height", 1080))))
    cap = hardware.limit(settings.use_gpu, width, height)
    start = 2 if settings.use_gpu else max(1, (os.cpu_count() or 2) // 4)
    return hardware.pick(tuning_key(data, settings), cap, start)


def seconds_of(chunk: Chunk) -> float:
    try:
        with open(chunk.meta, encoding="utf-8") as f:
            return float(json.load(f).get("seconds", 0))
    except (OSError, ValueError):
        return 0.0


def render_many(report, ffmpeg: str, data: dict, settings, todo: list[Chunk], width: int, height: int, fps: float,
                on_progress=None) -> None:
    """Рендерит недостающие куски, несколько сразу. Первая же ошибка или отмена останавливает остальные."""
    import threading
    from concurrent.futures import ThreadPoolExecutor

    from .tasks import Cancelled

    if not todo:
        return
    stop = threading.Event()
    count = min(len(todo), workers_for(data, settings))
    key = tuning_key(data, settings)
    done = [0.0] * len(todo)
    lock = threading.Lock()

    def one(n: int) -> None:
        def sub(p: int, text: str = "") -> None:
            with lock:
                done[n] = p / 100.0
                share = sum(done) / len(todo)
            if on_progress:
                on_progress(share, sum(1 for d in done if d >= 1.0))

        def check() -> None:
            if stop.is_set():
                raise Cancelled()
            report.check()
        sub.check = check
        try:
            check()
            render_chunk(sub, ffmpeg, data, settings, todo[n], width, height, fps)
            sub(100)
            if n < len(todo) - (count - 1):               # последние куски идут уже не при полной загрузке — в замер не берём
                hardware.report(key, count, todo[n].frames, seconds_of(todo[n]))
        except BaseException:
            stop.set()
            raise

    with ThreadPoolExecutor(max_workers=count, thread_name_prefix="lassubbik-chunk") as pool:
        futures = [pool.submit(one, n) for n in range(len(todo))]
        errors = [f.exception() for f in futures]            # ждём всех: никто не должен остаться писать в кэш
    real = [e for e in errors if e is not None and not isinstance(e, Cancelled)]
    if real:
        raise real[0]
    if any(isinstance(e, Cancelled) for e in errors):
        raise Cancelled()


def ready_share(data: dict, settings, duration: int, fps: float) -> float:
    parts = plan(data, settings, duration, fps)
    return sum(1 for c in parts if c.ready) / max(1, len(parts))


def render_chunk(report, ffmpeg: str, data: dict, settings, chunk: Chunk, width: int, height: int, fps: float,
                 background: bool = False) -> str:
    """Рендерит один кусок в кэш. Возвращает название кодировщика, которым он сжат.

    background=True — фоновый рендер, пока человек работает: процессор нейросети не отдаём, чтобы программа не тормозила."""
    from .fast_render import fast_render
    from .project import Project

    os.makedirs(CACHE_DIR, exist_ok=True)
    project = Project()
    project.load_dict(window_dict(data, chunk.start, chunk.end, settings.burn_subs))
    part = os.path.join(CACHE_DIR, f"{chunk.key}.{uuid.uuid4().hex[:8]}.tmp.mp4")
    piece = dataclasses.replace(settings, path=part)
    piece.video_only, piece.frames, piece.quiet = True, chunk.frames, True
    piece.background = background
    try:
        result = fast_render(report, ffmpeg, project, piece, width, height, fps)
        os.replace(part, chunk.path)
        with open(chunk.meta, "w", encoding="utf-8") as f:
            json.dump({"encoder": result["encoder"], "frames": chunk.frames, "smart": result.get("smart", ""),
                       "method": result.get("method", ""), "seconds": round(result.get("seconds", 0), 2)}, f, ensure_ascii=False)
        return result["encoder"]
    finally:
        for leftover in (part, part + ".part.mp4"):
            if os.path.exists(leftover):
                try:
                    os.remove(leftover)
                except OSError:
                    pass


def encoder_of(chunk: Chunk) -> str:
    try:
        with open(chunk.meta, encoding="utf-8") as f:
            return json.load(f).get("encoder", "")
    except (OSError, ValueError):
        return ""


def touch(chunks: list[Chunk]) -> None:
    """Отмечает куски как нужные сейчас — чистка кэша удаляет самые давние."""
    now = time.time()
    for chunk in chunks:
        for path in (chunk.path, chunk.meta):
            try:
                os.utime(path, (now, now))
            except OSError:
                pass


def trim_cache(keep: set[str] = frozenset()) -> None:
    """Держит кэш в разумных пределах: сначала уходят куски, которыми давно не пользовались."""
    try:
        listing = os.listdir(CACHE_DIR)
    except OSError:
        return
    hour_ago = time.time() - 3600
    for name in listing:                              # недоделанные куски (рендер прервали или программу закрыли)
        if ".tmp." in name:
            path = os.path.join(CACHE_DIR, name)
            try:
                if os.path.getmtime(path) < hour_ago:
                    os.remove(path)
            except OSError:
                pass
    names = [n for n in listing if n.endswith(".mp4") and ".tmp." not in n]
    files = []
    for name in names:
        path = os.path.join(CACHE_DIR, name)
        try:
            st = os.stat(path)
            files.append((st.st_mtime, st.st_size, path, name[:-4]))
        except OSError:
            pass
    total = sum(f[1] for f in files)
    week = time.time() - 7 * 86400
    for mtime, size, path, key in sorted(files):
        if key in keep or (total <= CACHE_LIMIT and mtime > week):
            continue
        for victim in (path, path[:-4] + ".json"):
            try:
                os.remove(victim)
            except OSError:
                pass
        total -= size


def export(report, ffmpeg: str, project, data: dict, settings, width: int, height: int, fps: float, log) -> dict:
    """Готовый ролик из кусков: недостающие дорендериваются, затем всё склеивается без пересжатия и получает звук."""
    from .audio import AudioCache
    from .fast_render import _quote, _run, mix_to_wav

    started = time.time()
    duration = project.duration
    chunks = plan(data, settings, duration, fps)
    missing = [c for c in chunks if not c.ready]
    log(f"\n=== {time.strftime('%Y-%m-%d %H:%M:%S')} · рендер кусками {width}x{height} {fps:g} кадр/с, {duration / 1000:.1f} с: "
        f"кусков {len(chunks)}, готово заранее {len(chunks) - len(missing)}, осталось отрендерить {len(missing)}, "
        f"одновременно {min(max(1, len(missing)), workers_for(data, settings))}")
    render_many(report, ffmpeg, data, settings, missing, width, height, fps,
                lambda share, ready_now: report(int(share * 92), f"Рендер · готово кусков: {ready_now} из {len(missing)}"))
    rendered = time.time()
    encoders = {encoder_of(c) for c in chunks}
    if len(encoders) != 1 or "" in encoders:          # куски сжаты по-разному (видеокарта отказала посреди работы) — так не склеить
        for chunk in chunks:
            for path in (chunk.path, chunk.meta):
                try:
                    os.remove(path)
                except OSError:
                    pass
        raise RuntimeError(f"куски сжаты разными кодировщиками: {sorted(encoders)}")
    touch(chunks)
    folder = tempfile.mkdtemp(prefix="lassubbik_join_")
    ext = os.path.splitext(settings.path)[1]
    tmp = settings.path + ".part" + ext
    try:
        report(93, "Свожу звук…")
        wav = os.path.join(folder, "audio.wav")
        mix_to_wav(lambda p, t="": None, project, AudioCache(), duration, wav, 0.0)
        listing = os.path.join(folder, "chunks.txt")
        with open(listing, "w", encoding="utf-8") as f:
            f.write("ffconcat version 1.0\n")
            for chunk in chunks:
                f.write(f"file '{_quote(chunk.path)}'\nduration {chunk.frames / fps:.6f}\n")
        cmd = [ffmpeg, "-y", "-hide_banner", "-loglevel", "error", "-nostats", "-progress", "pipe:1",
               "-f", "concat", "-safe", "0", "-i", listing, "-i", wav, "-map", "0:v", "-map", "1:a",
               "-c:v", "copy", "-c:a", "aac", "-b:a", "192k", "-t", f"{duration / 1000.0:.3f}"]
        if "265" in next(iter(encoders)) or "hevc" in next(iter(encoders)):
            cmd += ["-tag:v", "hvc1"]
        if ext in (".mp4", ".mov"):
            cmd += ["-movflags", "+faststart"]

        def join_report(p: int, text: str = "") -> None:
            report(94 + p * 6 // 100, "Склеиваю куски…")
        join_report.check = report.check
        _run(join_report, cmd + [tmp], duration, "Склейка")
        os.replace(tmp, settings.path)
    finally:
        shutil.rmtree(folder, ignore_errors=True)
        if os.path.exists(tmp):
            try:
                os.remove(tmp)
            except OSError:
                pass
    trim_cache({c.key for c in chunks})
    took = time.time() - started
    log(f"рендер кусками: дорендеривание {rendered - started:.1f} с, склейка и звук {time.time() - rendered:.1f} с, "
        f"итог {os.path.getsize(settings.path) / 2**20:.1f} МБ за {took:.1f} с")
    encoder = next(iter(encoders))
    ready = len(chunks) - len(missing)
    how: dict = {}
    for chunk in chunks:                              # чем и как быстро рендерились куски — для разбора по журналу
        try:
            with open(chunk.meta, encoding="utf-8") as f:
                info = json.load(f)
            entry = how.setdefault(info.get("method", "?"), [0, 0.0])
            entry[0] += 1
            entry[1] += info.get("seconds", 0)
        except (OSError, ValueError):
            pass
    log("куски: " + "; ".join(f"{name} — {n} шт., в среднем {total / n:.1f} с на кусок" for name, (n, total) in how.items()))
    method = (f"Склейка готовых кусков ({ready} из {len(chunks)} были отрендерены заранее)" if ready
              else "Рендер кусками")
    return {"path": settings.path, "size": os.path.getsize(settings.path), "encoder": encoder, "width": width, "height": height,
            "fps": fps, "seconds": took, "method": method, "gpu_note": "", "notes": [], "smart": "",
            "chunks": (ready, len(chunks))}
