"""Модель проекта: дорожки, клипы, сохранение в файл .lassubbik (JSON)."""
from __future__ import annotations

import math

import copy
import json
import os
import pickle
import uuid
from bisect import bisect_right
from operator import itemgetter
from dataclasses import asdict, dataclass, field, replace

_T, _BOX = itemgetter("t"), itemgetter("box")     # время и рамка ключа — без лямбды в горячих местах

FORMAT_VERSION = 2
MIN_CLIP_MS = 100
MIN_CUT_MS = 1           # разрезать можно где угодно: хоть в миллисекунде от края


def _new_id() -> str:
    return uuid.uuid4().hex[:8]


def _build(cls, data: dict):
    """Клип из сохранённого проекта; незнакомые поля (из более новой версии программы) пропускаются."""
    known = cls.__dataclass_fields__
    return cls(**{k: v for k, v in data.items() if k in known})


class quiet_gc:
    """На время тяжёлой работы в фоновом потоке откладывает сборку мусора.

    Большой проект — это миллионы мелких объектов; когда фоновый поток создаёт ещё столько же, Python запускает
    полную сборку мусора, и она на десятки миллисекунд останавливает все потоки, включая окно. Мусора здесь нет
    (обычные списки и словари), так что сборку можно спокойно отложить до конца работы."""
    _lock = __import__("threading").Lock()
    _depth = 0
    _was = True

    def __enter__(self):
        import gc
        with quiet_gc._lock:
            if quiet_gc._depth == 0:
                quiet_gc._was = gc.isenabled()
                gc.disable()
            quiet_gc._depth += 1
        return self

    def __exit__(self, *exc):
        import gc
        with quiet_gc._lock:
            quiet_gc._depth -= 1
            if quiet_gc._depth == 0 and quiet_gc._was:
                gc.enable()
        return False


def _track_dict(track) -> dict:
    """Дорожка обычным словарём — то же, что dataclasses.asdict, но в разы быстрее: глубокую копию клипа делает
    pickle, а не обход по одному значению. У проекта с масками от нейросети это сотни тысяч чисел."""
    clips = []
    for clip in track.clips:
        fields = type(clip).__dataclass_fields__
        clips.append(pickle.loads(pickle.dumps({k: v for k, v in vars(clip).items() if k in fields}, 5)))
    return {"name": track.name, "kind": track.kind, "clips": clips, "hidden": track.hidden, "locked": track.locked,
            "height": track.height}


def _num_suffix(clip) -> str:
    """« (1)», « (2)»… — если у клипа есть номер к его нынешнему имени (как у папок в Windows)."""
    return f" ({clip.num})" if clip.num and clip.num_base == clip.base_name else ""


@dataclass
class Clip:
    path: str            # исходный файл
    start: int           # позиция на таймлайне, мс
    src_in: int          # с какого места исходника начинается клип, мс
    duration: int        # длина на таймлайне, мс
    src_duration: int    # полная длина исходника, мс
    id: str = field(default_factory=_new_id)
    link: str = ""       # одинаковая метка у видеоклипа и его звука: они двигаются и режутся вместе
    num: int | None = None   # номер к одинаковым именам: «a.mp4», «a.mp4 (1)», «a.mp4 (2)» (даётся при создании)
    num_base: str = ""       # к какому имени относится номер
    group: str = ""      # одинаковая метка у соединённых клипов («Соединить» на таймлайне): выделяются и двигаются вместе

    @property
    def end(self) -> int:
        return self.start + self.duration

    @property
    def base_name(self) -> str:
        return os.path.basename(self.path)

    @property
    def name(self) -> str:
        return self.base_name + _num_suffix(self)


_PLAIN = None


@dataclass
class Sub:
    """Один субтитр. Ведёт себя на таймлайне как клип."""
    start: int
    duration: int
    text: str
    source: str = ""     # оригинал на английском (заполняется при переводе)
    id: str = field(default_factory=_new_id)
    style: dict | None = None   # свой стиль этой строки; None — общий стиль проекта
    # ключевые кадры движения текста: [{"t": мс от начала субтитра, "offset_x", "margin", "size", "rotation", "opacity"}]
    keys: list = field(default_factory=list)
    # режим ASS: стиль по имени, слой, имя, поля, эффект; over — значения с панели; anim/anim_ms — пресет появления
    ass: dict | None = None
    attach: dict | None = None             # прицеплен к трекеру: {"to": id трекера, "ref": [x, y, угол, размер] при прицеплении}
    group: str = ""      # одинаковая метка у соединённых клипов («Соединить» на таймлайне): выделяются и двигаются вместе

    @property
    def end(self) -> int:
        return self.start + self.duration

    @property
    def name(self) -> str:
        global _PLAIN
        text = self.text
        if self.ass is None and "<" not in text:  # обычный текст без разметки — как есть (имя спрашивают тысячи раз)
            return text.replace("\n", " ") + (" ◆" if self.keys else "")
        if _PLAIN is None:                        # функции подгружаем один раз, а не при каждом обращении
            from .ass_mode import plain_text
            from .richtext import plain
            _PLAIN = (plain, plain_text)
        clean = _PLAIN[1](text) if self.ass is not None else _PLAIN[0](text)
        return clean.replace("\n", " ") + (" ◆" if self.keys else "")

    def values_at(self, t: int) -> dict:
        """Положение, размер, поворот и прозрачность в момент t таймлайна — плавный переход между ключами."""
        if not self.keys:
            return {}
        rel = t - self.start
        keys = self.keys
        if rel <= keys[0]["t"]:
            a = b = keys[0]
        elif rel >= keys[-1]["t"]:
            a = b = keys[-1]
        else:
            a, b = next((x, y) for x, y in zip(keys, keys[1:]) if x["t"] <= rel <= y["t"])
        k = 0.0 if a is b else ease((rel - a["t"]) / max(1, b["t"] - a["t"]), a.get("ease"))
        out = {name: int(round(a[name] + (b[name] - a[name]) * k)) for name in KEY_PROPS}
        for name in a.keys() | b.keys():                # оформление, записанное в ключи: цвета, толщины, переключатели
            if name in EXTRA_PROPS:
                out[name] = _between(a.get(name, b.get(name)), b.get(name, a.get(name)), k)
        for name in LIST_PROPS:                         # перспектива и деформация тоже плавно переходят между ключами
            if name in a and name in b:
                out[name] = [round(x + (y - x) * k, 4) for x, y in zip(a[name], b[name])]
        return out

    def key_near(self, t: int, tolerance: float | None = None) -> dict | None:
        """Ключ на этом же кадре (в пределах половины кадра), а не на соседнем."""
        tolerance = KEY_TOL if tolerance is None else tolerance
        rel = t - self.start
        near = [k for k in self.keys if abs(k["t"] - rel) <= tolerance]
        return min(near, key=lambda k: abs(k["t"] - rel)) if near else None

    def shift_keys(self, t: int, base: dict, values: dict) -> None:
        """Правка анимированного текста на кадре без ключа при выключенной записи: всё движение сдвигается целиком —
        каждый ключ меняется на ту же величину, новых ключей нет."""
        now = self.values_at(t)
        limits = {"opacity": (0, 100), "size": (4, 6000)}
        for name, value in values.items():
            if name in KEY_PROPS:
                delta = int(value) - int(now.get(name, base.get(name, DEFAULT_STYLE[name])))
                lo, hi = limits.get(name, (-10**7, 10**7))
                for key in self.keys:
                    key[name] = int(max(lo, min(hi, int(key.get(name, base.get(name, DEFAULT_STYLE[name]))) + delta)))
            elif name in EXTRA_PROPS and any(name in key for key in self.keys):
                start = base.get(name, DEFAULT_STYLE[name])
                if isinstance(value, (int, float)) and not isinstance(value, bool):     # число — сдвигается, как движение
                    delta = value - now.get(name, start)
                    for key in self.keys:
                        key[name] = type(value)(key.get(name, start) + delta)
                else:                                   # цвет или переключатель «сдвинуть» нельзя — он становится общим
                    for key in self.keys:
                        key[name] = value
        for name, size in LIST_PROPS.items():
            if name in values:
                start = list(base.get(name) or [0.0] * size)
                for key in self.keys:
                    key.setdefault(name, list(start))
                was = now.get(name) or start
                delta = [float(v) - float(w) for v, w in zip(values[name], was)]
                for key in self.keys:
                    key[name] = [round(float(v) + d, 4) for v, d in zip(key[name], delta)]

    def set_key(self, t: int, base: dict, values: dict | None = None) -> dict:
        """Ставит (или правит) ключ в момент t. base — стиль субтитра, из него берётся то, чего в ключах ещё нет.
        Правка (values) при выключенной записи новый ключ не создаёт: на кадре с ключом правится он, на любом
        другом сдвигается всё движение. Без values — это «поставить ключ здесь», он ставится всегда."""
        key = self.key_near(t)
        if key is None and values and self.keys and not RECORD:
            self.shift_keys(t, base, values)
            return self.keys[0]
        if key is None:
            now = self.values_at(t) or {name: int(base.get(name, DEFAULT_STYLE[name])) for name in KEY_PROPS}
            key = {"t": int(max(0, min(self.duration, t - self.start))), **now}
            self.keys.append(key)
            self.keys.sort(key=lambda k: k["t"])
        if values:
            key.update({name: int(v) for name, v in values.items() if name in KEY_PROPS})
            for name, v in values.items():
                if name in EXTRA_PROPS:
                    for k in self.keys:                 # свойство раньше не анимировалось: у остальных ключей — как было
                        k.setdefault(name, base.get(name, DEFAULT_STYLE[name]))
                    key[name] = v
            for name, size in LIST_PROPS.items():
                if name in values:
                    if any(name not in k for k in self.keys):   # раньше не анимировалось: у всех ключей — как было
                        for k in self.keys:
                            k.setdefault(name, list(base.get(name) or [0.0] * size))
                    key[name] = [round(float(v), 4) for v in values[name]]
        return key

    def base_part(self, t: int, values: dict) -> dict:
        """Какая часть правки относится ко всей надписи, а не к ключам. Оформление (цвет, обводка, шрифт…) попадает
        в ключи, только если запись включена, курсор стоит на ключе или это свойство уже анимировано; иначе оно
        меняется у надписи целиком, как у текста без ключей. Место, размер, поворот и прозрачность — всегда ключи."""
        if not self.keys or RECORD or self.key_near(t) is not None:
            return {}
        return {name: v for name, v in values.items()
                if name in EXTRA_PROPS and not any(name in key for key in self.keys)}

    def remove_key(self, t: int) -> bool:
        key = self.key_near(t)
        if key:
            self.keys.remove(key)
        return bool(key)


def _between(a, b, k: float):
    """Значение свойства между двумя ключами: числа и цвета переходят плавно, остальное переключается на втором ключе."""
    if a == b or a is None or b is None:
        return b if a is None else a
    if isinstance(a, bool) or isinstance(b, bool):
        return b if k >= 1 else a
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        return int(round(a + (b - a) * k))
    if isinstance(a, str) and isinstance(b, str) and len(a) == 7 and len(b) == 7 and a[0] == b[0] == "#":
        try:
            x, y = (int(a[i:i + 2], 16) for i in (1, 3, 5)), (int(b[i:i + 2], 16) for i in (1, 3, 5))
            return "#" + "".join(f"{int(round(p + (q - p) * k)):02x}" for p, q in zip(x, y))
        except ValueError:
            pass
    return b if k >= 1 else a


KEY_PROPS = ("offset_x", "margin", "size", "rotation", "opacity")
# свойства-списки чисел, которые между ключами переходят плавно: перспектива (4 угла) и деформация (сетка 4×4 точек)
LIST_PROPS = {"warp": 8, "mesh": 32}
RECORD = False          # кнопка «Запись ключей»: включена — правка на кадре без ключа ставит новый ключ


def set_recording(on: bool) -> None:
    global RECORD
    RECORD = bool(on)

KEY_TOL = 18.0          # «тот же кадр» для ключей, мс: чуть меньше половины кадра; главное окно ставит по частоте ролика


def set_key_frame_rate(fps: float) -> None:
    """Ключ на соседнем кадре — это уже другой ключ: допуск — 45 % длины кадра."""
    global KEY_TOL
    # чуть больше половины кадра: ключ, оказавшийся ровно между кадрами (клип подвинули), находится с ближайшего
    # из них; соседние покадровые ключи при этом не сливаются — до них целый кадр
    KEY_TOL = max(2.0, 0.51 * 1000.0 / max(1.0, float(fps or 30.0)))     # что можно анимировать ключевыми кадрами

# как ехать от ключа к следующему (записывается в ключ "ease"; нет записи — ровно)
EASINGS = {"linear": "Ровно", "ease": "Плавно", "in": "Разгон", "out": "Торможение", "hold": "Скачком"}


def ease(k: float, mode: str | None) -> float:
    """Доля пути между двумя ключами с учётом плавности. k — доля времени (0…1)."""
    k = max(0.0, min(1.0, k))
    if mode == "ease":                          # медленно трогается, разгоняется и мягко останавливается
        return k * k * (3 - 2 * k)
    if mode == "in":                            # трогается медленно, к концу быстро
        return k * k * k
    if mode == "out":                           # начинает быстро, к ключу тормозит
        return 1 - (1 - k) ** 3
    if mode == "hold":                          # стоит до следующего ключа и перескакивает
        return 0.0 if k < 1 else 1.0
    return k


def segment_key(keys: list, rel: int) -> dict | None:
    """Ключ, с которого начинается отрезок, где сейчас стоит курсор (у него и настраивается плавность)."""
    before = [k for k in keys if k["t"] <= rel + 25]
    if not before or len(keys) < 2:
        return None
    key = before[-1]
    return key if key is not keys[-1] else (keys[-2] if abs(key["t"] - rel) <= 25 else None)


DEFAULT_STYLE = {
    "font": "Arial", "size": 56, "bold": True, "italic": False, "color": "#ffffff",
    "outline_on": True, "outline": 4, "outline_color": "#000000",
    "shadow": True, "shadow_offset": 3, "shadow_color": "#000000",
    "shadow_blur": 0,   # размытие тени: 0 — чёткая, больше — мягче
    "box": False, "box_color": "#000000", "box_opacity": 60,
    "box_pad": 20, "box_radius": 8,                 # поля вокруг текста и скругление углов фона
    "glow": False, "glow_color": "#ffffff", "glow_strength": 60, "glow_size": 18,   # сияние вокруг букв
    # градиент: буквы (и отдельно обводка) переливаются от основного цвета ко второму под углом (90° — сверху вниз)
    "grad_on": False, "grad_color": "#ffd400", "grad_angle": 90,
    "vertical": False,                          # буквы столбиком, сверху вниз
    "outline_grad_on": False, "outline_grad_color": "#ff3b8a", "outline_grad_angle": 90,
    "margin": 60,
    "offset_x": 0,      # сдвиг по горизонтали от центра: минус — влево, плюс — вправо
    "rotation": 0,      # поворот текста в градусах
    "letter_spacing": 0,    # добавка к расстоянию между буквами (может быть отрицательной)
    "scale_y": 100, "scale_x": 100,     # высота и ширина букв, %: надпись растягивается от своей нижней середины
    "line_spacing": 100,    # расстояние между строками, % от обычного
    "opacity": 100,     # непрозрачность всего субтитра, %: 100 — сплошной, 0 — невидимый
    "anim": "none",     # появление и исчезновение: none — сразу, fade — плавно, pop — увеличение, slide — выезд снизу
    "anim_ms": 250,     # сколько длится появление (и столько же исчезновение), мс
    # три отдельные анимации, как в CapCut (anim / anim_ms выше — прежняя одна на всё, читается из старых проектов):
    "anim_in": "none", "anim_in_ms": 400,           # ввод и его длительность
    "anim_out": "none", "anim_out_ms": 300,         # вывод и его длительность
    "anim_loop": "none", "anim_loop_speed": 100,    # зациклено и скорость, % (100 — обычная)
    # как надпись ложится на картинку: normal — поверх; multiply, overlay, soft_light, screen — смешивается с кадром
    "blend": "normal",
    "wear": 0, "wear_seed": 1,      # потёртость, %: краска местами стёрта (узор задаёт wear_seed)
}

# Оформление, которое тоже можно записать в ключи (кроме места, размера, поворота и прозрачности — они в KEY_PROPS).
# Появление и исчезновение (anim) — отдельная анимация, в ключи не идёт.
EXTRA_PROPS = frozenset(name for name in DEFAULT_STYLE if name not in KEY_PROPS and not name.startswith("anim"))


def blend_used(data) -> bool:
    """Есть ли в проекте (снимок to_dict) надпись, смешанная с кадром. Такую надпись нельзя заранее нарисовать
    картинкой для FFmpeg — ей нужен каждый кадр видео, поэтому рендер идёт покадрово."""
    if isinstance(data, dict):
        if data.get("subs_mode") == "ass":
            data = {k: v for k, v in data.items() if k != "tracks"}       # в режиме ASS субтитры рисует libass
        if data.get("blend", "normal") not in ("normal", None):
            return True
        # контуры масок, рамки и штрихи — сотни тысяч чисел, смешивания в них не бывает: не заглядываем
        return any(blend_used(v) for k, v in data.items() if isinstance(v, (dict, list)) and k not in _NO_BLEND)
    if isinstance(data, list):
        if data and isinstance(data[0], (int, float, str)):
            return False
        return any(blend_used(v) for v in data)
    return False


_NO_BLEND = frozenset(("points", "box", "strokes", "warp", "mesh", "hint", "markers", "prompt"))


BLENDS = {"normal": "Обычное", "multiply": "Умножение", "overlay": "Перекрытие", "soft_light": "Мягкий свет",
          "screen": "Осветление"}


ANIMATIONS = {"none": "Нет", "fade": "Плавное появление", "pop": "Увеличение", "slide": "Выезд снизу"}     # прежние названия

# Ввод: как надпись появляется. Вывод — те же движения задом наперёд, поэтому подписи у него свои.
ANIM_IN = {"none": "Нет", "fade": "Появление", "zoom_in": "Увеличение", "zoom_out": "Уменьшение", "spring": "Пружинка",
           "slide_up": "Снизу", "slide_down": "Сверху", "slide_left": "Слева", "slide_right": "Справа",
           "spin": "Поворот", "blur": "Размытие", "type": "Машинка", "letters": "По буквам", "words": "По словам",
           "cursor": "Набор с курсором", "drop": "Падение букв", "scatter": "Разброс", "shuffle": "Вразнобой",
           "neon": "Неон", "punch": "Удар", "wipe": "Шторка", "wipe_left": "Шторка справа", "wipe_up": "Шторка снизу",
           "wipe_down": "Шторка сверху", "wipe_mid": "Шторка из центра"}
ANIM_OUT = {"none": "Нет", "fade": "Исчезание", "zoom_in": "Уменьшение", "zoom_out": "Увеличение", "spring": "Пружинка",
            "slide_up": "Вниз", "slide_down": "Вверх", "slide_left": "Влево", "slide_right": "Вправо",
            "spin": "Поворот", "blur": "Размытие", "type": "Машинка", "letters": "По буквам", "words": "По словам",
            "cursor": "Стирание с курсором", "fall": "Падение букв", "lift": "Улёт вверх", "scatter": "Разлёт",
            "shuffle": "Вразнобой", "neon": "Неон", "punch": "Удар", "wipe": "Шторка", "wipe_left": "Шторка справа",
            "wipe_up": "Шторка снизу", "wipe_down": "Шторка сверху", "wipe_mid": "Шторка из центра"}
ANIM_LOOP = {"none": "Нет", "pulse": "Пульс", "shake": "Тряска", "swing": "Покачивание", "bounce": "Прыжки",
             "spin": "Вращение", "float": "Парение", "wave": "Волна", "jitter": "Дрожь букв", "blink": "Мигание",
             "glow": "Мерцание", "rainbow": "Радуга", "neon": "Неон", "colors": "Цветные буквы"}
ANIM_TEXT_ONLY = frozenset(("type", "letters", "words", "cursor", "drop", "fall", "lift", "scatter", "shuffle", "wave", "jitter",
                            "glow", "rainbow", "colors"))    # у картинки букв нет
_LEGACY_ANIM = {"fade": "fade", "pop": "zoom_in", "slide": "slide_up"}


def anim_spec(style: dict) -> tuple:
    """(ввод, мс, вывод, мс, зациклено, скорость %). Прежняя одна анимация (anim) читается как ввод и вывод сразу."""
    kin, kout = style.get("anim_in") or "none", style.get("anim_out") or "none"
    in_ms, out_ms = int(style.get("anim_in_ms", 400) or 400), int(style.get("anim_out_ms", 300) or 300)
    old = _LEGACY_ANIM.get(style.get("anim", "none"))
    if old and kin == "none" and kout == "none":
        kin = kout = old
        in_ms = out_ms = int(style.get("anim_ms", 250) or 250)
    if kin not in ANIM_IN:
        kin = "none"
    if kout not in ANIM_OUT:
        kout = "none"
    loop = style.get("anim_loop") or "none"
    return kin, in_ms, kout, out_ms, loop if loop in ANIM_LOOP else "none", int(style.get("anim_loop_speed", 100) or 100)


def anim_times(style: dict, duration: int) -> tuple[int, int]:
    """Сколько на самом деле длятся ввод и вывод: не дольше половины надписи каждый."""
    _kin, in_ms, _kout, out_ms, _loop, _speed = anim_spec(style)
    half = max(40, duration // 2)
    return max(40, min(in_ms, half)), max(40, min(out_ms, half))


def anim_windows(style: dict, start: int, duration: int) -> list[tuple[int, int]]:
    """Отрезки времени, на которых надпись меняется каждый кадр из-за анимации (для рендера)."""
    kin, _a, kout, _b, loop, _speed = anim_spec(style)
    if loop != "none":
        return [(start, start + duration)]
    in_ms, out_ms = anim_times(style, duration)
    return ([(start, start + in_ms)] if kin != "none" else []) + \
           ([(start + duration - out_ms, start + duration)] if kout != "none" else [])


def _noise(n: float) -> float:
    """Одно и то же «случайное» число −0.5…0.5 для одного и того же n."""
    x = math.sin(n * 12.9898) * 43758.5453
    return x - math.floor(x) - 0.5


def _enter(fx: dict, kind: str, k: float) -> None:
    """Ввод в момент k (0 — ещё не видно, 1 — стоит на месте). Вывод считается им же: k идёт от 1 к 0."""
    ease = 1 - (1 - k) ** 3                         # быстро в начале, мягко в конце
    soon = min(k * 1.5, 1.0)
    if kind == "fade":
        fx["alpha"] *= k
    elif kind == "zoom_in":
        over = 1 + 2.2 * (k - 1) ** 3 + 1.2 * (k - 1) ** 2        # чуть «перелетает» нужный размер и возвращается
        fx["scale"] *= 0.6 + 0.4 * over
        fx["alpha"] *= soon
    elif kind == "zoom_out":
        fx["scale"] *= 1 + 0.6 * (1 - ease)
        fx["alpha"] *= soon
    elif kind == "spring":
        fx["scale"] *= max(0.05, 1 - math.exp(-5 * k) * math.cos(k * math.pi * 3.5))
        fx["alpha"] *= min(k * 4, 1.0)
    elif kind in ("slide_up", "slide_down"):
        fx["dy"] += (1 - ease) * (90 if kind == "slide_up" else -90)
        fx["alpha"] *= soon
    elif kind in ("slide_left", "slide_right"):
        fx["dx"] += (1 - ease) * (-160 if kind == "slide_left" else 160)
        fx["alpha"] *= soon
    elif kind == "spin":
        fx["rot"] += (1 - ease) * -120
        fx["scale"] *= 0.5 + 0.5 * ease
        fx["alpha"] *= soon
    elif kind == "blur":
        fx["blur"] = max(fx["blur"], (1 - k) * 14)
        fx["alpha"] *= min(k * 1.3, 1.0)
    elif kind == "neon":                            # загорается, как неоновая вывеска: пара вспышек — и горит
        fx["alpha"] *= _NEON[min(len(_NEON) - 1, int(k * len(_NEON)))]
    elif kind.startswith("wipe"):                   # шторка: надпись открывается полосой (вывод — закрывается)
        fx["wipe"] = min(fx.get("wipe", 1.0), k * k * (3 - 2 * k))     # ровно, с мягким началом и концом
        fx["wipe_dir"] = kind
    elif kind == "punch":                           # удар: выскакивает крупной и резко садится на место
        fx["scale"] *= 1 + 0.8 * (1 - k) ** 4
        fx["alpha"] *= min(k * 5, 1.0)
    elif kind == "scatter":                         # буквы слетаются из разных мест (вывод — разлетаются)
        fx["letters"] = ("scatter", round(k, 3))
        fx["alpha"] *= min(k * 2.5, 1.0)
    elif kind in ("type", "letters", "words", "cursor", "drop", "fall", "lift", "shuffle"):
        fx["letters"] = ({"type": "type", "letters": "rise"}.get(kind, kind), round(k, 3))


# «Неон»: яркость надписи по ходу включения — короткие вспышки и провалы, потом горит ровно
_NEON = (0.0, 0.0, 1.0, 0.1, 0.1, 1.0, 1.0, 0.25, 1.0, 1.0, 0.55, 1.0, 1.0, 1.0, 1.0, 1.0)


def _loop(fx: dict, out: dict, style: dict, kind: str, phase: float) -> None:
    """Зацикленная анимация; phase — сколько кругов прошло с начала надписи."""
    wave = math.sin(2 * math.pi * phase)
    if kind == "pulse":
        fx["scale"] *= 1 + 0.07 * wave
    elif kind == "shake":
        step = int(phase * 14)
        fx["dx"] += _noise(step) * 10
        fx["dy"] += _noise(step + 0.5) * 10
    elif kind == "swing":
        fx["rot"] += 5 * wave
    elif kind == "bounce":
        fx["dy"] -= abs(math.sin(math.pi * phase)) * 22
    elif kind == "spin":
        fx["rot"] += 360 * ((phase * 0.5) % 1)
    elif kind == "float":
        fx["dy"] += 9 * math.sin(math.pi * phase)
    elif kind == "blink":
        fx["alpha"] *= 0.3 + 0.7 * (0.5 + 0.5 * math.cos(2 * math.pi * phase))
    elif kind == "glow":
        base = int(style.get("glow_strength", 60)) if style.get("glow") else 80
        out["glow"] = True
        out["glow_strength"] = int(round(base * (0.35 + 0.65 * (0.5 + 0.5 * wave))))
    elif kind == "neon":                            # барахлящая вывеска: изредка коротко подмигивает
        slot = int(phase * 6)
        if _noise(slot * 1.7) > 0.15:
            inside = phase * 6 - slot
            if inside < 0.44:                       # вспышка — несколько кадров: гаснет, загорается, снова мигает
                fx["alpha"] *= (0.15, 1.0, 0.35, 1.0)[min(3, int(inside / 0.11))]
    elif fx["letters"] is None:                     # по буквам; ввод и вывод по буквам важнее — они идут первыми
        if kind == "wave":
            fx["letters"] = ("wave", round(phase % 1, 3))
        elif kind == "jitter":
            fx["letters"] = ("jit", int(phase * 12))
        elif kind == "rainbow":
            fx["letters"] = ("rainbow", round((phase * 0.5) % 1, 3))
        elif kind == "colors":
            fx["letters"] = ("colors", int(phase * 4))


def animate(style: dict, rel: int, duration: int) -> dict:
    """Стиль надписи в момент rel (мс от её начала) с учётом ввода, вывода и зацикленной анимации.

    Возвращает тот же словарь, если анимации в этот момент нет. Служебные ключи: _scale — масштаб, _dx и _dy —
    сдвиг, _rot — добавочный поворот, _blur — размытие, _letters — что делать с каждой буквой (вид, момент).
    """
    kin, _a, kout, _b, loop, speed = anim_spec(style)
    if kin == "none" and kout == "none" and loop == "none":
        return style
    in_ms, out_ms = anim_times(style, duration)
    k_in = min(1.0, max(0.0, (rel + 20) / in_ms)) if kin != "none" else 1.0
    k_out = min(1.0, max(0.0, (duration - rel) / out_ms)) if kout != "none" else 1.0
    if k_in >= 1 and k_out >= 1 and loop == "none":
        return style
    out = dict(style)
    fx = {"scale": 1.0, "dx": 0.0, "dy": 0.0, "rot": 0.0, "alpha": 1.0, "blur": 0.0, "letters": None}
    if k_in < 1:
        _enter(fx, kin, k_in)
    if k_out < 1:
        _enter(fx, kout, k_out)
    if loop != "none":
        _loop(fx, out, style, loop, rel * max(10, speed) / 100.0 / 1000.0)
    if abs(fx["scale"] - 1) > 1e-4:
        out["_scale"] = round(fx["scale"], 3)
    if fx["dx"]:
        out["_dx"] = round(fx["dx"], 1)
    if fx["dy"]:
        out["_dy"] = round(fx["dy"], 1)
    if fx["rot"]:
        out["_rot"] = round(fx["rot"], 2)
    if fx["blur"] > 0.05:
        out["_blur"] = round(fx["blur"], 2)
    if fx["letters"] is not None:
        out["_letters"] = fx["letters"]
    if fx.get("wipe", 1.0) < 1:
        out["_wipe"] = round(max(0.0, fx["wipe"]), 4)
        if fx.get("wipe_dir", "wipe") != "wipe":
            out["_wipe_dir"] = fx["wipe_dir"]
    if fx["alpha"] < 1:
        out["opacity"] = int(round(style.get("opacity", 100) * max(0.0, fx["alpha"])))
    out["_anim"] = True                 # кадр анимации: окно просмотра двигает готовую картинку, а не рисует буквы заново
    return out


class FrameGrid:
    """Сетка кадров так, как её видит окно просмотра: кадр n показывает время ceil(n · 1000 / fps) мс.

    Рендер раскладывает все смены картинки (начало и конец субтитров, маски, ключи, анимация) по этой же сетке —
    поэтому в готовом видео всё появляется на том же кадре, что и в редакторе. Для кусков фонового рендера
    учитывается сдвиг куска: сетка остаётся сеткой всего ролика."""

    def __init__(self, fps: float, shift: int = 0) -> None:
        self.step = 1000.0 / max(1.0, float(fps or 30.0))
        self.shift = int(shift or 0)
        self.first = int(round(self.shift / self.step))

    def frame(self, ms: float) -> int:
        """Первый кадр, на котором уже виден момент ms."""
        return int(math.floor((ms + self.shift - 1 + 1e-6) / self.step)) + 1 - self.first

    def time(self, n: int) -> int:
        """Время кадра n в мс — то, что показывает окно просмотра на этом кадре."""
        return int(math.ceil((n + self.first) * self.step - 1e-6)) - self.shift

    def snap(self, ms: float) -> int:
        return self.time(self.frame(ms))

    def nearest(self, ms: float) -> int:
        """Время кадра, ближайшего к моменту ms (а не первого после него, как snap)."""
        n = self.frame(ms)
        return min((self.time(n), self.time(max(0, n - 1))), key=lambda at: abs(at - ms))

    def switch(self, n: int) -> float:
        """Секунда, где в списке картинок для FFmpeg меняется картинка: за четверть кадра до кадра n.
        Не ровно посередине: FFmpeg переводит время в шаги кадров и середину может округлить в любую сторону."""
        return 0.0 if n <= 0 else (n - 0.25) * self.step / 1000.0


NO_WARP = [0.0, 0.0, 1.0, 0.0, 1.0, 1.0, 0.0, 1.0]       # углы рамки без перспективы


def full_box(box: list) -> list:
    """Рамка маски с углами перспективы (если их не было — углы совпадают с рамкой). Контур, если был, отбрасывается."""
    return list(box[:4]) + (list(box[4:12]) if len(box) >= 12 else NO_WARP)


def corners_of(box: list) -> list[tuple[float, float]]:
    """Четыре угла маски в долях кадра: левый верхний, правый верхний, правый нижний, левый нижний."""
    cx, cy, w, h = box[:4]
    warp = box[4:12] if len(box) >= 12 else NO_WARP
    return [(cx - w / 2 + warp[2 * i] * w, cy - h / 2 + warp[2 * i + 1] * h) for i in range(4)]


def box_from_corners(corners: list) -> list:
    """Рамка маски по четырём углам (доли кадра): описанный прямоугольник и углы в его долях."""
    xs, ys = [c[0] for c in corners], [c[1] for c in corners]
    x0, y0 = min(xs), min(ys)
    w, h = max(max(xs) - x0, 1e-4), max(max(ys) - y0, 1e-4)
    warp = [v for x, y in corners for v in ((x - x0) / w, (y - y0) / h)]
    return [x0 + w / 2, y0 + h / 2, w, h] + warp


def outline_points(box: list) -> list[tuple[float, float]]:
    """Точки контура маски от нейросети в долях кадра (пусто, если контура нет)."""
    if len(box) <= 12:
        return []
    cx, cy, w, h = box[:4]
    x0, y0 = cx - w / 2, cy - h / 2
    rest = box[12:]
    return [(x0 + rest[i] * w, y0 + rest[i + 1] * h) for i in range(0, len(rest) - 1, 2)]


def box_with_outline(corners: list, outline: list) -> list:
    """Рамка по четырём углам и контур (точки в долях кадра), записанный в долях этой рамки."""
    box = box_from_corners(corners)
    if not outline:
        return box
    cx, cy, w, h = box[:4]
    x0, y0 = cx - w / 2, cy - h / 2
    return box + [v for x, y in outline for v in ((x - x0) / w, (y - y0) / h)]


def _unit_map(corners: list):
    """Перевод точки (u, v) в долях рамки маски в доли кадра — с учётом перспективы углов."""
    from PySide6.QtCore import QPointF
    from PySide6.QtGui import QPolygonF, QTransform
    square = QPolygonF([QPointF(0, 0), QPointF(1, 0), QPointF(1, 1), QPointF(0, 1)])
    quad = QPolygonF([QPointF(x, y) for x, y in corners])
    tf = QTransform()
    if not QTransform.quadToQuad(square, quad, tf):
        return None
    return lambda u, v: (lambda p: (p.x(), p.y()))(tf.map(QPointF(u, v)))


def grow_mask(mask, u0: float, v0: float, u1: float, v1: float) -> bool:
    """Карандаш вышел за рамку маски: рамка растёт до [u0…u1]×[v0…v1] (доли старой рамки, включает 0…1), а всё,
    что в долях рамки (контур, контур нейросети, штрихи), пересчитывается — на кадре маска не сдвигается.
    Прямоугольник и овал становятся контуром той же формы (иначе бы выросли вместе с рамкой). False — не вышло."""
    du, dv = u1 - u0, v1 - v0
    if du <= 1e-6 or dv <= 1e-6:
        return False

    def re(u: float, v: float) -> list:
        return [round((u - u0) / du, 5), round((v - v0) / dv, 5)]

    boxes = [mask.box] + [key["box"] for key in mask.keys]
    grown = []
    for box in boxes:
        to = _unit_map(corners_of(box))
        if to is None:
            return False
        corners = [to(u0, v0), to(u1, v0), to(u1, v1), to(u0, v1)]
        new = box_from_corners(corners)
        if len(box) < 12 and all(abs(a - b) < 1e-4 for a, b in zip(new[4:12], NO_WARP)):
            new = new[:4]                         # перспективы не было — и не появляется
        rest = box[12:]
        if rest:
            if len(new) < 12:
                new = new + list(NO_WARP)
            new += [v for i in range(0, len(rest) - 1, 2) for v in re(rest[i], rest[i + 1])]
        grown.append(new)
    if mask.shape in ("rect", "ellipse") or (mask.shape == "poly" and len(mask.points) < 3):
        if mask.shape == "ellipse":
            import math
            pts = [(0.5 + 0.5 * math.cos(2 * math.pi * k / 72), 0.5 + 0.5 * math.sin(2 * math.pi * k / 72)) for k in range(72)]
        else:
            pts = [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)]
        mask.shape, mask.points = "poly", [re(u, v) for u, v in pts]
    else:
        mask.points = [re(u, v) for u, v in mask.points]
    mask.box = grown[0]
    for key, box in zip(mask.keys, grown[1:]):
        key["box"] = box
    for stroke in mask.paint or []:
        stroke["pts"] = [re(u, v) for u, v in stroke["pts"]]
        stroke["rx"], stroke["ry"] = stroke["rx"] / du, stroke["ry"] / dv
    return True


def move_outline(start: list, corners: list) -> list:
    """Рамка с контуром start, перенесённая на новые углы corners: контур едет, крутится, растёт и наклоняется
    в перспективе вместе с углами (сама форма не меняется)."""
    outline = outline_points(start)
    if not outline:
        return box_from_corners(corners)
    h = homography(corners_of(start), corners)
    return box_with_outline(corners, [apply_h(h, x, y) for x, y in outline])


def quad_state(quad: list) -> tuple[float, float, float, float]:
    """Центр четырёхугольника, угол его верхней стороны (°, по часовой) и её длина."""
    cx = sum(p[0] for p in quad) / 4
    cy = sum(p[1] for p in quad) / 4
    (x0, y0), (x1, y1) = quad[0], quad[1]
    return cx, cy, math.degrees(math.atan2(y1 - y0, x1 - x0)), max(1e-6, math.hypot(x1 - x0, y1 - y0))


def _solve(a: list[list[float]], b: list[float]) -> list[float] | None:
    n = len(b)
    m = [row[:] + [b[i]] for i, row in enumerate(a)]
    for c in range(n):
        piv = max(range(c, n), key=lambda r: abs(m[r][c]))
        if abs(m[piv][c]) < 1e-12:
            return None
        m[c], m[piv] = m[piv], m[c]
        for r in range(n):
            if r != c:
                f = m[r][c] / m[c][c]
                for k in range(c, n + 1):
                    m[r][k] -= f * m[c][k]
    return [m[i][n] / m[i][i] for i in range(n)]


IDENTITY_H = [1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0]
# что прицепленный объект повторяет за трекером (по умолчанию — всё)
ATTACH_ALL = {"pos": True, "rot": True, "scale": True, "persp": True}
ATTACH_NAMES = {"pos": "Положение", "rot": "Поворот", "scale": "Размер", "persp": "Перспективу"}


def _similarity(cx: float, cy: float, angle: float, scale: float, tx: float, ty: float) -> list[float]:
    """Поворот на angle° и растяжение в scale раз вокруг (cx, cy), затем сдвиг на (tx, ty) — матрицей 3×3."""
    a = math.radians(angle)
    c, s_ = math.cos(a) * scale, math.sin(a) * scale
    return [c, -s_, cx - c * cx + s_ * cy + tx,
            s_, c, cy - s_ * cx - c * cy + ty,
            0.0, 0.0, 1.0]


def homography(src: list, dst: list) -> list[float]:
    """Перспективное преобразование (9 чисел по строкам), которое переводит четыре точки src в четыре точки dst."""
    a, b = [], []
    for (x, y), (u, v) in zip(src, dst):
        a.append([x, y, 1, 0, 0, 0, -u * x, -u * y]); b.append(u)
        a.append([0, 0, 0, x, y, 1, -v * x, -v * y]); b.append(v)
    h = _solve(a, b)
    return IDENTITY_H[:] if h is None else h + [1.0]


def apply_h(h: list, x: float, y: float) -> tuple[float, float]:
    w = h[6] * x + h[7] * y + h[8]
    w = w if abs(w) > 1e-9 else 1e-9
    return (h[0] * x + h[1] * y + h[2]) / w, (h[3] * x + h[4] * y + h[5]) / w


def invert_h(h: list) -> list[float]:
    a, b, c, d, e, f, g, k, i = h
    inv = [e * i - f * k, c * k - b * i, b * f - c * e,
           f * g - d * i, a * i - c * g, c * d - a * f,
           d * k - e * g, b * g - a * k, a * e - b * d]
    det = a * inv[0] + b * inv[3] + c * inv[6]
    return [v / det for v in inv] if abs(det) > 1e-15 else IDENTITY_H[:]


@dataclass
class Mask:
    """Маска-«заплатка»: закрывает область кадра размытием или цветом. На таймлайне ведёт себя как клип.

    Все координаты — в долях кадра (0…1), поэтому маска не зависит от разрешения.
    """
    start: int
    duration: int
    shape: str = "rect"                                   # rect — прямоугольник, ellipse — круг/овал, poly — контур пером
    box: list = field(default_factory=lambda: [0.5, 0.5, 0.3, 0.2])    # центр x, центр y, ширина, высота
    points: list = field(default_factory=list)            # для контура: точки [x, y] в долях рамки box
    fill: str = "blur"                                    # blur — размытие, color — заливка цветом, smart — умная заливка
    color: str = "#000000"
    strength: int = 30                                    # сила размытия
    feather: int = 0                                      # мягкость края
    keys: list = field(default_factory=list)              # ключевые кадры: [{"t": мс от начала маски, "box": [...]}]
    id: str = field(default_factory=_new_id)
    attach: dict | None = None                            # прицеплена к трекеру (см. Sub.attach)
    # подсказка слежению «Форма» на одном кадре: {"t": мс от начала маски, "box": [x0, y0, x1, y1],
    # "points": [[x, y, 1 — «это он» / 0 — «это не он»]]} — всё в долях кадра
    prompt: dict | None = None
    num: int | None = None                                # номер к одинаковым именам: «Трекер», «Трекер (1)»…
    num_base: str = ""
    off: bool = False                                     # маска скрыта галочкой: её нет ни в окне, ни в готовом видео
    tracker: bool = False                                 # галочка «Трекер»: маска и закрывает, и за ней ездят другие объекты
    # деформация сеткой 4×4 (как у текста): сдвиги 16 точек от ровного положения — 32 числа в долях рамки маски.
    # Одна форма на всю маску: она едет вместе с рамкой по ключам и при слежении. Точки не выходят за рамку
    # и не заходят за соседние — лист не выворачивается. None — маска ровная
    mesh: list | None = None
    hides: bool = True                                    # трекер прячет то, что на дорожках под ним (текст, маски, рисунки)
    # карандаш и ластик: штрихи {"op": "add" — добавить место / "cut" — стереть, "rx", "ry" — радиус кисти,
    # "pts": [[u, v], …]} в долях рамки маски, по порядку. Едут, тянутся и крутятся вместе с рамкой. None — штрихов нет
    paint: list | None = None
    group: str = ""      # одинаковая метка у соединённых клипов («Соединить» на таймлайне): выделяются и двигаются вместе

    @property
    def end(self) -> int:
        return self.start + self.duration

    @property
    def base_name(self) -> str:
        return {"blur": "Размытие", "color": "Цвет", "smart": "Умная заливка", "tracker": "⌖ Трекер"}.get(self.fill, self.fill)

    @property
    def cuts(self) -> bool:
        """Прячет ли маска то, что лежит на дорожках под ней: размытие и умная заливка — всегда (там видно
        размытое или зачищенное видео), трекер — если у него включено «Прячет то, что под ним»."""
        return (self.fill == "tracker" and self.hides) or (self.fill in ("blur", "smart") and not self.off)

    @property
    def is_tracker(self) -> bool:
        """За маской могут ездить другие объекты: это трекер или маска с галочкой «Трекер»."""
        return self.fill == "tracker" or self.tracker

    @property
    def name(self) -> str:
        mark = "⌖ " if self.tracker and self.fill != "tracker" else ""
        return mark + self.base_name + _num_suffix(self) + (" ◆" if self.keys else "")

    @property
    def warped(self) -> bool:
        """У маски есть перспектива или поворот: в рамке (box) после центра и размера лежат 4 угла."""
        # map/len/itemgetter идут без Python-цикла: у маски после слежения ключ на каждом кадре (тысячи)
        return len(self.box) > 4 or (bool(self.keys) and max(map(len, map(_BOX, self.keys))) > 4)

    @property
    def outlined(self) -> bool:
        """Форму маски на каждом кадре нашла нейросеть: в ключах лежит свой контур."""
        return bool(self.keys) and max(map(len, map(_BOX, self.keys))) > 12

    def box_at(self, t: int) -> list:
        """Положение и размер маски в момент t таймлайна (между ключевыми кадрами — плавный переход).

        Рамка — [центр x, центр y, ширина, высота]; у маски с перспективой дальше 8 чисел — углы (левый верхний,
        правый верхний, правый нижний, левый нижний) в долях этой рамки; у маски, форму которой нашла нейросеть,
        ещё дальше — точки контура (x, y в долях рамки)."""
        warped = self.warped
        if not self.keys:
            return full_box(self.box) if warped else list(self.box)

        def shaped(box: list) -> list:
            if len(box) > 12:
                return full_box(box) + list(box[12:])
            return full_box(box) if warped else list(box)

        rel = t - self.start
        keys = self.keys
        if rel <= keys[0]["t"]:
            return shaped(keys[0]["box"])
        if rel >= keys[-1]["t"]:
            return shaped(keys[-1]["box"])
        i = bisect_right(keys, rel, key=_T)                # ключи идут по времени: нужный отрезок — делением пополам
        for a, b in ((keys[i - 1], keys[i]),) if 0 < i < len(keys) else zip(keys, keys[1:]):
            if a["t"] <= rel <= b["t"]:
                k = ease((rel - a["t"]) / max(1, b["t"] - a["t"]), a.get("ease"))
                if len(a["box"]) > 12 or len(b["box"]) > 12:   # контур нейросети: берётся ближайший кадр
                    return shaped(a["box"] if k < 0.5 else b["box"])
                if warped:                       # углы едут по прямой каждый сам по себе
                    ca, cb = corners_of(a["box"]), corners_of(b["box"])
                    return box_from_corners([(p[0] + (q[0] - p[0]) * k, p[1] + (q[1] - p[1]) * k) for p, q in zip(ca, cb)])
                return [x + (y - x) * k for x, y in zip(a["box"], b["box"])]
        return shaped(keys[-1]["box"])

    def key_near(self, t: int, tolerance: float | None = None) -> dict | None:
        """Ключ на этом же кадре (в пределах половины кадра). Раньше брали 45 мс — при 24 к/с это соседний
        кадр, и новый ключ на следующем кадре не ставился: правка уходила в предыдущий."""
        tolerance = KEY_TOL if tolerance is None else tolerance
        rel = t - self.start
        near = [k for k in self.keys if abs(k["t"] - rel) <= tolerance]
        return min(near, key=lambda k: abs(k["t"] - rel)) if near else None

    def set_box(self, t: int, box: list) -> None:
        """Меняет положение. Если у маски есть ключевые кадры, правка записывается ключом в момент t."""
        box = [float(v) for v in box]
        if not self.keys:
            self.box = box
            return
        key = self.key_near(t)
        if key:
            key["box"] = box
        elif not RECORD:                          # запись выключена: новых ключей нет — сдвигается всё движение маски
            delta = [new - old for new, old in zip(box, self.box_at(t))]
            for k in self.keys:
                moved = [v + d for v, d in zip(k["box"], delta)]
                moved[2], moved[3] = max(0.002, moved[2]), max(0.002, moved[3])
                k["box"] = moved
        else:
            self.keys.append({"t": int(t - self.start), "box": box})
            self.keys.sort(key=lambda k: k["t"])

    def add_key(self, t: int) -> None:
        if not self.key_near(t):
            self.keys.append({"t": int(t - self.start), "box": self.box_at(t)})
            self.keys.sort(key=lambda k: k["t"])

    def remove_key(self, t: int) -> bool:
        key = self.key_near(t)
        if not key:
            return False
        self.keys.remove(key)
        if not self.keys:
            self.box = list(key["box"])       # последний ключ убран — маска остаётся там, где стояла
        return True


@dataclass
class Drawing:
    """Рисунок от руки поверх видео (например, перевод рукописного письма). На таймлайне ведёт себя как клип."""
    start: int
    duration: int
    # штрихи: {"color": "#rrggbb", "size": толщина в единицах кадра 1080, "points": [[x, y, нажим 0…1], …]} — x, y в долях кадра
    strokes: list = field(default_factory=list)
    id: str = field(default_factory=_new_id)
    attach: dict | None = None             # прицеплен к трекеру (см. Sub.attach)
    num: int | None = None                 # номер к одинаковым именам: «Рисунок», «Рисунок (1)»…
    num_base: str = ""
    group: str = ""      # одинаковая метка у соединённых клипов («Соединить» на таймлайне): выделяются и двигаются вместе

    @property
    def end(self) -> int:
        return self.start + self.duration

    base_name = "Рисунок"

    @property
    def name(self) -> str:
        return self.base_name + _num_suffix(self)


IMAGE_EXT = (".png", ".jpg", ".jpeg", ".webp")


def is_image(path: str) -> bool:
    return os.path.splitext(path)[1].lower() in IMAGE_EXT


PICTURE_MS = 5000          # сколько картинка стоит на таймлайне, когда её только добавили

# оформление картинки: у неё нет букв, обводки и тени — только место, размер, поворот, прозрачность и смешивание
PICTURE_STYLE = {"outline_on": False, "outline": 0, "shadow": False, "glow": False, "box": False,
                 "grad_on": False, "outline_grad_on": False, "vertical": False, "wear": 0}


@dataclass
class Picture(Sub):
    """Картинка (PNG, JPG, WEBP) поверх видео. Двигается, растёт, крутится и цепляется к трекеру так же, как текст.

    В её стиле "size" — высота картинки в единицах кадра 1080, "margin" — отступ её низа от низа кадра."""
    path: str = ""
    num: int | None = None                 # номер к одинаковым именам: «лого.png», «лого.png (1)»…
    num_base: str = ""

    @property
    def base_name(self) -> str:
        return os.path.basename(self.path)

    @property
    def name(self) -> str:
        return self.base_name + _num_suffix(self) + (" ◆" if self.keys else "")


# водяной знак рисуется тем же кодом, что и субтитры, поэтому у него такой же набор настроек
WATERMARK_STYLE = {**DEFAULT_STYLE, "size": 34, "bold": False, "outline": 2, "shadow": False, "opacity": 55, "margin": 30}


@dataclass
class Track:
    name: str
    kind: str = "video"
    clips: list[Clip] = field(default_factory=list)
    hidden: bool = False     # дорожка выключена: её не видно и не слышно ни в окне, ни в готовом видео
    locked: bool = False     # клипы нельзя случайно выбрать, сдвинуть или удалить на таймлайне
    height: int | None = None    # высота на таймлайне, которую выставили мышью; None — подстраивается сама

    def sort(self) -> None:
        self.clips.sort(key=lambda c: c.start)

    @property
    def end(self) -> int:
        return max((c.end for c in self.clips), default=0)


class Project:
    """Дорожки хранятся сверху вниз: tracks[0] — верхняя, она перекрывает нижние."""

    def __init__(self) -> None:
        self.path: str | None = None
        self.width = 1920
        self.height = 1080
        self.fps = 30.0
        self.tracks: list[Track] = [Track("Видео 2"), Track("Видео 1"),
                                    Track("Аудио 1", "audio"), Track("Аудио 2", "audio")]
        self.style: dict = dict(DEFAULT_STYLE)
        self.markers: list[int] = []          # метки на таймлайне, мс
        self.range: dict = {"in": None, "out": None}   # отрезок для рендера (клавиши I и O), мс; None — край ролика
        self.watermark: dict = {"on": False, "text": "", "style": dict(WATERMARK_STYLE),
                                "corners": False, "every": 10}    # corners — переходить из угла в угол раз в every секунд
        self.cover: dict = {"on": False, "path": ""}     # картинка-обложка: первый кадр готового ролика
        # Окно для рендера кусками: проект сдвинут так, что кусок начинается в нуле (клипы могут начинаться раньше нуля).
        self.subs_mode = "plain"              # "ass" — вкладка «Субтитры» работает с настоящим .ass (показ и рендер — libass)
        self.ass: dict | None = None          # стили, [Script Info] и прочее скрипта .ass (см. ass_mode)
        self.time_shift = 0                   # на сколько мс сдвинут — нужно тому, что зависит от времени всего ролика
        self.fixed_duration = 0               # длина окна; 0 — обычный проект, длина считается по клипам

    # ---------- сохранение ----------
    def to_dict(self) -> dict:
        return {
            "version": FORMAT_VERSION,
            "width": self.width,
            "height": self.height,
            "fps": self.fps,
            "style": self.style,
            "markers": self.markers,
            "range": self.range,
            "watermark": self.watermark,
            "cover": self.cover,
            "subs_mode": self.subs_mode,
            "ass": self.ass,
            "tracks": [_track_dict(t) for t in self.tracks],
        }

    def dumps(self) -> str:
        """Проект одной строкой для файла. Пишем плотно, без отступов: файл с масками от нейросети выходит
        в несколько раз меньше, а запись — в несколько раз быстрее."""
        # Текст собирается по одному клипу, а не одним вызовом на весь проект: запись идёт в фоновом потоке,
        # и один долгий вызов на это время останавливал бы и окно (потоки Python работают по очереди).
        data = self.to_dict()
        tracks = data.pop("tracks")
        dump = lambda value: json.dumps(value, ensure_ascii=False, separators=(",", ":"))  # noqa: E731
        parts = []
        for track in tracks:
            clips = track.pop("clips")
            parts.append(dump(track)[:-1] + ',"clips":[' + ",".join(dump(c) for c in clips) + "]}")
        return dump(data)[:-1] + ',"tracks":[' + ",".join(parts) + "]}"

    def load_dict(self, d: dict) -> None:
        if d.get("version", 1) > FORMAT_VERSION:
            raise ValueError("Проект создан в более новой версии LasSubbik.")
        self.width = int(d.get("width", 1920))
        self.height = int(d.get("height", 1080))
        self.fps = float(d.get("fps", 30.0))
        self.style = {**DEFAULT_STYLE, **d.get("style", {})}
        self.markers = sorted({int(m) for m in d.get("markers", [])})
        rng = d.get("range") if isinstance(d.get("range"), dict) else {}
        self.range = {k: (int(rng[k]) if isinstance(rng.get(k), (int, float)) else None) for k in ("in", "out")}
        wm = d.get("watermark", {})
        self.watermark = {"on": bool(wm.get("on", False)), "text": str(wm.get("text", "")),
                          "style": {**WATERMARK_STYLE, **wm.get("style", {})},
                          "corners": bool(wm.get("corners", False)), "every": max(1, int(wm.get("every", 10))),
                          **({"attach": wm["attach"]} if wm.get("attach") else {})}
        cover = d.get("cover", {})
        self.cover = {"on": bool(cover.get("on", False)), "path": str(cover.get("path", ""))}
        self.subs_mode = "ass" if d.get("subs_mode") == "ass" else "plain"
        ass = d.get("ass")
        self.ass = {"info": [tuple(x) for x in ass.get("info", [])], "styles": list(ass.get("styles", [])),
                    "comments": list(ass.get("comments", [])), "extra": str(ass.get("extra", ""))} if ass else None
        self.tracks = [
            Track(t["name"], t.get("kind", "video"),
                  [_build({"subs": Sub, "masks": Mask, "draw": Drawing, "images": Picture}.get(t.get("kind"), Clip), c) for c in t.get("clips", [])],
                  hidden=bool(t.get("hidden", False)), locked=bool(t.get("locked", False)),
                  height=int(t["height"]) if t.get("height") else None)
            for t in d.get("tracks", [])
        ]
        for track in self.tracks:              # своё оформление строки — всегда полный стиль (в 1.0.1 после ASS бывал неполный)
            if track.kind == "subs":
                for sub in track.clips:
                    if sub.style:
                        sub.style = {**self.style, **sub.style}
        self.time_shift = int(d.get("_shift", 0))
        self.fixed_duration = int(d.get("_duration", 0))
        if not any(t.kind == "video" for t in self.tracks):
            self.tracks.append(Track("Видео 1"))
        if d.get("version", 1) < 2:
            self._add_missing_audio()

    def _add_missing_audio(self) -> None:
        """Проекты старого формата: звук жил внутри видеоклипа. Выносим его на звуковые дорожки."""
        for clip in list(self.video_clips):
            clip.link = clip.link or _new_id()
            audio = Clip(clip.path, clip.start, clip.src_in, clip.duration, clip.src_duration, link=clip.link)
            self.add_clip(self.track_for("audio", audio.start, audio.duration), audio)

    def snapshot(self) -> tuple:
        """Снимок проекта: для отмены, для записи на диск в фоне, для фонового рендера.

        Делается при каждой правке, поэтому важна скорость. Каждый клип упаковывается отдельно (pickle — в разы
        быстрее JSON). Клип, который с прошлого снимка не менялся, даёт те же байты — тогда берётся прежний кусок,
        и десятки шагов отмены не держат в памяти десятки копий тяжёлых масок. Снимки можно сравнивать на ==."""
        known = self.__dict__.get("_snap_blobs") or {}
        seen: dict = {}
        tracks = []
        for track in self.tracks:
            clips = []
            for clip in track.clips:
                blob = pickle.dumps(clip, 5)
                old = known.get(clip.id)
                if old is not None and old == blob:
                    blob = old
                seen[clip.id] = blob
                clips.append((clip.id, blob))
            tracks.append(((track.name, track.kind, track.hidden, track.locked, track.height), tuple(clips)))
        self._snap_blobs = seen
        head = pickle.dumps((self.width, self.height, self.fps, self.style, self.markers, self.watermark, self.cover,
                             self.subs_mode, self.ass), 5)
        return ("snap2", head, tuple(tracks))

    def restore(self, snap) -> None:
        if isinstance(snap, str):                 # снимок прежнего вида (JSON)
            self.load_dict(json.loads(snap))
            return
        _tag, head, tracks = snap
        (self.width, self.height, self.fps, self.style, self.markers, self.watermark, self.cover,
         self.subs_mode, self.ass) = pickle.loads(head)
        self.tracks = [Track(name, kind, [pickle.loads(blob) for _cid, blob in clips], hidden=hidden, locked=locked,
                             height=height) for (name, kind, hidden, locked, height), clips in tracks]
        if not any(t.kind == "video" for t in self.tracks):
            self.tracks.append(Track("Видео 1"))

    @classmethod
    def from_snapshot(cls, snap) -> "Project":
        """Отдельный проект из снимка — с ним можно работать в другом потоке, пока в окне правят настоящий."""
        project = cls()
        project.restore(snap)
        return project

    def save(self, path: str) -> None:
        tmp = path + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            f.write(self.dumps())
        os.replace(tmp, path)
        self.path = path

    def load(self, path: str) -> None:
        from .bundle import absolute_paths
        with open(path, encoding="utf-8") as f:
            data = json.load(f)
        absolute_paths(data, os.path.dirname(os.path.abspath(path)))     # собранный проект: файлы лежат рядом с ним
        self.load_dict(data)
        self.shared_presets = dict(data.get("shared_presets") or {})     # стили, приехавшие вместе с проектом
        self.path = path

    # ---------- запросы ----------
    @property
    def duration(self) -> int:
        return self.fixed_duration or max((t.end for t in self.tracks), default=0)

    def render_range(self) -> tuple[int, int] | None:
        """Отрезок для рендера (начало, конец) в мс, если его задали клавишами I и O; иначе None."""
        a, b = self.range.get("in"), self.range.get("out")
        if a is None and b is None:
            return None
        a = max(0, a or 0)
        b = min(self.duration, b if b is not None else self.duration)
        return (a, b) if b - a >= 100 else None

    @property
    def is_empty(self) -> bool:
        return all(not t.clips for t in self.tracks)

    @property
    def video_clips(self) -> list[Clip]:
        return [c for t in self.tracks if t.kind == "video" for c in t.clips]

    @property
    def audio_clips(self) -> list[Clip]:
        return [c for t in self.tracks if t.kind == "audio" for c in t.clips]

    @property
    def audible_clips(self) -> list[Clip]:
        """Звуковые клипы с невыключенных дорожек — то, что слышно в окне и попадает в готовое видео."""
        return [c for t in self.tracks if t.kind == "audio" and not t.hidden for c in t.clips]

    @property
    def visible_masks(self) -> list["Mask"]:
        return [m for t in self.tracks if t.kind == "masks" and not t.hidden for m in t.clips
                if m.fill != "tracker" and not m.off]

    @property
    def watermark_visible(self) -> bool:
        return bool(self.watermark["on"] and self.watermark["text"].strip())

    @property
    def cover_path(self) -> str:
        """Файл обложки, если она включена и картинка на месте."""
        path = self.cover["path"]
        return path if self.cover["on"] and path and os.path.exists(path) else ""

    # ---------- порядок слоёв ----------
    # Дорожки лежат друг на друге так же, как стоят в списке: верхняя дорожка — верхний слой. Субтитры, картинки,
    # рисунки и маски с заливкой цветом рисуются по этому порядку. Видео закрывает всё, что стоит под ним.
    # Трекер, поднятый над надписями, прячет их в своей области — надпись «уходит за предмет», за которым он следит.
    # Размытие и умная заливка действуют на само видео; поднятые над надписями, они тоже прячут их в своей
    # области (по контуру, без мягкого края) — видно размытое или зачищенное видео без следов надписи.

    def top_video_index(self, t: int) -> int | None:
        """Номер самой верхней видеодорожки, на которой в момент t есть клип (её кадр и виден)."""
        for ti, track in enumerate(self.tracks):
            if track.kind == "video" and not track.hidden and any(c.start <= t < c.end for c in track.clips):
                return ti
        return None

    def _open_tracks(self, t: int, kind: str):
        """Невыключенные дорожки этого вида, которые в момент t не закрыты видео сверху, — снизу вверх."""
        top = self.top_video_index(t) if any(tr.kind == "video" for tr in self.tracks[:-1]) else None
        for ti in range(len(self.tracks) - 1, -1, -1):
            track = self.tracks[ti]
            if track.kind == kind and not track.hidden and (top is None or ti < top):
                yield track

    def layers_at(self, t: int, subs: bool = True) -> list[tuple[str, object, int]]:
        """Всё, что лежит поверх видео в момент t, снизу вверх: (вид, объект, номер дорожки).
        Виды: "mask" — маска с заливкой цветом, "cut" — трекер, "draw", "image", "sub"."""
        top = self.top_video_index(t)
        ass = self.subs_mode == "ass"
        out = []
        for ti in range(len(self.tracks) - 1, -1, -1):
            track = self.tracks[ti]
            if track.hidden or track.kind in ("video", "audio") or (top is not None and ti > top):
                continue
            for clip in track.clips:
                if not (clip.start <= t < clip.end):
                    continue
                if track.kind == "masks":
                    if clip.cuts:
                        # трекер, размытие и умная заливка над надписями прячут их в своей области: там видно
                        # видео (размытое или зачищенное), как будто надписи не было
                        out.append(("cut", clip, ti))
                    elif clip.fill == "color" and not clip.off:
                        out.append(("mask", clip, ti))
                elif track.kind == "draw":
                    if clip.strokes:
                        out.append(("draw", clip, ti))
                elif track.kind == "images":
                    out.append(("image", clip, ti))
                elif track.kind == "subs" and subs and not ass and clip.text.strip():
                    out.append(("sub", clip, ti))
        return out

    def cutters_over(self, ti: int, t: int) -> list["Mask"]:
        """Трекеры, размытия и умные заливки, которые в момент t стоят выше дорожки ti: в их области объекты
        этой дорожки не видны."""
        return [m for i, track in enumerate(self.tracks[:ti]) if track.kind == "masks" and not track.hidden
                for m in track.clips if m.start <= t < m.end
                and m.cuts]

    def masks_over(self, t: int) -> set:
        """id масок с заливкой цветом, под которыми в момент t лежит надпись, картинка или рисунок: такие маски
        рисуются вместе с надписями (по порядку дорожек), а не закрашиваются в кадре до них."""
        seen, out = False, set()
        for kind, obj, _ti in self.layers_at(t):
            if kind == "mask":
                if seen:
                    out.add(obj.id)
            elif kind != "cut":
                seen = True
        return out

    def draw_items(self, t: int, subs: bool = True, color_masks=False) -> list[tuple[str, dict]]:
        """Всё, что рисуется поверх кадра в момент t, снизу вверх по порядку дорожек — пары (текст, стиль).

        color_masks=True — сюда же попадают все маски с заливкой цветом (так их накладывает быстрый рендер);
        color_masks="over" — только те, что лежат над надписями (остальные запасной рендер закрашивает в кадре сам).
        Трекер над надписями даёт пару с ключом "cut": в его области всё нарисованное до него стирается.
        """
        items: list = []
        over = self.masks_over(t) if color_masks == "over" else None
        drawn = False                               # есть ли уже что стирать трекеру
        for kind, obj, _ti in self.layers_at(t, subs):
            if kind == "mask":
                if color_masks is True or (over is not None and obj.id in over):
                    items.append(("", {"mask": {"shape": obj.shape, "points": obj.points, "color": obj.color,
                                                "feather": obj.feather, "box": [round(v, 5) for v in self.mask_box(obj, t)],
                                                **({"mesh": obj.mesh} if obj.mesh else {})}}))
                    drawn = True
            elif kind == "cut":
                if drawn:
                    items.append(("", {"cut": {"shape": obj.shape, "points": obj.points,
                                               "box": [round(v, 5) for v in self.mask_box(obj, t)],
                                               **({"mesh": obj.mesh} if obj.mesh else {})}}))
            elif kind == "draw":
                items.append(("", {"strokes": self.drawing_strokes(obj, t)}))
                drawn = True
            else:                                   # картинка или субтитр
                items.append((obj.text if kind == "sub" else "", animate(self.style_at(obj, t), t - obj.start, obj.duration)))
                drawn = True
        if self.watermark_visible:
            items.append((self.watermark["text"], self.watermark_style(t)))
        return items

    def watermark_style(self, t: int) -> dict:
        """Стиль водяного знака в момент t. В режиме «по углам» положение считается само, остальное берётся из настроек."""
        wm = self.watermark
        if not wm["corners"]:
            return self.parent_style(wm["style"], wm.get("attach"), t)
        from .subtitles import corner_position      # здесь нужен размер текста, его умеет мерить только модуль отрисовки
        corner = (max(0, int(t) + self.time_shift) // (wm["every"] * 1000)) % 4
        return {**wm["style"], "rotation": 0, **corner_position(wm["text"], wm["style"], self.width, self.height, corner)}

    frozen: frozenset = frozenset()          # id объектов, занятых фоновой задачей; в файл проекта не пишется

    def is_locked(self, clip_id: str) -> bool:
        """Лежит ли объект на заблокированной дорожке."""
        if clip_id in self.frozen:               # с объектом работает фоновая задача (слежение) — руками не трогаем
            return True
        found = self.find(clip_id)
        return bool(found) and self.tracks[found[0]].locked

    def style_at(self, sub: "Sub", t: int) -> dict:
        """Стиль субтитра в момент t с учётом его ключевых кадров и трекера, к которому он прицеплен."""
        style = self.style_for(sub)
        style = {**style, **sub.values_at(t)} if sub.keys else style
        if isinstance(sub, Picture):
            style = {**style, "image": sub.path}
        return self.parent_style(style, sub.attach, t)

    # ---------- трекеры: объекты едут, крутятся и растут вместе с отслеженным предметом ----------
    @property
    def trackers(self) -> list["Mask"]:
        return [m for t in self.tracks if t.kind == "masks" for m in t.clips if m.is_tracker]

    def has_riders(self, mask_id: str) -> bool:
        """Прицеплено ли что-нибудь к этой маске (текст, маска, рисунок, картинка, водяной знак)."""
        if (self.watermark.get("attach") or {}).get("to") == mask_id:
            return True
        return any((getattr(c, "attach", None) or {}).get("to") == mask_id for t in self.tracks for c in t.clips)

    def set_fill(self, mask: "Mask", fill: str) -> None:
        """Сменить заливку маски. Был трекер, за которым что-то ездит, — галочка «Трекер» включается сама:
        прицепленное не теряет своего трекера, а маска при этом начинает закрывать."""
        if mask.fill == "tracker" and fill != "tracker" and self.has_riders(mask.id):
            mask.tracker = True
        mask.fill = fill

    def tracker_quad(self, tracker_id: str, t: int) -> list[tuple[float, float]] | None:
        """Четыре угла трекера в момент t (пиксели кадра): левый верхний, правый верхний, правый нижний, левый нижний."""
        found = self.find(tracker_id)
        m = found[1] if found else None
        if not isinstance(m, Mask) or not m.is_tracker:
            return None
        t = max(m.start, min(m.end - 1, int(t)))         # вне клипа трекера — как на его краю
        return [(x * self.width, y * self.height) for x, y in corners_of(m.box_at(t))]

    def tracker_state(self, tracker_id: str, t: int) -> tuple[float, float, float, float] | None:
        """Трекер в момент t: центр (пиксели), угол верхней стороны (°, по часовой) и её длина."""
        quad = self.tracker_quad(tracker_id, t)
        return None if quad is None else quad_state(quad)

    def attach_to(self, attach_owner, tracker_id: str, t: int) -> bool:
        """Прицепить объект к трекеру: запоминается, где трекер был сейчас — дальше объект повторяет его движение."""
        quad = self.tracker_quad(tracker_id, t)
        if quad is None:
            return False
        value = {"to": tracker_id, "quad": [round(v, 3) for q in quad for v in q]}
        if isinstance(attach_owner, dict):
            attach_owner["attach"] = value
        else:
            attach_owner.attach = value
        return True

    def parent_delta(self, attach: dict | None, t: int):
        """Как трекер изменился от момента прицепления: (центр тогда, центр сейчас, поворот °, во сколько раз вырос,
        перспектива — матрица 3×3, переводящая точку кадра «тогда» в точку «сейчас»)."""
        if not attach:
            return None
        now = self.tracker_quad(attach.get("to", ""), t)
        if now is None:
            return None
        if "quad" in attach:
            q = attach["quad"]
            ref = [(q[0], q[1]), (q[2], q[3]), (q[4], q[5]), (q[6], q[7])]
        else:                                          # старая запись: только центр, угол и размер
            rx, ry, ra, rs = attach["ref"]
            a = math.radians(ra)
            ux, uy, vx, vy = math.cos(a) * rs / 2, math.sin(a) * rs / 2, -math.sin(a) * rs / 2, math.cos(a) * rs / 2
            ref = [(rx - ux - vx, ry - uy - vy), (rx + ux - vx, ry + uy - vy), (rx + ux + vx, ry + uy + vy), (rx - ux + vx, ry - uy + vy)]
        smooth = int(attach.get("smooth", 0) or 0)
        if smooth > 0:
            now = self._smooth_quad(attach.get("to", ""), t, now, smooth)
        (px, py, pa, ps), (qx, qy, qa, qs) = quad_state(ref), quad_state(now)
        use = {**ATTACH_ALL, **(attach.get("use") or {})}
        if all(use.values()):
            return (px, py), (qx, qy), qa - pa, qs / max(1e-6, ps), homography(ref, now)
        # Повторяем только выбранное. Форма «сейчас» раскладывается на сдвиг, поворот, размер и то, что остаётся, —
        # перспективу. Перспектива переносится на рамку «тогда» на её же месте, затем — выбранные сдвиг, поворот, размер.
        da = (qa - pa) if use["rot"] else 0.0
        ds = qs / max(1e-6, ps) if use["scale"] else 1.0
        tx, ty = (qx - px, qy - py) if use["pos"] else (0.0, 0.0)
        shape = ref
        if use["persp"]:
            full = _similarity(px, py, qa - pa, qs / max(1e-6, ps), qx - px, qy - py)
            back = invert_h(full)
            shape = [apply_h(back, x, y) for x, y in now]          # «сейчас», возвращённое на место и в размер «тогда»
        chosen = _similarity(px, py, da, ds, tx, ty)
        target = [apply_h(chosen, x, y) for x, y in shape]
        return (px, py), (px + tx, py + ty), da, ds, homography(ref, target)

    def _smooth_quad(self, tracker_id: str, t: int, now: list, smooth: int) -> list:
        """Сглаживание дрожания трекера: углы усредняются по соседним кадрам (с весом — ближние важнее).
        smooth 0…100 → до ±8 кадров в каждую сторону."""
        radius = max(1, round(smooth / 100 * 8))
        step = 1000.0 / max(1.0, self.fps or 30.0)
        sums = [[0.0, 0.0] for _ in range(4)]
        total = 0.0
        for k in range(-radius, radius + 1):
            quad = now if k == 0 else self.tracker_quad(tracker_id, int(round(t + k * step)))
            if quad is None:
                continue
            w = math.exp(-0.5 * (k / (radius / 2 + 0.5)) ** 2)
            total += w
            for i, (x, y) in enumerate(quad):
                sums[i][0] += x * w
                sums[i][1] += y * w
        return [(sx / total, sy / total) for sx, sy in sums] if total else now

    @staticmethod
    def _move_point(x: float, y: float, delta, inverse: bool = False) -> tuple[float, float]:
        h = delta[4]
        return apply_h(invert_h(h) if inverse else h, x, y)

    def parent_style(self, style: dict, attach: dict | None, t: int) -> dict:
        """Стиль текста (субтитра или знака) с учётом трекера: вся надпись проходит через перспективу трекера."""
        delta = self.parent_delta(attach, t)
        if delta is None:
            return style
        return {**style, "_post": [round(v, 9) for v in delta[4]]}

    def mask_box(self, mask: "Mask", t: int, inverse: bool = False, box: list | None = None) -> list:
        """Рамка маски в момент t с учётом трекера (углы едут, крутятся и сходятся в перспективе вместе с ним)."""
        box = list(box if box is not None else mask.box_at(t))
        delta = self.parent_delta(mask.attach, t)
        if delta is None:
            return box
        def move(x: float, y: float) -> tuple[float, float]:
            px, py = self._move_point(x * self.width, y * self.height, delta, inverse)
            return px / self.width, py / self.height
        # контур от нейросети едет вместе с углами — иначе прицепленная маска-контур становилась четырёхугольником
        return box_with_outline([move(x, y) for x, y in corners_of(box)], [move(x, y) for x, y in outline_points(box)])

    def drawing_strokes(self, drawing: "Drawing", t: int, inverse: bool = False, strokes: list | None = None) -> list:
        """Штрихи рисунка в момент t с учётом трекера; толщина растёт вместе с ним."""
        strokes = strokes if strokes is not None else drawing.strokes
        delta = self.parent_delta(drawing.attach, t)
        if delta is None:
            return strokes
        ds = delta[3]
        out = []
        for st in strokes:
            pts = []
            for q in st["points"]:
                x, y = self._move_point(q[0] * self.width, q[1] * self.height, delta, inverse)
                pts.append([x / self.width, y / self.height] + list(q[2:]))
            out.append({**st, "points": pts, "size": st.get("size", 10) * (1 / ds if inverse else ds)})
        return out

    def style_for(self, sub: "Sub") -> dict:
        return {**self.style, **sub.style} if sub.style else self.style

    def track_for(self, kind: str, start: int, duration: int, prefer: int | None = None) -> int:
        """Дорожка нужного вида, где свободно это место. Если все заняты — создаёт новую."""
        order = [i for i, t in enumerate(self.tracks) if t.kind == kind]
        if kind != "audio":
            order.reverse()                 # видео и субтитры кладём снизу вверх, звук — сверху вниз
        if prefer is not None and prefer in order:
            order = [prefer] + [i for i in order if i != prefer]
        for i in order:
            if self.can_place(i, start, duration):
                return i
        return self.tracks.index(self.add_track(kind))

    def partner(self, clip) -> tuple[int, Clip] | None:
        """Сцепленный клип: звук для видео или видео для звука."""
        link = getattr(clip, "link", "")
        if not link:
            return None
        for ti, t in enumerate(self.tracks):
            for c in t.clips:
                if c.id != clip.id and getattr(c, "link", "") == link:
                    return ti, c
        return None

    def group_members(self, clip) -> list[str]:
        """Клипы, соединённые с этим («Соединить»), вместе с ним самим."""
        tag = getattr(clip, "group", "")
        if not tag:
            return [clip.id]
        return [c.id for t in self.tracks for c in t.clips if getattr(c, "group", "") == tag]

    def unlink(self, clip_id: str) -> None:
        found = self.find(clip_id)
        if found:
            other = self.partner(found[1])
            found[1].link = ""
            if other:
                other[1].link = ""

    def move_group(self, clip_id: str, ti: int, start: int) -> bool:
        """Двигает клип вместе со сцепленным. Сцепленный остаётся на своей дорожке."""
        found = self.find(clip_id)
        if not found:
            return False
        old_ti, clip = found
        other = self.partner(clip)
        if not other:
            return self.move(clip_id, ti, start)
        oti, oclip = other
        new_other = oclip.start + (start - clip.start)
        if self.tracks[ti].kind != self.tracks[old_ti].kind or new_other < 0:
            return False
        if not self.can_place(ti, start, clip.duration, ignore=clip.id):
            return False
        if not self.can_place(oti, new_other, oclip.duration, ignore=oclip.id):
            return False
        self.move(oclip.id, oti, new_other)
        return self.move(clip_id, ti, start)

    def remove_group(self, clip_id: str) -> bool:
        found = self.find(clip_id)
        if not found:
            return False
        other = self.partner(found[1])
        if other:
            self.remove(other[1].id)
        return self.remove(clip_id)

    def close_gap(self, g0: int, g1: int) -> int:
        """Вырезает из проекта время от g0 до g1 целиком: всё, что правее, съезжает влево на длину выреза —
        видео, звук, субтитры, маски, картинки, рисунки и маркеры, чтобы ничего не разошлось. Что лежало внутри
        выреза, убирается; что выходило за его край — подрезается по краю. Возвращает, сколько мс вырезано."""
        g0, g1 = max(0, int(g0)), int(g1)
        length = g1 - g0
        if length <= 0:
            return 0
        for at in (g1, g0):                      # клипы, которые пересекают край выреза, режем по краю
            for cid in [c.id for t in self.tracks for c in t.clips]:
                found = self.find(cid)
                if found and found[1].start < at < found[1].end:
                    self.split_group(cid, at)
        for cid in [c.id for t in self.tracks for c in t.clips if g0 <= c.start and c.end <= g1]:
            self.remove(cid)
        for track in self.tracks:
            for clip in track.clips:
                if clip.start >= g1:
                    clip.start -= length
            track.sort()
        self.markers = sorted({m for m in self.markers if m < g0} | {m - length for m in self.markers if m >= g1})
        return length

    def split_group(self, clip_id: str, t: int):
        """Режет клип и сцепленный с ним. Правые половины остаются сцепленными между собой."""
        found = self.find(clip_id)
        if not found:
            return None
        other = self.partner(found[1])
        right = self.split(clip_id, t)
        if right is not None and other:
            other_right = self.split(other[1].id, t)
            right.link = other_right.link = _new_id() if other_right is not None else ""
            if other_right is None:
                right.link = ""
        return right

    # ---------- субтитры ----------
    @property
    def subs(self) -> list[Sub]:
        """Все субтитры со всех дорожек субтитров, по времени."""
        return sorted((s for t in self.tracks if t.kind == "subs" for s in t.clips), key=lambda s: s.start)

    @property
    def masks(self) -> list[Mask]:
        return sorted((m for t in self.tracks if t.kind == "masks" for m in t.clips), key=lambda m: m.start)

    @property
    def drawings(self) -> list[Drawing]:
        return sorted((d for t in self.tracks if t.kind == "draw" for d in t.clips), key=lambda d: d.start)

    def drawings_at(self, t: int) -> list[Drawing]:
        """Рисунки, видимые в момент t, снизу вверх."""
        return [d for track in self._open_tracks(t, "draw") for d in track.clips if d.start <= t < d.end]

    def pictures_at(self, t: int) -> list[Picture]:
        """Картинки, видимые в момент t, снизу вверх."""
        return [c for track in self._open_tracks(t, "images") for c in track.clips if c.start <= t < c.end]

    def masks_at(self, t: int, trackers: bool = False) -> list[Mask]:
        """Маски, действующие в момент t, снизу вверх (верхняя дорожка ложится последней). Трекеры — только по просьбе:
        они ничего не закрывают, за ними лишь ездят другие объекты."""
        open_ = set(map(id, self._open_tracks(t, "masks")))
        return [m for track in reversed(self.tracks) if track.kind == "masks" and not track.hidden
                for m in track.clips if m.start <= t < m.end and (m.fill == "tracker" or (not m.off and id(track) in open_))
                and (trackers or m.fill != "tracker")]

    def subs_at(self, t: int) -> list[Sub]:
        """Субтитры, видимые в момент t. Их может быть несколько: по одному с каждой дорожки."""
        return [s for track in self._open_tracks(t, "subs") for s in track.clips if s.start <= t < s.end]

    def subs_track_index(self, create: bool = False) -> int | None:
        found = [i for i, t in enumerate(self.tracks) if t.kind == "subs"]
        if found:
            return found[-1]                # основная дорожка — нижняя из дорожек субтитров
        if not create:
            return None
        self.add_track("subs")
        return 0

    def set_subs(self, subs: list[Sub]) -> None:
        track = self.tracks[self.subs_track_index(create=True)]
        track.clips = list(subs)
        track.sort()

    def sub_at(self, t: int) -> Sub | None:
        return next(iter(self.subs_at(t)), None)

    def assign_numbers(self) -> None:
        """Одинаковые имена не повторяются: новому клипу — свой номер, как у папок в Windows:
        «Трекер», «Трекер (1)», «Трекер (2)». Номер даётся один раз и дальше не меняется; куски после разреза
        оставляют имя целого. Если у маски сменили способ (Размытие → Трекер), номер берётся заново.
        Субтитры не нумеруются — их и так видно по тексту."""
        groups: dict[tuple, list] = {}
        for ti, track in enumerate(self.tracks):
            if track.kind == "subs":
                continue
            for clip in track.clips:
                if not hasattr(clip, "num"):
                    continue
                kind = "video" if track.kind == "video" else track.kind
                groups.setdefault((kind, clip.base_name), []).append((clip.start, ti, clip))
        for (_kind, base), items in groups.items():
            items.sort(key=lambda it: (it[0], it[1]))
            used = {c.num or 0 for _s, _t, c in items if c.num is not None and c.num_base == base}
            for _s, _t, clip in items:
                if clip.num is not None and clip.num_base == base:
                    continue
                n = 0
                while n in used:
                    n += 1
                clip.num, clip.num_base = n, base
                used.add(n)

    def find(self, clip_id: str | None) -> tuple[int, Clip] | None:
        if clip_id is None:
            return None
        for ti, t in enumerate(self.tracks):
            for c in t.clips:
                if c.id == clip_id:
                    return ti, c
        return None

    def top_clip_at(self, t: int) -> Clip | None:
        """Клип, который виден в момент t (с самой верхней дорожки)."""
        for track in self.tracks:
            if track.kind != "video" or track.hidden:
                continue
            for c in track.clips:
                if c.start <= t < c.end:
                    return c
        return None

    def can_place(self, ti: int, start: int, duration: int, ignore: str | None = None) -> bool:
        if start < 0 or not (0 <= ti < len(self.tracks)):
            return False
        end = start + duration
        return all(c.id == ignore or end <= c.start or start >= c.end for c in self.tracks[ti].clips)

    def neighbours(self, ti: int, clip: Clip) -> tuple[int, int | None]:
        """Границы, в которых клип может растягиваться: конец соседа слева и начало соседа справа."""
        left, right = 0, None
        for c in self.tracks[ti].clips:
            if c.id == clip.id:
                continue
            if c.end <= clip.start:
                left = max(left, c.end)
            elif c.start >= clip.end:
                right = c.start if right is None else min(right, c.start)
        return left, right

    # ---------- изменения ----------
    def add_clip(self, ti: int, clip: Clip) -> None:
        self.tracks[ti].clips.append(clip)
        self.tracks[ti].sort()

    def remove(self, clip_id: str) -> bool:
        found = self.find(clip_id)
        if not found:
            return False
        ti, clip = found
        track = self.tracks[ti]
        track.clips.remove(clip)
        # опустевшая дорожка убирается вместе с последним объектом; по одной видео- и звуковой дорожке остаётся всегда
        if not track.clips and (track.kind not in ("video", "audio") or sum(1 for t in self.tracks if t.kind == track.kind) > 1):
            del self.tracks[ti]
        return True

    def move(self, clip_id: str, ti: int, start: int) -> bool:
        found = self.find(clip_id)
        if not found:
            return False
        old_ti, clip = found
        if self.tracks[ti].kind != self.tracks[old_ti].kind:
            return False
        if not self.can_place(ti, start, clip.duration, ignore=clip.id):
            return False
        if old_ti != ti:
            self.tracks[old_ti].clips.remove(clip)
            self.tracks[ti].clips.append(clip)
        clip.start = start
        self.tracks[ti].sort()
        return True

    def split(self, clip_id: str, t: int):
        """Режет клип в момент t. Возвращает правую половину или None, если резать негде."""
        found = self.find(clip_id)
        if not found:
            return None
        ti, clip = found
        if t - clip.start < MIN_CUT_MS or clip.end - t < MIN_CUT_MS:
            return None
        left_len = t - clip.start
        if isinstance(clip, Drawing):
            right = replace(clip, id=_new_id(), start=t, duration=clip.duration - left_len, strokes=copy.deepcopy(clip.strokes))
            clip.duration = left_len
            self.add_clip(ti, right)
            return right
        if isinstance(clip, Mask):
            right = replace(clip, id=_new_id(), start=t, duration=clip.duration - left_len, points=[list(p) for p in clip.points],
                            mesh=list(clip.mesh) if clip.mesh else None,
                            paint=copy.deepcopy(clip.paint) if clip.paint else None,
                            box=clip.box_at(t), keys=[{**k, "t": k["t"] - left_len, "box": list(k["box"])} for k in clip.keys])
            clip.duration = left_len
            self.add_clip(ti, right)
            return right
        if isinstance(clip, Picture):           # картинка режется как есть: обе половины — та же картинка
            right = replace(clip, id=_new_id(), start=t, duration=clip.duration - left_len, style=dict(clip.style or {}),
                            keys=[{**key, "t": key["t"] - left_len} for key in clip.keys],
                            attach=dict(clip.attach) if clip.attach else None)
            clip.duration = left_len
            self.add_clip(ti, right)
            return right
        if isinstance(clip, Sub):
            # текст при разрезе не делится: обе половины — та же реплика целиком (со своим оформлением, оригиналом
            # и ключами). Раньше слова раскладывались по половинам, и от реплики оставались обрывки
            right = replace(clip, id=_new_id(), start=t, duration=clip.duration - left_len,
                            style=dict(clip.style) if clip.style else None,
                            keys=[{**key, "t": key["t"] - left_len} for key in clip.keys],
                            ass=copy.deepcopy(clip.ass), attach=copy.deepcopy(clip.attach))
            clip.duration = left_len
            self.add_clip(ti, right)
            return right
        right = Clip(clip.path, t, clip.src_in + left_len, clip.duration - left_len, clip.src_duration, link=clip.link,
                     num=clip.num, num_base=clip.num_base)      # разрез не меняет имя
        clip.duration = left_len
        self.add_clip(ti, right)
        return right

    def move_track(self, src: int, dst: int) -> bool:
        """Переставляет дорожку src на место dst (номер в списке после перестановки). Верхняя дорожка — верхний слой."""
        if not (0 <= src < len(self.tracks)):
            return False
        dst = max(0, min(len(self.tracks) - 1, dst))
        if dst == src:
            return False
        self.tracks.insert(dst, self.tracks.pop(src))
        return True

    def can_remove_track(self, ti: int) -> bool:
        """Последнюю видеодорожку удалить нельзя."""
        if not (0 <= ti < len(self.tracks)):
            return False
        return self.tracks[ti].kind != "video" or sum(1 for t in self.tracks if t.kind == "video") > 1

    def remove_track(self, ti: int) -> bool:
        if not self.can_remove_track(ti):
            return False
        del self.tracks[ti]
        return True

    def add_marker(self, t: int) -> bool:
        if t in self.markers:
            return False
        self.markers = sorted(self.markers + [int(t)])
        return True

    def add_track(self, kind: str = "video") -> Track:
        n = sum(1 for t in self.tracks if t.kind == kind) + 1
        if kind == "subs":                  # новая дорожка субтитров ложится поверх остальных
            track = Track("Субтитры" if n == 1 else f"Субтитры {n}", "subs")
            self.tracks.insert(0, track)
            return track
        if kind == "images":                # картинки — под субтитрами, поверх рисунков и масок
            track = Track("Картинки" if n == 1 else f"Картинки {n}", "images")
            at = next((i for i, t in enumerate(self.tracks) if t.kind != "subs"), len(self.tracks))
            self.tracks.insert(at, track)
            return track
        if kind == "draw":                  # рисунки от руки — под субтитрами и картинками, но поверх масок
            track = Track("Рисунок" if n == 1 else f"Рисунок {n}", "draw")
            at = next((i for i, t in enumerate(self.tracks) if t.kind not in ("subs", "images")), len(self.tracks))
            self.tracks.insert(at, track)
            return track
        if kind == "masks":                 # дорожки масок — между рисунками и видео
            track = Track("Маски" if n == 1 else f"Маски {n}", "masks")
            at = next((i for i, t in enumerate(self.tracks) if t.kind not in ("subs", "images", "draw")), len(self.tracks))
            self.tracks.insert(at, track)
            return track
        if kind == "audio":                 # звуковые дорожки идут вниз
            track = Track(f"Аудио {n}", "audio")
            self.tracks.append(track)
            return track
        track = Track(f"Видео {n}")
        first_video = next((i for i, t in enumerate(self.tracks) if t.kind == "video"), len(self.tracks))
        self.tracks.insert(first_video, track)
        return track


def fmt_time(ms: int, tenths: bool = True, millis: bool = False) -> str:
    """Время как ММ:СС. millis — с миллисекундами (00:01.250), tenths — с десятыми долями."""
    ms = max(0, int(ms))
    s, rest = divmod(ms, 1000)
    m, s = divmod(s, 60)
    h, m = divmod(m, 60)
    out = f"{h}:{m:02d}:{s:02d}" if h else f"{m:02d}:{s:02d}"
    if millis:
        return f"{out}.{rest:03d}"
    return f"{out}.{rest // 100}" if tenths else out
