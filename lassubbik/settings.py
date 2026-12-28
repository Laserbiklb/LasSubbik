"""Настройки программы и пресеты оформления субтитров (файл settings.json рядом с программой)."""
from __future__ import annotations

import json
import os
import time

from .paths import SETTINGS_PATH
from .project import DEFAULT_STYLE


class Settings:
    def __init__(self, path: str = SETTINGS_PATH) -> None:
        self.path = path
        self.presets: dict[str, dict] = {}
        self.default_preset: str | None = None
        self.volume = 100
        self.colors: list[str] = []           # «Мои цвета» в окне выбора цвета
        self.render: dict = {}                # последние настройки рендера
        self.list_height = 220                # высота списка субтитров в панели
        self.snap = True                      # «магнит» на таймлайне
        self.sections: dict = {}              # какие разделы оформления раскрыты
        self.window: dict = {}                # размер окна и панелей с прошлого запуска
        self.asr_cuda_asked = False
        self.shape_cuda_asked = False         # уже спрашивали про torch с CUDA для слежения по форме           # уже спрашивали, качать ли torch с CUDA для автосубтитров
        self.asr_speed: dict = {}             # замеры автосубтитров: {"gpu": секунд звука в секунду, "cpu": …}
        self.mask_fill = "blur"               # чем закрывает новая маска: как у последней настроенной
        self.mask_strength = 30
        self.hard_fill = "smart"              # чем закрывать найденные вшитые субтитры: smart, blur или color
        self.hard_strength = 40
        self.hard_color = "#000000"
        self.pen_color = "#101010"            # перо для рисунка от руки
        self.pen_size = 10
        self.pen_shape = "free"               # чем рисует перо: free — от руки, rect, ellipse, line, arrow
        self.pen_fill = False                 # прямоугольник и овал — залитые
        self.show_ass_tags = True             # режим ASS: теги видны в поле правки текста
        self.spell_ignore: list[str] = []     # слова, которые проверка текста не считает ошибками (имена, сленг)
        self.toast_pos = "br"                  # где сообщения внутри окна: br, bl, tr, tl — углы, c — посередине
        self.notify_on = True                  # уведомления Windows, когда долгая задача закончилась, а окно не на виду
        self.auto_update = True                # проверять обновления при запуске и раз в час
        self.autosave_min = 2                  # раз во сколько минут откладывать несохранённую работу на случай сбоя;
        # 0 — после каждого действия, и прямо в файл проекта
        self.cache_gb = 12                     # сколько места на диске можно занять заготовками фонового рендера
        self.lag_log = False                   # журнал лагов: сторож записывает, когда окно замирает и на чём
        self.show_source = True                # в списке субтитров под переводом серым — английский оригинал
        self.hotkeys: dict[str, list[str]] = {}   # горячие клавиши, которые человек поменял (код команды → клавиши)
        self.ripple_gap = True                 # удалили кусок видео из середины — всё правее съезжает влево
        self.ripple_start = True               # удалили кусок в начале — ролик со всем остальным съезжает к нулю
        self.touchpad = False                  # таймлайн под тачпад: вверх-вниз — дорожки, вбок — время
        self.views: dict = {}                  # где остановились в каждом проекте: {путь: {"t", "pps", "scroll", …}}
        self.frame_dir = ""                    # куда в прошлый раз сохраняли кадр и собранный проект
        self.bundle_dir = ""
        self.animations = True                 # анимация интерфейса (переезды плашек, раскрытие блоков)
        self.mask_brush = 20                   # радиус карандаша и ластика масок (единицы кадра 1080)
        self.always_save = False               # при закрытии и открытии другого проекта сохранять без вопроса
        self.bg_render = True                  # фоновый рендер кусков, пока идёт работа над проектом
        self.track_mode = "object"            # как следить за объектом: object, plane или shape
        self.update_checked = 0.0             # когда в последний раз спрашивали GitHub о новой версии
        self.update_skip = ""                 # версия, которую попросили не предлагать
        self.next_later = 0.0                 # когда про LasSubbik 2 ответили «Позже»
        self.next_never = False               # про LasSubbik 2 больше не напоминать
        self.translate_with = ""              # чем переводить: chatgpt, deepl или offline (пусто — ещё не выбирали)
        self.translate_offline = ""           # какая нейросеть без интернета: hy-small, hy-big, gemma
        self.prompt_translate = ""            # свой промт перевода для ChatGPT (пусто — обычный)
        self.prompt_cover = ""                # свой промт обложки для ChatGPT (пусто — обычный)
        self.deepl_key = ""                   # ключ DeepL API
        self.font_favorites: list[str] = []   # избранные шрифты — в начале списков шрифтов
        self.font_categories: dict[str, list[str]] = {}   # свои категории шрифтов: название → шрифты
        self.font_recent: list[str] = []      # шрифты, которые применяли последними (новые первыми)
        self.font_on_video = True             # меню шрифтов: примерять шрифт на видео (под мышью и выбранный)
        self.font_cyr = False                 # меню шрифтов: показывать только шрифты с русскими буквами
        self.font_category_colors: dict[str, str] = {}    # цвет метки у своих категорий шрифтов
        self.task_history: dict = {}          # сколько шли задачи в прошлые разы — для оценки «осталось»
        self.groq_key = ""                    # ключ Groq: автосубтитры онлайн (бесплатный тариф)
        self.assembly_key = ""                # ключ AssemblyAI: автосубтитры онлайн (50 $ бесплатно, дальше платно)
        self.asr_where = "local"              # где распознавать автосубтитры: local — на компьютере, groq — онлайн
        self.recent: list[dict] = []          # последние проекты: [{"path": …, "time": …}], новые первыми
        try:
            with open(path, encoding="utf-8") as f:
                data = json.load(f)
            self.presets = {str(k): {**DEFAULT_STYLE, **v} for k, v in data.get("presets", {}).items()}
            self.default_preset = data.get("default_preset")
            self.volume = max(0, min(100, int(data.get("volume", 100))))
            self.colors = [str(c) for c in data.get("colors", [])]
            self.render = dict(data.get("render", {}))
            self.list_height = max(90, min(1500, int(data.get("list_height", 220))))
            self.snap = bool(data.get("snap", True))
            self.sections = {str(k): bool(v) for k, v in dict(data.get("sections", {})).items()}
            self.window = dict(data.get("window", {}))
            self.hard_fill = data.get("hard_fill", "smart") if data.get("hard_fill") in ("smart", "blur", "color") else "smart"
            self.hard_strength = max(1, min(400, int(data.get("hard_strength", 40))))
            self.hard_color = str(data.get("hard_color", "#000000"))
            self.asr_cuda_asked = bool(data.get("asr_cuda_asked", False))
            self.shape_cuda_asked = bool(data.get("shape_cuda_asked", False))
            self.asr_speed = {k: float(v) for k, v in dict(data.get("asr_speed", {})).items() if k in ("gpu", "cpu")}
            self.pen_color = str(data.get("pen_color", "#101010"))
            self.pen_size = max(1, min(200, int(data.get("pen_size", 10))))
            shape = data.get("pen_shape", "free")
            self.pen_shape = shape if shape in ("free", "rect", "ellipse", "line", "arrow") else "free"
            self.pen_fill = bool(data.get("pen_fill", False))
            self.show_ass_tags = bool(data.get("show_ass_tags", True))
            self.spell_ignore = [str(w) for w in data.get("spell_ignore", [])][:5000]
            self.translate_with = str(data.get("translate_with", ""))
            self.translate_offline = str(data.get("translate_offline", ""))
            self.prompt_translate = str(data.get("prompt_translate", ""))
            self.prompt_cover = str(data.get("prompt_cover", ""))
            self.deepl_key = str(data.get("deepl_key", ""))
            self.groq_key = str(data.get("groq_key", ""))
            self.assembly_key = str(data.get("assembly_key", ""))
            self.font_favorites = [str(f) for f in data.get("font_favorites", [])] if isinstance(data.get("font_favorites"), list) else []
            cats = data.get("font_categories", {})
            self.font_categories = {str(k): [str(x) for x in v] for k, v in cats.items() if isinstance(v, list)} \
                if isinstance(cats, dict) else {}
            self.font_recent = [str(f) for f in data.get("font_recent", [])][:20] if isinstance(data.get("font_recent"), list) else []
            self.font_cyr = bool(data.get("font_cyr", False))
            self.font_on_video = bool(data.get("font_on_video", True))
            colors = data.get("font_category_colors", {})
            self.font_category_colors = {str(k): str(v) for k, v in colors.items()} if isinstance(colors, dict) else {}
            self.task_history = data.get("task_history", {}) if isinstance(data.get("task_history"), dict) else {}
            self.asr_where = data.get("asr_where", "local") if data.get("asr_where") in ("local", "groq", "assembly") else "local"
            self.bg_render = bool(data.get("bg_render", True))
            self.always_save = bool(data.get("always_save", False))
            self.mask_brush = int(data.get("mask_brush", 20)) if isinstance(data.get("mask_brush", 20), (int, float)) else 20
            self.animations = bool(data.get("animations", True))
            self.lag_log = bool(data.get("lag_log", False))
            self.frame_dir = str(data.get("frame_dir", ""))
            views = data.get("views", {})
            self.views = {str(k): dict(v) for k, v in views.items() if isinstance(v, dict)} if isinstance(views, dict) else {}
            self.bundle_dir = str(data.get("bundle_dir", ""))
            self.touchpad = bool(data.get("touchpad", False))
            self.ripple_gap = bool(data.get("ripple_gap", True))
            self.ripple_start = bool(data.get("ripple_start", True))
            self.show_source = bool(data.get("show_source", True))
            self.notify_on = bool(data.get("notify_on", True))
            self.auto_update = bool(data.get("auto_update", True))
            self.autosave_min = data.get("autosave_min") if data.get("autosave_min") in (0, 1, 2, 5, 30, 60) else 2
            self.cache_gb = data.get("cache_gb") if data.get("cache_gb") in (5, 12, 30) else 12
            hot = data.get("hotkeys", {})
            self.hotkeys = {str(k): [str(x) for x in v][:2] for k, v in hot.items() if isinstance(v, list)} \
                if isinstance(hot, dict) else {}
            self.toast_pos = data.get("toast_pos", "br") if data.get("toast_pos") in ("br", "bl", "tr", "tl", "c") else "br"
            self.track_mode = data.get("track_mode", "object") if data.get("track_mode") in ("object", "plane", "shape") else "object"
            self.update_checked = float(data.get("update_checked", 0.0))
            self.update_skip = str(data.get("update_skip", ""))
            self.next_later = float(data.get("next_later", 0.0))
            self.next_never = bool(data.get("next_never", False))
            self.recent = [{"path": str(r["path"]), "time": float(r.get("time", 0))} for r in data.get("recent", [])][:8]
        except (OSError, ValueError, AttributeError):
            pass

    def save(self) -> None:
        tmp = self.path + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump({"presets": self.presets, "default_preset": self.default_preset, "volume": self.volume,
                       "colors": self.colors, "render": self.render,
                       "list_height": self.list_height, "snap": self.snap, "sections": self.sections, "window": self.window, "hard_fill": self.hard_fill, "hard_strength": self.hard_strength, "hard_color": self.hard_color, "asr_speed": self.asr_speed, "asr_cuda_asked": self.asr_cuda_asked, "shape_cuda_asked": self.shape_cuda_asked, "pen_color": self.pen_color, "pen_size": self.pen_size, "pen_shape": self.pen_shape, "pen_fill": self.pen_fill, "show_ass_tags": self.show_ass_tags, "spell_ignore": self.spell_ignore, "translate_with": self.translate_with, "translate_offline": self.translate_offline, "prompt_translate": self.prompt_translate, "prompt_cover": self.prompt_cover, "deepl_key": self.deepl_key, "groq_key": self.groq_key, "assembly_key": self.assembly_key, "task_history": self.task_history, "font_favorites": self.font_favorites, "font_categories": self.font_categories, "font_recent": self.font_recent, "font_cyr": self.font_cyr, "font_on_video": self.font_on_video, "font_category_colors": self.font_category_colors, "asr_where": self.asr_where, "recent": self.recent, "bg_render": self.bg_render, "always_save": self.always_save, "mask_brush": self.mask_brush, "animations": self.animations, "lag_log": self.lag_log, "frame_dir": self.frame_dir, "views": self.views, "bundle_dir": self.bundle_dir, "touchpad": self.touchpad, "ripple_gap": self.ripple_gap, "ripple_start": self.ripple_start, "hotkeys": self.hotkeys, "show_source": self.show_source, "notify_on": self.notify_on, "auto_update": self.auto_update, "autosave_min": self.autosave_min, "cache_gb": self.cache_gb, "toast_pos": self.toast_pos, "track_mode": self.track_mode, "update_checked": self.update_checked, "update_skip": self.update_skip, "next_later": self.next_later, "next_never": self.next_never}, f, ensure_ascii=False, indent=1)
        for attempt in range(6):
            try:
                os.replace(tmp, self.path)
                return
            except PermissionError:          # Windows: файл на миг занят антивирусом или индексатором — подождём
                time.sleep(0.05 * (attempt + 1))
            except OSError:
                break
        # не получилось — не страшно: настройки запишутся при следующем изменении, программа из-за этого не падает

    def default_style(self) -> dict:
        """Стиль, в котором создаются новые субтитры."""
        return dict(self.presets.get(self.default_preset or "", DEFAULT_STYLE))
