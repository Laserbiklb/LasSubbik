"""Рендер: собирает таймлайн в готовый файл. Субтитры рисуются прямо в кадр (хардсабы).

Картинка берётся с верхнего видимого клипа, звук сводится со всех звуковых дорожек,
субтитры рисует та же функция, что и в окне просмотра, поэтому в файле они выглядят так же.
"""
from __future__ import annotations

import json
import os
import time
from dataclasses import dataclass, replace
from fractions import Fraction

import numpy as np
from PySide6.QtCore import Qt
from PySide6.QtGui import QImage, QPainter

from .audio import RATE, AudioCache, mix
from .fast_render import _log, fast_render, find_ffmpeg, passthrough
from . import chunks, gpu_runtime, hardware
from .inpaint import Inpainter, apply_smart_yuv
from .masks import apply_yuv, blur_groups
from .models import LAMA
from .project import blend_used, FrameGrid, Project
from .subtitles import draw_subtitle, filled_box
from .tasks import Cancelled

HEIGHTS = {"Как в проекте": 0, "720p": 720, "1080p": 1080, "1440p (2K)": 1440, "2160p (4K)": 2160}
FPS_CHOICES = {"Как в проекте": 0.0, "24": 24.0, "25": 25.0, "30": 30.0, "50": 50.0, "60": 60.0}
FORMATS = {"MP4": ".mp4", "MOV": ".mov", "MKV": ".mkv"}
# качество: чем меньше число, тем лучше картинка и больше файл
QUALITY = {"Высокое (большой файл)": 17, "Обычное": 21, "Сжатое (маленький файл)": 26}
CODECS = {"H.264 (открывается везде)": ("libx264", "h264_nvenc"), "H.265 (файл меньше)": ("libx265", "hevc_nvenc")}


@dataclass
class RenderSettings:
    path: str
    height: int = 0            # 0 — как в проекте
    fps: float = 0.0           # 0 — как в проекте
    codec: str = "H.264 (открывается везде)"
    crf: int = 21
    burn_subs: bool = True
    use_gpu: bool = False
    quick: bool = False        # самый быстрый режим кодировщика: рендер быстрее, файл при том же качестве больше
    allow_fast: bool = True    # False — не использовать FFmpeg (нужно для проверок запасного рендера)
    chunked: bool = True       # рендер кусками с запоминанием: готовые куски берутся из кэша, ролик склеивается
    ass_exact: bool = False    # режим ASS: True — вшивать той же libass, что и в окне просмотра (точно, но медленнее)
    span: tuple | None = None  # рендер только отрезка (начало, конец) в мс — клавиши I и O на таймлайне


def saved_settings(saved: dict, path: str = "") -> RenderSettings:
    """Настройки рендера из того, что в прошлый раз выбрали в окне «Рендер» (ими же пользуется фоновый рендер)."""
    return RenderSettings(
        path=path, height=HEIGHTS.get(saved.get("height"), 0), fps=FPS_CHOICES.get(saved.get("fps"), 0.0),
        codec=saved.get("codec") if saved.get("codec") in CODECS else next(iter(CODECS)),
        crf=QUALITY.get(saved.get("quality"), QUALITY["Обычное"]), burn_subs=bool(saved.get("burn_subs", True)),
        use_gpu=bool(saved.get("use_gpu", True)) and gpu_available(), quick=bool(saved.get("quick", False)),
        ass_exact=bool(saved.get("ass_exact", False)))


def card_encoder(codec: str) -> str | None:
    """Кодировщик видеокарты для выбранного кодека, который здесь работает: NVENC (NVIDIA), AMF (AMD)
    или QuickSync (Intel). Программа сама знает, какие видеокарты стоят, и пробует только их. None — ни один не годится."""
    family = "hevc" if "265" in CODECS[codec][0] else "h264"
    return hardware.hw_encoder(find_ffmpeg(), family)


def gpu_available() -> bool:
    """Можно ли сжимать видео видеокартой на этом компьютере. Проверяется делом, а не по названию карты."""
    if find_ffmpeg() is None:           # FFmpeg ещё не скачан — проверить нечем: решаем по тому, есть ли NVIDIA
        return bool(hardware.gpu())
    return card_encoder(next(iter(CODECS))) is not None


def encoder_options(name: str, crf: int, quick: bool) -> list[dict]:
    """Настройки кодировщика видеокарты (от лучших к простым — если драйвер какие-то не понимает)."""
    q = str(crf + 2)
    if name.endswith("_amf"):
        return [{"quality": "speed" if quick else "balanced", "rc": "cqp", "qp_i": q, "qp_p": q, "qp_b": q},
                {"rc": "cqp", "qp_i": q, "qp_p": q}, {}]
    if name.endswith("_qsv"):
        return [{"preset": "veryfast" if quick else "medium", "global_quality": q}, {"global_quality": q}, {}]
    return [{"preset": "p1" if quick else "p4", "rc": "vbr", "cq": q, "b": "0"}, {"rc": "vbr", "cq": q}, {}]


def output_size(project: Project, height: int) -> tuple[int, int]:
    h = height or project.height
    w = int(round(project.width * h / max(1, project.height)))
    return max(2, w - w % 2), max(2, h - h % 2)       # кодировщикам нужны чётные размеры


class ClipReader:
    """Читает кадры одного исходника подряд. Назад не перематывает без нужды."""

    def __init__(self, path: str) -> None:
        import av
        self.container = av.open(path)
        self.stream = self.container.streams.video[0]
        self.stream.thread_type = "AUTO"
        self.frames = None
        self.current = None
        self.next = None

    def _seek(self, ms: int) -> None:
        self.container.seek(int(max(0, ms) * 1000), backward=True)
        self.frames = self.container.decode(self.stream)
        self.current = self.next = None

    def frame_at(self, ms: int):
        """Кадр, который показывается в момент ms исходника."""
        target = ms / 1000.0
        if self.frames is None or (self.current is not None and (self.current.time or 0) > target + 0.001) \
                or (self.current is not None and target - (self.current.time or 0) > 3.0):
            self._seek(ms)
        while True:
            if self.next is None:
                self.next = next(self.frames, None)
                if self.next is None:
                    return self.current
            if self.current is None or (self.next.time or 0) <= target + 0.001:
                self.current, self.next = self.next, None
                continue
            return self.current

    def close(self) -> None:
        self.container.close()


def _planes(frame) -> list[np.ndarray]:
    """Плоскости кадра yuv420p как массивы, в которые можно писать: яркость и две цветовые (вдвое меньше)."""
    out = []
    for i, plane in enumerate(frame.planes[:3]):
        h = frame.height if i == 0 else (frame.height + 1) // 2
        w = frame.width if i == 0 else (frame.width + 1) // 2
        out.append(np.frombuffer(plane, dtype=np.uint8).reshape(-1, plane.line_size)[:h, :w])
    return out


def compose_frame(project: Project, readers: dict, t: int, width: int, height: int):
    """Кадр таймлайна в момент t в размере выхода (yuv420p, можно менять) или None, если видео в этом месте нет."""
    import av
    clip = project.top_clip_at(t)
    if clip is None:
        return None
    reader = readers.get(clip.path)
    if reader is None:
        reader = readers[clip.path] = ClipReader(clip.path)
    source = reader.frame_at(clip.src_in + (t - clip.start))
    if source is None:
        return None
    if abs(source.width * height - source.height * width) <= max(width, height):
        frame = source.reformat(width, height, "yuv420p")
        if frame is source:                     # кадр исходника трогать нельзя: он может понадобиться ещё раз
            frame = av.VideoFrame.from_ndarray(source.to_ndarray(), format="yuv420p")
        return frame
    scale = min(width / source.width, height / source.height)       # другие пропорции: вписываем в чёрный кадр
    fw = min(width, max(2, int(source.width * scale)) // 2 * 2)
    fh = min(height, max(2, int(source.height * scale)) // 2 * 2)
    frame = _black_frame(width, height)
    x, y = (width - fw) // 4 * 2, (height - fh) // 4 * 2
    small, big = _planes(source.reformat(fw, fh, "yuv420p")), _planes(frame)
    big[0][y:y + fh, x:x + fw] = small[0]
    big[1][y // 2:(y + fh) // 2, x // 2:(x + fw) // 2] = small[1]
    big[2][y // 2:(y + fh) // 2, x // 2:(x + fw) // 2] = small[2]
    return frame


def _black_frame(width: int, height: int):
    import av
    frame = av.VideoFrame(width, height, "yuv420p")
    y, u, v = _planes(frame)
    y[:] = 16
    u[:] = 128
    v[:] = 128
    return frame


def _yuv_to_rgb(y: np.ndarray, u: np.ndarray, v: np.ndarray, hd: bool) -> np.ndarray:
    """Кусок кадра в «телевизионном» YUV → RGB 0…1 (цвет уже растянут на полный размер)."""
    y, u, v = (y.astype(np.float32) - 16) / 219.0, (u.astype(np.float32) - 128) / 224.0, (v.astype(np.float32) - 128) / 224.0
    if hd:
        r, g, b = y + 1.5748 * v, y - 0.18732 * u - 0.46812 * v, y + 1.8556 * u
    else:
        r, g, b = y + 1.402 * v, y - 0.344136 * u - 0.714136 * v, y + 1.772 * u
    return np.clip(np.stack([r, g, b], axis=-1), 0.0, 1.0)


def _rgb_to_yuv(rgb: np.ndarray, hd: bool):
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    if hd:
        y = 0.2126 * r + 0.7152 * g + 0.0722 * b
        u, v = (b - y) / 1.8556, (r - y) / 1.5748
    else:
        y = 0.299 * r + 0.587 * g + 0.114 * b
        u, v = (b - y) / 1.772, (r - y) / 1.402
    return 16 + 219 * y, 128 + 224 * u, 128 + 224 * v


def blend_rgb(mode: str, cb: np.ndarray, cs: np.ndarray) -> np.ndarray:
    """Способ смешивания (как в Qt и в CSS): cb — кадр, cs — цвет надписи, оба 0…1."""
    if mode == "multiply":
        return cb * cs
    if mode == "screen":
        return cb + cs - cb * cs
    if mode == "overlay":
        return np.where(cb <= 0.5, 2 * cb * cs, 1 - 2 * (1 - cb) * (1 - cs))
    if mode == "soft_light":
        d = np.where(cb <= 0.25, ((16 * cb - 12) * cb + 4) * cb, np.sqrt(cb))
        return np.where(cs <= 0.5, cb - (1 - 2 * cs) * cb * (1 - cb), cb + (2 * cs - 1) * (d - cb))
    return cs


def _draw_items(items: list[tuple[str, dict]], width: int, height: int) -> QImage:
    image = QImage(width, height, QImage.Format.Format_ARGB32_Premultiplied)
    image.fill(0)
    painter = QPainter(image)
    for text, style in items:
        draw_subtitle(painter, text, style, width, height)
    painter.end()
    return image


class _BlendPart:
    """Надпись, которая смешивается с кадром: её цвет считается вместе с цветом видео под ней на каждом кадре."""

    def __init__(self, mode: str, image: QImage, width: int, height: int, hd: bool) -> None:
        self.mode, self.hd = mode, hd
        pixels = np.frombuffer(image.constBits(), dtype=np.uint8).reshape(height, image.bytesPerLine())
        pixels = pixels[:, : width * 4].reshape(height, width, 4)
        box = filled_box(pixels)
        self.empty = box is None
        if self.empty:
            return
        self.y0, self.x0 = box[1] & ~1, box[0] & ~1
        self.y1 = min(height - height % 2, (box[3] + 1) & ~1)
        self.x1 = min(width - width % 2, (box[2] + 1) & ~1)
        crop = pixels[self.y0:self.y1, self.x0:self.x1].astype(np.float32) / 255.0
        self.alpha = crop[..., 3:4]
        self.color = np.where(self.alpha > 0, crop[..., 2::-1] / np.maximum(self.alpha, 1e-6), 0.0).clip(0, 1)

    def apply(self, frame) -> None:
        if self.empty:
            return
        y, u, v = _planes(frame)
        cy0, cy1, cx0, cx1 = self.y0 // 2, self.y1 // 2, self.x0 // 2, self.x1 // 2
        py = y[self.y0:self.y1, self.x0:self.x1]
        pu, pv = u[cy0:cy1, cx0:cx1], v[cy0:cy1, cx0:cx1]
        up = np.repeat(np.repeat(pu, 2, axis=0), 2, axis=1)
        vp = np.repeat(np.repeat(pv, 2, axis=0), 2, axis=1)
        cb = _yuv_to_rgb(py, up, vp, self.hd)
        out = (1 - self.alpha) * cb + self.alpha * blend_rgb(self.mode, cb, self.color)
        ny, nu, nv = _rgb_to_yuv(out, self.hd)
        py[:] = np.clip(np.round(ny), 0, 255).astype(np.uint8)

        def half(m: np.ndarray) -> np.ndarray:
            return m.reshape(m.shape[0] // 2, 2, m.shape[1] // 2, 2).mean(axis=(1, 3))
        pu[:] = np.clip(np.round(half(nu)), 0, 255).astype(np.uint8)
        pv[:] = np.clip(np.round(half(nv)), 0, 255).astype(np.uint8)


class Overlay:
    """Субтитры, нарисованные один раз и готовые к наложению на кадр.

    Рисование текста с обводкой, тенью и сиянием — самая дорогая операция рендера. Поэтому картинка
    субтитров рисуется один раз на реплику, обрезается до занятой области и заранее переводится
    в цветовой формат видео. На каждом кадре остаётся только смешать небольшой прямоугольник.
    Надписи со смешиванием (умножение, перекрытие…) кладутся отдельно и по порядку — им нужен цвет кадра.
    """

    def __init__(self, items: list[tuple[str, dict]], width: int, height: int, hd: bool, image: QImage | None = None) -> None:
        from .subtitles import blend_of
        self.parts: list = []
        if image is None:                        # image — готовая картинка (режим ASS: её рисует libass)
            group: list = []
            end = ("", {"blend": "__end"})
            for item in items + [end]:
                text, style = item
                mode = "__end" if item is end else blend_of(style)
                if mode == "normal":                    # обычные надписи, рисунки и маски цветом — одной картинкой
                    group.append((text, style))
                    continue
                if group:
                    self.parts.append(_YuvPart(_draw_items(group, width, height), width, height, hd))
                    group = []
                if mode not in ("normal", "__end"):
                    plain = {**style, "blend": "normal"}
                    self.parts.append(_BlendPart(mode, _draw_items([(text, plain)], width, height), width, height, hd))
        else:
            self.parts.append(_YuvPart(image, width, height, hd))
        self.parts = [part for part in self.parts if not part.empty]
        self.empty = not self.parts

    def apply(self, frame) -> None:
        for part in self.parts:
            part.apply(frame)


class _YuvPart:
    def __init__(self, image: QImage, width: int, height: int, hd: bool) -> None:
        pixels = np.frombuffer(image.constBits(), dtype=np.uint8).reshape(height, image.bytesPerLine())
        pixels = pixels[:, : width * 4].reshape(height, width, 4)       # порядок B, G, R, A; цвета уже умножены на A
        box = filled_box(pixels)
        self.empty = box is None
        if self.empty:
            return
        self.y0, self.x0 = box[1] & ~1, box[0] & ~1                                  # границы чётные: цвет хранится
        self.y1 = min(height - height % 2, (box[3] + 1) & ~1)                        # в видео с шагом в 2 пикселя
        self.x1 = min(width - width % 2, (box[2] + 1) & ~1)
        crop = pixels[self.y0:self.y1, self.x0:self.x1].astype(np.float32)
        b, g, r, a = crop[..., 0], crop[..., 1], crop[..., 2], crop[..., 3] / 255.0
        if hd:      # стандарт цвета BT.709 для HD, BT.601 для маленьких кадров
            y = 16 * a + 0.18259 * r + 0.61423 * g + 0.06201 * b
            u = 128 * a - 0.10064 * r - 0.33857 * g + 0.43922 * b
            v = 128 * a + 0.43922 * r - 0.39894 * g - 0.04027 * b
        else:
            y = 16 * a + 0.25679 * r + 0.50413 * g + 0.09791 * b
            u = 128 * a - 0.14822 * r - 0.29099 * g + 0.43922 * b
            v = 128 * a + 0.43922 * r - 0.36779 * g - 0.07143 * b

        def half(m: np.ndarray) -> np.ndarray:
            # среднее по квадратам 2×2. Складываем в том же порядке, что и прежний reshape(...).mean(...), —
            # числа выходят те же до бита, а считается в несколько раз быстрее
            return ((m[0::2, 0::2] + m[0::2, 1::2]) + (m[1::2, 0::2] + m[1::2, 1::2])) * np.float32(0.25)

        def fixed(m: np.ndarray) -> np.ndarray:
            return np.clip(np.round(m * 256.0), 0, 65535).astype(np.uint16)

        self.keep_y, self.add_y = fixed(1.0 - a), fixed(y)
        self.keep_c, self.add_u, self.add_v = fixed(1.0 - half(a)), fixed(half(u)), fixed(half(v))

    def apply(self, frame) -> None:
        if self.empty:
            return
        y, u, v = _planes(frame)
        part = y[self.y0:self.y1, self.x0:self.x1]
        part[:] = ((part.astype(np.uint32) * self.keep_y + self.add_y) >> 8).astype(np.uint8)
        cy0, cy1, cx0, cx1 = self.y0 // 2, self.y1 // 2, self.x0 // 2, self.x1 // 2
        for plane, add in ((u, self.add_u), (v, self.add_v)):
            part = plane[cy0:cy1, cx0:cx1]
            part[:] = ((part.astype(np.uint32) * self.keep_c + add) >> 8).astype(np.uint8)


def _try_encoder(name: str, options: dict, width: int, height: int, rate: Fraction) -> str:
    """Пробный запуск кодировщика отдельно от файла. Возвращает пустую строку или текст ошибки."""
    import av
    try:
        ctx = av.CodecContext.create(name, "w")
        ctx.width, ctx.height, ctx.pix_fmt = width, height, "yuv420p"
        ctx.time_base = 1 / rate
        ctx.framerate = rate
        ctx.options = dict(options)
        ctx.open()
        return ""
    except Exception as exc:  # noqa: BLE001
        return str(exc) or exc.__class__.__name__


def _open_video_stream(container, settings: RenderSettings, width: int, height: int, rate: Fraction):
    """Создаёт видеопоток. Возвращает (поток, имя кодировщика, почему не запустилась видеокарта)."""
    software = CODECS[settings.codec][0]
    on_card = card_encoder(settings.codec) or CODECS[settings.codec][1]
    # быстрые настройки сжатия: файл чуть больше, зато кодирование в разы быстрее «средних»
    name, options = software, {"crf": str(settings.crf), "preset": "superfast" if settings.quick else "veryfast"}
    gpu_note = ""
    if settings.use_gpu:
        for attempt in encoder_options(on_card, settings.crf, settings.quick):
            gpu_note = _try_encoder(on_card, attempt, width, height, rate)
            if not gpu_note:
                name, options = on_card, attempt
                break
    stream = container.add_stream(name, rate=rate)
    stream.width, stream.height, stream.pix_fmt = width, height, "yuv420p"
    if name == "libx265":
        options = {**options, "x265-params": "log-level=error"}
    stream.options = options
    if name.startswith(("libx265", "hevc_")):
        stream.codec_context.codec_tag = "hvc1"      # чтобы H.265 открывался в плеерах Apple
    return stream, name, gpu_note


def span_dict(data: dict, start: int, end: int) -> dict:
    """Снимок проекта, где остался только отрезок [start, end), сдвинутый к нулю, — для рендера отрезка.

    Видео и звук обрезаются по краям отрезка (сдвигается место в исходнике). Субтитры, маски, рисунки и картинки
    только сдвигаются и могут начинаться раньше нуля — так их анимации и ключи считаются от настоящего начала;
    лишнее отрежет длина ролика. Время всего ролика (знак по углам) помнит _shift, как у рендера кусками."""
    import copy
    out = copy.deepcopy(data)
    for track in out["tracks"]:
        kind = track.get("kind", "video")
        clips = []
        for clip in track["clips"]:
            c0, c1 = clip["start"], clip["start"] + clip["duration"]
            tracker = kind == "masks" and (clip.get("fill") == "tracker" or bool(clip.get("tracker")))
            if (c1 <= start or c0 >= end) and not tracker:
                continue
            if kind in ("video", "audio"):
                cut = max(0, start - c0)
                clip["src_in"] = clip["src_in"] + cut
                clip["start"] = max(c0, start) - start
                clip["duration"] = min(c1, end) - max(c0, start)
            else:
                clip["start"] = c0 - start
            clips.append(clip)
        track["clips"] = clips
    out["markers"] = [m - start for m in data.get("markers", []) if start <= m < end]
    out["cover"] = {"on": False, "path": ""}         # обложка — первый кадр всего ролика, не отрезка
    out["_shift"], out["_duration"] = start, end - start
    out.pop("range", None)
    return out


def render(report, project_data: dict, settings: RenderSettings) -> dict:
    """Фоновая задача. project_data — снимок проекта (Project.to_dict), чтобы правки в окне не мешали рендеру."""
    import av

    if settings.span:                     # только отрезок: дальше рендер такой же, как у целого ролика
        project_data = span_dict(project_data, int(settings.span[0]), int(settings.span[1]))
        settings = replace(settings, span=None, chunked=False)

    project = Project()
    project.load_dict(project_data)
    inpainter = None                      # сеть умной заливки загружается при первой такой маске
    cache = AudioCache()
    duration = project.duration
    if duration <= 0:
        raise RuntimeError("Таймлайн пуст.")
    missing = sorted({c.name for c in project.video_clips + project.audio_clips if not os.path.exists(c.path)})
    if missing:
        raise RuntimeError("Не найдены исходные файлы:\n" + "\n".join(missing))

    width, height = output_size(project, settings.height)
    fps = settings.fps or project.fps or 30.0
    rate = Fraction(fps).limit_denominator(1001)
    # Сначала быстрый путь через FFmpeg. Если его нет или он не справился — запасной рендер ниже.
    fast_error = ""
    ffmpeg = find_ffmpeg() if settings.allow_fast else None
    if ffmpeg and blend_used(project_data):
        _log(f"\n=== {time.strftime('%Y-%m-%d %H:%M:%S')} · текст смешивается с кадром, работает покадровый рендер")
        ffmpeg = None
    if ffmpeg and len(blur_groups(project.visible_masks)) > 4:
        _log(f"\n=== {time.strftime('%Y-%m-%d %H:%M:%S')} · слишком много разных размытий, работает покадровый рендер")
        ffmpeg = None
    if ffmpeg and settings.use_gpu and card_encoder(settings.codec) is None:
        # кодировщик видеокарты на этом компьютере не запускается — сразу работаем процессором, без пробных попыток
        settings = replace(settings, use_gpu=False)
        _log(f"\n=== {time.strftime('%Y-%m-%d %H:%M:%S')} · кодировщик видеокарты здесь не работает, рендер идёт процессором")
    # Самый быстрый путь: если в кадре ничего не меняется, видео не пересжимается вовсе.
    if ffmpeg and settings.chunked:
        try:
            copied = passthrough(report, ffmpeg, project, settings, width, height, fps)
            if copied:
                return copied
        except Cancelled:
            raise
        except Exception as exc:  # noqa: BLE001 — не вышло: рендерим как обычно
            _log(f"без пересжатия не удалось, рендерю как обычно: {exc}")
    # Склейка из готовых кусков: имеет смысл, когда фоновый рендер успел подготовить хотя бы половину ролика.
    # С пустым кэшем быстрее отрендерить целиком — у каждого куска есть свои накладные расходы на запуск.
    if (ffmpeg and settings.chunked and chunks.usable(project_data)
            and chunks.ready_share(project_data, settings, duration, fps) >= chunks.MIN_READY):
        try:
            return chunks.export(report, ffmpeg, project, project_data, settings, width, height, fps, _log)
        except Cancelled:
            raise
        except Exception as exc:  # noqa: BLE001 — кусками не вышло: рендерим целиком, как раньше
            _log(f"рендер кусками не удался, рендерю целиком: {exc}")
    if ffmpeg:
        try:
            return fast_render(report, ffmpeg, project, settings, width, height, fps)
        except Cancelled:
            raise
        except Exception as exc:  # noqa: BLE001
            fast_error = str(exc)
            _log(f"быстрый рендер не удался, включаю запасной: {fast_error}")
    else:
        _log(f"\n=== {time.strftime('%Y-%m-%d %H:%M:%S')} · FFmpeg не найден, работает запасной рендер")
    total = max(1, int(round(duration / 1000.0 * fps)))
    grid = FrameGrid(fps, project.time_shift)
    tmp = settings.path + ".part" + os.path.splitext(settings.path)[1]
    readers: dict[str, ClipReader] = {}
    overlays: dict[tuple, Overlay] = {}
    ass_track = None
    ass_cache: list = [None, None]
    if project.subs_mode == "ass" and settings.burn_subs and project.subs:
        from . import ass_mode, libass
        ass_track = libass.AssRenderer()
        ass_track.set_script(ass_mode.build_script(project, offset=project.time_shift))
    hd = height >= 720
    gpu_note = ""
    started = time.time()
    encoder = ""
    done = False
    try:
        with av.open(tmp, "w") as out:
            vstream, encoder, gpu_note = _open_video_stream(out, settings, width, height, rate)
            astream = out.add_stream("aac", rate=RATE)
            astream.layout = "stereo"
            astream.bit_rate = 192_000
            resampler = av.AudioResampler(format=astream.format.name, layout="stereo", rate=RATE,
                                          frame_size=astream.codec_context.frame_size or 1024)
            audio_pos = 0
            audio_shift = 0                     # на столько отсчётов звук сдвинут вперёд из-за кадра обложки

            def push_audio(until: int, flush: bool = False) -> None:
                nonlocal audio_pos
                if until > audio_pos:
                    data = mix(project, cache, audio_pos, until - audio_pos)
                    frame = av.AudioFrame.from_ndarray(np.ascontiguousarray(data.reshape(1, -1)), format="s16", layout="stereo")
                    frame.sample_rate = RATE
                    frame.pts = audio_pos + audio_shift
                    frame.time_base = Fraction(1, RATE)
                    audio_pos = until
                    for part in resampler.resample(frame):
                        out.mux(astream.encode(part))
                if flush:
                    for part in resampler.resample(None):
                        out.mux(astream.encode(part))
                    out.mux(astream.encode(None))

            lead = 0
            cover = project.cover_path
            if cover:                           # обложка: один кадр перед роликом и столько же тишины в звуке
                picture = QImage(cover).convertToFormat(QImage.Format.Format_RGB888)
                if not picture.isNull():
                    canvas = QImage(width, height, QImage.Format.Format_RGB888)
                    canvas.fill(0)
                    fitted = picture.scaled(width, height, Qt.AspectRatioMode.KeepAspectRatio,
                                            Qt.TransformationMode.SmoothTransformation)
                    painter = QPainter(canvas)
                    painter.drawImage((width - fitted.width()) // 2, (height - fitted.height()) // 2, fitted)
                    painter.end()
                    rgb = np.frombuffer(canvas.constBits(), dtype=np.uint8).reshape(height, canvas.bytesPerLine())
                    rgb = np.ascontiguousarray(rgb[:, : width * 3].reshape(height, width, 3))
                    first = av.VideoFrame.from_ndarray(rgb, format="rgb24").reformat(width, height, "yuv420p")
                    first.pts = 0
                    first.time_base = 1 / rate
                    out.mux(vstream.encode(first))
                    silence = np.zeros((1, int(round(RATE / fps)) * 2), dtype=np.int16)
                    quiet = av.AudioFrame.from_ndarray(silence, format="s16", layout="stereo")
                    quiet.sample_rate = RATE
                    quiet.pts = 0
                    quiet.time_base = Fraction(1, RATE)
                    for part in resampler.resample(quiet):
                        out.mux(astream.encode(part))
                    audio_shift = silence.shape[1] // 2
                    lead = 1
            for index in range(total):
                if index % 10 == 0:
                    spent = time.time() - started
                    speed = index / spent if spent > 0.5 else 0.0
                    text = f"Кадр {index + 1} из {total}"
                    if speed > 0:
                        left = (total - index) / speed
                        eta = f"{int(left // 60)} мин {int(left % 60)} с" if left >= 60 else f"{int(left) + 1} с"
                        text += f" · {speed:.0f} кадр/с · осталось {eta}"
                    report(int(index / total * 100), text)
                t = grid.time(index)                    # то же время кадра, что в окне просмотра
                clip = project.top_clip_at(t)
                # субтитры, картинки, рисунки и водяной знак: (текст, стиль) — по порядку дорожек; маска с заливкой
                # цветом, поднятая над надписью, рисуется вместе с ними, остальные закрашиваются прямо в кадре
                # маски с заливкой цветом — всегда вместе с надписями, по порядку дорожек (как в быстром рендере):
                # маска, размытие или трекер выше по дорожкам закрывают их так же, как надписи
                subs = project.draw_items(t, settings.burn_subs, True)
                frame_masks = [(m, project.mask_box(m, t)) for m in project.masks_at(t) if m.fill != "color"]
                source = None
                if clip is not None:
                    reader = readers.get(clip.path)
                    if reader is None:
                        reader = readers[clip.path] = ClipReader(clip.path)
                    source = reader.frame_at(clip.src_in + (t - clip.start))

                if source is None:
                    frame = _black_frame(width, height)
                elif abs(source.width * height - source.height * width) <= max(width, height):
                    frame = source.reformat(width, height, "yuv420p")
                    if (subs or frame_masks) and frame is source:    # кадр исходника трогать нельзя: он может понадобиться ещё раз
                        frame = av.VideoFrame.from_ndarray(source.to_ndarray(), format="yuv420p")
                else:                               # другие пропорции: вписываем картинку в чёрный кадр
                    scale = min(width / source.width, height / source.height)
                    fw = min(width, max(2, int(source.width * scale)) // 2 * 2)
                    fh = min(height, max(2, int(source.height * scale)) // 2 * 2)
                    frame = _black_frame(width, height)
                    x, y = (width - fw) // 4 * 2, (height - fh) // 4 * 2
                    small = _planes(source.reformat(fw, fh, "yuv420p"))
                    big = _planes(frame)
                    big[0][y:y + fh, x:x + fw] = small[0]
                    big[1][y // 2:(y + fh) // 2, x // 2:(x + fw) // 2] = small[1]
                    big[2][y // 2:(y + fh) // 2, x // 2:(x + fw) // 2] = small[2]
                if frame_masks and source is not None:      # маски закрывают картинку, надписи ложатся поверх них
                    smart = [pair for pair in frame_masks if pair[0].fill == "smart"]
                    if smart and LAMA.ready:
                        inpainter = inpainter or Inpainter()
                        apply_smart_yuv(_planes(frame), smart, width, height, hd, inpainter, report.check)
                    apply_yuv(_planes(frame), frame_masks, width, height, hd)
                if subs:
                    key = tuple((text, json.dumps(style, sort_keys=True)) for text, style in subs)
                    overlay = overlays.get(key)
                    if overlay is None:
                        if len(overlays) > 16:
                            overlays.clear()
                        overlay = overlays[key] = Overlay(subs, width, height, hd)
                    overlay.apply(frame)
                if ass_track is not None:              # режим ASS: кадр субтитров рисует libass
                    res = ass_track.render(t + project.time_shift, width, height, (width, height))
                    if res is not None:
                        if ass_cache[0] is not res:
                            arr, ax, ay = res
                            full = np.zeros((height, width, 4), dtype=np.uint8)
                            full[ay:ay + arr.shape[0], ax:ax + arr.shape[1]] = arr
                            img = QImage(full.data, width, height, width * 4, QImage.Format.Format_ARGB32_Premultiplied).copy()
                            ass_cache[:] = [res, Overlay([], width, height, hd, img)]
                        if not ass_cache[1].empty:
                            ass_cache[1].apply(frame)
                frame.pts = index + lead
                frame.time_base = 1 / rate
                frame.pict_type = 0        # тип кадра выбирает кодировщик
                out.mux(vstream.encode(frame))
                push_audio(int(round((index + 1) / fps * RATE)))

            push_audio(int(round(duration / 1000.0 * RATE)), flush=True)
            out.mux(vstream.encode(None))
            report(99, "Дописываю файл")
        os.replace(tmp, settings.path)
        done = True
    finally:
        for reader in readers.values():
            reader.close()
        if not done and os.path.exists(tmp):
            try:
                os.remove(tmp)
            except OSError:
                pass
    report(100, "Готово")
    smart_note = ""
    if inpainter is not None:
        smart_note = f"умная заливка считалась на: {inpainter.device}, запусков сети: {inpainter.runs}"
        if not inpainter.gpu and gpu_runtime.last_note:
            smart_note += f" (видеокарта не завелась: {gpu_runtime.last_note})"
        inpainter.close()
    _log(f"запасной рендер: {encoder}, {time.time() - started:.1f} с, {os.path.getsize(settings.path) / 2**20:.1f} МБ. {smart_note}")
    return {"path": settings.path, "size": os.path.getsize(settings.path), "encoder": encoder,
            "width": width, "height": height, "fps": fps, "seconds": time.time() - started,
            "method": "Запасной рендер", "notes": [fast_error] if fast_error else [], "smart": smart_note,
            "gpu_note": gpu_note if settings.use_gpu and not encoder.endswith(hardware.HW_SUFFIXES) else ""}
