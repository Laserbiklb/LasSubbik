"""Главное окно LasSubbik."""
from __future__ import annotations

import copy
import dataclasses
import json
import math
import os
import threading
import time
import uuid

import subprocess
import re
import sys

import numpy as np

from PySide6.QtCore import QEasingCurve, QEvent, QPropertyAnimation, QPoint, QRectF, QSize, Qt, QTimer, QUrl, Signal
from PySide6.QtGui import QAction, QDesktopServices, QFont, QFontMetrics, QIcon, QImage, QPainterPath, QPolygonF
from PySide6.QtWidgets import (
    QAbstractItemView, QAbstractScrollArea, QAbstractSpinBox, QCheckBox, QDialog, QFontComboBox, QFrame, QApplication, QComboBox, QFileDialog, QLineEdit, QMenu, QPlainTextEdit, QTableWidget, QTextEdit, QHBoxLayout, QLabel, QMainWindow, QMessageBox, QPushButton,
    QScrollArea, QSizePolicy, QSlider, QSpinBox, QSplitter, QTabWidget, QToolBar, QToolButton, QVBoxLayout, QWidget,
)

from . import humane
from . import hotkeys, richtext
from . import project as project_mod
from . import shown as shown_version
from . import widgets as _widgets
from .widgets import SlideGroup, FitScroll, JumpSlider, Squeeze, SlidePill, Toast, fade_in, panel_header, plural
from . import APP_NAME
from .asr import transcribe_best
from . import torch_cuda
from .audio import AUDIO_EXT, AudioCache, build_cache, is_audio, is_cached
from .media import VIDEO_EXT, is_video, probe_files
from .models import ALIGN, ASR, LAMA, OCR, OLD_ASR_DIR, SAM2, SAM2V, VAD, VIT, fmt_size, missing_size, prepare
from .player import PlayerView, Transport, frame_image
from .proxy import build_proxies, missing as missing_proxies
from .project import (IMAGE_EXT, PICTURE_MS, PICTURE_STYLE, Clip, Drawing, Mask, Picture, Project, Sub, Track,
                      corners_of, fmt_time, is_image)
from .draw_panel import DrawLayer, DrawPanel, erase
from .extras_panel import ExtrasPanel
from .fonts_catalog import FONTS_DIR, download as download_fonts, files_for, load_installed
from .fonts_menu import FontLibrary, FontsDialog, quick_menu
from . import gpu_runtime
from .icons import icon
from .inpaint import SmartPreview, preview_key
from .mask_items import MaskLayer, OverPatch
from .masks import preview_patches
from .mask_preview import MaskPreview
from .masks_panel import FILLS, MasksPanel
from .ocr import find_best, read_region
from .tracker import simplify, track, track_shape
from .fast_render import FFMPEG_SIZE, download_ffmpeg, find_ffmpeg
from .paths import APP_DIR, AUTOSAVE_PATH
from .report import build_report
from .render import ClipReader, output_size, render
from .render_dialog import RenderDialog
from .settings import Settings
from .bg_render import BackgroundRender
from .start_screen import StartScreen, make_thumb
from .subs_io import SUB_EXT, is_subs, load_subs
from .subs_panel import SubsPanel
from .subtitles import SubtitleItem, to_srt
from .tasks import ProgressOverlay, TaskRunner
from .timeline import TimelinePanel
from .translate import join_ass, split_ass
from .translate_dialog import TranslateChooser, TranslateDialog

PROJECT_FILTER = "Проект LasSubbik (*.lassubbik)"
OPEN_FILTER = "Проект или собранный архив (*.lassubbik *.zip)"
VIDEO_FILTER = ("Видео, звук и картинки (" + " ".join("*" + e for e in VIDEO_EXT + AUDIO_EXT + IMAGE_EXT) + ");;"
                "Картинки (" + " ".join("*" + e for e in IMAGE_EXT) + ");;Все файлы (*)")
EMPTY_HINT = "Перетащите видео или звук в окно или нажмите «Импорт»"
MAX_UNDO = 100
HOLD_DELAY_MS = 350      # сколько держать стрелку, прежде чем начнётся быстрая перемотка
HOLD_FRAMES = 4          # кадров за один шаг быстрой перемотки (шаги идут 30 раз в секунду)


MODE_MONTAGE = 4
MODE_ICONS = {4: "montage", 0: "subs", 1: "clean", 2: "draw", 3: "mark"}
# режимы в верхней полосе: название и номер страницы правой панели
MODES = (("Субтитры", 0), ("Чистка кадра", 1), ("Оформление", MODE_MONTAGE))

def render_after_background(report, bg, data: dict, settings) -> dict:
    """Фоновая задача рендера: сначала дожидается, пока фоновый рендер отпустит свои куски, потом рендерит."""
    bg.stop()                                    # фон уже остановлен (идёт задача), но кусок мог быть на середине
    limit = time.time() + 20
    while bg.running and time.time() < limit:
        report(0, "Останавливаю фоновый рендер…")
        time.sleep(0.05)
    return render(report, data, settings)


class MainWindow(QMainWindow):
    updateFound = Signal(object)                 # проверка обновлений идёт в стороне, ответ приходит сюда

    def __init__(self) -> None:
        super().__init__()
        load_installed()                         # шрифты из папки fonts рядом с программой
        self.fonts = FontLibrary(self)           # следит за новыми шрифтами: они появляются без перезапуска
        self._ctrl_keys: dict[tuple[bool, int], QAction] = {}    # (Shift, код клавиши) → действие
        self.settings = Settings()
        self.project = Project()
        self.project.style = self.settings.default_style()
        self.undo_stack: list[str] = []
        self.redo_stack: list[str] = []
        self.dirty = False
        self.setAcceptDrops(True)
        self.resize(1280, 800)

        self.view = PlayerView()
        self.view.setAcceptDrops(False)          # иначе окно просмотра «съедает» перетаскивание файлов
        self.view.viewport().setAcceptDrops(False)
        self._anim_show: dict | None = None      # идёт показ анимации субтитра из панели
        self._fullscreen = False
        self._was_maximized = False
        self.sub_items: list[SubtitleItem] = []  # по одному слою на каждый субтитр, видимый одновременно
        self._sub_layer(0)
        self.cache = AudioCache()
        self.transport = Transport(self.project, self.view, self.cache)
        self.panel = TimelinePanel(self.project, self.cache)
        self.timeline = self.panel.timeline
        self.subs_panel = SubsPanel(self.project, self.settings)
        self.extras = ExtrasPanel(self.project, self.settings)
        self.masks_panel = MasksPanel(self.project, self.settings)
        self.masks_panel.aboutToChange.connect(self._push_undo)
        self.masks_panel.changed.connect(self._project_changed)
        self.masks_panel.drawRequested.connect(self.start_mask)
        self.masks_panel.brushRequested.connect(self._mask_brush)
        self.masks_panel.maskSelected.connect(self._mask_picked)
        self.masks_panel.trackRequested.connect(self.track_mask)
        self.masks_panel.pointsToggled.connect(self._sam_points_mode)
        self.masks_panel.pointsCleared.connect(self._sam_points_clear)
        self.masks_panel.pointsCheck.connect(self._sam_points_check)
        self.masks_panel.hardsubsRequested.connect(self.find_hardsubs)
        self.masks_panel.gpuRequested.connect(self.speed_up_with_gpu)
        self._region_pick = False                # следующий нарисованный прямоугольник — место поиска вшитых субтитров
        self._read_pick = False                  # следующий нарисованный прямоугольник — прочитать в нём текст
        self._object_pick = False                # следующая рамка — маска по форме объекта (нейросеть SAM)
        self.draw_panel = DrawPanel(self.project, self.settings)
        self.draw_panel.aboutToChange.connect(self._push_undo)
        self.draw_panel.changed.connect(self._project_changed)
        self.draw_panel.penToggled.connect(self._pen_mode)
        self.draw_panel.penChanged.connect(self._pen_setup)
        self.draw_panel.eraserToggled.connect(self._eraser_mode)
        self.view.eraseBegin.connect(self._erase_begin)
        self.view.erasePoint.connect(self._erase_point)
        self._erase_undo = False
        self.draw_layer = DrawLayer(self.project)
        self.draw_layer.on_select = lambda drawing_id: self.timeline.select(drawing_id)
        self.draw_layer.on_press = lambda: (self.transport.pause(), self._push_undo())
        self.draw_layer.on_edit = self._drawing_edit
        self.draw_layer.on_release = self._sub_drag_end
        self.view.scene().addItem(self.draw_layer)
        self.view.strokeDrawn.connect(self._stroke_drawn)
        self.view.shapeDrawn.connect(self._shape_drawn)
        self.view.emptyClicked.connect(self._deselect)
        self.view.contextRequested.connect(self._view_menu)
        self._text_editor: QPlainTextEdit | None = None
        self.toast_box = Toast(self)
        self.toast_box.corner = self.settings.toast_pos   # где появляются сообщения (меню «Файл»)
        self.start = StartScreen(self)           # стартовый экран: виден, пока проект пуст
        self.start.filesDropped.connect(self._open_paths)
        self.start.chooseFiles.connect(self.import_dialog)
        self.start.openProject.connect(self.open_dialog)
        self.start.openRecent.connect(self._open_recent)
        self.start.removeRecent.connect(self._forget_recent)
        self.start.recoverChosen.connect(self._recovery_answer)
        self._recovery_data: dict | None = None
        self._autosave = QTimer(self)
        self._autosave.setInterval(self.autosave_interval())                 # как часто — в «Настройках»
        from . import chunks as _chunks
        _chunks.CACHE_LIMIT = self.settings.cache_gb * 2**30
        self._autosave.timeout.connect(self.autosave)
        self._autosave.start()
        self.view.zoomChanged.connect(lambda z: self.statusBar().showMessage(
            f"Картинка приближена: {z * 100:.0f}% · двигать — колёсиком, Shift+колёсико или средней кнопкой мыши" if z > 1
            else "Картинка показана целиком.", 4000))
        self.view.zoomChanged.connect(lambda _z: self._update_status())
        self._pen_setup()
        self.mask_layer = MaskLayer(self.project)
        self.mask_preview = MaskPreview(self)          # размытие под масками при проигрывании — в отдельном потоке
        self.mask_preview.ready.connect(self._mask_preview_ready)
        self.mask_layer.on_select = lambda mask_id: self.timeline.select(mask_id)
        self.mask_layer.on_press = lambda: (self.transport.pause(), self._push_undo())
        self.mask_layer.on_edit = self._mask_drag
        self.mask_layer.on_release = self._sub_drag_end
        self.mask_layer.on_mesh = self._mask_mesh
        self.mask_layer.on_mesh_struct = lambda mask, fn: self._mesh_struct(mask, fn)
        self.view.scene().addItem(self.mask_layer)
        self.view.maskDrawn.connect(self._mask_drawn)
        self.view.maskPainted.connect(self._mask_painted)
        self.view.mask_brush = float(self.settings.mask_brush)
        self.masks_panel.brushSized.connect(lambda v: (setattr(self.view, "mask_brush", v), self.view.viewport().update()))
        self.view.samPoint.connect(self._sam_point)
        self.view.drawCancelled.connect(lambda: (self.masks_panel.set_drawing(None), self.masks_panel.show_points(False), setattr(self, "_region_pick", False), setattr(self, "_read_pick", False), setattr(self, "_object_pick", False),
                                                 self.draw_panel.set_pen(False), self.draw_panel.set_eraser(False)))
        self.smart = SmartPreview()              # умная заливка для окна просмотра считается в фоне
        self.smart.ready.connect(self._smart_ready)
        self._smart_done: dict[str, tuple] = {}  # id маски → (ключ кадра, картинка, рамка)
        self._smart_timer = QTimer(self)
        self._smart_timer.setSingleShot(True)
        self._smart_timer.setInterval(300)
        self._smart_timer.timeout.connect(self._smart_request)
        self._lama_asked = False
        self._gpu_asked = False
        self._smart_asked: list = []
        self.masks_panel.changed.connect(self._check_smart_model)
        self._video_frame = None                 # последний показанный кадр — из него берётся картинка для размытия
        self.view.minimap.need_thumb = lambda: self._minimap_thumb()
        self._frame_rgb = None
        self.view.video_item.videoSink().videoFrameChanged.connect(self._on_video_frame)
        self.extras.aboutToChange.connect(self._push_undo)
        self.extras.changed.connect(self._project_changed)
        self.extras.captureFrameRequested.connect(self.capture_cover)
        self.extras.coverGptRequested.connect(self.cover_gpt)
        # водяной знак — такой же слой, как субтитр: его можно тащить, растягивать и вращать на видео
        self.wm_item = SubtitleItem(self.project)
        self.wm_item.setZValue(500)
        self.wm_item.on_press = lambda: (self.transport.pause(), self._push_undo())
        self.wm_item.on_edit = self._wm_drag
        self.wm_item.on_release = self._sub_drag_end
        self.wm_item.on_mesh_struct = lambda fn: self._mesh_struct(self.wm_item, fn)
        self.view.scene().addItem(self.wm_item)
        # режим ASS: субтитры рисует libass — со всеми тегами, как в плеерах
        from .ass_view import AssLayer
        self.ass_layer = AssLayer(self.project)
        self.ass_layer.setZValue(100)
        self.ass_layer.setVisible(False)
        self.ass_layer.on_press = self._ass_press
        self.ass_layer.on_move = self._ass_move
        self.ass_layer.on_release = self._ass_release
        self.ass_layer.on_double = lambda sub: self.edit_sub_text(None, sub)
        self.view.scene().addItem(self.ass_layer)

        from .tasks import Downloads
        self.downloads = Downloads(self, self._task_failed)   # загрузки — в фоне, программой можно пользоваться
        self._dl_ready = None                                 # (заголовок, подпись, действие) — скачалось, можно продолжить
        self._build_actions()
        self._build_layout()
        _widgets.ANIMATE = self.settings.animations
        from .saver import Saver
        self.saver = Saver(self)                 # проект пишется на диск в фоне — окно при сохранении не замирает
        self.saver.failed.connect(self._save_failed)
        from .lagwatch import LagWatch
        self.lag = LagWatch(self._lag_context)   # журнал лагов (включается в настройках, раздел «Помощь»)
        self.transport.playingChanged.connect(
            lambda on: self.lag.play_begin(self.project.fps) if on else self.lag.play_end())
        if self.settings.lag_log:
            self.lag.start()
        from .models_box import ModelsBox
        self.models_box = ModelsBox()            # список моделей нужен сразу; само окно настроек строится при первом открытии
        self._settings_dialog = None
        self.models_box.downloadRequested.connect(
            lambda specs: self.downloads.run("Модели", prepare, list(specs), on_done=lambda _ok: self.models_box.refresh()))
        self.models_box.addonRequested.connect(self._get_addon)
        self.models_box.removeRequested.connect(self._remove_download)
        from .action_bar import ActionBar
        self.action_bar = ActionBar(self.view.viewport())   # кнопки над выделенным на видео
        self._action_timer = QTimer(self)
        self._action_timer.setInterval(120)                  # следит за выделением, временем, масштабом и перетаскиванием
        self._action_timer.timeout.connect(self._update_action_bar)
        self._action_timer.start()

        self.overlay = ProgressOverlay(self)
        self.tasks = TaskRunner(self.overlay, self._task_failed)
        self.tasks.history = self.settings.task_history       # «осталось примерно» с учётом прошлых запусков
        self.tasks.save_history = self.settings.save
        from . import hardware
        hardware.gpu_known()                         # спрашиваем драйвер видеокарты заранее, в стороне — потом ответ уже есть
        hardware.adapters_known()                    # и список всех видеокарт (AMD, Intel) — тоже заранее, в стороне
        self.updateFound.connect(self._update_answer)
        self.tasks.progress.connect(self._track_progress)
        self.tasks.done.connect(self._task_finished)
        self.tasks.stateChanged.connect(self._task_show)
        self.tasks.queued.connect(lambda new, now: self.toast(f"«{new}» начнётся, когда закончится «{now}»."))
        self.downloads.done.connect(lambda t: (self._show_done(t), self._away() and self._notify(
            f"{APP_NAME}: {t} — скачано", "Щёлкните, чтобы открыть программу.")))
        self.tasks.busyChanged.connect(self._track_stop)
        self._update_found = None                    # найденный, но ещё не установленный выпуск (для значка внизу)
        self._update_notified = ""                   # о какой версии уже было уведомление Windows
        self._tray_click = None
        QTimer.singleShot(20000, self._sweep_caches)    # звук и копии роликов, не открывавшихся месяц, — удаляем
        QTimer.singleShot(1500, self._offer_next)       # вышел LasSubbik 2
        QTimer.singleShot(5000, lambda: self.check_updates(when="start"))   # при каждом запуске — новая версия на GitHub?
        self._update_timer = QTimer(self)            # и каждый час, пока программа открыта
        self._update_timer.setInterval(3600_000)
        self._update_timer.timeout.connect(lambda: self.check_updates(when="hourly"))
        self._update_timer.start()
        QTimer.singleShot(15000, self._update_cleanup)
        QTimer.singleShot(8000, self._remove_old_asr)
        self.bg = BackgroundRender(self)             # фоновый рендер кусков ролика, пока идёт работа
        self.bg.enabled = self.settings.bg_render
        self.bg.changed.connect(self._bg_changed)
        self.tasks.busyChanged.connect(self.bg.hold)
        self.transport.playingChanged.connect(lambda on: None if on else self.bg.poke(600))

        self.timeline.seekRequested.connect(self.transport.seek)
        self.timeline.seekExact.connect(lambda t: self.transport.seek(t, exact=True))
        self.timeline.aboutToChange.connect(self._push_undo)
        self.timeline.changed.connect(self._project_changed)
        self.timeline.keysMoved.connect(lambda _cid: (self._show_sub_at(self.transport.shown_t), self._update_masks()))
        self.timeline.message.connect(lambda text: self.statusBar().showMessage(text, 5000))
        self.timeline.selectionChanged.connect(self._selection_changed)
        self.timeline.selectionChanged.connect(lambda _id: self._show_sam_prompt())
        self.timeline.activated.connect(lambda cid: self.subs_panel.select(cid, edit=True))
        self.subs_panel.preview.connect(self._subs_preview)
        self.subs_panel.aboutToChange.connect(self._push_undo)
        self.subs_panel.changed.connect(self._project_changed)
        self.subs_panel.subSelected.connect(self._sub_selected)
        self.subs_panel.autoRequested.connect(self.auto_subs)
        self.subs_panel.autoWhereRequested.connect(self._auto_where)
        self.subs_panel.show_auto_where()
        self.subs_panel.translateRequested.connect(self.translate_subs)
        self.subs_panel.spellRequested.connect(self.check_spelling)
        # ошибки в репликах ищутся сами, пока вы работаете, и подчёркиваются в списке и в поле правки
        from . import live_spell, rich_edit
        live_spell.LIVE = self.live_spell = live_spell.LiveSpell(self)
        self.live_spell.ignore = {w.lower() for w in self.settings.spell_ignore}
        self.live_spell.updated.connect(self._spell_updated)
        rich_edit.ON_IGNORE = self._spell_ignore_word
        rich_edit.FONT_PICKER = self._pick_word_font        # «Все шрифты…» для выделенных слов
        rich_edit.FONT_RECENT = self._word_fonts
        self.subs_panel.readTextRequested.connect(self.read_text_pick)
        self.subs_panel.perspRequested.connect(self._persp_selected)
        self.subs_panel.perspClearRequested.connect(self._persp_clear_selected)
        self.subs_panel.exportSrtRequested.connect(self.export_srt)
        self.subs_panel.exportAssRequested.connect(self.export_ass)
        self.subs_panel.fontMenuRequested.connect(lambda: self.font_quick("subs"))
        self.extras.fontMenuRequested.connect(lambda: self.font_quick("watermark"))
        self.subs_panel.ass_panel.fontMenuRequested.connect(lambda: self.font_quick("ass"))
        self.subs_panel.animPreview.connect(self.preview_animation)
        self._anim_timer = QTimer(self)
        self._anim_timer.setInterval(16)
        self._anim_timer.timeout.connect(self._anim_tick)
        self.subs_panel.importSubsRequested.connect(self.import_subs)
        self.transport.timeChanged.connect(self._time_changed)
        self.transport.frameTimeChanged.connect(self._show_sub_at)
        self.transport.frameTimeChanged.connect(lambda _t: self._show_sam_prompt())
        self.timeline.hoverTime.connect(self.transport.preview)
        self.transport.playingChanged.connect(lambda on: self.play_btn.setIcon(self._play_icons[1 if on else 0]))
        self.transport.anchorChanged.connect(self.timeline.set_anchor)
        self.transport.error.connect(lambda text: self.statusBar().showMessage(
            "Видео не проигрывается: " + humane.plain(text, "плеер не смог прочитать этот файл."), 8000))

        self._step_dir = 0
        self._hold_delay = QTimer(self)
        self._hold_delay.setSingleShot(True)
        self._hold_delay.setInterval(HOLD_DELAY_MS)
        self._hold_timer = QTimer(self)
        self._hold_timer.setInterval(33)
        self._hold_delay.timeout.connect(self._hold_timer.start)
        self._hold_timer.timeout.connect(self._hold_tick)

        self.transport.set_volume(self.settings.volume)
        self.apply_hotkeys()
        self._refresh_ui()
        QApplication.instance().installEventFilter(self)

    # ---------- интерфейс ----------
    def _action(self, text: str, slot, *keys: str, checkable: bool = False) -> QAction:
        act = QAction(text, self)
        # Сочетания регистрируем только латиницей. Если добавить к тому же действию русскую букву,
        # в русской раскладке совпадают оба варианта, Qt считает сочетание неоднозначным и не выполняет ничего.
        # Раскладку вместо этого обрабатывает eventFilter — по коду самой клавиши.
        # Клавиши здесь не задаются: все горячие клавиши ловит eventFilter по таблице из hotkeys.py —
        # так они работают в любой раскладке и их можно переназначить (Файл → «Горячие клавиши…»).
        act.setCheckable(checkable)
        act.triggered.connect(slot)
        self.addAction(act)
        return act

    def _build_actions(self) -> None:
        a = self._action
        self.act_import = a("Импорт", self.import_dialog, "Ctrl+I")
        self.act_open = a("Открыть проект", self.open_dialog, "Ctrl+O")
        self.act_save = a("Сохранить", self.save, "Ctrl+S")
        self.act_save_as = a("Сохранить как…", self.save_as, "Ctrl+Shift+S")
        self.act_bundle = a("Собрать проект в архив…", self.bundle_project)
        self.act_bundle.setToolTip("Проект вместе с видео, картинками, шрифтами и стилями — одним zip-файлом, "
                                   "чтобы открыть на другом компьютере")
        self.act_frame = a("Сохранить кадр…", self.save_frame, "Ctrl+Shift+E")
        self.act_render = a("Рендер", self.render_dialog, "Ctrl+M", "Ctrl+Ь")
        self.act_undo = a("Отменить", self.undo, "Ctrl+Z", "Ctrl+Я")
        self.act_redo = a("Вернуть", self.redo, "Ctrl+Shift+Z", "Ctrl+Y", "Ctrl+Shift+Я", "Ctrl+Н")
        # одиночные клавиши (V, C, пробел, Delete…) ловит eventFilter ниже: так они работают
        # в любой раскладке и не «умирают», когда фокус стоит в поле панели справа
        self.act_select = a("Курсор", lambda: self.set_tool("select"), checkable=True)
        self.act_razor = a("Обрезка", lambda: self.set_tool("razor"), checkable=True)
        self.act_pen = a("Карандаш", self.toggle_pen, checkable=True)

        self.act_copy = a("Копировать", lambda: self.timeline.copy_selected(), "Ctrl+C", "Ctrl+С")
        self.act_cut = a("Вырезать", lambda: self.timeline.cut_selected(), "Ctrl+X", "Ctrl+Ч")
        self.act_paste = a("Вставить", lambda: self.timeline.paste(), "Ctrl+V", "Ctrl+М")
        self.act_select_all = a("Выделить всё", lambda: self.timeline.select_all(), "Ctrl+A", "Ctrl+Ф")
        self.act_marker = a("Маркер", lambda: self.timeline.add_marker())
        self.act_range_in = a("Начало отрезка для рендера", lambda: self._range_mark("in"))
        self.act_range_out = a("Конец отрезка для рендера", lambda: self._range_mark("out"))
        self.act_range_clear = a("Убрать отрезок для рендера", lambda: self._range_mark(None))
        self.act_full = a("На весь экран", lambda: self.toggle_fullscreen(), "F11")
        self.act_report = a("Собрать отчёт о неполадке…", self.make_report)
        self.act_hardware = a("Что программа знает о компьютере…", self.show_hardware)
        self.act_update = a("Проверить обновления…", lambda: self.check_updates(manual=True))
        self.act_history = a("Что нового (история версий)…", self.show_history)
        self.act_keys = a("Клавиши", self.show_keys, "F1")
        self.act_bg = a("Фоновый рендер", self.toggle_bg_render)
        self.act_bg.setCheckable(True)
        self.act_bg.setChecked(self.settings.bg_render)
        self.act_bg.setToolTip("Пока вы работаете, программа заранее рендерит куски ролика. Кнопке «Рендер» остаётся их склеить.")
        self.act_key = a("Ключ на этом кадре", self.add_key_here)
        self.act_key.setToolTip("Поставить ключевой кадр выбранной маске или субтитру")
        self.act_record = a("Запись ключей", lambda on: self._record_changed(on), checkable=True)
        self.act_snap = a("Магнит", self.toggle_snap, checkable=True)
        self.act_snap.setChecked(self.settings.snap)
        self.timeline.snap_on = self.settings.snap
        self.timeline.touchpad = self.settings.touchpad
        self.timeline.ripple_gap = self.settings.ripple_gap
        self.timeline.ripple_start = self.settings.ripple_start
        self.act_split = a("Разрезать по курсору", lambda: self.timeline.split_at_playhead(), "Ctrl+B", "Ctrl+И")
        self.act_delete = a("Удалить клип", lambda: self.timeline.delete_selected())
        self.act_play = a("Воспроизведение", lambda: self.transport.toggle())
        self.act_play_here = a("Пауза на месте", lambda: self.transport.toggle_here())
        self.act_home = a("В начало", lambda: self.transport.seek(0, sound=False))
        self.act_end = a("В конец", lambda: self.transport.seek(self.project.duration))
        self.act_fit = a("Показать весь таймлайн", lambda: self.timeline.zoom_to_fit(), "Shift+Z", "Shift+Я")
        self.act_track = a("+ Дорожка", self.add_track_menu)
        self.act_hotkeys = a("Горячие клавиши…", self.edit_hotkeys)
        self._cmd_actions = {
            "play": self.act_play, "play_here": self.act_play_here, "home": self.act_home, "end": self.act_end, "full": self.act_full,
            "select": self.act_select, "razor": self.act_razor, "pen": self.act_pen, "split": self.act_split, "delete": self.act_delete,
            "marker": self.act_marker, "range_in": self.act_range_in, "range_out": self.act_range_out,
            "range_clear": self.act_range_clear, "snap": self.act_snap, "record": self.act_record, "key": self.act_key,
            "fit": self.act_fit, "copy": self.act_copy, "cut": self.act_cut, "paste": self.act_paste,
            "select_all": self.act_select_all, "undo": self.act_undo, "redo": self.act_redo, "import": self.act_import,
            "open": self.act_open, "save": self.act_save, "save_as": self.act_save_as, "render": self.act_render,
            "keys": self.act_keys, "frame": self.act_frame}
        # подсказки с клавишами: {код} заменяется текущей клавишей; без клавиши « ({код})» просто пропадает
        self._tips: list = []
        self._menu_texts = {act: act.text() for act in (self.act_import, self.act_open, self.act_save, self.act_save_as,
                                                        self.act_keys)}
        own = {self.act_select: "Курсор ({select})", self.act_razor: "Обрезка ({razor})",
               self.act_pen: "Карандаш: рисовать и писать прямо на видео ({pen})\nНастройки пера появляются в этой же полосе. "
                             "Esc, правая кнопка мыши или «Курсор» — закончить.",
               self.act_marker: "Поставить маркер на месте курсора ({marker})",
               self.act_full: "Показать видео на весь экран ({full}). Выйти — Esc",
               self.act_record: "Запись ключей ({record}): пока включена, любая правка на видео ставит "
                                "ключевой кадр на этом кадре — у текста, маски, трекера.\n"
                                "Выключена — новые ключи не появляются: на кадре с ключом правится он, "
                                "на любом другом сдвигается всё движение целиком.",
               self.act_snap: "Магнит ({snap}): курсор времени и края клипов цепляются за соседние клипы и маркеры, "
                              "текст и маски на видео — за середину кадра. Ctrl во время переноса по видео — на время без магнита",
               self.act_play: "Воспроизведение; стоп — обратно к красному курсору ({play}). Пауза на месте — {play_here}",
               self.act_key: "Ключ на этом кадре: запомнить, где сейчас стоит выбранный текст, картинка или маска ({key})\nЗапись ключей для этого включать не нужно."}
        self._act_tips = {act: own.get(act, act.text() + " ({%s})" % cid) for cid, act in self._cmd_actions.items()}
        for act, template in self._act_tips.items():
            self._tip(act, template)
        self.timeline.addTrackRequested.connect(self.add_track_menu)
        self.timeline.removeVoiceRequested.connect(self.remove_voice)
        self.act_select.setChecked(True)

    def _build_layout(self) -> None:
        # верхняя полоса: название, меню файла, режимы работы, отмена и рендер
        top = QToolBar()
        top.setMovable(False)
        top.setContextMenuPolicy(Qt.ContextMenuPolicy.PreventContextMenu)
        logo = QLabel(APP_NAME)
        logo.setObjectName("logo")
        top.addWidget(logo)
        file_btn = QPushButton("Файл  ▾")
        file_btn.setObjectName("flatButton")
        file_btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        file_menu = QMenu(file_btn)
        file_menu.setToolTipsVisible(True)       # у пунктов-переключателей подсказка, что они делают
        self.act_ass_mode = QAction("Субтитры в режиме ASS (libass)", self)
        self.act_ass_mode.setCheckable(True)
        self.act_ass_mode.setToolTip("Вкладка «Субтитры» работает с настоящим .ass: стили по имени, все теги, показ и рендер через libass. "
                                     "Настройка этого проекта.")
        self.act_ass_mode.triggered.connect(self.toggle_ass_mode)
        # в «Файле» — только работа с проектом; всё остальное — в окне «Настройки»
        self.act_settings = QAction("Настройки…", self)
        self.act_settings.triggered.connect(lambda: self.open_settings())
        for act in (self.act_import, self.act_open, self.act_save, self.act_save_as, self.act_bundle):
            file_menu.addAction(act)
        file_menu.addSeparator()
        file_menu.addAction(self.act_frame)
        file_menu.addSeparator()
        file_menu.addAction(self.act_settings)
        file_menu.addSeparator()
        file_menu.addAction(self.act_update)
        file_menu.addAction(self.act_history)
        file_btn.setMenu(file_menu)
        top.addWidget(file_btn)
        def top_sep() -> QWidget:
            holder = QWidget()
            lay = QHBoxLayout(holder)
            lay.setContentsMargins(8, 0, 8, 0)
            line = QWidget()
            line.setObjectName("topSep")
            line.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
            line.setFixedSize(1, 18)
            lay.addWidget(line)
            return holder

        top.addWidget(top_sep())
        self.project_label = QLabel("Новый проект")
        self.project_label.setObjectName("projectName")
        name_actions = [top.addWidget(self.project_label)]
        self.project_state = QLabel()               # «· изменён», пока есть несохранённые правки
        self.project_state.setObjectName("projectState")
        name_actions.append(top.addWidget(self.project_state))

        def stretch() -> QWidget:
            gap = QWidget()
            gap.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
            return gap

        top.addWidget(stretch())
        modes = self.mode_pill = SlidePill()         # подсветка выбранного режима переезжает от кнопки к кнопке
        modes_row = QHBoxLayout(modes)
        modes_row.setContentsMargins(4, 4, 4, 4)
        modes_row.setSpacing(4)
        self.mode_buttons: dict[int, QPushButton] = {}
        for title, index in MODES:
            btn = QPushButton(" " + title)
            btn.setIcon(icon(MODE_ICONS[index]))
            btn.setIconSize(QSize(16, 16))
            btn.setObjectName("modeButton")
            btn.setCheckable(True)
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            btn.clicked.connect(lambda _=False, i=index: self.set_mode(i))
            self.mode_buttons[index] = btn
            modes_row.addWidget(btn)
        self._start_hidden = [top.addWidget(modes)]      # на стартовом экране режимы и «Рендер» не нужны
        top.addWidget(stretch())
        for act, name, tip in ((self.act_undo, "undo", "Отменить ({undo})"), (self.act_redo, "redo", "Вернуть ({redo})")):
            btn = QPushButton()
            btn.setObjectName("iconButton")
            pair = QIcon(icon(name, "#b9b9c4", "#b9b9c4"))
            pair.addPixmap(icon(name, "#4a4a55", "#4a4a55").pixmap(32, 32), QIcon.Mode.Disabled)
            btn.setIcon(pair)
            btn.setIconSize(QSize(16, 16))
            btn.setFixedSize(30, 28)
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            self._tip(btn, tip)
            btn.clicked.connect(act.trigger)
            btn.setEnabled(act.isEnabled())
            act.enabledChanged.connect(btn.setEnabled)
            top.addWidget(btn)
        top.addWidget(top_sep())
        render_btn = QPushButton("Рендер")
        render_btn.setObjectName("primaryButton")
        render_btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self._tip(render_btn, "Сохранить готовое видео с вшитыми субтитрами ({render})")
        render_btn.clicked.connect(self.act_render.trigger)
        self._start_hidden.append(top.addWidget(render_btn))
        self.render_btn = render_btn
        self.addToolBar(top)
        self._top_bar = top

        def mode_titles(compact: bool) -> None:      # узко — у режимов остаются значки, название в подсказке
            for (title, index) in MODES:
                btn = self.mode_buttons[index]
                btn.setText("" if compact else " " + title)
                btn.setToolTip(title if compact else "")
            self.mode_pill.update()
        self._top_squeeze = Squeeze(top, [lambda c: [a.setVisible(not c) for a in name_actions], mode_titles])

        bar = QWidget()
        bar.setObjectName("bar")
        bar.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        row = QHBoxLayout(bar)
        row.setContentsMargins(8, 5, 8, 5)
        row.setSpacing(0)

        def button(act: QAction, name: str | None = None) -> QPushButton:
            btn = QPushButton(act.text())
            if act in self._act_tips:
                self._tip(btn, self._act_tips[act])
            else:
                btn.setToolTip(act.toolTip())
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            btn.setCheckable(act.isCheckable())
            btn.setChecked(act.isChecked())
            btn.clicked.connect(act.trigger)
            if act.isCheckable():
                act.toggled.connect(btn.setChecked)
            if name:
                btn.setObjectName(name)
            return btn

        def icon_button(act: QAction, name: str, tip: str, box: int = 26, size: int = 15, colour: str = "#b9b9c4") -> QPushButton:
            btn = button(act, "barIcon")
            btn.setText("")
            btn.setIcon(icon(name, colour, colour))
            btn.setIconSize(QSize(size, size))
            btn.setFixedSize(box, box)
            self._tip(btn, tip)
            return btn

        def separator() -> QWidget:
            line = QWidget()
            line.setObjectName("barSep")
            line.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
            line.setFixedSize(1, 18)
            return line

        # слева — время: текущее крупно, длительность приглушённо
        self.timecode = QLabel()
        self.timecode.setObjectName("timecode")
        self.timecode.setTextFormat(Qt.TextFormat.RichText)
        self.timecode.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
        self.timecode.setCursor(Qt.CursorShape.IBeamCursor)
        self.timecode.setToolTip("Щёлкните и введите время — курсор перейдёт туда.\n"
                                 "Например: 1:23.5 · 83 (секунды) · +5 или -2.5 (сдвиг от текущего места) · 120к (номер кадра)")
        self.timecode.installEventFilter(self)
        left = QHBoxLayout()
        left.setContentsMargins(6, 0, 0, 0)
        left.setSpacing(6)
        left.addWidget(self.timecode)
        left.addSpacing(10)
        # инструменты правки — тут же, под видео, с подписями: курсор и обрезка, запись ключей, магнит, маркер
        tools = QWidget()
        tools.setObjectName("seg")
        tools.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        tools_row = QHBoxLayout(tools)
        tools_row.setContentsMargins(2, 2, 2, 2)
        tools_row.setSpacing(2)
        labelled: list[tuple[QPushButton, str]] = []
        self._tool_buttons: dict = {}
        for act, name, text in ((self.act_select, "cursor", "Курсор"), (self.act_razor, "razor", "Обрезка"),
                                (self.act_pen, "draw", "Карандаш")):
            btn = button(act, "segButton")
            btn.setText(" " + text)
            btn.setIcon(icon(name, "#e6e6ee", "#e6e6ee"))
            btn.setIconSize(QSize(14, 14))
            tools_row.addWidget(btn)
            labelled.append((btn, text))
            self._tool_buttons[act] = btn
        left.addWidget(tools)
        SlideGroup(tools, [b for b, _t in labelled])          # «Курсор / Обрезка / Карандаш»: плашка переезжает
        record = button(self.act_record, "recordButton")
        record.setText(" Запись ключей")
        record.setIcon(icon("record", "#e5484d", "#e5484d"))
        record.setIconSize(QSize(12, 12))
        labelled.append((record, "Запись ключей"))
        left.addWidget(record)
        key_btn = icon_button(self.act_key, "key", self._act_tips.get(self.act_key, "Ключ на этом кадре"))
        left.addWidget(key_btn)                  # ◆ — ключ только на этом кадре, без включения записи
        snap = button(self.act_snap, "toolToggle")
        snap.setText(" Магнит")
        snap.setIcon(icon("magnet", "#dcdce4", "#dcdce4"))
        snap.setIconSize(QSize(14, 14))
        labelled.append((snap, "Магнит"))
        left.addWidget(snap)
        marker_btn = icon_button(self.act_marker, "marker", "Маркер на месте курсора ({marker})")
        left.addWidget(marker_btn)
        left.addStretch(1)

        def tool_titles(compact: bool) -> None:      # у инструментов только значки, название — во всплывающей подсказке
            compact = True
            for btn, text in labelled:
                if not btn.toolTip():
                    btn.setToolTip(text)
                btn.setText("" if compact else " " + text)
                btn.setMinimumWidth(0)
                if not compact and btn.isCheckable():   # выбранная кнопка пишется жирным — место под жирный текст заранее
                    bold = QFont(btn.font())
                    bold.setWeight(QFont.Weight.DemiBold)
                    extra = QFontMetrics(bold).horizontalAdvance(btn.text()) - btn.fontMetrics().horizontalAdvance(btn.text())
                    btn.setMinimumWidth(btn.sizeHint().width() + max(0, extra) + 2)
        # по центру — воспроизведение и шаг на кадр
        self._play_icons = (icon("play", "#ffffff", "#ffffff"), icon("pause", "#ffffff", "#ffffff"))
        self.play_btn = button(self.act_play, "playRound")
        self.play_btn.setText("")
        self.play_btn.setIcon(self._play_icons[0])
        self.play_btn.setIconSize(QSize(15, 15))
        self.play_btn.setFixedSize(28, 28)
        self.act_prev = self._action("На кадр назад", lambda: self._frame_button(-1))
        self.act_next = self._action("На кадр вперёд", lambda: self._frame_button(1))
        middle = QHBoxLayout()
        middle.setSpacing(8)
        prev_btn = icon_button(self.act_prev, "prev", "На кадр назад (←)")
        next_btn = icon_button(self.act_next, "next", "На кадр вперёд (→)")
        middle.addWidget(prev_btn)
        middle.addWidget(self.play_btn)
        middle.addWidget(next_btn)
        # скорость просмотра: только для просмотра в программе, звук без изменения тона, на готовое видео не влияет
        self.speed_btn = QPushButton("1×")
        self.speed_btn.setObjectName("barIcon")
        self.speed_btn.setFixedHeight(24)
        self.speed_btn.setMinimumWidth(38)
        self.speed_btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.speed_btn.setToolTip("Скорость просмотра. Тон звука не меняется. На готовое видео не влияет.")
        speed_menu = QMenu(self.speed_btn)
        self._speed_actions = {}
        for rate in self.SPEEDS:
            act = speed_menu.addAction(self._speed_text(rate))
            act.setCheckable(True)
            act.setChecked(rate == 1.0)
            act.triggered.connect(lambda _c=False, r=rate: self._set_speed(r))
            self._speed_actions[rate] = act
        self.speed_btn.setMenu(speed_menu)
        self.speed_btn.setStyleSheet("QPushButton::menu-indicator { width: 0; image: none; }"
                                     " QPushButton { color: #b9b9c4; padding: 0 6px; }")
        middle.addWidget(self.speed_btn)
        # справа — второстепенное: номер кадра, громкость, полный экран
        self.frame_info = QLabel()
        self.frame_info.setObjectName("barInfo")
        volume_icon = QToolButton()                   # щелчок по динамику — звук выключить и включить
        volume_icon.setAutoRaise(True)
        volume_icon.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        volume_icon.setCursor(Qt.CursorShape.PointingHandCursor)
        volume_icon.setIconSize(QSize(15, 15))
        volume_icon.setFixedSize(24, 24)
        volume_icon.setStyleSheet("QToolButton { border: none; background: transparent; padding: 0; }"
                                  " QToolButton:hover { background: rgba(255,255,255,0.08); border-radius: 5px; }")
        volume_icon.clicked.connect(self._toggle_mute)
        self.volume_icon = volume_icon
        self.muted = False
        self._show_mute()
        self.volume = JumpSlider(Qt.Orientation.Horizontal)
        self.volume.setRange(0, 100)
        self.volume.setFixedWidth(80)
        self.volume.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.volume.setToolTip("Громкость в программе. На готовое видео не влияет.")
        self.volume.setValue(self.settings.volume)
        self.volume.valueChanged.connect(self._volume_changed)
        self.volume.sliderReleased.connect(self.settings.save)
        self.volume.installEventFilter(self.subs_panel.no_wheel)     # колёсико громкость не трогает
        right = QHBoxLayout()
        right.setSpacing(8)
        right.addStretch(1)
        right.addWidget(self.frame_info)
        right.addSpacing(4)
        right.addWidget(separator())
        right.addSpacing(4)
        right.addWidget(volume_icon)
        right.addWidget(self.volume)
        right.addSpacing(4)
        right.addWidget(separator())
        # приближение картинки: кнопка-лупа открывает ползунок; пока приближено, в углу видео — карта кадра
        self.zoom_btn = QPushButton()
        self.zoom_btn.setObjectName("barIcon")
        self.zoom_btn.setCheckable(True)
        self.zoom_btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.zoom_btn.setIcon(icon("zoom", "#b9b9c4", "#ffffff"))
        self.zoom_btn.setIconSize(QSize(15, 15))
        self.zoom_btn.setFixedSize(26, 26)
        self._tip(self.zoom_btn, "Приблизить картинку. Ещё: Ctrl + колёсико над видео; двигать — колёсиком, средней кнопкой "
                                 "мыши или по карте в углу.")
        self.zoom_btn.clicked.connect(self._zoom_popup)
        self.view.zoomChanged.connect(self._zoom_synced)
        right.addWidget(self.zoom_btn)
        full_btn = icon_button(self.act_full, "full", self._act_tips[self.act_full])
        right.addWidget(full_btn)
        row.addLayout(left, 1)                  # края одинаковой ширины — кнопки стоят ровно под серединой
        row.addLayout(middle, 0)
        row.addSpacing(8)
        row.addWidget(self.draw_panel, 0)       # настройки карандаша: видны вместо правой части, пока он включён
        self.draw_panel.hide()
        self.draw_panel.size_bar.installEventFilter(self.subs_panel.no_wheel)
        row.addLayout(right, 1)
        frame_sep, volume_sep = [w for w in bar.findChildren(QWidget)
                                 if w.objectName() == "barSep" and not self.draw_panel.isAncestorOf(w)][:2]
        self._pen_bar_on = False

        def hide(*widgets):
            return lambda compact: [w.setVisible(not compact and not self._pen_bar_on) for w in widgets]

        def uncenter(compact: bool) -> None:     # тесно — кнопки воспроизведения сдвигаются вправо, но подписи остаются
            row.setStretchFactor(left, 0 if compact or self._pen_bar_on else 1)

        def pen_bar(on: bool) -> None:
            """Карандаш включён: в полосе остаются время, инструменты и «Пуск», остальное уступает место настройкам пера."""
            self._pen_bar_on = on
            for widget in (record, key_btn, snap, marker_btn, prev_btn, next_btn, full_btn, self.zoom_btn):
                widget.setVisible(not on)
            self.draw_panel.setVisible(on)
            if self.isVisible():                 # одно гаснет, другое проявляется: видно, что полоса сменила содержимое
                for widget in ((self.draw_panel,) if on else (record, key_btn, snap, marker_btn, prev_btn, next_btn, full_btn,
                                                               self.frame_info, self.volume)):
                    if widget.isVisible():
                        fade_in(widget, 150)
            middle.setContentsMargins(10 if on else 0, 0, 0, 0)      # «Пуск» не прилипает к инструментам
            row.setStretchFactor(self.draw_panel, 1 if on else 0)
            row.setStretchFactor(right, 0 if on else 1)
            self._bar_squeeze.apply()
        self._show_pen_bar = pen_bar

        def bar_need() -> int:
            for part in (left, middle, right):
                part.invalidate()
            l, m, r = left.sizeHint().width(), middle.sizeHint().width(), right.sizeHint().width()
            margins = row.contentsMargins()
            extra = margins.left() + margins.right() + row.spacing() * 2
            if self._pen_bar_on:
                return l + m + r + extra + self.draw_panel.sizeHint().width() + 16
            if row.stretch(0) == 1:              # середина ровно по центру: обоим краям нужна ширина большего из них
                return 2 * max(l, r) + m + extra
            return l + m + r + extra
        tool_titles(True)
        self._bar_squeeze = Squeeze(bar, [hide(self.frame_info, frame_sep), uncenter,
                                          hide(volume_icon, self.volume, volume_sep)], lower_minimum=True, need=bar_need)

        bottom = self._bottom = QWidget()
        low = QHBoxLayout(bottom)
        low.setContentsMargins(0, 0, 0, 0)
        low.setSpacing(0)
        low.addWidget(self.panel, 1)
        # видео и строка управления под ним
        centre = QWidget()
        centre_col = QVBoxLayout(centre)
        centre_col.setContentsMargins(0, 0, 0, 0)
        centre_col.setSpacing(0)
        centre_col.addWidget(self.view, 1)
        centre_col.addWidget(bar)
        self._transport_bar = bar

        def scrolled(widget: QWidget) -> QScrollArea:
            area = FitScroll()
            holder = QWidget()
            lay = QVBoxLayout(holder)
            lay.setContentsMargins(0, 0, 0, 0)
            lay.addWidget(widget)
            lay.addStretch(1)
            area.setWidget(holder)
            self.subs_panel.no_wheel.protect(widget)
            return area

        self.tabs = QTabWidget()
        self.tabs.setDocumentMode(True)
        self.tabs.addTab(self.subs_panel, "Субтитры")
        self.tabs.addTab(scrolled(self.masks_panel), "Маски")
        self.tabs.addTab(QWidget(), "")          # место бывшей вкладки «Рисунок» — карандаш теперь в полосе под видео
        self.tabs.addTab(QWidget(), "")          # место бывшего режима «Знак и обложка» — теперь он внутри «Монтажа»
        self.tabs.addTab(scrolled(self._montage_panel()), "Оформление")
        self.tabs.tabBar().hide()               # режимы переключаются кнопками в верхней полосе
        for spin in self.tabs.findChildren(QSpinBox):       # число — спокойная плашка справа от ползунка, без стрелочек
            spin.setButtonSymbols(QSpinBox.ButtonSymbols.NoButtons)
            spin.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
        self.tabs.currentChanged.connect(self._mode_changed)
        self.set_mode(0)
        upper = QSplitter(Qt.Orientation.Horizontal)
        upper.addWidget(centre)
        upper.addWidget(self.tabs)
        upper.setStretchFactor(0, 1)
        upper.setStretchFactor(1, 0)
        upper.setSizes([900, 380])

        split = QSplitter(Qt.Orientation.Vertical)
        split.addWidget(upper)
        split.addWidget(bottom)
        split.setStretchFactor(0, 3)
        split.setStretchFactor(1, 1)
        split.setSizes([540, 240])
        self.setCentralWidget(split)
        self._upper, self._split = upper, split
        # строка состояния: слева подсказка под текущий режим, справа — постоянные сведения
        self.mode_hint = QLabel()
        self.mode_hint.setObjectName("statusInfo")
        self.statusBar().addWidget(self.mode_hint, 1)
        self.statusBar().setSizeGripEnabled(False)
        self.status_bg, self.status_snap, self.status_zoom, self.status_frame = QLabel(), QLabel(), QLabel(), QLabel()
        self.status_bg.setToolTip("Фоновый рендер: сколько кусков ролика уже готово. Готовые куски — зелёная полоска над таймлайном.")
        from PySide6.QtWidgets import QProgressBar
        self.status_bar_fill = QProgressBar()        # сколько ролика уже отрендерено заранее — полоской
        self.status_bar_fill.setObjectName("statusProgress")
        self.status_bar_fill.setTextVisible(False)
        self.status_bar_fill.setFixedSize(70, 6)
        self.status_bar_fill.setRange(0, 100)
        self.status_bar_fill.setVisible(False)
        self.status_gpu = QLabel()                    # горит, когда нейросети считает видеокарта
        self.status_gpu.setObjectName("gpuChip")
        self.status_gpu.setVisible(False)
        self.status_dl = QPushButton()               # загрузка в фоне: проценты; щелчок — отменить или продолжить
        self.status_dl.setObjectName("dlChip")
        self.status_dl.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.status_dl.setVisible(False)
        self.status_dl.clicked.connect(self._dl_menu)
        self.status_task = QPushButton()             # свёрнутая задача: название и проценты; щелчок — вернуть окно прогресса
        self.status_task.setObjectName("dlChip")
        self.status_task.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.status_task.setVisible(False)
        self.status_task.clicked.connect(lambda: self.tasks.restore())
        self.downloads.changed.connect(self._dl_show)
        self.downloads.ready.connect(self._dl_done)
        self.status_update = QPushButton()           # «Есть обновление X» — щелчок открывает список изменений
        self.status_update.setObjectName("updChip")
        self.status_update.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.status_update.setToolTip("Вышла новая версия программы. Щелчок — что нового и обновить.")
        self.status_update.setVisible(False)
        self.status_update.clicked.connect(lambda: self._open_update())
        self.status_next = QPushButton("LasSubbik 2")   # новая программа: щелчок открывает окно о ней
        self.status_next.setObjectName("nextChip")
        self.status_next.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.status_next.setToolTip("Вышла новая программа — LasSubbik 2. Щелчок — подробнее.")
        self.status_next.setVisible(False)
        self.status_next.clicked.connect(lambda: self._show_next())
        self.status_done = QLabel()                  # «✓ Готово» после долгой задачи — короткая зелёная галочка
        self.status_done.setObjectName("doneChip")
        self.status_done.setVisible(False)
        self._done_timer = QTimer(self)
        self._done_timer.setSingleShot(True)
        self._done_timer.timeout.connect(self.status_done.hide)
        self.statusBar().addPermanentWidget(self.status_done)
        self.statusBar().addPermanentWidget(self.status_update)
        self.statusBar().addPermanentWidget(self.status_next)
        self.statusBar().addPermanentWidget(self.status_task)
        self.statusBar().addPermanentWidget(self.status_dl)
        self.statusBar().addPermanentWidget(self.status_bg)
        self.statusBar().addPermanentWidget(self.status_bar_fill)
        self.statusBar().addPermanentWidget(self.status_gpu)
        for label in (self.status_bg, self.status_snap, self.status_zoom, self.status_frame):
            label.setObjectName("statusInfo")
            if label is not self.status_bg:
                self.statusBar().addPermanentWidget(label)
        self.statusBar().messageChanged.connect(lambda text: self.mode_hint.setVisible(not text))
        self._update_status()

    # ---------- приближение картинки ----------
    def _zoom_popup(self) -> None:
        """Ползунок приближения над кнопкой-лупой: минус, ползунок (100–1200 %), плюс."""
        box = getattr(self, "_zoom_box", None)
        if box is None:
            box = self._zoom_box = QFrame(self, Qt.WindowType.Popup | Qt.WindowType.FramelessWindowHint)
            box.setObjectName("zoomBox")
            box.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
            row = QHBoxLayout(box)
            row.setContentsMargins(10, 8, 10, 8)
            row.setSpacing(8)

            def small(name: str, tip: str, step: float) -> QPushButton:
                btn = QPushButton()
                btn.setObjectName("barIcon")
                btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
                btn.setIcon(icon(name, "#d6d6de", "#ffffff"))
                btn.setIconSize(QSize(16, 16))
                btn.setFixedSize(26, 26)
                btn.setToolTip(tip)
                btn.clicked.connect(lambda: self.view.set_zoom(self.view.zoom_level * step))
                return btn
            self._zoom_bar = JumpSlider(Qt.Orientation.Horizontal)
            self._zoom_bar.setRange(100, int(self.view.ZOOM_MAX * 100))
            self._zoom_bar.setFixedWidth(130)
            self._zoom_bar.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            self._zoom_bar.valueChanged.connect(lambda v: self.view.set_zoom(v / 100.0))
            self._zoom_label = QLabel()
            self._zoom_label.setObjectName("progressDetail")
            self._zoom_label.setFixedWidth(46)
            self._zoom_label.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
            reset = QPushButton("100 %")
            reset.setObjectName("ghost")
            reset.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            reset.setToolTip("Показать кадр целиком")
            reset.clicked.connect(lambda: self.view.set_zoom(1.0))
            row.addWidget(small("zoom_out", "Отдалить", 1 / 1.25))
            row.addWidget(self._zoom_bar)
            row.addWidget(small("zoom_in", "Приблизить", 1.25))
            row.addWidget(self._zoom_label)
            row.addWidget(reset)
        self._zoom_synced(self.view.zoom_level)
        box.adjustSize()
        corner = self.zoom_btn.mapToGlobal(QPoint(self.zoom_btn.width(), 0))
        box.move(corner.x() - box.width(), corner.y() - box.height() - 6)
        box.show()

    def _zoom_synced(self, level: float) -> None:
        """Приближение поменялось (ползунком, колёсиком, сбросом) — кнопка и ползунок показывают его."""
        self.zoom_btn.setChecked(level > 1.0)
        bar = getattr(self, "_zoom_bar", None)
        if bar is not None:
            bar.blockSignals(True)
            bar.setValue(int(round(level * 100)))
            bar.blockSignals(False)
            self._zoom_label.setText(f"{round(level * 100)} %")

    SPEEDS = (0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0)

    @staticmethod
    def _speed_text(rate: float) -> str:
        return f"{rate:g}×".replace(".", ",")

    def _set_speed(self, rate: float) -> None:
        """Скорость просмотра в программе (звук без изменения тона). На рендер не влияет."""
        self.transport.set_rate(rate)
        self.speed_btn.setText(self._speed_text(rate))
        for r, act in self._speed_actions.items():
            act.setChecked(r == rate)
        # не 1× — подсвечиваем, чтобы не забыть, что смотришь не на обычной скорости
        color = "#b9b9c4" if rate == 1.0 else "#ffb454"
        self.speed_btn.setStyleSheet("QPushButton::menu-indicator { width: 0; image: none; }"
                                     f" QPushButton {{ color: {color}; padding: 0 6px; }}")

    def _volume_changed(self, value: int) -> None:
        self.settings.volume = value
        if self.muted:                           # тронули ползунок — звук включается, как в плеерах
            self.muted = False
            self._show_mute()
        self.transport.set_volume(value)

    def _toggle_mute(self) -> None:
        """Щелчок по динамику: звук в программе выключить полностью или вернуть прежнюю громкость."""
        self.muted = not self.muted
        self.transport.set_volume(0 if self.muted else self.volume.value())
        self._show_mute()

    def _show_mute(self) -> None:
        self.volume_icon.setIcon(icon("mute" if self.muted else "volume", "#ff8a80" if self.muted else "#b9b9c4"))
        self.volume_icon.setToolTip("Звук выключен — щёлкните, чтобы включить" if self.muted
                                    else "Громкость в программе (на готовое видео не влияет). Щёлкните — выключить звук")

    def _frame_button(self, direction: int) -> None:
        """Кнопки «на кадр назад / вперёд» под видео."""
        self.transport.pause()
        self._step_dir = direction
        self._step(1)

    # ---------- покадровая перемотка стрелками ----------
    def _step(self, frames: int) -> None:
        index = self.transport.frame_index(self.transport.t) + self._step_dir * frames
        self.transport.seek(self.transport.frame_time(index))

    def _start_stepping(self, direction: int) -> None:
        self.transport.pause()
        self._step_dir = direction
        self._step(1)
        self._hold_timer.stop()
        self._hold_delay.start()

    def _stop_stepping(self) -> None:
        self._hold_delay.stop()
        self._hold_timer.stop()

    def _hold_tick(self) -> None:
        if QApplication.activeWindow() is not self:
            self._stop_stepping()
        else:
            self._step(HOLD_FRAMES)

    # русские буквы на тех же клавишах, что и латинские (раскладка ЙЦУКЕН)
    _RU = dict(zip("ФИСВУАПРШОЛДЬТЩЗЙКЫЕГМЦЧНЯ", "ABCDEFGHIJKLMNOPQRSTUVWXYZ"))

    def _latin_code(self, key: int) -> int:
        """Код латинской клавиши для нажатой буквы, в том числе русской."""
        if 0x41 <= key <= 0x5A:
            return key
        return ord(self._RU.get(chr(key).upper(), "\0")) if 0x0400 <= key <= 0x04FF else 0

    @property
    def settings_dialog(self):
        """Окно «Настройки»: создаётся, когда его впервые открывают, — запуск программы на этом не теряет времени."""
        if self._settings_dialog is None:
            from .settings_dialog import SettingsDialog
            self._settings_dialog = SettingsDialog(self)
        return self._settings_dialog

    _INPUT_EVENTS = frozenset((QEvent.Type.MouseButtonPress, QEvent.Type.MouseButtonRelease, QEvent.Type.KeyPress,
                               QEvent.Type.Wheel, QEvent.Type.TabletPress, QEvent.Type.TabletMove))

    _EV_MOVE = QEvent.Type.MouseMove
    _WATCHED_EVENTS = _INPUT_EVENTS | {QEvent.Type.MouseMove, QEvent.Type.Show, QEvent.Type.FocusOut, QEvent.Type.KeyRelease}

    def eventFilter(self, obj, event) -> bool:
        kind = event.type()
        if kind not in self._WATCHED_EVENTS:
            return False             # остальные события (их большинство) нас не касаются
        if kind in self._INPUT_EVENTS or (kind == self._EV_MOVE and event.buttons()):
            bg = getattr(self, "bg", None)       # человек работает руками — фоновый рендер на полсекунды замирает
            if bg is not None:
                bg.touched()
        if kind == QEvent.Type.Show and isinstance(obj, QFontComboBox) and not obj.property("stars"):
            obj.setProperty("stars", True)       # список шрифтов: звёздочки избранного, избранные в начале
            from .font_favorites import install
            install(obj, self.settings)
        if kind == QEvent.Type.Show and isinstance(obj, QDialog) and obj.isWindow() \
                and not obj.property("faded") and _widgets.ANIMATE:
            obj.setProperty("faded", True)       # окна и вопросы проявляются за 0,15 с, а не выскакивают
            obj.setWindowOpacity(0.0)
            fade = QPropertyAnimation(obj, b"windowOpacity", obj)
            fade.setDuration(150)
            fade.setStartValue(0.0)
            fade.setEndValue(1.0)
            fade.setEasingCurve(QEasingCurve.Type.OutCubic)
            fade.start(QPropertyAnimation.DeletionPolicy.DeleteWhenStopped)
        if obj is getattr(self, "timecode", None) and kind == QEvent.Type.MouseButtonPress \
                and event.button() == Qt.MouseButton.LeftButton:
            self._edit_timecode()
            return True
        if obj is self._text_editor and self._text_editor is not None:
            if kind == QEvent.Type.KeyPress:
                if event.key() == Qt.Key.Key_Escape:
                    self._finish_text_edit(save=False)
                    return True
                if event.key() in (Qt.Key.Key_Return, Qt.Key.Key_Enter) and not event.modifiers() & Qt.KeyboardModifier.ShiftModifier:
                    self._finish_text_edit(save=True)
                    return True
            elif kind == QEvent.Type.FocusOut and not obj.busy and event.reason() != Qt.FocusReason.PopupFocusReason:
                QTimer.singleShot(0, self._maybe_finish_text_edit)
            return False
        if kind == QEvent.Type.MouseButtonPress and event.button() == Qt.MouseButton.LeftButton:
            self._maybe_stop_pen(obj)
            self._maybe_empty_click(obj, event)
            return False
        if kind == QEvent.Type.KeyRelease:
            if self._step_key and not event.isAutoRepeat():
                name = hotkeys.event_name(event)
                if name is not None and hotkeys.base(name) == self._step_key:
                    self._step_key = ""
                    self._stop_stepping()
            return False
        if kind != QEvent.Type.KeyPress:
            return False
        if QApplication.activeWindow() is not self or QApplication.activePopupWidget() or QApplication.activeModalWidget():
            return False
        focus = QApplication.focusWidget()
        in_spin = isinstance(focus, QAbstractSpinBox) or isinstance(focus.parent() if focus else None, QAbstractSpinBox)
        typing = isinstance(focus, (QPlainTextEdit, QTextEdit)) or (isinstance(focus, QLineEdit) and not in_spin)
        if not typing and not in_spin and event.key() in (Qt.Key.Key_Escape, Qt.Key.Key_Return, Qt.Key.Key_Enter) \
                and not self.view.draw_tool and self._leave_shape_modes():
            return True                          # Enter или Esc закрывают сетку деформации и ручки перспективы
        name = hotkeys.event_name(event)
        if name is None:
            return False
        if self._fullscreen and name == "Esc" and not self.view.draw_tool:
            self.toggle_fullscreen(False)
            return True
        cid = self._key_map.get(name)
        if cid is None:
            return False
        key = hotkeys.base(name)
        held = bool(event.modifiers() & (Qt.KeyboardModifier.ControlModifier | Qt.KeyboardModifier.AltModifier))
        if typing:
            # человек печатает: работают только сочетания с Ctrl/Alt и F1…F12, кроме тех, что нужны самому полю
            if not held and not (key[:1] == "F" and key[1:].isdigit()):
                return False
            if held and key in self.TEXT_KEYS:
                return False
        if in_spin:                            # поле с числом: цифры, стрелки, Delete, Ctrl+C/V — его
            if not held and key in self.SPIN_KEYS:
                return False
            if held and key in ("A", "C", "V", "X"):
                return False
        if isinstance(focus, QComboBox) and not held and key in ("Left", "Right", "Up", "Down", "Home", "End", "Del"):
            return False
        if not held and key in ("Return", "Enter") and self.view.draw_tool:
            return False                       # рисуется маска-многоугольник: Enter замыкает контур
        if isinstance(focus, QTableWidget) and not held and key in ("Home", "End", "Up", "Down"):
            return False                       # в списке Home и End листают строки
        if cid in ("step_back", "step_fwd"):
            if not event.isAutoRepeat():       # удержание обрабатывает свой таймер с постоянной скоростью
                self._step_key = key
                self._start_stepping(-1 if cid == "step_back" else 1)
            return True
        if event.isAutoRepeat():
            return True
        self._cmd_actions[cid].trigger()
        return True

    # клавиши, которые нужны полю ввода текста и полю с числом — горячими клавишами там не перехватываются
    TEXT_KEYS = {"A", "C", "V", "X", "Z", "Y", "Left", "Right", "Up", "Down", "Home", "End", "Backspace", "Del"}
    SPIN_KEYS = {"Del", "Backspace", "Home", "End", "Left", "Right", "Up", "Down", "-", ".", ",", "Return", "Enter",
                 "0", "1", "2", "3", "4", "5", "6", "7", "8", "9"}
    _step_key = ""

    # ---------- настройка горячих клавиш ----------
    def _tip(self, target, template: str) -> None:
        """Подсказка с клавишей: {код команды} подставляется заново после каждой смены клавиш."""
        self._tips.append((target, template))
        target.setToolTip(self._with_keys(template))

    def _with_keys(self, text: str) -> str:
        keys = getattr(self, "_keys", None) or hotkeys.current(self.settings)

        def shown(cid: str) -> str:
            return " или ".join(hotkeys.display(k) for k in keys.get(cid, []))
        text = re.sub(r"\s?\(\{(\w+)\}\)", lambda m: f" ({shown(m.group(1))})" if shown(m.group(1)) else "", text)
        return re.sub(r"\{(\w+)\}", lambda m: shown(m.group(1)) or "—", text)

    def apply_hotkeys(self) -> None:
        """Таблица «клавиша → команда» из настроек; подсказки и пункты меню показывают новые клавиши."""
        self._keys = hotkeys.current(self.settings)
        self._key_map = {name: cid for cid, names in self._keys.items() for name in names}
        for target, template in self._tips:
            try:
                target.setToolTip(self._with_keys(template))
            except RuntimeError:               # кнопка уже удалена
                pass
        cmd_of = {act: cid for cid, act in self._cmd_actions.items()}
        for act, text in self._menu_texts.items():
            names = self._keys.get(cmd_of.get(act, ""), [])
            act.setText(text + ("\t" + hotkeys.display(names[0]) if names else ""))
        if hasattr(self, "timeline"):
            self.timeline.fit_tip = self._with_keys("Показать весь таймлайн ({fit})")
        if hasattr(self, "mode_hint"):
            self.mode_hint.setText(self._with_keys(self.MODE_HINTS.get(self.tabs.currentIndex(), "")))

    def edit_hotkeys(self) -> None:
        self.open_settings("keys")

    def open_settings(self, section: str | None = None) -> None:
        """Файл → «Настройки…»: окно с разделами, всё применяется сразу."""
        self.settings_dialog.open_at(section)

    def set_tool(self, tool: str) -> None:
        self.act_select.setChecked(tool == "select")
        self.act_razor.setChecked(tool == "razor")
        self.timeline.set_tool(tool)
        if hasattr(self, "draw_panel"):          # выбрали курсор или обрезку — рисование закончено
            self.draw_panel.set_pen(False)
            self.draw_panel.set_eraser(False)
            self._sync_pen_bar()

    def toggle_pen(self) -> None:
        """Кнопка «Карандаш» под видео: включает рисование, повторное нажатие — выключает."""
        drawing = self.draw_panel.pen.isChecked() or self.draw_panel.eraser.isChecked()
        self.draw_panel.set_eraser(False)
        self.draw_panel.set_pen(not drawing)
        self._sync_pen_bar()

    def _sync_pen_bar(self) -> None:
        """Полоса под видео и три кнопки инструментов показывают, идёт ли рисование."""
        on = self.draw_panel.pen.isChecked() or self.draw_panel.eraser.isChecked()
        self.act_pen.setChecked(on)
        buttons = getattr(self, "_tool_buttons", None)
        if buttons:
            buttons[self.act_pen].setChecked(on)
            buttons[self.act_select].setChecked(self.act_select.isChecked() and not on)
            buttons[self.act_razor].setChecked(self.act_razor.isChecked() and not on)
        if on != getattr(self, "_pen_bar_on", False) and hasattr(self, "_show_pen_bar"):
            self._show_pen_bar(on)
        hint = self.draw_panel.hint.text()
        if on and hint:
            self.statusBar().showMessage(hint + " " + self.draw_panel.state.text(), 12000)
        elif not on and getattr(self, "_pen_hinted", False):
            self.statusBar().clearMessage()
        self._pen_hinted = on

    def _spell_texts(self) -> list[str]:
        """Тексты реплик так, как они видны в списке (без тегов и разметки) — их и проверяем."""
        from .ass_mode import plain_text
        return [plain_text(s.text) if s.ass is not None else richtext.plain(s.text) for s in self.project.subs]

    def _spell_updated(self) -> None:
        self.subs_panel.spell_refresh()
        editor = getattr(self, "_text_editor", None)
        if editor is not None and hasattr(editor, "spell"):
            editor.spell.rehighlight()
        for edit in self.subs_panel.findChildren(QTextEdit):      # открытая правка строки в списке
            if hasattr(edit, "spell"):
                edit.spell.rehighlight()

    def _sweep_caches(self) -> None:
        """Раз за запуск, в стороне: служебный звук и копии для просмотра, которыми не пользовались 30 дней."""
        import threading

        from . import audio, proxy
        from .paths import sweep_old
        threading.Thread(target=lambda: [sweep_old(d) for d in (audio.CACHE_DIR, proxy.PROXY_DIR)], daemon=True).start()

    def _spell_words_changed(self) -> None:
        """Словарь поменяли в «Настройках»: проверка на лету сразу учитывает."""
        from . import rich_edit
        rich_edit.SPELL_IGNORE = set(self.settings.spell_ignore)
        self.live_spell.ignore = set(self.settings.spell_ignore)
        self._spell_updated()

    def _spell_ignore_word(self, word: str) -> None:
        """«Это не ошибка — запомнить слово»: больше не подчёркивается нигде."""
        from . import rich_edit
        words = set(self.settings.spell_ignore) | {word.lower()}
        self.settings.spell_ignore = sorted(words)
        self.settings.save()
        rich_edit.SPELL_IGNORE = set(self.settings.spell_ignore)
        self.live_spell.ignore = set(self.settings.spell_ignore)
        self._spell_updated()

    def _refresh_ui(self) -> None:
        self.project.assign_numbers()            # одинаковых имён у клипов нет: «Трекер», «Трекер (1)»…
        project_mod.set_key_frame_rate(self.project.fps)   # «ключ на этом кадре» — по длине кадра этого ролика
        if hasattr(self, "live_spell"):
            self.live_spell.ignore = {w.lower() for w in self.settings.spell_ignore}
            self.live_spell.request(self._spell_texts())
        name = os.path.basename(self.project.path) if self.project.path else "Новый проект"
        self.setWindowTitle(f"{name}{' •' if self.dirty else ''} — {APP_NAME}")
        self.project_label.setText(os.path.splitext(name)[0])
        self.project_state.setText("· изменён" if self.dirty and not self.project.is_empty else "")
        self._update_status()
        self.act_undo.setEnabled(bool(self.undo_stack))
        self.act_redo.setEnabled(bool(self.redo_stack))
        self.view.set_hint(EMPTY_HINT if self.project.is_empty else "")
        self._update_start()
        if hasattr(self, "masks_panel"):
            self._show_sam_prompt()               # точки-подсказки «Формы» — и после отмены правки
        self.bg.poke()                           # что-то могло измениться — фоновый рендер проверит свои куски
        layers = self.sub_items + [self.wm_item, self.mask_layer, self.draw_layer, self.ass_layer]
        self.ass_layer.refresh()
        self.act_ass_mode.setChecked(self.project.subs_mode == "ass")
        for item in layers:
            item.prepareGeometryChange()
        self.view.set_frame_size(self.project.width, self.project.height)
        for item in layers:
            item.update()
        self.extras.reload()
        self.masks_panel.reload()
        self.draw_panel.reload()
        self._update_masks()
        self.subs_panel.reload()
        self.timeline.sync_height()
        self.panel.sync_bar()
        self._time_changed(self.transport.t)

    def _time_changed(self, t: int) -> None:
        self.timeline.set_playhead(t, follow=True)       # экран всегда идёт за курсором: стрелки, проигрывание, переходы
        self.subs_panel.set_playhead(t)
        self.timecode.setText(f'<span style="font-size:11.5pt; color:#ffffff;">{fmt_time(t, millis=True)}</span>'
                              f'<span style="color:#6f6f7a;">&nbsp;/ {fmt_time(self.project.duration, millis=True)}</span>')
        self.frame_info.setText(f"кадр {self.transport.frame_index(t)}   ·   {self.project.fps:g} к/с")
        grew = False
        for label in (self.timecode, self.frame_info):   # текст стал длиннее (длинный ролик) — полоса заново решает, что сжать
            need = label.sizeHint().width()
            if label.isVisible() and need > label.minimumWidth():
                label.setMinimumWidth(need + 4)
                grew = True
        if grew:
            QTimer.singleShot(0, self._bar_squeeze.apply)
        self._show_sub_at(self.transport.shown_t)

    @property
    def sub_item(self) -> SubtitleItem:
        return self.sub_items[0]

    def _sub_layer(self, index: int) -> SubtitleItem:
        while len(self.sub_items) <= index:
            item = SubtitleItem(self.project)
            item.sub = None
            item.on_press = lambda it=item: self._sub_drag_start(it)
            item.on_edit = lambda values, it=item: self._sub_drag(it, values)
            item.on_double = lambda it=item: self.edit_sub_text(it)
            item.on_release = self._sub_drag_end
            item.on_mesh_struct = lambda fn, it=item: self._mesh_struct(it, fn)
            item.setZValue(100 + len(self.sub_items))
            self.view.scene().addItem(item)
            self.sub_items.append(item)
        return self.sub_items[index]

    def _show_sub_at(self, t: int) -> None:
        subs = self.project.subs_at(t)
        if self.project.subs_mode == "ass":                 # субтитры рисует libass; наши слои пустые
            self.ass_layer.selected_id = self.timeline.selected
            self.ass_layer.set_time(t)
            subs = []
        subs = self.project.pictures_at(t) + subs          # картинки — те же слои, только ниже текста
        for i, sub in enumerate(subs):
            item = self._sub_layer(i)
            if item.sub is not sub and item.persp_edit:      # слой достался другому объекту: режим перспективы не переносим
                item._toggle_persp(False)
            if item.sub is not sub and item.mesh_edit:       # и режим деформации тоже
                item._toggle_mesh(False)
            item.sub = sub
            found = self.project.find(sub.id)              # слой — по порядку дорожек: верхняя дорожка выше
            if found:
                z = self._layer_z(found[0])
                if item.zValue() != z:
                    item.setZValue(z)
            if self._anim_show is None:
                item.anim = (t - sub.start, sub.duration)     # появление и исчезновение видны и на паузе, кадр за кадром
            item.key_values = self._sub_values(sub, t)        # текст с ключевыми кадрами стоит там, где должен быть сейчас
            free = not self.project.is_locked(sub.id)         # текст на заблокированной дорожке мышью не двигается
            item.setAcceptedMouseButtons(Qt.MouseButton.AllButtons if free else Qt.MouseButton.NoButton)
            item.setAcceptHoverEvents(free)
            item.set_text(" " if isinstance(sub, Picture) else sub.text, sub.style)
        for item in self.sub_items[len(subs):]:
            item.sub = None
            item.key_values = None
            item.set_text("")
        self._quiet_others()
        wm = self.project.watermark
        self.extras.playhead = t
        self.wm_item.set_text(wm["text"] if self.project.watermark_visible else "", self.project.watermark_style(t))
        self._update_drawings()
        if self.draw_panel.playhead != self.transport.t:
            self.draw_panel.playhead = self.transport.t
            self.draw_panel.reload()
        if self.masks_panel.playhead != self.transport.t:
            self.masks_panel.playhead = self.transport.t
            if self.masks_panel.selected:
                self.masks_panel.reload()        # кнопки ключей зависят от того, где стоит курсор
        self._update_masks()

    # ---------- маски ----------
    def _selection_changed(self, clip_id) -> None:
        """Выделение на таймлайне: открываем вкладку того, что выбрано."""
        found = self.project.find(clip_id)
        item = found[1] if found else None
        self.subs_panel.select(clip_id)
        self.masks_panel.select(clip_id)
        self.draw_panel.selected = clip_id
        self.draw_panel.reload()
        self._update_drawings()
        if isinstance(item, Mask):
            self.tabs.setCurrentIndex(1)
        elif isinstance(item, Sub):
            self.tabs.setCurrentIndex(0)                 # картинку правит та же панель — без вкладок про буквы
        pic = item if isinstance(item, Picture) else None
        if pic is not self.subs_panel.picture:
            self.subs_panel.set_picture(pic)
        self._update_masks()
        self._quiet_others()

    def _selected_objects(self) -> list:
        """Всё, что выделено на таймлайне (одно или несколько), — сами клипы, без сцепленных пар."""
        ids = set(self.timeline.multi) | ({self.timeline.selected} if self.timeline.selected else set())
        out = []
        for cid in ids:
            found = self.project.find(cid)
            if found:
                out.append(found[1])
        return out

    def _quiet_others(self) -> None:
        """Выделен объект на видео (маска, текст, картинка, рисунок) — у остальных при наведении нет рамок и ручек,
        а там, где лежат выделенные объекты с их ручками, мышь достаётся им, даже если сверху другой текст.
        Выделено несколько — рамки видны у всех выделенных."""
        chosen = [o for o in self._selected_objects() if isinstance(o, (Mask, Sub, Drawing))]
        self.masks_panel.group = [o for o in chosen if isinstance(o, Mask)]       # настройки — всем выделенным
        self.subs_panel.group_subs = [o for o in chosen if isinstance(o, Sub)]
        on_video = bool(chosen)
        many = len(chosen) > 1
        group = {o.id for o in chosen if isinstance(o, Mask)}
        if self.mask_layer.group != group:
            self.mask_layer.group = group
            self.mask_layer.update()
        area = self.mask_layer.selected_area() if group else None
        subs = {id(o) for o in chosen if isinstance(o, Sub)}
        for owner in self.sub_items:
            if owner.sub is not None and id(owner.sub) in subs and owner.text:
                shape = owner.mapToScene(owner.shape())
                if area is None:
                    area = shape
                else:
                    area = area.united(shape)
        for item in self.sub_items:
            mine = item.sub is not None and id(item.sub) in subs
            quiet = on_video and not mine
            give = area if quiet and area is not None and not area.isEmpty() else None
            picked = mine and many
            if item.quiet != quiet or item.picked != picked or (item.yield_area is None) != (give is None) or \
                    (give is not None and item.yield_area != give):
                item.quiet, item.yield_area, item.picked = quiet, give, picked
                item.update()
        if self.mask_layer.quiet != on_video:
            self.mask_layer.quiet = on_video
            self.mask_layer.update()

    def _mask_picked(self, mask_id: str) -> None:
        found = self.project.find(mask_id)
        if found:
            keep = mask_id in self.timeline.multi and len(self.timeline.multi) > 1   # из выделенных — выделение не сбрасываем
            self.timeline.select(mask_id, notify=False, keep_multi=keep)
            if not (found[1].start <= self.transport.t < found[1].end) and not self.transport.playing:
                self.transport.seek(found[1].start, sound=False)
            self._update_masks()

    # ---------- уведомления ----------
    def _set_toast_pos(self, key: str) -> None:
        self.settings.toast_pos = key
        self.settings.save()
        self.toast_box.corner = key
        self.toast("Сообщения будут появляться здесь.")

    def toast(self, text: str) -> None:
        """Короткое сообщение в углу окна вместо окна, которое нужно закрывать."""
        self.toast_box.show_text(text)

    def resizeEvent(self, e) -> None:
        super().resizeEvent(e)
        if hasattr(self, "overlay"):
            self.overlay.setGeometry(self.rect())
        if self.toast_box.isVisible():
            self.toast_box.place()
        self._place_start()

    # ---------- стартовый экран ----------
    def _place_start(self) -> None:
        centre = self.centralWidget()
        if centre is not None:
            self.start.setGeometry(centre.geometry())

    def _update_start(self) -> None:
        """Пока в проекте ничего нет, поверх редактора лежит стартовый экран; с первым видео он растворяется."""
        empty = self.project.is_empty and not self.project.path
        for act in getattr(self, "_start_hidden", ()):
            appear = not empty and not act.isVisible()
            act.setVisible(not empty)
            if appear and self.isVisible():      # режимы и «Рендер» проявляются вместе с проектом
                widget = self._top_bar.widgetForAction(act)
                if widget is not None:
                    fade_in(widget, 200)
        if empty != getattr(self, "_on_start", None):
            self._on_start = empty
            self._update_status()
        if empty:
            self._place_start()
            self.start.enter(self.settings.recent)
            self.toast_box.raise_()
        else:
            self.start.leave()

    def _remember_recent(self, path: str) -> None:
        path = os.path.abspath(path)
        same = os.path.normcase(path)
        self.settings.recent = ([{"path": path, "time": time.time()}]
                                + [r for r in self.settings.recent if os.path.normcase(r["path"]) != same])[:8]
        make_thumb(self.project, path)
        try:
            self.settings.save()
        except OSError:
            pass

    def _forget_recent(self, path: str) -> None:
        old = list(self.settings.recent)
        self._set_recent([r for r in old if r["path"] != path])
        if len(old) != len(self.settings.recent):           # 5 секунд, чтобы вернуть случайно убранный
            self.toast_box.show_action(f"«{os.path.basename(path)}» убран из списка.", "Вернуть",
                                       lambda: self._set_recent(old))

    def _set_recent(self, recent: list[dict]) -> None:
        self.settings.recent = recent
        try:
            self.settings.save()
        except OSError:
            pass
        self.start.set_recent(self.settings.recent)

    def _open_recent(self, path: str) -> None:
        if not os.path.exists(path):
            self.toast("Файл проекта не найден — возможно, его перенесли или удалили. Крестик на карточке уберёт его из списка.")
            return
        self.open_project(path)

    # ---------- правка текста прямо на видео ----------
    def edit_sub_text(self, item: SubtitleItem | None, sub=None) -> None:
        sub = sub if sub is not None else (item.sub if item is not None else None)
        if sub is None or self.view.draw_tool or isinstance(sub, Picture):     # у картинки текста нет
            return
        self._finish_text_edit(save=True)
        self.transport.pause()
        self.timeline.select(sub.id)
        from . import rich_edit
        from .rich_edit import AssEdit, FormatBar, RichEdit, tags_checkbox
        rich_edit.SPELL_IGNORE = set(self.settings.spell_ignore)
        if sub.ass is not None:                       # режим ASS: место строки знает libass, текст — с тегами
            box = self.ass_layer._box_of(sub.id) or QRectF(self.project.width * 0.3, self.project.height * 0.8,
                                                         self.project.width * 0.4, self.project.height * 0.08)
            rect = self.view.mapFromScene(box).boundingRect().adjusted(-24, -14, 24, 14)
            editor = AssEdit(self.view.viewport(), self.settings.show_ass_tags)
        else:
            item = item or next((it for it in self.sub_items if it.sub is sub), None)
            if item is None:
                return
            rect = self.view.mapFromScene(item.text_rect).boundingRect().adjusted(-24, -14, 24, 14)
            editor = RichEdit(self.view.viewport())
        editor.setObjectName("textEditor")
        editor.set_markup(sub.text)
        bar = FormatBar(editor, self.settings, self.view.viewport())      # Ж К Ч З и цвет — для выделенных слов
        if sub.ass is not None:
            bar.layout().addWidget(tags_checkbox(editor, self.settings))
        bar.adjustSize()
        width, height = max(320, rect.width()), max(74, rect.height())
        x = max(4, min(self.view.viewport().width() - width - 4, rect.center().x() - width // 2))
        y = max(4 + bar.height() + 4, min(self.view.viewport().height() - height - 4, rect.center().y() - height // 2))
        editor.setGeometry(x, y, width, height)
        bar.move(x, y - bar.height() - 4)
        bar.show()
        editor.bar = bar
        source = (sub.source or "").strip() if self.settings.show_source else ""
        if source and source != (sub.text or "").strip():      # оригинал — под полем: поле закрывает надпись на видео
            from .subs_panel import source_hint
            hint = source_hint(editor, source)
            tall = hint.heightForWidth(width)
            below = y + height if y + height + tall <= self.view.viewport().height() - 4 else bar.y() - tall - 2
            hint.setGeometry(x, max(0, below), width, tall)
            hint.show()
            hint.raise_()
        editor.setToolTip("Enter — готово · Shift+Enter — новая строка · Esc — отмена\n"
                          "Выделите слово: Ctrl+I — курсив, Ctrl+B — жирный, Ctrl+U — подчёркнутый")
        editor.sub_id = sub.id
        editor.installEventFilter(self)
        self._text_editor = editor
        editor.show()
        editor.setFocus()
        editor.selectAll()
        self.statusBar().showMessage("Правка текста: Enter — готово, Shift+Enter — новая строка, Esc — отмена · "
                                     "выделите слово: Ctrl+I курсив, Ctrl+B жирный, Ctrl+U подчёркнутый")

    def _maybe_finish_text_edit(self) -> None:
        editor = self._text_editor
        if editor is not None and not editor.busy and not editor.hasFocus():     # фокус не вернулся (не окошко цвета)
            self._finish_text_edit(save=True)

    def _finish_text_edit(self, save: bool) -> None:
        editor, self._text_editor = self._text_editor, None
        if editor is None:
            return
        found = self.project.find(editor.sub_id)
        text = editor.markup().strip()
        editor.removeEventFilter(self)
        editor.hide()
        editor.deleteLater()
        editor.bar.hide()
        editor.bar.deleteLater()
        if getattr(editor, "_source_hint", None) is not None:
            editor._source_hint.hide()
        self.statusBar().clearMessage()
        if save and found and text and text != found[1].text:
            self._push_undo()
            found[1].text = text
            self._project_changed()
        self.view.setFocus()

    # ---------- меню по правой кнопке на видео ----------
    def _view_menu(self, screen_pos, scene_pos) -> None:
        if self._mesh_pin_menu(scene_pos):      # открыта сетка деформации и щёлкнули по её точке
            return
        t = self.transport.shown_t
        target = None
        ass = self.project.subs_mode == "ass"
        if ass:
            target = self.ass_layer.sub_at(scene_pos)
        for item in (reversed(self.sub_items) if target is None else []):
            if ass and not isinstance(item.sub, Picture):     # в режиме ASS наши слои — только картинки
                continue
            if item.sub is not None and not self.project.is_locked(item.sub.id) and item._hit(scene_pos):
                target = item.sub
                break
        if target is None and self.project.watermark_visible and not self.project.watermark["corners"] \
                and self.wm_item._hit(scene_pos):              # водяной знак: только перспектива
            menu = QMenu(self)
            self._persp_actions(menu, self.wm_item)
            menu.exec(screen_pos)
            return
        if target is None:
            hit = self.draw_layer._hit(scene_pos) or self.mask_layer._hit(scene_pos)
            target = hit[0] if hit else None
        if target is None:
            if self.project.top_clip_at(t) is not None:
                menu = QMenu(self)
                menu.addAction("Прочитать текст в рамке…", self.read_text_pick)
                menu.addSeparator()
                menu.addAction(self.act_frame)
                menu.exec(screen_pos)
            return
        self.timeline.select(target.id)
        menu = QMenu(self)
        menu.addAction("Прочитать текст в рамке…", self.read_text_pick)
        menu.addSeparator()
        if isinstance(target, Sub) and ass:
            menu.addAction("Изменить текст", lambda: self.edit_sub_text(None, target))
            act = menu.addAction("Перспектива — тянуть углы")
            act.setCheckable(True)
            act.setChecked(self.ass_layer.persp_id == target.id)
            act.toggled.connect(lambda on: self.ass_layer.set_persp(target.id if on else None))
            menu.addAction("Убрать перспективу", lambda: self._ass_clear_persp(target))
        elif isinstance(target, Sub):
            item = next(it for it in self.sub_items if it.sub is target)
            if not isinstance(target, Picture):
                menu.addAction("Изменить текст", lambda: self.edit_sub_text(item))
            else:
                self._picture_actions(menu, target)
            self._persp_actions(menu, item)
        if isinstance(target, Sub) and not isinstance(target, Picture) and (target.source or "").strip():
            source = target.source.strip()
            menu.addAction("Скопировать оригинал",
                           lambda: (QApplication.clipboard().setText(source), self.toast("Оригинал скопирован")))
        if isinstance(target, Mask):            # то, что раньше было в полоске над маской, — теперь здесь
            fills = menu.addMenu(f"Заливка: {FILLS.get(target.fill, target.fill)}")
            for key, text in FILLS.items():
                act = fills.addAction(text, lambda k=key: self._set_mask_fill(target, k))
                act.setCheckable(True)
                act.setChecked(target.fill == key)
            act = menu.addAction("Деформация — тянуть сетку")     # как у текста: сетка 4×4 точек
            act.setCheckable(True)
            act.setChecked(self.mask_layer.mesh_edit == target.id)
            act.toggled.connect(lambda on, m=target: self._mask_mesh_toggle(m, on))
            clear = menu.addAction("Убрать деформацию", lambda m=target: self._mask_mesh_clear(m))
            clear.setEnabled(bool(target.mesh))
            menu.addSeparator()
        if not (isinstance(target, Mask) and target.fill == "tracker"):
            self.timeline._attach_menu(menu, target)      # «К трекеру» / «За трекером»
        if isinstance(target, (Sub, Mask)):
            on_key = target.key_near(t) is not None
            menu.addAction("Убрать ключ с этого кадра" if on_key else "◆ Ключ на этом кадре",
                           (lambda: self._remove_key_here(target)) if on_key else self.add_key_here)
        menu.addAction("Дублировать", lambda: self._duplicate(target))
        menu.addSeparator()
        menu.addAction("Удалить", self.timeline.delete_selected)
        menu.exec(screen_pos)

    # ---------- полоска действий над выделенным ----------
    def _action_target(self):
        """Выделенный на таймлайне субтитр, маска или рисунок, если он сейчас виден на кадре; иначе None."""
        if (self.transport.playing or len(self.timeline.multi) > 1 or self._text_editor is not None or self.view.draw_tool
                or QApplication.mouseButtons() != Qt.MouseButton.NoButton or not self.isActiveWindow()):
            return None
        found = self.project.find(self.timeline.selected)
        target = found[1] if found else None
        if not isinstance(target, (Sub, Mask, Drawing)) or self.project.is_locked(target.id):
            return None
        t = self.transport.shown_t
        if not (target.start <= t < target.end):
            return None
        return target

    def _action_rect(self, target):
        """Где выделенное на экране (в координатах окна просмотра)."""
        from PySide6.QtCore import QRectF
        t = self.transport.shown_t
        if isinstance(target, Sub):
            if self.project.subs_mode == "ass":
                box = self.ass_layer._box_of(target.id)
                scene = self.ass_layer.mapRectToScene(box) if box else None
            else:
                item = next((it for it in self.sub_items if it.sub is target and it.isVisible()), None)
                # рамка текста (с поворотом и перспективой), а не весь кадр, который занимает слой
                scene = item.mapToScene(item._warp().map(QPolygonF(item._frame()))).boundingRect() \
                    if item and not item.text_rect.isEmpty() else None
        elif isinstance(target, Mask):
            box = self.project.mask_box(target, t)
            scene = self.mask_layer.mapRectToScene(self.mask_layer._rect(list(box[:4])))
        else:
            from .draw_panel import stroke_bounds
            scene = self.draw_layer.mapRectToScene(QRectF(stroke_bounds(target.strokes, *self.draw_layer._size())))
        if scene is None or scene.isEmpty():
            return None
        return self.view.mapFromScene(scene).boundingRect()

    def _update_action_bar(self) -> None:
        # Полоска кнопок над выделенным убрана по просьбе: всё то же — в меню правой кнопки мыши
        self.action_bar.clear()
        return
        target = self._action_target()
        rect = self._action_rect(target) if target is not None else None
        if rect is None or not self.view.viewport().rect().intersects(rect):
            self.action_bar.clear()
            return
        t = self.transport.shown_t
        ass = self.project.subs_mode == "ass"
        item = next((it for it in self.sub_items if it.sub is target), None) if isinstance(target, Sub) and not ass else None
        persp = (self.ass_layer.persp_id == target.id) if ass else bool(item and item.persp_edit)
        on_key = isinstance(target, (Sub, Mask)) and target.key_near(t) is not None
        attached = bool(getattr(target, "attach", None))
        state = (target.id, persp, getattr(target, "fill", None), on_key, repr(getattr(target, "attach", None)),
                 len(self.project.trackers), ass)
        if state != self.action_bar.key:
            buttons: list = []
            if isinstance(target, Sub):
                if ass:
                    buttons.append(("Перспектива", lambda: self.ass_layer.set_persp(None if persp else target.id),
                                    "toggle-on" if persp else "toggle-off"))
                elif item is not None:
                    buttons.append(("Перспектива", lambda: item._toggle_persp(not persp), "toggle-on" if persp else "toggle-off"))
            if isinstance(target, Mask):
                fills = QMenu(self)
                for key, text in FILLS.items():
                    act = fills.addAction(text, lambda k=key: self._set_mask_fill(target, k))
                    act.setCheckable(True)
                    act.setChecked(target.fill == key)
                buttons.append((f"Заливка: {FILLS.get(target.fill, target.fill)} ▾", fills, ""))
            if not (isinstance(target, Mask) and target.fill == "tracker"):
                holder = QMenu(self)
                self.timeline._attach_menu(holder, target)
                if holder.actions() and holder.actions()[0].menu():
                    buttons.append(("За трекером ▾" if attached else "К трекеру ▾", holder.actions()[0].menu(), ""))
                    holder.setParent(None)
                    self._action_holder = holder           # подменю живёт, пока жив его хозяин
            if isinstance(target, (Sub, Mask)):
                buttons.append(("Убрать ключ" if on_key else "◆ Ключ",
                                (lambda: self._remove_key_here(target)) if on_key else self.add_key_here, ""))
            buttons += [None, ("Дублировать", lambda: self._duplicate(target), ""),
                        ("Удалить", self.timeline.delete_selected, "danger")]
            self.action_bar.set_buttons(state, buttons)
        self.action_bar.place(rect)

    def _persp_selected(self) -> None:
        """Кнопка «Тянуть углы на видео» в панели: ручки перспективы у выбранного текста."""
        found = self.project.find(self.timeline.selected)
        sub = found[1] if found and isinstance(found[1], Sub) else None
        if sub is None:
            self.toast("Выберите субтитр в списке или на таймлайне.")
            return
        if not (sub.start <= self.transport.shown_t < sub.end):
            self.transport.seek(sub.start, sound=False)
        if self.project.subs_mode == "ass":
            self.ass_layer.set_persp(sub.id)
            return
        self._show_sub_at(self.transport.shown_t)
        item = next((it for it in self.sub_items if it.sub is sub), None)
        if item is not None:
            item._toggle_persp(True)

    def _set_mask_fill(self, mask: Mask, fill: str) -> None:
        if mask.fill == fill:
            return
        self._push_undo()
        self.project.set_fill(mask, fill)
        self._project_changed()
        self.masks_panel.reload()
        self._check_smart_model()

    def _picture_actions(self, menu: QMenu, pic: Picture) -> None:
        """Меню картинки на видео: прозрачность, смешивание с кадром, появление, исходный размер, замена файла."""
        from .project import ANIM_IN, ANIM_TEXT_ONLY, BLENDS, anim_spec
        t = self.transport.shown_t
        style = self.project.style_at(pic, t)
        opacity = menu.addMenu(f"Непрозрачность: {int(style.get('opacity', 100))} %")
        for value in (100, 75, 50, 25):
            act = opacity.addAction(f"{value} %", lambda v=value: self._picture_set(pic, {"opacity": v}))
            act.setCheckable(True)
            act.setChecked(int(style.get("opacity", 100)) == value)
        opacity.addAction("Своё значение…", lambda: self._picture_opacity(pic))
        blend = menu.addMenu(f"Смешивание: {BLENDS.get(style.get('blend', 'normal'), 'Обычное')}")
        for key, name in BLENDS.items():
            act = blend.addAction(name, lambda k=key: self._picture_set(pic, {"blend": k}))
            act.setCheckable(True)
            act.setChecked(style.get("blend", "normal") == key)
        shown_in = anim_spec(style)[0]
        anim = menu.addMenu(f"Появление: {ANIM_IN.get(shown_in, 'Нет')}")
        for key, name in ANIM_IN.items():
            if key in ANIM_TEXT_ONLY:
                continue
            act = anim.addAction(name, lambda k=key: self._picture_set(pic, {"anim": "none", "anim_in": k, "anim_out": k}))
            act.setCheckable(True)
            act.setChecked(shown_in == key)
        menu.addAction("Исходный размер и по центру", lambda: self._picture_reset(pic))
        menu.addAction("Заменить картинку…", lambda: self._picture_replace(pic))
        menu.addSeparator()

    def _picture_set(self, pic: Picture, values: dict) -> None:
        """Правка картинки из меню. Положение, размер, поворот и прозрачность при ключах (или записи) — ключом на кадре."""
        self._push_undo()
        keyed = {k: v for k, v in values.items() if k in ("offset_x", "margin", "size", "rotation", "opacity")}
        t = self.transport.shown_t
        if keyed and (pic.keys or self._recording):
            pic.set_key(t, self.project.style_for(pic), keyed)
            values = {k: v for k, v in values.items() if k not in keyed}
        pic.style = {**(pic.style or {}), **values}
        self._project_changed()
        self._show_sub_at(t)

    def _picture_opacity(self, pic: Picture) -> None:
        from PySide6.QtWidgets import QInputDialog
        now = int(self.project.style_at(pic, self.transport.shown_t).get("opacity", 100))
        value, ok = QInputDialog.getInt(self, APP_NAME, "Непрозрачность картинки, %:", now, 0, 100, 5)
        if ok:
            self._picture_set(pic, {"opacity": value})

    def _picture_reset(self, pic: Picture) -> None:
        from .subtitles import load_image
        image = load_image(pic.path)
        if image is None:
            self.toast("Файл картинки не найден.")
            return
        p = self.project
        size = max(8, min(6000, int(round(image.height() * 1080.0 / max(1, p.height)))))
        self._push_undo()
        pic.keys = []
        pic.style = {**(pic.style or {}), "size": size, "margin": int(round((1080 - size) / 2)), "offset_x": 0,
                     "rotation": 0, "scale_x": 100, "scale_y": 100, "warp": [0.0] * 8}
        self._project_changed()
        self._show_sub_at(self.transport.shown_t)

    def _picture_replace(self, pic: Picture) -> None:
        """Другой файл на том же месте: размер по высоте сохраняется, ширина — по пропорциям новой картинки."""
        from .subtitles import load_image
        path, _ = QFileDialog.getOpenFileName(self, "Заменить картинку", os.path.dirname(pic.path),
                                              "Картинки (" + " ".join("*" + e for e in IMAGE_EXT) + ")")
        if not path:
            return
        if load_image(path) is None:
            self.toast("Не удалось открыть картинку: " + os.path.basename(path))
            return
        self._push_undo()
        pic.path, pic.num = os.path.abspath(path), None
        self.project.assign_numbers()
        self._project_changed()
        self._show_sub_at(self.transport.shown_t)

    def _persp_actions(self, menu: QMenu, item: SubtitleItem) -> None:
        """Перспектива текста: включить ручки на углах или убрать искажение."""
        act = menu.addAction("Перспектива — тянуть углы")
        act.setCheckable(True)
        act.setChecked(item.persp_edit)
        act.toggled.connect(item._toggle_persp)
        clear = menu.addAction("Убрать перспективу", item._clear_persp)
        clear.setEnabled(bool(any(item._style().get("warp") or [])))
        act = menu.addAction("Деформация — тянуть сетку")     # как «Деформация» в Photoshop: сетка 4×4 точек
        act.setCheckable(True)
        act.setChecked(item.mesh_edit)
        act.toggled.connect(item._toggle_mesh)
        act.toggled.connect(lambda on: on and self.statusBar().showMessage(
            "Тяните точки сетки или сам лист. Alt+щелчок по сетке — новые линии точек, правый щелчок по добавленной "
            "точке — убрать её линию. Enter или Esc — готово.", 8000))
        clear = menu.addAction("Убрать деформацию", item._clear_mesh)
        clear.setEnabled(bool(any(item._style().get("mesh") or [])))
        menu.addSeparator()

    def _persp_clear_selected(self) -> None:
        """Кнопка «Сбросить» рядом с перспективой: выбранный текст снова ровный, на всех кадрах."""
        found = self.project.find(self.timeline.selected)
        sub = found[1] if found and isinstance(found[1], Sub) else None
        if sub is None:
            self.toast("Выберите субтитр в списке или на таймлайне.")
            return
        if self.project.subs_mode == "ass":
            self._ass_clear_persp(sub)
            return
        style = sub.style if sub.style is not None else self.project.style
        if not any(style.get("warp") or ()) and not any(any(k.get("warp") or ()) for k in sub.keys):
            self.toast("У этого текста перспективы нет.")
            return
        self._push_undo()
        if any(style.get("warp") or ()):
            style["warp"] = [0.0] * 8
        for key in sub.keys:                     # перспектива могла быть записана ключами — убираем её из них
            key.pop("warp", None)
        for item in self.sub_items:
            if item.sub is sub and item.persp_edit:
                item._toggle_persp(False)
        self._project_changed()
        self._show_sub_at(self.transport.shown_t)
        self.toast("Перспектива убрана.")

    def _ass_clear_persp(self, sub: Sub) -> None:
        """Режим ASS: строка снова плоская — без \\frx, \\fry и своего центра поворота."""
        self._push_undo()
        over = (sub.ass or {}).setdefault("over", {})
        for prop in ("frx", "fry", "org"):
            over.pop(prop, None)
            for k in sub.keys or []:
                k.pop(prop, None)
        self.ass_layer.set_persp(None)
        self.ass_layer.refresh()
        self._project_changed()

    def _remove_key_here(self, target) -> None:
        self._push_undo()
        target.remove_key(self.transport.shown_t)
        self._project_changed()

    def _duplicate(self, target) -> None:
        """Копия субтитра, маски или рисунка на том же времени, на свободной дорожке."""
        found = self.project.find(target.id)
        if not found:
            return
        kind = self.project.tracks[found[0]].kind
        self._push_undo()
        twin = copy.deepcopy(target)
        twin.id = Clip("", 0, 0, 1, 1).id
        if hasattr(twin, "num"):
            twin.num = None                      # копии — свой номер к имени
        self.project.add_clip(self.project.track_for(kind, twin.start, twin.duration), twin)
        self._project_changed()
        self.timeline.select(twin.id)
        self.toast("Копия создана на отдельной дорожке — она лежит поверх оригинала, сдвиньте её мышью.")

    # ---------- журнал лагов ----------
    def set_lag_log(self, on: bool) -> None:
        self.settings.lag_log = on
        self.settings.save()
        if on:
            self.lag.start()
            self.toast("Журнал лагов включён. Поработайте как обычно, потом соберите отчёт о неполадке.")
        else:
            self.lag.stop()

    def show_lag_log(self) -> None:
        from PySide6.QtCore import QUrl
        from PySide6.QtGui import QDesktopServices
        from .lagwatch import LAG_PATH
        self.lag.save(force=True)
        if not os.path.exists(LAG_PATH):
            self.toast("Журнала пока нет — включите «Журнал лагов» и немного поработайте.")
            return
        QDesktopServices.openUrl(QUrl.fromLocalFile(LAG_PATH))

    def _lag_context(self) -> dict:
        """Что за окно и видео сейчас — для шапки журнала лагов. Имён файлов и текста здесь нет."""
        screen = self.screen()
        view = self.view.viewport()
        p = self.project
        clip = getattr(self.transport, "_clip", None)
        light = "нет видео под курсором"
        if clip is not None:
            from .proxy import view_path
            light = "да" if view_path(clip.path) != clip.path else "нет — показывается само видео"
        frame = getattr(self, "_video_frame", None)
        shown = f"{frame.width()}×{frame.height()}" if frame is not None and frame.isValid() else "—"
        return {
            "окно программы": f"{self.width()}×{self.height()}",
            "экран": f"{screen.size().width()}×{screen.size().height()}, масштаб Windows {round(screen.devicePixelRatio() * 100)} %" if screen else "—",
            "окно просмотра": f"{view.width()}×{view.height()}",
            "кадр проекта": f"{p.width}×{p.height}, {p.fps:g} кадров/с",
            "кадр, который показывает плеер": shown,
            "лёгкая копия для просмотра": light,
            "в проекте": f"реплик {len(p.subs)}, масок {len(p.masks)}, дорожек {len(p.tracks)}, длина {p.duration // 1000} с",
            "анимация интерфейса": "вкл" if self.settings.animations else "выкл",
            "фоновый рендер": "вкл" if getattr(self.settings, "bg_render", False) else "выкл",
        }

    # ---------- отчёт о неполадке ----------
    def make_report(self) -> None:
        desktop = os.path.join(os.path.expanduser("~"), "Desktop")
        folder = desktop if os.path.isdir(desktop) else os.path.expanduser("~")
        default = os.path.join(folder, f"{APP_NAME}-отчёт-{time.strftime('%Y-%m-%d_%H-%M')}.zip")
        path, _ = QFileDialog.getSaveFileName(self, "Куда сохранить отчёт", default, "Архив (*.zip)")
        if not path:
            return
        if not path.lower().endswith(".zip"):
            path += ".zip"
        p = self.project
        summary = {"кадр": f"{p.width}x{p.height}", "кадров в секунду": p.fps, "длительность, с": round(p.duration / 1000, 1),
                   "дорожки": [{"вид": t.kind, "клипов": len(t.clips), "выключена": t.hidden} for t in p.tracks],
                   "маски": [m.fill for m in p.masks], "файлы": sorted({os.path.basename(c.path) for c in p.video_clips + p.audio_clips})}
        self.tasks.run("Отчёт о неполадке", build_report, path, summary, on_done=self._report_ready)

    def _report_ready(self, path: str) -> None:
        box = QMessageBox(self)
        box.setWindowTitle(APP_NAME)
        box.setText(f"Отчёт готов: {os.path.basename(path)}\n\nВнутри журналы программы, её настройки и сведения о компьютере "
                    "(система, видеокарта, версии библиотек, названия файлов проекта). Самих видео и текста субтитров там нет.")
        show = box.addButton("Показать в папке", QMessageBox.ButtonRole.AcceptRole)
        box.addButton("Закрыть", QMessageBox.ButtonRole.RejectRole)
        box.exec()
        if box.clickedButton() is show:
            self._show_in_folder(path)

    def _show_in_folder(self, path: str) -> None:
        try:
            if sys.platform == "win32":
                subprocess.Popen(["explorer", "/select,", os.path.normpath(path)])
            else:
                QDesktopServices.openUrl(QUrl.fromLocalFile(os.path.dirname(path)))
        except OSError:
            pass

    # ---------- автосохранение ----------
    def autosave_interval(self) -> int:
        """Как часто срабатывает автосохранение, мс. «После каждого действия» — проверка каждые полсекунды."""
        return 500 if self.settings.autosave_min == 0 else self.settings.autosave_min * 60_000

    def autosave(self) -> None:
        """Раз в две минуты кладёт несохранённый проект в служебный файл — на случай сбоя или отключения света.
        В режиме «после каждого действия» — сохраняет сам проект, как только правка закончена."""
        if not self.dirty or self.project.is_empty or self.tasks.blocking:
            return
        if self.settings.autosave_min == 0:
            if QApplication.mouseButtons() != Qt.MouseButton.NoButton:
                return                           # мышь ещё тянет маску или текст — сохраним, когда отпустят
            if self.project.path:
                self._save_to(self.project.path, quiet=True)
                return
        try:                                     # снимок — в окне, запись — в фоне: работа не прерывается
            where = self.project.path
            self.saver.write(AUTOSAVE_PATH, self.project.snapshot(),
                             lambda project: '{"path":' + json.dumps(where, ensure_ascii=False) + ',"project":' + project.dumps() + "}")
        except Exception:  # noqa: BLE001
            pass

    def _drop_autosave(self) -> None:
        self.saver.cancel(AUTOSAVE_PATH)          # если автосохранение ещё пишется или ждёт — оно уже не нужно
        try:
            os.remove(AUTOSAVE_PATH)
        except OSError:
            pass

    def offer_recovery(self) -> None:
        """При запуске: если остался файл автосохранения, значит прошлый раз программа закрылась не сама."""
        if not os.path.exists(AUTOSAVE_PATH):
            return
        try:
            with open(AUTOSAVE_PATH, encoding="utf-8") as f:
                data = json.load(f)
        except (OSError, ValueError):
            self._drop_autosave()
            return
        name = os.path.basename(data.get("path") or "") or "несохранённый проект"
        try:
            when = time.strftime("%H:%M", time.localtime(os.path.getmtime(AUTOSAVE_PATH)))
        except OSError:
            when = ""
        self._recovery_data = data               # вопрос задаёт плашка на стартовом экране, а не отдельное окно
        self.start.set_recovery(f"Есть несохранённая работа{' от ' + when if when else ''}: «{name}»")

    def _recovery_answer(self, restore: bool) -> None:
        data, self._recovery_data = self._recovery_data, None
        self.start.set_recovery("")
        if not restore or not data:
            self._drop_autosave()
            return
        self.project.load_dict(data["project"])
        self.project.path = data.get("path") or ""
        self.undo_stack.clear()
        self.redo_stack.clear()
        self._project_changed()
        self.timeline.zoom_to_fit()
        self.transport.seek(0, sound=False)
        self.cache.forget()
        self._prepare_audio()
        self.set_mode(0)
        self.toast("Проект восстановлен. Сохраните его, чтобы не потерять.")

    # ---------- раскладка окна ----------
    def restore_layout(self) -> None:
        saved = self.settings.window
        try:
            if saved.get("w") and saved.get("h"):
                self.resize(int(saved["w"]), int(saved["h"]))
            if "x" in saved and "y" in saved:       # место окна — если тот монитор ещё есть, иначе Windows поставит само
                from PySide6.QtCore import QPoint as _P
                corner = _P(int(saved["x"]) + 40, int(saved["y"]) + 20)
                if any(sc.availableGeometry().contains(corner) for sc in QApplication.screens()):
                    self.move(int(saved["x"]), int(saved["y"]))
            if len(saved.get("upper", [])) == 2:
                self._upper.setSizes([int(v) for v in saved["upper"]])
            if len(saved.get("split", [])) == 2:
                self._split.setSizes([int(v) for v in saved["split"]])
        except (TypeError, ValueError):
            pass

    def _remember_layout(self) -> None:
        if self._fullscreen:
            self.toggle_fullscreen(False)
        normal = self.normalGeometry() if self.isMaximized() else self.geometry()
        size = normal.size()
        frame = self.frameGeometry() if not self.isMaximized() else normal
        self.settings.window = {"w": size.width(), "h": size.height(), "max": self.isMaximized(),
                                "x": frame.x(), "y": frame.y(),
                                "upper": self._upper.sizes(), "split": self._split.sizes()}

    # ---------- режимы работы ----------
    def set_mode(self, index: int) -> None:
        self.tabs.setCurrentIndex(index)
        self._mode_changed(index)

    MODE_HINTS = {
        MODE_MONTAGE: "Тяните клипы по таймлайну · водяной знак двигается мышью на видео · {keys} — все клавиши",
        0: "Тяните текст на видео, чтобы подвинуть · двойной щелчок — правка текста · {step_back} {step_fwd} — по одному кадру",
        1: "Выберите фигуру и обведите место на видео · маску тяните за середину, размер — за угол, Ctrl + угол — перспектива · {delete} — удалить",
        2: "Включите перо и пишите прямо на видео · готовый рисунок двигается и растягивается мышью",
        3: "Водяной знак двигается мышью прямо на видео · обложка добавляется первым кадром ролика",
    }

    def show_hardware(self) -> None:
        """Показывает, что программа сама выяснила о компьютере и что из этого выбрала — по разделам."""
        from PySide6.QtWidgets import QDialog, QDialogButtonBox, QTextBrowser
        from . import hardware
        dialog = QDialog(self)
        dialog.setWindowTitle("Что программа знает о компьютере")
        dialog.resize(680, 600)
        col = QVBoxLayout(dialog)
        view = QTextBrowser()
        view.setOpenExternalLinks(False)
        view.setHtml(hardware.summary_html())
        col.addWidget(view, 1)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Close)
        copy = buttons.addButton("Скопировать подробности", QDialogButtonBox.ButtonRole.ActionRole)
        copy.setToolTip("Всё как есть, с текстами ошибок — для отчёта о неполадке")
        copy.clicked.connect(lambda: (QApplication.clipboard().setText(hardware.summary()),
                                      copy.setText("Скопировано")))
        buttons.rejected.connect(dialog.reject)
        col.addWidget(buttons)
        dialog.exec()

    # ---------- LasSubbik 2 ----------
    def _offer_next(self) -> None:
        """При запуске: окно о новой программе, не чаще раза в неделю. Кнопка внизу остаётся, пока LasSubbik 2 не поставили."""
        from . import successor
        if successor.installed():
            return
        self.status_next.setVisible(True)
        if not successor.due(self.settings):
            return
        # Открыт вопрос о несохранённой работе или идёт задача — подождём, поверх не лезем
        if QApplication.activeModalWidget() or QApplication.activePopupWidget() or self.tasks.busy:
            QTimer.singleShot(3000, self._offer_next)
            return
        self._show_next()

    def _show_next(self) -> None:
        from . import successor
        answer = successor.ask(self)
        if answer == "never":
            self.settings.next_never = True
        else:
            self.settings.next_later = time.time()
        self.settings.save()
        if answer == "page" and not successor.open_page():
            self.toast(f"Не получилось открыть браузер. Адрес страницы: {successor.PAGE}")

    # ---------- обновления через GitHub ----------
    def check_updates(self, manual: bool = False, when: str = "") -> None:
        """Спрашивает GitHub о новой версии в стороне: при запуске, каждый час и по кнопке."""
        import threading

        from . import updater
        if not manual and not self.settings.auto_update:     # автоматическая проверка выключена в «Настройках»
            return

        def work() -> None:
            try:
                found = updater.latest(force=True)
                error = ""
            except Exception as exc:  # noqa: BLE001 — нет сети, GitHub недоступен
                found, error = None, str(exc)
            self.updateFound.emit({"release": found, "manual": manual, "error": error, "when": when})
        threading.Thread(target=work, daemon=True).start()

    def _update_answer(self, answer: dict) -> None:
        from . import shown
        release, manual = answer["release"], answer["manual"]
        if not answer["error"]:
            self.settings.update_checked = time.time()
            self.settings.save()
        if release is None:
            if manual:
                self.toast("Не получилось проверить обновления. " + humane.plain(answer["error"]) if answer["error"]
                           else f"У вас последняя версия ({shown()}).")
            return
        self._update_found = release
        self.status_update.setText(f"⬆ Есть обновление {shown(release['version'])}")
        self.status_update.setVisible(True)
        if not manual and answer.get("when") == "hourly":
            # посреди работы окно не открываем — значок внизу и уведомление Windows (по одному разу на версию)
            if self._update_notified != release["version"] and release["version"] != self.settings.update_skip:
                self._update_notified = release["version"]
                self._notify_update(release["version"])
            return
        if not manual and release["version"] == self.settings.update_skip:
            return
        self._show_update(release)

    def _notify_update(self, version: str) -> None:
        """Уведомление Windows «Вышла новая версия»; щелчок по нему открывает окно со списком изменений."""
        self._notify(f"{APP_NAME}: вышла версия {shown_version(version)}", "Щёлкните, чтобы посмотреть, что нового, и обновиться.",
                     self._open_update)

    def _notify(self, title: str, text: str, on_click=None, error: bool = False, force: bool = False) -> None:
        """Уведомление Windows; щелчок по нему — on_click (по умолчанию просто показать окно программы)."""
        from PySide6.QtWidgets import QSystemTrayIcon
        if not QSystemTrayIcon.isSystemTrayAvailable() or not (self.settings.notify_on or force):
            return
        if getattr(self, "_tray", None) is None:
            self._tray = QSystemTrayIcon(QApplication.windowIcon(), self)
            self._tray.setToolTip(APP_NAME)
            self._tray.messageClicked.connect(lambda: (self._tray_click or self._bring_front)())
            self._tray.activated.connect(lambda _r: self._bring_front())
        self._tray_click = on_click
        self._tray.show()
        icon = QSystemTrayIcon.MessageIcon.Warning if error else QSystemTrayIcon.MessageIcon.Information
        self._tray.showMessage(title, text, icon, 15000)
        QTimer.singleShot(60_000, self._tray.hide)       # значок в трее нужен только на время уведомления

    def _bring_front(self) -> None:
        if self.isMinimized():
            self.showNormal()
        self.raise_()
        self.activateWindow()

    def _away(self) -> bool:
        """Пользователь сейчас не смотрит на программу: окно свёрнуто или поверх другое окно."""
        return self.isMinimized() or not self.isActiveWindow()

    # ---------- время с клавиатуры ----------
    def _parse_time(self, text: str) -> int | None:
        """«1:23.5», «0:01:23», «83», «+5», «-2.5», «120к» (кадр) → миллисекунды; None — не разобрать."""
        text = text.strip().lower().replace(",", ".").replace(" ", "")
        if not text:
            return None
        if text[-1] in "кkfк":                   # номер кадра
            try:
                return self.transport.frame_time(int(float(text[:-1])))
            except ValueError:
                return None
        sign = 0
        if text[0] in "+-":
            sign = 1 if text[0] == "+" else -1
            text = text[1:]
        try:
            parts = [float(p) for p in text.split(":")]
        except ValueError:
            return None
        if not 1 <= len(parts) <= 3 or any(p < 0 for p in parts):
            return None
        seconds = 0.0
        for part in parts:
            seconds = seconds * 60 + part
        ms = int(round(seconds * 1000))
        return self.transport.t + sign * ms if sign else ms

    def _edit_timecode(self) -> None:
        """Щелчок по времени под видео: поле ввода на его месте. Enter — перейти, Esc — передумать."""
        if self.project.duration <= 0 or getattr(self, "_time_edit", None) is not None:
            return
        self.transport.pause()
        edit = QLineEdit(self.timecode.parentWidget())
        edit.setObjectName("timeEdit")
        edit.setText(fmt_time(self.transport.t, millis=True))
        edit.setGeometry(self.timecode.geometry().adjusted(-2, 0, 2, 0))
        edit.selectAll()
        self._time_edit = edit

        def close(go: bool) -> None:
            if self._time_edit is None:
                return
            self._time_edit = None
            value = self._parse_time(edit.text()) if go else None
            edit.deleteLater()
            self.view.setFocus()
            if go and value is None:
                self.toast("Не понял время. Примеры: 1:23.5, 83, +5, 120к (кадр).")
            elif value is not None:
                self.transport.seek(max(0, min(self.project.duration, value)), sound=False)

        edit.returnPressed.connect(lambda: close(True))
        edit.editingFinished.connect(lambda: close(False))     # ушли из поля, не нажав Enter, — ничего не меняем
        cancel = QAction(edit)
        cancel.setShortcut("Esc")
        cancel.setShortcutContext(Qt.ShortcutContext.WidgetShortcut)
        cancel.triggered.connect(lambda: close(False))
        edit.addAction(cancel)
        edit.show()
        edit.setFocus()

    TRACK_TITLES = ("Форма объекта", "Слежение за объектом")

    def _task_show(self) -> None:
        """Плашка свёрнутой задачи внизу окна; заодно снимаем блокировку маски, когда её слежение кончилось."""
        tasks = self.tasks
        if not hasattr(self, "status_task") or not hasattr(self, "render_btn"):
            return
        if tasks.busy and tasks.minimized:
            more = len(tasks.waiting())
            text = f"Останавливаю «{tasks.title}»…" if tasks.cancelling else \
                f"⏳ {tasks.title} · {tasks.percent} %" + (f"  (+{more} в очереди)" if more else "")
            self.status_task.setText(text)
            self.status_task.setToolTip((tasks.detail + "\n" if tasks.detail else "") +
                                        "".join(f"В очереди: {t}\n" for t in tasks.waiting()) +
                                        "Щелчок — показать окно задачи (там же «Отмена»)")
        self.status_task.setVisible(tasks.busy and tasks.minimized)
        # пока идёт задача (даже свёрнутая), рендер не запустить: в ролик попало бы недоделанное
        self.act_render.setEnabled(not tasks.busy)
        self.render_btn.setEnabled(not tasks.busy)
        self.render_btn.setToolTip(f"Рендер будет доступен, когда закончится «{tasks.title}»" if tasks.busy else
                                   self._with_keys("Сохранить готовое видео с вшитыми субтитрами ({render})"))
        watch = getattr(self, "_track_watch", None)
        if watch:
            if tasks.title in self.TRACK_TITLES:
                self._track_started = True
            elif getattr(self, "_track_started", False):      # слежение кончилось (или отменено) — маска снова свободна
                self._track_stop(False)

    def _task_finished(self, title: str, seconds: float) -> None:
        if self.tasks.minimized:                 # шла в фоне — скажем, что готово
            self.toast(f"«{title}» — готово.")
        if seconds >= 3:
            self._show_done(title)
        if seconds >= 20 and self._away():       # долгая работа закончилась, а окно свёрнуто — скажем
            minutes = f"{seconds / 60:.0f} мин" if seconds >= 90 else f"{seconds:.0f} с"
            self._notify(f"{APP_NAME}: {title} — готово", f"Заняло {minutes}. Щёлкните, чтобы открыть программу.")

    def _open_update(self) -> None:
        if self._update_found is not None:
            self.showNormal() if self.isMinimized() else None
            self.raise_()
            self.activateWindow()
            self._show_update(self._update_found)

    def _show_update(self, release: dict) -> None:
        from . import __version__
        from . import updater
        fresh = updater.notes_after(release["notes"], __version__)       # все выпуски после вашей версии, а не только последний
        if not fresh and release["notes"].strip():
            fresh = [(release["version"], release["notes"].strip())]
        intro = (f"Вышла новая версия {APP_NAME}: {shown_version(release['version'])} (у вас {shown_version()})."
                 + (f" С вашей версии вышло обновлений: {len(fresh)} — ниже всё, что изменилось." if len(fresh) > 1 else ""))
        footer = "Настройки, модели и проекты останутся как есть. После обновления программа перезапустится."
        answer = self._notes_dialog("Обновление", intro, updater.to_html(fresh) or "<p>Что нового — не написано.</p>",
                                    footer, [("Обновить", "update"), ("Позже", "later"), ("Пропустить эту версию", "skip")])
        if answer == "skip":
            self.settings.update_skip = release["version"]
            self.settings.save()
            self.status_update.setVisible(False)
            return
        if answer != "update":
            return
        self.tasks.run("Обновление программы", updater.install, release, on_done=self._updated)

    def _notes_dialog(self, title: str, intro: str, html: str, footer: str, buttons: list[tuple[str, str]]) -> str:
        """Окно с историей изменений: текст прокручивается, сколько бы выпусков в нём ни было."""
        from PySide6.QtWidgets import QDialog, QHBoxLayout, QLabel, QPushButton, QTextBrowser, QVBoxLayout
        dialog = QDialog(self)
        dialog.setWindowTitle(f"{APP_NAME} — {title}")
        dialog.resize(620, 560)
        col = QVBoxLayout(dialog)
        col.setContentsMargins(16, 14, 16, 14)
        top = QLabel(intro)
        top.setObjectName("dialogTitle")
        top.setWordWrap(True)
        col.addWidget(top)
        view = QTextBrowser()
        view.setOpenExternalLinks(True)
        view.setHtml(html)
        col.addWidget(view, 1)
        if footer:
            low = QLabel(footer)
            low.setObjectName("progressDetail")
            low.setWordWrap(True)
            col.addWidget(low)
        row = QHBoxLayout()
        row.addStretch(1)
        chosen = {"key": ""}
        for i, (text, key) in enumerate(buttons):
            btn = QPushButton(text)
            btn.setAutoDefault(False)
            if i == 0:
                btn.setObjectName("primaryButton")
            btn.clicked.connect(lambda _c=False, k=key: (chosen.update(key=k), dialog.accept()))
            row.addWidget(btn)
        col.addLayout(row)
        dialog.exec()
        return chosen["key"]

    def show_history(self) -> None:
        """Файл → «Что нового…»: изменения всех версий, новые сверху."""
        from . import __version__, updater
        text = updater.local_history()
        if not updater.sections(text):
            QApplication.setOverrideCursor(Qt.CursorShape.WaitCursor)
            try:
                text = updater.fetch_history()
            except Exception:  # noqa: BLE001 — нет интернета: покажем, что есть
                text = text or ""
            finally:
                QApplication.restoreOverrideCursor()
        items = updater.sections(text)
        if not items:
            self.toast("Историю версий не получилось открыть: файла нет, а до GitHub не достучаться.")
            return
        self._notes_dialog("Что нового", f"История версий · у вас {shown_version()}", updater.to_html(items, __version__),
                           "", [("Закрыть", "close")])

    def _remove_old_asr(self) -> None:
        """Прежняя модель распознавания речи (Parakeet, 2,4 ГБ) больше не нужна — удаляем её в фоне."""
        import shutil
        from .paths import MODELS_DIR
        old = os.path.join(MODELS_DIR, OLD_ASR_DIR)
        if os.path.isdir(old):
            threading.Thread(target=shutil.rmtree, args=(old,), kwargs={"ignore_errors": True}, daemon=True).start()

    def _update_cleanup(self) -> None:
        """Программа после обновления запустилась и работает — резервная копия старой версии больше не нужна."""
        from . import updater
        try:
            updater.cleanup()
        except OSError:
            pass

    def _updated(self, version: str) -> None:
        if self.tasks.busy:                      # задача обновления ещё не освободила окно — чуть подождём
            QTimer.singleShot(300, lambda: self._updated(version))
            return
        from . import updater
        if not self.close():                     # не дали закрыть (несохранённый проект — «Отмена»)
            self.toast(f"Версия {shown_version(version)} поставлена — она включится при следующем запуске программы.")
            return
        updater.restart()

    def toggle_bg_render(self) -> None:
        on = self.act_bg.isChecked()
        self.settings.bg_render = on
        self.settings.save()
        self.bg.set_enabled(on)
        self.toast("Фоновый рендер включён: готовые куски отмечаются зелёной полоской над таймлайном." if on
                   else "Фоновый рендер выключен.")

    def _bg_changed(self) -> None:
        self.timeline.set_cache_ranges(self.bg.ranges())
        if not hasattr(self, "status_bg"):
            return
        ready, total = self.bg.progress()
        if self.bg.missing:
            self.status_bg.setText("Фоновый рендер ждёт: нет исходного видео")
        elif not total:
            self.status_bg.setText("")
        elif ready == total:
            self.status_bg.setText("Рендер готов")
        else:
            self.status_bg.setText(f"Рендер готов на {ready * 100 // total} %")
        self.status_bar_fill.setVisible(bool(total) and not self.bg.missing)
        self.status_bar_fill.setValue(ready * 100 // total if total else 0)
        self._update_gpu_chip()

    def _update_gpu_chip(self) -> None:
        on = gpu_runtime.cuda_ready() or gpu_runtime.dml_ready() or torch_cuda.ready()
        self.status_gpu.setVisible(bool(on))
        self.status_gpu.setText("● Видеокарта")
        parts = [name for ok, name in ((gpu_runtime.cuda_ready(), "умная заливка и поиск надписей (CUDA)"),
                                       (gpu_runtime.dml_ready() and not gpu_runtime.cuda_ready(),
                                        "умная заливка и поиск надписей (DirectML), если быстрее процессора"),
                                       (torch_cuda.ready(), "автосубтитры")) if ok]
        self.status_gpu.setToolTip("На видеокарте считаются: " + "; ".join(parts) if parts else "")

    def _update_status(self) -> None:
        if not hasattr(self, "mode_hint"):
            return
        hint = "" if getattr(self, "_on_start", False) else self.MODE_HINTS.get(self.tabs.currentIndex(), "")
        self.mode_hint.setText(self._with_keys(hint))     # на стартовом экране подсказывать про видео рано
        self.mode_hint.setToolTip(self.mode_hint.text())       # в узком окне подсказка обрезана — целиком во всплывающей
        self.status_snap.setText("Магнит включён" if self.timeline.snap_on else "Магнит выключен")
        self.status_zoom.setText(f"Видео {round(self.view.zoom_level * 100)} %")
        self.status_frame.setText(f"{self.project.width}×{self.project.height}")

    def _mode_changed(self, index: int) -> None:
        for i, btn in self.mode_buttons.items():
            btn.setChecked(i == index)
        if index in self.mode_buttons:
            self.mode_pill.select(self.mode_buttons[index])
        self._update_status()
        if index != 1 and self.view.draw_tool == "sampoints":     # точки ставятся только в «Чистке кадра»
            self.view.start_drawing(None)
            self.masks_panel.show_points(False)
        if index != 1 and self.view.draw_tool in ("mbrush", "merase"):   # карандаш и ластик масок — тоже
            self.view.start_drawing(None)
            self.masks_panel.set_drawing(None)
        if hasattr(self, "masks_panel"):
            self._show_sam_prompt()
        self._shown_mode = index                # панель меняется сразу: смену режима показывает плашка наверху

    def _montage_panel(self) -> QWidget:
        """Режим «Монтаж»: обложка (превью) и водяной знак ролика."""
        panel = QWidget()
        col = QVBoxLayout(panel)
        col.setContentsMargins(14, 12, 14, 12)
        col.setSpacing(8)
        head, _count = panel_header("Оформление")
        col.addLayout(head)

        # импорт — в меню «Файл» и на стартовом экране; модели и помощь — в «Настройках»
        # водяной знак и обложка — здесь же: отдельный режим ради двух галочек был лишним
        card = QWidget()
        card.setObjectName("card")
        card.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        card_col = QVBoxLayout(card)
        card_col.setContentsMargins(0, 0, 0, 4)
        card_col.addWidget(self.extras)
        col.addWidget(card)
        col.addStretch(1)
        return panel

    def show_keys(self) -> None:
        """F1: все клавиши такими, какие они сейчас (с учётом переназначенных), и кнопка «Настроить…»."""
        keys = getattr(self, "_keys", None) or hotkeys.current(self.settings)
        lines, group = [], None
        for cid, title, _d, section in hotkeys.COMMANDS:
            if section != group:
                group = section
                lines.append(f"<br><b>{section}</b>")
            shown = " или ".join(hotkeys.display(k) for k in keys.get(cid, [])) or "<span style='color:#777'>нет клавиши</span>"
            lines.append(f"{shown} — {title}")
        lines.append("<br><b>Мышь</b>")
        lines += hotkeys.MOUSE_HELP.split(" · ")
        box = QMessageBox(self)
        box.setWindowTitle("Клавиши")
        box.setTextFormat(Qt.TextFormat.RichText)
        box.setText("<br>".join(lines[1:]))
        setup = box.addButton("Настроить…", QMessageBox.ButtonRole.ActionRole)
        box.addButton("Закрыть", QMessageBox.ButtonRole.RejectRole)
        box.exec()
        if box.clickedButton() is setup:
            self.edit_hotkeys()

    def _get_addon(self, key: str) -> None:
        if key == "torch":
            self.downloads.run("Дополнение CUDA", torch_cuda.install_safe,
                           on_done=lambda problem: (self.toast("Не скачалось. " + humane.plain(problem)) if problem else
                                                    self.toast("Готово: автосубтитры теперь считает видеокарта."),
                                                    self.models_box.refresh()))
        else:
            self.speed_up_with_gpu()

    def _remove_download(self, kind: str, what) -> None:
        """Кнопка «Удалить» в блоке «Модели и ускорение»."""
        import shutil
        from .models_box import ADDON_DIRS
        if self.tasks.busy or self.downloads.busy:
            self.toast("Сейчас идёт задача или загрузка — удалить можно, когда она закончится.")
            return
        if kind == "model":
            title = ", ".join(s.title for s in what)
            folders = [s.dir for s in what]
        else:
            title = {"cuda": "дополнение CUDA", "dml": "дополнение DirectML",
                     "torch": "дополнение CUDA для автосубтитров и слежения по форме"}[what]
            folders = [ADDON_DIRS[what]]
        if not self._ask(f"Удалить с диска: {title}?\n\nЕсли понадобится снова, программа предложит скачать.", yes="Удалить"):
            return
        gpu_runtime.drop_shared()                # помощник на видеокарте держит файлы — отпускаем
        failed = []
        for folder in folders:
            shutil.rmtree(folder, ignore_errors=True)
            if os.path.exists(folder):
                failed.append(folder)
        self.models_box.refresh()
        if failed:
            self.toast("Часть файлов занята и не удалилась — закройте программу и удалите папку вручную:\n" + failed[0])

    def add_key_here(self) -> None:
        """Кнопка ◆: ключевой кадр для того, что выбрано на таймлайне."""
        found = self.project.find(self.timeline.selected)
        item = found[1] if found else None
        if isinstance(item, Mask):
            self.masks_panel.add_key()
        elif isinstance(item, Picture):              # у картинки нет своей панели: ключ ставится сразу
            t = self.transport.shown_t
            if not (item.start <= t < item.end):
                self.statusBar().showMessage("Поставьте курсор времени на картинку.", 4000)
                return
            self._push_undo()
            item.set_key(t, self.project.style_for(item))
            self._project_changed()
            self._show_sub_at(t)
        elif isinstance(item, Sub):
            t = self.transport.shown_t
            if not (item.start <= t <= item.end):
                self.statusBar().showMessage("Поставьте курсор времени на этот субтитр.", 4000)
            elif item.key_near(t):
                self.statusBar().showMessage("На этом кадре ключ уже стоит.", 4000)
            else:
                self.subs_panel._add_key()           # панель не трогаем: какая вкладка открыта, такая и остаётся
                self.statusBar().showMessage("Ключ поставлен. Перейдите на другой кадр и подвиньте текст — он поедет сам.", 6000)
        else:
            self.statusBar().showMessage("Чтобы поставить ключ, выберите маску, субтитр или картинку.", 4000)

    def toggle_fullscreen(self, on: bool | None = None) -> None:
        """Видео на весь экран: остаётся только картинка. Пробел, стрелки и остальные клавиши работают как обычно."""
        on = (not self._fullscreen) if on is None else on
        if on == self._fullscreen:
            return
        self._fullscreen = on
        if on:
            self._was_maximized = self.isMaximized()
        for widget in (self._top_bar, self._bottom, self._transport_bar, self.tabs, self.statusBar()):
            widget.setVisible(not on)
        if not hasattr(self, "_fs_hint_timer"):          # один таймер: частые входы-выходы не путают время показа
            self._fs_hint_timer = QTimer(self)
            self._fs_hint_timer.setSingleShot(True)
            self._fs_hint_timer.timeout.connect(self._hide_fs_hint)
        if on:
            self.showFullScreen()
            if not self.project.is_empty:
                full = self._with_keys("{full}").split(" или ")[0]
                text = "Esc" + (f" или {full}" if full and full != "—" else "") + " — выйти из полного экрана"
                play = self._with_keys("{play}")
                if play and play != "—":
                    text += f" · {play.split(' или ')[0]} — проигрывание"
                self.view.set_hint(text, badge=True)
                self._fs_hint_timer.start(2500)
        else:
            self._fs_hint_timer.stop()
            self._hide_fs_hint()                         # вышли — подсказка про выход больше не нужна
        if not on and self._was_maximized:
            self.showMaximized()
        elif not on:
            self.showNormal()
        self.view.setFocus()

    def _hide_fs_hint(self) -> None:
        self.view.set_hint(EMPTY_HINT if self.project.is_empty else "")

    def toggle_snap(self, on: bool | None = None) -> None:
        on = (not self.timeline.snap_on) if on is None or not isinstance(on, bool) else on
        self.timeline.snap_on = self.settings.snap = on
        self.act_snap.setChecked(on)
        self.settings.save()
        self.statusBar().showMessage("Магнит включён." if on else "Магнит выключен: ничего не цепляется.", 3000)
        self._update_status()

    def _maybe_stop_pen(self, obj) -> None:
        """Перо или ластик включены, а щёлкнули мимо видео (таймлайн, другие панели) — рисование выключается.
        Щелчки по полосе под видео (настройки пера, «Пуск», время) его не трогают."""
        if self.view.draw_tool not in ("pen", "eraser") or not isinstance(obj, QWidget) or obj.window() is not self:
            return
        if obj is self.view or self.view.isAncestorOf(obj) or obj is self._transport_bar or self._transport_bar.isAncestorOf(obj):
            return
        if QApplication.activePopupWidget():
            return
        self.view.start_drawing(None)
        self.view.drawCancelled.emit()

    def _maybe_empty_click(self, obj, event) -> None:
        """Щелчок по пустому месту где угодно в окне (фон панели, пустая часть списка, полоса под видео) снимает
        выделение так же, как щелчок по пустому месту кадра. Окно просмотра и таймлайн решают это сами."""
        if not isinstance(obj, QWidget) or obj.window() is not self or QApplication.activePopupWidget():
            return
        if obj is not QApplication.widgetAt(event.globalPosition().toPoint()):
            return                                       # то же нажатие, всплывающее к родителям, — смотрим только самый верхний
        parent = obj.parentWidget()
        if isinstance(parent, QAbstractItemView) and obj is parent.viewport():
            if parent.indexAt(event.position().toPoint()).isValid():
                return                                   # строка списка — это выбор, а не пустое место
        elif isinstance(parent, QAbstractScrollArea) and obj is parent.viewport() and not isinstance(parent, QScrollArea):
            return                                       # поле ввода текста (его внутренняя область) — ставим курсор, а не снимаем выделение
        elif type(obj) not in (QWidget, QLabel, QFrame, QScrollArea) and obj.objectName() not in ("bar", "seg"):
            return                                       # кнопка, поле, ползунок — у них свои дела
        if self.view.isAncestorOf(obj) or obj is self.view or self.timeline.isAncestorOf(obj) or obj is self.timeline:
            return
        if isinstance(obj, QLabel) and obj.textInteractionFlags() & Qt.TextInteractionFlag.LinksAccessibleByMouse:
            return
        self._deselect()

    def _migrate_meshes(self) -> bool:
        """Деформации, записанные первыми сборками в точках кадра, переводит в доли размера надписи — тогда они
        растут и уменьшаются вместе с ней (иначе размер менялся, а изгиб оставался прежним). Форма на экране
        при переводе остаётся такой, какая есть сейчас. True — что-то переведено."""
        from .subtitles import _layout, mesh_shares
        project, changed = self.project, False
        w, h = project.width, project.height
        scale = h / 1080.0

        def shares(mesh, text: str, style: dict):
            if not mesh or not any(abs(float(v)) > 8 for v in mesh):
                return None                      # пусто или уже в долях
            placed = _layout(text, {k: v for k, v in style.items() if k != "mesh"}, w, h)
            if placed is None:
                return None
            return [round(v, 4) for v in mesh_shares(mesh, placed[-1], scale)]
        for row in project.tracks:
            if row.kind not in ("subs", "images"):
                continue
            for clip in row.clips:
                picture = isinstance(clip, Picture)
                base = project.style_for(clip)
                if picture:
                    base = {**base, "image": clip.path}
                text = " " if picture else clip.text
                if clip.style and clip.style.get("mesh"):
                    new = shares(clip.style["mesh"], text, base)
                    if new is not None:
                        clip.style["mesh"] = new
                        changed = True
                for key in clip.keys:
                    if key.get("mesh"):
                        new = shares(key["mesh"], text, {**base, **{k: v for k, v in key.items() if k != "t"}})
                        if new is not None:
                            key["mesh"] = new
                            changed = True
        return changed

    def _leave_shape_modes(self) -> bool:
        """Выйти из деформации (сетка) и перспективы (ручки на углах). Сделанное остаётся; True — что-то было открыто."""
        left = False
        for item in self.sub_items + [self.wm_item]:
            if item.mesh_edit:
                item._toggle_mesh(False)
                left = True
            if item.persp_edit:
                item._toggle_persp(False)
                left = True
        if getattr(self.ass_layer, "persp_id", None):
            self.ass_layer.set_persp(None)
            left = True
        if self.mask_layer.mesh_edit:            # сетка деформации маски
            self.mask_layer.set_mesh_edit(None)
            left = True
        return left

    def _deselect(self) -> None:
        """Щелчок по пустому месту кадра: снимаем выделение и убираем курсор ввода из полей."""
        focused = QApplication.focusWidget()
        if focused is not None and focused is not self.view:
            focused.clearFocus()
        self.view.setFocus()
        for item in self.sub_items + [self.wm_item]:      # режим перспективы (ручки на углах) тоже снимается
            if item.persp_edit:
                item._toggle_persp(False)
            if item.mesh_edit:
                item._toggle_mesh(False)
        if getattr(self.ass_layer, "persp_id", None):
            self.ass_layer.set_persp(None)
        if self.timeline.selected is not None or self.timeline.multi:
            self.timeline.select(None)
            self.timeline.update()

    # ---------- рисунок от руки ----------
    def _pen_setup(self) -> None:
        self.view.pen_color, self.view.pen_size = self.settings.pen_color, float(self.settings.pen_size)
        self.view.pen_shape, self.view.pen_fill = self.settings.pen_shape, self.settings.pen_fill
        self.view.eraser_size = max(10.0, self.settings.pen_size * 1.5)

    def _update_drawings(self) -> None:
        chosen = self.project.find(self.timeline.selected)
        selected = chosen[1].id if chosen and isinstance(chosen[1], Drawing) else None
        if self.view.draw_tool in ("pen", "eraser"):      # пока пишем или стираем, рамка только мешала бы
            selected = None
        t = self.transport.shown_t
        shown = [dataclasses.replace(d, strokes=self.project.drawing_strokes(d, t)) if d.attach else d
                 for d in self.project.drawings_at(t)]          # прицепленный рисунок показываем там, где трекер
        self.draw_layer.set_state(shown, selected)
        tracks = [i for i, tr in enumerate(self.project.tracks) if tr.kind == "draw" and any(d.id == s.id for s in shown for d in tr.clips)]
        z = self._layer_z(min(tracks)) if tracks else 60     # рисунки — одним слоем, на высоте верхней из своих дорожек
        if self.draw_layer.zValue() != z:
            self.draw_layer.setZValue(z)

    def _drawing_edit(self, drawing_id: str, strokes: list) -> None:
        found = self.project.find(drawing_id)
        if found:
            drawing = found[1]
            if drawing.attach:                  # с экрана — обратно в собственные координаты рисунка
                strokes = self.project.drawing_strokes(drawing, self.transport.shown_t, inverse=True, strokes=strokes)
            drawing.strokes = strokes
            self._update_drawings()

    def _eraser_mode(self, on: bool) -> None:
        if on and not self.project.drawings:
            self.draw_panel.set_eraser(False)
            self.draw_panel.set_pen(True)        # стирать нечего — остаётся перо
            self.toast("Стирать пока нечего: рисунков нет.")
            return
        if on:
            self.transport.pause()
            self.masks_panel.set_drawing(None)
            self._region_pick = False
        if on or self.view.draw_tool == "eraser":
            self.view.start_drawing("eraser" if on else None)
        self._update_drawings()
        self._sync_pen_bar()

    def _erase_begin(self) -> None:
        self._erase_undo = True                  # шаг отмены появится, только если ластик что-то задел

    def _erase_point(self, x: float, y: float) -> None:
        p = self.project
        changed = False
        for drawing in p.drawings_at(self.transport.shown_t):
            ex, ey = x, y
            delta = p.parent_delta(drawing.attach, self.transport.shown_t)
            if delta is not None:               # ластик ведём по собственным координатам прицепленного рисунка
                ex, ey = p._move_point(x * p.width, y * p.height, delta, inverse=True)
                ex, ey = ex / p.width, ey / p.height
            result = erase(drawing.strokes, ex, ey, self.view.eraser_size / 1080.0, p.width / max(1, p.height))
            if result is None:
                continue
            if self._erase_undo:
                self._push_undo()
                self._erase_undo = False
            drawing.strokes = result
            if not result:
                p.remove(drawing.id)
            changed = True
        if changed:
            self._project_changed()

    def _pen_mode(self, on: bool) -> None:
        if on and self.project.duration <= 0:
            self.toast("Сначала добавьте видео.")
            self.draw_panel.set_pen(False)
            self._sync_pen_bar()
            return
        if on:
            self.transport.pause()
            self.masks_panel.set_drawing(None)
            self._region_pick = False
        if on or self.view.draw_tool == "pen":
            self.view.start_drawing("pen" if on else None)
        self._update_drawings()
        self._sync_pen_bar()

    def _stroke_drawn(self, points: list) -> None:
        self._add_strokes([{"points": points}])

    def _shape_drawn(self, parts: list) -> None:
        self._add_strokes(parts)

    def _add_strokes(self, parts: list) -> None:
        """Готовый штрих или фигура: добавляем к рисунку под курсором времени или создаём новый рисунок."""
        t = self.transport.t
        strokes = [{"color": self.settings.pen_color, "size": self.settings.pen_size, **part} for part in parts]
        if len(strokes) > 1:                    # стрелка из двух штрихов убирается одним «Убрать последний штрих»
            group = uuid.uuid4().hex[:8]
            for stroke in strokes:
                stroke["group"] = group
        self._push_undo()
        drawing = self.draw_panel.current()
        if drawing is None:
            clip = self.project.top_clip_at(t)
            left = (clip.end if clip else self.project.duration) - t
            duration = max(500, min(3000, left)) if left >= 500 else 3000
            drawing = Drawing(t, duration)
            self.project.add_clip(self.project.track_for("draw", t, duration), drawing)
            self.statusBar().showMessage("Рисунок создан. Когда и как долго он виден, меняется на таймлайне.", 6000)
        drawing.strokes.extend(strokes)
        self._project_changed()
        self.timeline.select(drawing.id, notify=False)
        self.draw_panel.selected = drawing.id
        self.draw_panel.reload()

    def start_mask(self, tool: str) -> None:
        if self.project.duration <= 0:
            self.toast("Сначала добавьте видео.")
            self.masks_panel.set_drawing(None)
            return
        self.transport.pause()
        self.draw_panel.set_pen(False)
        self.draw_panel.set_eraser(False)
        same = (tool == "object") == self._object_pick and self.view.draw_tool == ("rect" if tool == "object" else tool)
        tool = None if same else tool                            # повторное нажатие отменяет рисование
        self._object_pick = tool == "object"                     # «По объекту»: рамкой, форму найдёт нейросеть
        self.view.start_drawing("rect" if tool == "object" else tool)
        self.masks_panel.set_drawing(tool)

    def _mask_brush(self, tool: str) -> None:
        """Карандаш или ластик для выбранной маски (повторное нажатие — выключить)."""
        if self.view.draw_tool == tool:
            self.view.start_drawing(None)
            self.masks_panel.set_drawing(None)
            return
        if self.masks_panel.current() is None:
            self.toast("Сначала выберите маску — карандаш и ластик правят её форму.")
            if self.view.draw_tool in ("mbrush", "merase"):
                self.view.start_drawing(None)
            self.masks_panel.set_drawing(None)
            return
        self.transport.pause()
        self.draw_panel.set_pen(False)
        self.draw_panel.set_eraser(False)
        self._object_pick = False
        self.view.mask_brush = float(self.settings.mask_brush)
        self.view.start_drawing(tool)
        self.masks_panel.set_drawing(tool)

    def _mask_painted(self, op: str, pts: list, radius: float) -> None:
        """Штрих карандаша или ластика: переводим в доли рамки маски, а если карандаш вышел за рамку — рамка растёт."""
        import math
        from PySide6.QtCore import QPointF
        from PySide6.QtGui import QPolygonF, QTransform
        from . import meshwarp
        mask = self.masks_panel.current()
        if mask is None:
            self.toast("Сначала выберите маску — карандаш и ластик правят её форму.")
            return
        t = self._mask_time()
        if not (mask.start <= t < mask.end):
            self.toast("Маски нет на этом кадре — перейдите туда, где она есть.")
            return
        W, H = self.project.width, self.project.height
        quad = [QPointF(x * W, y * H) for x, y in corners_of(self.project.mask_box(mask, t))]
        to_unit = QTransform()
        square = QPolygonF([QPointF(0, 0), QPointF(1, 0), QPointF(1, 1), QPointF(0, 1)])
        if not QTransform.quadToQuad(QPolygonF(quad), square, to_unit):
            return

        def length(a, b) -> float:
            return max(1e-3, math.hypot(a.x() - b.x(), a.y() - b.y()))
        width = (length(quad[0], quad[1]) + length(quad[3], quad[2])) / 2
        height = (length(quad[0], quad[3]) + length(quad[1], quad[2])) / 2
        rpx = radius * H
        stroke = {"op": op, "rx": round(rpx / width, 5), "ry": round(rpx / height, 5),
                  "pts": [[round(p.x(), 5), round(p.y(), 5)] for p in (to_unit.map(QPointF(x * W, y * H)) for x, y in pts)]}
        us = [u for u, _v in stroke["pts"]]
        vs = [v for _u, v in stroke["pts"]]
        self._push_undo()
        mask.paint = list(mask.paint or []) + [stroke]
        u0, v0 = min(0.0, min(us) - stroke["rx"]), min(0.0, min(vs) - stroke["ry"])
        u1, v1 = max(1.0, max(us) + stroke["rx"]), max(1.0, max(vs) + stroke["ry"])
        if op == "add" and (u0 < 0 or v0 < 0 or u1 > 1 or v1 > 1):
            if meshwarp.bent(mask.mesh) or mask.is_tracker:
                self.toast("За рамку этой маски карандаш не выходит: у неё деформация или за ней ездят другие объекты.")
            else:
                project_mod.grow_mask(mask, u0, v0, u1, v1)
        self._project_changed()
        self._update_masks()

    def find_hardsubs(self, where: str, region: list | None = None) -> None:
        """Вшитые субтитры: найти, закрыть умной заливкой и создать субтитры с их текстом."""
        clips = [c for c in sorted(self.project.video_clips, key=lambda c: c.start) if os.path.exists(c.path)]
        if not clips:
            self.toast("Сначала добавьте видео.")
            return
        self.transport.pause()
        if where == "draw" and region is None:
            self._region_pick = True
            self.view.start_drawing("rect")
            self.statusBar().showMessage("Обведите на видео место, где появляются субтитры. Esc — отмена.")
            return
        region = region or ([0.0, 0.5, 1.0, 1.0] if where == "bottom" else [0.0, 0.0, 1.0, 1.0])
        jobs = [(c.path, c.src_in, c.src_in + c.duration, c.start - c.src_in) for c in clips]
        self._with_models([OCR], lambda: self.tasks.run("Поиск вшитых субтитров", find_best, jobs, region,
                                                         on_done=self._hardsubs_found, background=True))

    def _hardsubs_found(self, items: list[dict]) -> None:
        if not items:
            self.toast("Вшитых субтитров не нашлось. Если они есть, выберите "
                                                    "«Обвести место мышью» и покажите, где они появляются.")
            return
        self._push_undo()
        p = self.project
        aspect = p.width / max(1, p.height)
        for item in items:
            x0, y0, x1, y1 = item["box"]
            start, duration = item["start"], max(200, item["end"] - item["start"])
            pad_y, pad_x = (y1 - y0) * 0.25, (y1 - y0) * 0.5 / aspect
            box = [(x0 + x1) / 2, (y0 + y1) / 2, min(1.0, x1 - x0 + 2 * pad_x), min(1.0, y1 - y0 + 2 * pad_y)]
            mask = Mask(start, duration, box=box, fill=self.settings.hard_fill, strength=self.settings.hard_strength,
                        color=self.settings.hard_color)
            if item.get("keys"):                  # надпись едет: маска следует за ней кадр в кадр
                def padded(b: list) -> list:
                    py, px = (b[3] - b[1]) * 0.25, (b[3] - b[1]) * 0.5 / aspect
                    return [(b[0] + b[2]) / 2, (b[1] + b[3]) / 2, min(1.0, b[2] - b[0] + 2 * px), min(1.0, b[3] - b[1] + 2 * py)]
                path = simplify([(ms, padded(b)) for ms, b in item["keys"]], 0.0015)
                mask.keys = [{"t": int(ms - start), "box": [round(float(v), 5) for v in b]} for ms, b in path]
                mask.box = list(mask.keys[0]["box"])
            p.add_clip(p.track_for("masks", start, duration), mask)
            sub = Sub(start, duration, item["text"])
            if not (abs(box[0] - 0.5) < 0.08 and y1 > 0.72):      # надпись была не внизу по центру — ставим субтитр туда же
                sub.style = {**p.style, "margin": int(round((1 - y1) * 1080)), "offset_x": int(round((box[0] - 0.5) * aspect * 1080))}
            p.add_clip(p.track_for("subs", start, duration), sub)
        self._project_changed()
        self._check_smart_model()
        self.toast(f"Найдено вшитых субтитров: {len(items)}.\n\nКаждый закрыт маской, и для каждого "
                                "создан субтитр с английским текстом. Лишнее (например, логотип канала) удалите на "
                                "таймлайне, затем нажмите «Перевести».")

    def read_text_pick(self) -> None:
        """Обвести мышью место на кадре — нейросеть прочитает там текст и создаст с ним субтитр."""
        if self.project.top_clip_at(self.transport.shown_t) is None:
            self.toast("Под курсором времени нет видео. Поставьте курсор на кадр с текстом.")
            return
        self.transport.pause()
        self._region_pick = False
        self._read_pick = True
        self.view.start_drawing("rect")
        self.statusBar().showMessage("Обведите рамкой текст на видео — его прочитает нейросеть. Esc — отмена.")

    def _read_region(self, box: list) -> None:
        t = self.transport.shown_t
        clip = self.project.top_clip_at(t)
        if clip is None or not os.path.exists(clip.path):
            self.toast("Под рамкой нет видео.")
            return
        cx, cy, w, h = box[:4]
        region = [max(0.0, cx - w / 2), max(0.0, cy - h / 2), min(1.0, cx + w / 2), min(1.0, cy + h / 2)]
        src = clip.src_in + (t - clip.start)
        self._with_models([OCR], lambda: self.tasks.run("Чтение текста с кадра", read_region, clip.path, src, region,
                                                         on_done=lambda result: self._text_read(t, result)))

    def _text_read(self, t: int, result: dict) -> None:
        text = (result or {}).get("text", "").strip()
        if not text:
            self.toast("В рамке не получилось прочитать текст. Обведите его поплотнее; нейросеть читает английский.")
            return
        p = self.project
        clip = p.top_clip_at(t)
        end = clip.end if clip else p.duration
        duration = max(500, min(3000, end - t)) if end - t >= 500 else 3000
        self._push_undo()
        sub = Sub(t, duration, text)
        x0, y0, x1, y1 = result["box"]
        aspect = p.width / max(1, p.height)
        if not (abs((x0 + x1) / 2 - 0.5) < 0.08 and y1 > 0.72):   # текст был не внизу по центру — субтитр ставим туда же
            sub.style = {**p.style, "margin": int(round((1 - y1) * 1080)), "offset_x": int(round(((x0 + x1) / 2 - 0.5) * aspect * 1080))}
        if p.subs_mode == "ass":
            from . import ass_mode
            sub.ass = {"style": "Default", "layer": 0, "name": "", "marginl": 0, "marginr": 0, "marginv": 0,
                       "effect": "", "over": {}}
            sub.style = None
            rx, ry = ass_mode.play_res(p)
            if not (abs((x0 + x1) / 2 - 0.5) < 0.08 and y1 > 0.72):
                sub.ass["over"]["pos"] = (round((x0 + x1) / 2 * rx, 1), round(y1 * ry, 1))
        p.add_clip(p.track_for("subs", t, duration), sub)
        self._project_changed()
        self.timeline.select(sub.id)
        self.tabs.setCurrentIndex(0)
        QApplication.clipboard().setText(text)
        self.toast("Текст прочитан: создан субтитр, текст также скопирован.\n\nПроверьте его — нейросеть может ошибиться "
                   "в отдельных буквах. Двойной щелчок по субтитру — правка.")

    def _mask_drawn(self, shape: str, box: list, points: list) -> None:
        self.masks_panel.set_drawing(None)
        if self._read_pick:
            self._read_pick = False
            self.statusBar().clearMessage()
            self._read_region(box)
            return
        if self._region_pick:
            self._region_pick = False
            self.statusBar().clearMessage()
            cx, cy, w, h = box
            self.find_hardsubs("draw", [max(0.0, cx - w / 2), max(0.0, cy - h / 2), min(1.0, cx + w / 2), min(1.0, cy + h / 2)])
            return
        t = self.transport.t
        clip = self.project.top_clip_at(t)
        end = clip.end if clip else self.project.duration
        duration = max(500, min(3000, end - t)) if end - t >= 500 else 3000
        self._push_undo()
        mask = Mask(t, duration, shape=shape, box=[float(v) for v in box], points=points,
                    fill="blur", strength=self.settings.mask_strength)   # новая маска — размытие; способ меняют во «Виде»
        self.project.add_clip(self.project.track_for("masks", t, duration), mask)
        self._project_changed()
        self.timeline.select(mask.id)
        self.statusBar().showMessage("Маска создана. Её длину меняйте на таймлайне, чем закрыть — в «Чистке кадра».", 6000)
        if self._object_pick:
            self._object_pick = False
            self._shape_once(mask, t)

    def _shape_once(self, mask: Mask, t: int) -> None:
        """«По объекту»: нейросеть находит точную форму предмета в рамке на этом кадре; маска её повторяет."""
        clip = self.project.top_clip_at(t)
        if clip is None or not os.path.exists(clip.path):
            self.toast("Под рамкой нет видео — оставил прямоугольник.")
            return
        src = clip.src_in + (t - clip.start)
        box = list(mask.box)

        def done(result: dict) -> None:
            found = self.project.find(mask.id)
            points = result.get("points") or []
            if not found or not points:
                self.toast("Нейросеть не нашла предмет в рамке — оставил прямоугольник. Обведите плотнее.")
                return
            _ms, shaped = min(points, key=lambda p: abs(p[0] - src))
            self._push_undo()
            mask.box = [float(v) for v in shaped]
            mask.keys = [{"t": max(0, t - mask.start), "box": list(mask.box)}]   # как у слежения «Форма»: контур в ключе
            self._project_changed()
            self.masks_panel.reload()

        self._with_models([SAM2], lambda: self.tasks.run("Форма объекта", track_shape, clip.path, src,
                                                         src + max(60, int(2000 / max(1.0, self.project.fps))), box, False,
                                                         on_done=done))

    # ---------- точки-подсказки для слежения «Форма» ----------
    def _prompt_here(self, mask, t: int) -> dict | None:
        """Подсказка маски, если она поставлена на этом кадре."""
        prompt = getattr(mask, "prompt", None)
        if not prompt or not prompt.get("points"):
            return None
        half = 500 / max(1.0, self.project.fps)
        return prompt if abs(mask.start + prompt["t"] - t) <= half else None

    def _show_sam_prompt(self) -> None:
        mask = self.masks_panel.current() if self.tabs.currentIndex() == 1 else None
        prompt = self._prompt_here(mask, self.transport.shown_t) if mask is not None else None
        self.view.set_sam_prompt((prompt["box"], prompt["points"]) if prompt else None)

    @staticmethod
    def _prompt_box(prompt: dict) -> list:
        """Рамка для нейросети: та, к которой ставили точки, но расширенная, чтобы все точки «это он» были внутри.
        Иначе нейросеть ищет только в старой рамке (часто — по контуру прошлой неудачной попытки) и точки снаружи
        ничего не меняют."""
        x0, y0, x1, y1 = prompt["box"]
        pad = 0.03
        for x, y, lab in prompt["points"]:
            if lab:
                x0, y0 = min(x0, x - pad), min(y0, y - pad)
                x1, y1 = max(x1, x + pad), max(y1, y + pad)
        x0, y0, x1, y1 = max(0.0, x0), max(0.0, y0), min(1.0, x1), min(1.0, y1)
        return [(x0 + x1) / 2, (y0 + y1) / 2, x1 - x0, y1 - y0]

    def _sam_points_mode(self, on: bool) -> None:
        mask = self.masks_panel.current()
        if on and mask is not None and mask.start <= self.transport.shown_t <= mask.end:
            self.transport.pause()
            self.view.start_drawing("sampoints")
            self.statusBar().showMessage("Щелчок по объекту — «это он», Ctrl+щелчок — «это не он», по точке — убрать. "
                                         "Esc или щелчок мимо кадра — готово.")
        else:
            if on:
                self.toast("Поставьте курсор времени на маску — точки ставятся на кадре, с которого начнётся слежение.")
            if self.view.draw_tool == "sampoints":
                self.view.start_drawing(None)
            self.statusBar().clearMessage()
        self.masks_panel.show_points(self.view.draw_tool == "sampoints")

    def _sam_point(self, x: float, y: float, positive: bool) -> None:
        mask = self.masks_panel.current()
        t = self.transport.shown_t
        if mask is None or not (mask.start <= t <= mask.end):
            return
        self._push_undo()
        prompt = self._prompt_here(mask, t)
        if prompt is None:                       # первая точка на этом кадре: запоминаем и рамку, какой она была
            q = corners_of(mask.box_at(t))
            xs, ys = [p[0] for p in q], [p[1] for p in q]
            clamp = lambda v: round(min(1.0, max(0.0, v)), 4)      # noqa: E731 — рамка может вылезать за кадр
            prompt = {"t": t - mask.start, "box": [clamp(min(xs)), clamp(min(ys)), clamp(max(xs)), clamp(max(ys))],
                      "points": []}
            mask.prompt = prompt
        pts = prompt["points"]
        near = [p for p in pts if abs(p[0] - x) < 0.015 and abs(p[1] - y) < 0.015 * 16 / 9]
        if near:
            pts.remove(near[0])                  # щелчок по точке убирает её
        else:
            pts.append([round(x, 4), round(y, 4), 1 if positive else 0])
        self._project_changed()
        self._show_sam_prompt()
        self.masks_panel.show_points()

    def _sam_points_clear(self) -> None:
        mask = self.masks_panel.current()
        if mask is not None and getattr(mask, "prompt", None):
            self._push_undo()
            mask.prompt = None
            self._project_changed()
        self._show_sam_prompt()
        self.masks_panel.show_points()

    def _sam_points_check(self) -> None:
        """Найти форму по рамке и точкам только на этом кадре — видно сразу, до слежения по всему ролику."""
        mask = self.masks_panel.current()
        t = self.transport.shown_t
        prompt = self._prompt_here(mask, t) if mask is not None else None
        clip = self.project.top_clip_at(t)
        if prompt is None:
            self.toast("Точки стоят на другом кадре — перейдите на него или поставьте точки здесь.")
            return
        if clip is None or not os.path.exists(clip.path):
            self.toast("Под маской в этом месте нет видео.")
            return
        if self.view.draw_tool == "sampoints":
            self.view.start_drawing(None)
            self.masks_panel.show_points(False)
        from .sam_video import track_best
        src = clip.src_in + (t - clip.start)
        step = int(1000 / max(1.0, self.project.fps)) + 1
        box = self._prompt_box(prompt)

        def done(result: dict) -> None:
            found = self.project.find(mask.id)
            points = result.get("points") or []
            if not found or not points:
                self.toast("Нейросеть ничего не нашла по этим подсказкам — поставьте точку прямо на объект.")
                return
            _ms, shaped = min(points, key=lambda p: abs(p[0] - src))
            self._push_undo()
            rel = t - mask.start
            mask.keys = [k for k in mask.keys if abs(k["t"] - rel) > step // 2]
            mask.keys.append({"t": rel, "box": [float(v) for v in shaped]})
            mask.keys.sort(key=lambda k: k["t"])
            if len(mask.keys) == 1:
                mask.box = [float(v) for v in shaped]
            self._project_changed()
            self.masks_panel.reload()
            self.mask_layer.reveal(mask.id)          # найденный контур обводится, как будто его рисуют
            self.toast("Так обведётся на этом кадре. Если не то — добавьте точек и проверьте ещё раз, "
                       "если то — «Следить вперёд» или «назад».")

        self._with_models([SAM2V], lambda: self.tasks.run("Проверка формы на кадре", track_best, clip.path, src, src + step,
                                                          box, False, prompt["points"], on_done=done), "Проверить")

    def track_mask(self, backward: bool) -> None:
        """Слежение: ведём выбранную маску за объектом от текущего кадра до конца (или начала) маски."""
        mask = self.masks_panel.current()
        t = self.transport.shown_t if not self.transport.playing else self.transport.t
        self.transport.pause()
        clip = self.project.top_clip_at(t)
        if mask is None or not (mask.start <= t <= mask.end):
            return
        if clip is None or not os.path.exists(clip.path):
            self.toast("Под маской в этом месте нет видео.")
            return
        t_from, t_to = (max(mask.start, clip.start), t) if backward else (t, min(mask.end, clip.end))
        if t_to - t_from < 40:
            return
        to_src = clip.src_in - clip.start
        box = self.project.mask_box(mask, t)        # где маска на экране: у прикреплённой к трекеру — вместе с ним
        mode = self.settings.track_mode
        job = {"mask": mask.id, "from": t_from, "to": t_to, "offset": to_src, "box": box, "backward": backward}
        if mode == "shape":                     # SAM 2 в режиме видео: помнит объект и узнаёт его, даже если он мнётся
            from .sam_video import track_best
            prompt = self._prompt_here(mask, t)
            hints = None
            if prompt:                          # точки-подсказки на этом кадре: рамка — та, к которой их ставили
                box = self._prompt_box(prompt)
                hints = prompt["points"]
            elif getattr(mask, "prompt", None) and mask.prompt.get("points"):
                self.toast(f"Точки стоят на кадре {fmt_time(mask.start + mask.prompt['t'], millis=True)} — "
                           "слежу отсюда только по рамке. Чтобы они учлись, начните слежение с того кадра.")
            if self.view.draw_tool == "sampoints":
                self.view.start_drawing(None)
                self.masks_panel.show_points(False)

            def run() -> None:
                self._watch_track(mask.id, t, t_from if backward else t_to)
                self.tasks.run("Форма объекта", track_best, clip.path, t_from + to_src, t_to + to_src, box, backward, hints,
                               on_done=lambda result: self._tracked(job, result), background=True)

            def with_gpu() -> None:
                # видеокарта NVIDIA без torch с CUDA: один раз предлагаем скачать — слежение по форме в разы быстрее
                if torch_cuda.ready() or self.settings.shape_cuda_asked or not torch_cuda.possible():
                    run()
                    return
                self.settings.shape_cuda_asked = True
                self.settings.save()
                if self._ask("Слежение по форме можно считать на видеокарте NVIDIA — это в разы быстрее, чем процессором "
                             "(на процессоре — секунды на каждый кадр).\n\nДля этого нужно один раз скачать дополнение "
                             "(около 2 ГБ, на диске займёт около 4 ГБ). Оно же ускоряет автосубтитры. "
                             "Если связь оборвётся, загрузка продолжится с того же места.",
                             yes="Скачать", no="Считать процессором"):
                    def installed(problem: str) -> None:
                        if problem:
                            self.toast("Дополнение CUDA не скачалось — слежение посчитает процессор. " + humane.plain(problem))
                        self.models_box.refresh()
                    self.downloads.run("Дополнение CUDA", torch_cuda.install_safe, on_done=installed,
                                       then=("Запустить слежение", run))
                else:
                    run()
            self._with_models([SAM2V], with_gpu, "Запустить слежение")
            return
        def run_points() -> None:
            self._watch_track(mask.id, t, t_from if backward else t_to)
            self.tasks.run("Слежение за объектом", track, clip.path, t_from + to_src, t_to + to_src, box, backward, mode,
                           on_done=lambda result: self._tracked(job, result), background=True)
        if mode == "plane" or VIT.ready:
            run_points()
            return
        # нейросеть, которая подхватывает быстрый объект, когда точки потерялись, — 0,7 МБ, качается один раз и сама
        self.downloads.run("Нейросеть слежения", prepare, [VIT], on_done=lambda _ok: self.models_box.refresh(),
                           then=("Запустить слежение", run_points))

    def _show_done(self, title: str) -> None:
        """Долгая задача или загрузка закончилась: зелёная галочка внизу на пару секунд."""
        self.status_done.setText(f"✓ {title} — готово")
        self.status_done.show()
        fade_in(self.status_done, 200)
        self._done_timer.start(3000)

    def _watch_track(self, mask_id: str, start: int, end: int) -> None:
        """Пока идёт слежение, на клипе маски по ходу встают ромбики — видно, докуда дошло."""
        self._track_watch = (mask_id, start, end)
        self._track_started = False
        self.project.frozen = frozenset({mask_id})      # пока идёт слежение, эту маску руками не двигаем
        self.timeline.set_progress(mask_id, start, end, 0.0)

    def _track_progress(self, percent: int) -> None:
        watch = getattr(self, "_track_watch", None)
        if watch:
            self.timeline.set_progress(watch[0], watch[1], watch[2], percent / 100.0)

    def _track_stop(self, busy: bool) -> None:
        if not busy and getattr(self, "_track_watch", None):
            self._track_watch = None
            self._track_started = False
            self.project.frozen = frozenset()
            self.timeline.set_progress(None)

    def _tracked(self, job: dict, result: dict) -> None:
        found = self.project.find(job["mask"])
        shaped = result.get("method") == "форма"
        start_box = job["box"]
        outlined = not shaped and len(start_box) > 12
        if outlined:
            # маска-контур от нейросети, а следили «Объектом» или «Плоскостью»: контур едет вместе с рамкой.
            # Ключ — на каждом кадре: между ключами с контуром маска не плавно едет, а берёт ближайший
            points = [(ms, project_mod.move_outline(start_box, corners_of(box))) for ms, box in result["points"]]
        else:
            points = result["points"] if shaped else simplify(result["points"])  # форма меняется на каждом кадре
        if not found or len(result["points"]) < 2:
            self.toast("Нейросеть не нашла объект в рамке. Обведите его рамкой поплотнее." if shaped else
                       "Не получилось зацепиться за объект: под маской слишком однородная "
                       "картинка. Попробуйте обвести участок с заметными деталями.")
            return
        mask = found[1]
        self._push_undo()
        first = result["points"][0][0] - job["offset"] - mask.start
        last = result["points"][-1][0] - job["offset"] - mask.start
        if not mask.keys:                       # маска стояла на месте: вне отрезка слежения она там и останется
            still = list(mask.box)
            if not job["backward"] and first > 40:
                mask.keys.append({"t": 0, "box": still})
        mask.keys = [k for k in mask.keys if not (first - 20 <= k["t"] <= last + 20)]
        for ms, box in points:
            t_key = int(ms - job["offset"] - mask.start)
            if mask.attach:                     # маска едет за трекером: в ключ идёт место относительно него
                box = self.project.mask_box(mask, mask.start + t_key, inverse=True, box=box)
            mask.keys.append({"t": t_key, "box": [round(float(v), 5) for v in box]})
        mask.keys.sort(key=lambda k: k["t"])
        self._project_changed()
        self.timeline.select(mask.id, notify=False)
        note = f"Слежение готово ({result.get('method', 'объект')}), ключей: {len(points)}."
        if result.get("gaps"):
            note += f" Кадров, где объект не нашёлся: {result['gaps']} — там маска идёт между соседними ключами."
        if shaped:
            note += f" Считалось на: {result.get('device', '')}."
        if result["lost"] is not None:
            at = result["lost"] - job["offset"]
            self.transport.seek(at, sound=False)
            self.toast(f"Объект потерян на {fmt_time(at, millis=True)} — курсор стоит на этом месте.\n\n"
                                    "Поправьте маску мышью и нажмите слежение ещё раз, оно продолжит отсюда.")
        self.statusBar().showMessage(note, 6000)

    def _mask_drag(self, mask_id: str, box: list) -> None:
        found = self.project.find(mask_id)
        if found:
            mask, t = found[1], self.transport.shown_t
            old = self.project.mask_box(mask, t)
            if getattr(self, "_grp", None) is None or self._grp["primary"] is not mask:
                self._grp_begin(mask, list(old))
            guides = []
            if self._view_snap() and abs(box[2] - old[2]) < 1e-6 and abs(box[3] - old[3]) < 1e-6:    # перенос, а не размер
                if abs(box[0] - 0.5) < 0.012:
                    box = [0.5] + list(box[1:])
                    guides.append(("v", self.project.width / 2))
                if abs(box[1] - 0.5) < 0.02:
                    box = [box[0], 0.5] + list(box[2:])
                    guides.append(("h", self.project.height / 2))
            self.view.set_guides(guides)
            if mask.attach:                     # маска едет за трекером: возвращаем рамку в её собственные координаты
                box = self.project.mask_box(mask, t, inverse=True, box=box)
            if self._recording and not mask.keys:   # запись ключей: первая правка превращает положение в ключ
                mask.add_key(t)
            mask.set_box(t, box)
            self._grp_follow_mask(self.project.mask_box(mask, t))
            self._update_masks()

    def _grp_follow_mask(self, now: list) -> None:
        """Выделено несколько: то, что сделали с этой маской на видео, — и с остальными выделенными."""
        grp = getattr(self, "_grp", None)
        drag = self.mask_layer._drag
        if not grp or not grp["others"] or not drag:
            return
        start, mode = grp["start"], drag.get("mode", "move")
        W, H = self.project.width, self.project.height
        if mode == "move":
            self._grp_apply(("move", (now[0] - start[0]) * W, (now[1] - start[1]) * H))
        elif mode in ("tl", "tr", "bl", "br", "e0", "e1", "e2", "e3"):
            self._grp_apply(("scale", now[2] / max(1e-6, start[2]), now[3] / max(1e-6, start[3])))
        elif mode == "rot":
            a, b = [(x * W, y * H) for x, y in corners_of(start)][:2]
            c, d = [(x * W, y * H) for x, y in corners_of(now)][:2]
            turn = math.degrees(math.atan2(d[1] - c[1], d[0] - c[0]) - math.atan2(b[1] - a[1], b[0] - a[0]))
            self._grp_apply(("rot", (turn + 180) % 360 - 180))

    def _mesh_struct(self, target, fn) -> bool:
        """Поменять устройство сетки деформации (новые линии или удаление линии) — у текста, картинки, водяного
        знака или маски. У текста с ключами — во всех ключах сразу: у всех ключей сетка должна быть одна и та же,
        иначе изгиб не перетекал бы от ключа к ключу. Форма при разрезе не меняется. False — не вышло."""
        from . import meshwarp
        if isinstance(target, Mask):
            new = fn(target.mesh)
            if new is None:
                return self._mesh_refused()
            self._push_undo()
            target.mesh = new
            self._project_changed()
            self.mask_layer.update()
            return True
        item = target
        if item is self.wm_item:
            style = self.project.watermark["style"]
            keys = []
        else:
            sub = item.sub
            if sub is None:
                return False
            new = fn(self.project.style_for(sub).get("mesh"))
            if new is None:
                return self._mesh_refused()
            self._push_undo()
            if sub.style is None:
                sub.style = dict(self.project.style)
            style, keys = sub.style, sub.keys
        new = fn(style.get("mesh"))
        if new is None:
            return self._mesh_refused()
        if item is self.wm_item:
            self._push_undo()
        style["mesh"] = new
        for key in keys:
            if key.get("mesh") is not None:
                moved = fn(key["mesh"])
                key["mesh"] = moved if moved is not None else meshwarp.with_offsets(new, meshwarp.parse(new)[2] * 0)
        self._project_changed()
        if item is self.wm_item:
            self.wm_item.set_text(self.wm_item.text, self.project.watermark_style(self.transport.shown_t))
        else:
            self._show_sub_at(self.transport.shown_t)
        item.update()
        return True

    def _mesh_refused(self) -> bool:
        self.statusBar().showMessage("Здесь линию сетки не добавить: слишком близко к другой линии или их уже много "
                                     "(не больше 8 кусков по каждой стороне).", 5000)
        return False

    def _mesh_pin_menu(self, scene_pos) -> bool:
        """Правый щелчок по точке открытой сетки деформации: точку на добавленной линии — убрать вместе с линией."""
        from . import meshwarp
        for item in self.sub_items + [self.wm_item]:
            pin = item.mesh_pin_at(scene_pos) if item.isVisible() else None
            if pin is None:
                continue
            mesh = item._style().get("mesh")
            row, col = divmod(pin, meshwarp.dims(mesh)[1])
            if not meshwarp.removable(mesh, row, col):
                self.statusBar().showMessage("Эту точку не убрать: убираются только точки на добавленных линиях "
                                             "(Alt+щелчок по сетке добавляет линии).", 5000)
                return True
            self._mesh_struct(item, lambda m, r=row, c=col: meshwarp.remove(m, r, c))
            return True
        hit = self.mask_layer.mesh_pin_at(scene_pos)
        if hit is not None:
            mask, pin = hit
            row, col = divmod(pin, meshwarp.dims(mask.mesh)[1])
            if not meshwarp.removable(mask.mesh, row, col):
                self.statusBar().showMessage("Эту точку не убрать: убираются только точки на добавленных линиях "
                                             "(Alt+щелчок по сетке добавляет линии).", 5000)
                return True
            self._mesh_struct(mask, lambda m, r=row, c=col: meshwarp.remove(m, r, c))
            return True
        return False

    def _mask_mesh(self, mask_id: str, mesh: list) -> None:
        """Точку сетки деформации маски тянут мышью (ограничения уже наложены — см. masks.limit_mesh)."""
        found = self.project.find(mask_id)
        if found and isinstance(found[1], Mask):
            found[1].mesh = mesh if any(mesh) else None
            self._update_masks()
            self.mask_layer.update()

    def _mask_mesh_toggle(self, mask: Mask, on: bool) -> None:
        self.mask_layer.set_mesh_edit(mask.id if on else None)
        if on:
            self.statusBar().showMessage("Тяните точки сетки — маска гнётся. Alt+щелчок по сетке — новые линии точек, "
                                         "правый щелчок по добавленной точке — убрать её линию. Enter или Esc — готово.", 8000)

    def _mask_mesh_clear(self, mask: Mask) -> None:
        if not mask.mesh:
            return
        self._push_undo()
        mask.mesh = None
        self._project_changed()

    def _minimap_thumb(self, frame=None) -> None:
        """Уменьшенный кадр для карты в углу окна просмотра."""
        frame = frame if frame is not None else self._video_frame
        if frame is None or not frame.isValid():
            return
        image = frame_image(frame)
        if image.isNull():
            return
        width = self.view.minimap.width() * 2     # вдвое крупнее карты — на экранах с увеличением тоже чётко
        self.view.minimap.set_frame(image.scaledToWidth(max(40, width), Qt.TransformationMode.SmoothTransformation))

    def _on_video_frame(self, frame) -> None:
        # На паузе плеер часто присылает тот же самый кадр ещё раз (после любой правки). Узнаём его по времени
        # и не переводим в картинку заново — на 4K это самая дорогая часть обновления размытия.
        stamp = (frame.startTime(), frame.width(), frame.height()) if frame.isValid() else None
        same = stamp is not None and stamp[0] >= 0 and stamp == getattr(self, "_frame_stamp", None) and not self.transport.playing
        self._video_frame = frame
        self._frame_stamp = stamp
        if self.transport.playing:
            self.lag.frame()                     # журнал лагов считает, как ровно идут кадры
        if not same:
            self._frame_rgb = None
            self._frame_serial = getattr(self, "_frame_serial", 0) + 1
            if self.view.minimap.isVisible():    # карта кадра при приближении: на ней сам кадр, не чаще 5 раз в секунду
                now = time.monotonic()
                if not self.transport.playing or now - getattr(self, "_thumb_at", 0.0) > 0.2:
                    self._thumb_at = now
                    self._minimap_thumb(frame)
        if self.mask_layer.active or self.project.masks:
            if self.transport.playing:
                self._masks_while_playing()
            else:
                self._update_masks()

    def _mask_time(self) -> int:
        """Момент, для которого ставить маски в окне просмотра: время кадра, который сейчас виден на экране.

        Часы таймлайна и картинка расходятся: при проигрывании и быстрой перемотке плеер показывает кадр с опозданием.
        Маска по часам уезжала бы вперёд — размытие «не успевало» за предметом. Поэтому, если видимый кадр отстал
        больше чем на кадр, маски ставятся по нему, а не по часам."""
        t = self.transport.shown_t
        frame, clip = getattr(self, "_video_frame", None), getattr(self.transport, "_clip", None)
        if frame is None or clip is None or not frame.isValid():
            return t
        stamp = frame.startTime()                    # микросекунды от начала файла; −1 — время неизвестно
        if stamp < 0:
            return t
        at = clip.start + (stamp / 1000.0 - clip.src_in)
        step = 1000.0 / max(1.0, float(self.project.fps or 30.0))
        if abs(at - t) < step * 1.05 or abs(at - t) > 5000 or not (clip.start - step <= at <= clip.end + step):
            return t                                 # тот же кадр (или время явно не от этого места) — по часам
        from .project import FrameGrid
        return FrameGrid(self.project.fps).time(int(round(at / step)))

    def _masks_while_playing(self) -> None:
        """Во время проигрывания кадр уходит помощнику в отдельном потоке (mask_preview): перевод кадра в картинку
        и размытие идут там, окно программы не ждёт. Пока помощник занят, кадры не копятся — берётся свежий."""
        t = self._mask_time()
        active = [(m, self.project.mask_box(m, t)) for m in self.project.masks_at(t, trackers=True)]
        if not active and not self.mask_layer.active:
            return
        on_video = self.project.top_clip_at(t) is not None
        covers = [(m, box) for m, box in active if m.fill != "tracker"]
        frame = self._video_frame if on_video else None
        self._masks_state = None                    # после остановки слой обновится заново, уже на полном кадре
        self.mask_preview.request(frame, active, covers)

    def _mask_preview_ready(self, serial: int, active: list, result: tuple) -> None:
        if not self.transport.playing or serial < getattr(self, "_mask_shown", 0):
            return                                  # уже остановились (там слой обновился сам) или ответ устарел
        self._mask_shown = serial
        has_frame, patches = result
        covers = [(m, box) for m, box in active if m.fill != "tracker"]
        # пока помощник считал размытие, видео ушло вперёд: рамки и заплатки ставим туда, где маска на кадре,
        # который виден сейчас (само размытое пятно то же — оно и так размыто, а место должно быть точным)
        now = self._mask_time()
        placed = {m.id: self.project.mask_box(m, now) for m, _b in active if m.start <= now <= m.end}
        if has_frame and len(patches) == len(covers):
            moved = []
            for (image, spot), (mask, was) in zip(patches, covers):     # заплатка едет на столько же, на сколько маска
                to = placed.get(mask.id, was)
                moved.append((image, [spot[0] + to[0] - was[0], spot[1] + to[1] - was[1], *spot[2:]]))
            patches = moved
        active = [(m, placed.get(m.id, box)) for m, box in active]
        covers = [(m, box) for m, box in active if m.fill != "tracker"]
        if has_frame and len(patches) == len(covers):
            t = now
            for i, (mask, box) in enumerate(covers):
                done = self._smart_done.get(mask.id) if mask.fill == "smart" else None
                if done and done[0] == preview_key(mask, box, t):
                    patches[i] = (done[1], done[2])
        selected = self.timeline.selected if isinstance((self.project.find(self.timeline.selected) or (0, None))[1], Mask) else None
        self._set_mask_state(active, patches, selected)

    # ---------- порядок слоёв в окне просмотра ----------
    def _layer_z(self, ti: int) -> float:
        """Высота слоя для объектов дорожки ti: верхняя дорожка — выше всех."""
        return 100.0 + (len(self.project.tracks) - ti)

    def _cut_path(self, ti: int, t: int):
        """Область, где объекты дорожки ti не видны: над ними стоят трекеры (надпись «уходит за предмет»)."""
        cutters = self.project.cutters_over(ti, t)
        if not cutters:
            return None
        from .masks import poly_of, shape_path, warp_of
        w, h = float(self.project.width), float(self.project.height)
        path = QPainterPath()
        path.setFillRule(Qt.FillRule.WindingFill)
        for mask in cutters:
            box = self.project.mask_box(mask, t)
            rect = QRectF((box[0] - box[2] / 2) * w, (box[1] - box[3] / 2) * h, box[2] * w, box[3] * h)
            path.addPath(shape_path(mask, rect, warp_of(box), poly_of(box)))
        return path

    def _set_mask_state(self, active: list, patches: list, selected) -> None:
        """Маски в окне просмотра. Заливка цветом, поднятая над надписями, уходит на свой слой — выше текста."""
        covers = [(m, box) for m, box in active if m.fill != "tracker"]
        lifted = self.project.masks_over(self._mask_time()) if len(patches) == len(covers) else set()
        pool = self.__dict__.setdefault("_over_patches", [])
        used = 0
        if lifted:
            below = []
            for (mask, _box), patch in zip(covers, patches):
                if mask.id not in lifted:
                    below.append(patch)
                    continue
                if used == len(pool):
                    item = OverPatch(self.project)
                    self.view.scene().addItem(item)
                    pool.append(item)
                found = self.project.find(mask.id)
                pool[used].setZValue(self._layer_z(found[0]) if found else 50)
                # маска, трекер, размытие выше по дорожкам закрывают эту заливку так же, как закрывают надписи
                pool[used].cut = self._cut_path(found[0], self._mask_time()) if found else None
                pool[used].set_patch(*patch)
                pool[used].setVisible(True)
                used += 1
            patches = below
        for item in pool[used:]:
            if item.isVisible():
                item.setVisible(False)
        self.mask_layer.set_state(active, patches, selected)

    def _frame_pixels(self):
        """Текущий кадр как массив RGB уменьшенного размера (для размытия в окне просмотра)."""
        if self._frame_rgb is None and self._video_frame is not None and self._video_frame.isValid():
            image = frame_image(self._video_frame)
            if not image.isNull():
                limit = 960
                if image.width() > limit:
                    image = image.scaledToWidth(limit, Qt.TransformationMode.FastTransformation)
                image = image.convertToFormat(QImage.Format.Format_RGB888)
                data = np.frombuffer(image.constBits(), dtype=np.uint8).reshape(image.height(), image.bytesPerLine())
                # обязательно копия: память картинки освобождается сразу после выхода отсюда
                self._frame_rgb = data[:, : image.width() * 3].reshape(image.height(), image.width(), 3).copy()
        return self._frame_rgb

    def _refresh_cuts(self, t: int) -> None:
        """Какие части надписей и картинок спрятаны масками и трекерами, стоящими над ними. Пересчитывается при
        каждом обновлении масок — и когда идёт время, и когда маску двигают или меняют мышью: надпись прячется
        сразу, а не после следующего сдвига курсора времени."""
        for item in self.sub_items:
            sub = item.sub
            found = self.project.find(sub.id) if sub is not None else None
            cut = self._cut_path(found[0], t) if found else None
            old = getattr(item, "cut", None)
            if cut is None and old is None:
                continue
            if cut is None or old is None or cut != old:
                item.cut = cut
                item.update()
        # рисунки: у каждого — свои закрывающие маски (по его дорожке)
        cuts = {}
        for drawing in self.draw_layer.active:
            found = self.project.find(drawing.id)
            cut = self._cut_path(found[0], t) if found else None
            if cut is not None:
                cuts[drawing.id] = cut
        if cuts or self.draw_layer.cuts:
            if set(cuts) != set(self.draw_layer.cuts) or any(cuts[k] != self.draw_layer.cuts.get(k) for k in cuts):
                self.draw_layer.cuts = cuts
                self.draw_layer.update()

    def _update_masks(self) -> None:
        t = self._mask_time()
        self._refresh_cuts(t)
        active = [(m, self.project.mask_box(m, t)) for m in self.project.masks_at(t, trackers=True)]
        if not active and not self.mask_layer.active:
            return
        on_video = self.project.top_clip_at(t) is not None
        selected = self.timeline.selected if isinstance((self.project.find(self.timeline.selected) or (0, None))[1], Mask) else None
        # Одна правка вызывает это обновление несколько раз подряд. Если ни кадр, ни маски не изменились,
        # размытие заново не считаем — иначе ползунки заметно отстают от мыши.
        state = (getattr(self, "_frame_serial", 0), on_video, selected, self.mask_layer.active, self.transport.playing,
                 tuple(sorted(self.project.masks_over(t))),            # какие маски подняты над надписями
                 tuple((m.id, tuple(box), m.fill, m.strength, m.feather, m.color, m.shape, str(m.points), str(m.mesh), str(m.paint), m.hides,
                        self._smart_done.get(m.id, (None,))[0] if m.fill == "smart" else None) for m, box in active))
        if state == getattr(self, "_masks_state", None):
            return
        self._masks_state = state
        covers = [(m, box) for m, box in active if m.fill != "tracker"]      # трекер ничего не закрывает
        frame = self._frame_pixels() if on_video and any(m.fill != "color" for m, _b in covers) else None
        patches = preview_patches(frame, covers)
        if frame is not None and len(patches) == len(covers):
            waiting = False
            for i, (mask, box) in enumerate(covers):
                if mask.fill == "smart":
                    done = self._smart_done.get(mask.id)
                    if done and done[0] == preview_key(mask, box, t):
                        patches[i] = (done[1], done[2])
                    else:
                        waiting = True
            if waiting and not self.transport.playing and LAMA.ready:
                self._smart_timer.start()         # считаем, когда кадр «устоится»: не на каждое движение мыши
        self._set_mask_state(active, patches, selected)
        self._quiet_others()                      # маска сдвинулась — место, где мышь достаётся ей, тоже

    def _check_smart_model(self) -> None:
        """Первая маска с умной заливкой: предлагаем скачать нейросеть."""
        if not any(m.fill == "smart" for m in self.project.masks):
            return
        if not LAMA.ready:
            if not self._lama_asked:
                self._lama_asked = True
                self._with_models([LAMA], lambda: self._with_gpu(self._update_masks, None), None)
        elif not self._gpu_asked:
            self._with_gpu(self._update_masks, None)

    def _with_gpu(self, then, label: str | None = "Продолжить") -> None:
        """Один раз предлагает скачать дополнение, с которым умная заливка считается на видеокарте."""
        kind = gpu_runtime.offer()
        if not kind or self._gpu_asked:
            then()
            return
        self._gpu_asked = True
        size = fmt_size(gpu_runtime.CUDA_SIZE if kind == "cuda" else gpu_runtime.SIZE)
        text = ("Умную заливку можно считать на видеокарте NVIDIA через CUDA — обычно это в разы быстрее.\n\n"
                if kind == "cuda" else
                "Умную заливку можно считать на видеокарте. Насколько это быстрее, "
                "зависит от видеокарты: программа сама замерит и будет считать там, где быстрее.\n\n")
        if self._ask(text + f"Скачать для этого дополнение ({size})? Нужно один раз.", yes="Скачать"):
            self.downloads.run("Ускорение видеокартой", gpu_runtime.install_and_check, on_done=self._gpu_checked,
                               then=(label, then))
        else:
            then()

    def speed_up_with_gpu(self) -> None:
        """Кнопка «Ускорить видеокартой»: скачать дополнение и проверить, что умная заливка пошла на видеокарту."""
        self._gpu_asked = True
        # проверка идёт делом — нейросетью умной заливки, поэтому сначала нужна она сама
        self._with_models([LAMA], lambda: self.downloads.run("Ускорение видеокартой", gpu_runtime.install_and_check,
                                                             on_done=self._gpu_checked), None)

    def _gpu_checked(self, problem: str) -> None:
        self.smart.retry_device = True           # предпросмотр тоже переходит на видеокарту
        self.masks_panel.reload()
        self.bg.poke(300)                        # фоновый рендер теперь может считать умную заливку заранее
        if not problem:
            self.toast("Готово: умная заливка теперь считается видеокартой.")
            return
        if problem == gpu_runtime.NO_MODEL:
            self.toast("Дополнение для видеокарты скачано. Сработает ли оно, программа проверит сама, "
                       "когда в первый раз понадобится умная заливка.")
            return
        self._log_gpu_problem(problem)
        if problem.startswith("CUDA не завелась, считает DirectML"):
            QMessageBox.information(self, APP_NAME, "Дополнение CUDA на этом компьютере не завелось — я его удалил, чтобы "
                                    "не занимало место. Умная заливка по-прежнему считается видеокартой через DirectML.\n\n"
                                    "Подробности — в файле lassubbik-gpu.log в папке программы.")
            return
        humane.message_box(self, APP_NAME, "Дополнение скачано, но видеокарта умную заливку не посчитала — "
                           "она будет считаться процессором, как раньше.", problem)

    def _log_gpu_problem(self, problem: str) -> None:
        try:
            with open(gpu_runtime.LOG, "a", encoding="utf-8") as f:
                f.write(f"\n{time.strftime('%Y-%m-%d %H:%M:%S')} проверка по кнопке «Ускорить видеокартой»: {problem}\n")
        except OSError:
            pass

    def _smart_request(self) -> None:
        t = self.transport.shown_t
        frame = self._frame_pixels()
        if frame is None or self.transport.playing or self.project.top_clip_at(t) is None:
            return
        items = [(m, b, preview_key(m, b, t)) for m in self.project.masks_at(t) if m.fill == "smart"
                 for b in [self.project.mask_box(m, t)]]
        items = [(copy.deepcopy(m), box, key) for m, box, key in items]
        keys = [key for _m, _b, key in items]
        if keys != self._smart_asked and any(self._smart_done.get(m.id, (None,))[0] != key for m, _b, key in items):
            self._smart_asked = keys              # один и тот же кадр дважды не просим
            self.statusBar().showMessage("Умная заливка: считаю этот кадр…")
            self.smart.request(frame.copy(), items)

    def _smart_ready(self, results: list) -> None:
        for mask_id, key, image, box in results:
            self._smart_done[mask_id] = (key, image, box)
        self.statusBar().clearMessage()
        self._update_masks()

    def _wm_drag(self, values: dict) -> None:
        if self.project.watermark["corners"]:           # в режиме «по углам» место выбирает программа
            values = {k: v for k, v in values.items() if k == "size"}
        wm = self.project.watermark
        wm["style"].update(values)         # знак за трекером: значения уже пересчитаны в его собственные (это делает сам слой)
        self.wm_item.set_text(self.wm_item.text, self.project.watermark_style(self.transport.shown_t))

    def capture_cover(self) -> None:
        """Берёт кадр, на котором стоит курсор воспроизведения, и делает его обложкой — таким, каким он будет
        в готовом видео: с субтитрами, масками, рисунками и картинками (тот же код, что у «Сохранить кадр»)."""
        t = self.transport.shown_t
        if self.project.top_clip_at(t) is None:
            self.toast("В этом месте таймлайна нет видео. Поставьте курсор на нужный кадр.")
            return
        if self.tasks.busy:
            self.toast(f"Идёт «{self.tasks.title}». Кадр можно взять, когда она закончится.")
            return
        self.transport.pause()
        folder = os.path.join(APP_DIR, "cache", "covers")
        os.makedirs(folder, exist_ok=True)
        path = os.path.join(folder, f"cover_{Clip('', 0, 0, 1, 1).id}.png")

        def done(out: str) -> None:
            self.extras.set_cover(out)
            self.statusBar().showMessage("Кадр с надписями взят как обложка", 4000)

        self._render_still(t, path, "Обложка из кадра", done)

    def cover_gpt(self) -> None:
        """Обложка через ChatGPT: чистый кадр (без субтитров и водяного знака) и промт — в буфер, дальше окно-подсказка."""
        t = self.transport.shown_t
        if self.project.top_clip_at(t) is None:
            self.toast("В этом месте таймлайна нет видео. Поставьте курсор на нужный кадр.")
            return
        if self.tasks.busy:
            self.toast(f"Идёт «{self.tasks.title}». Кадр можно взять, когда она закончится.")
            return
        self.transport.pause()
        from .cover_gpt import CoverGptDialog, cover_prompt
        folder = os.path.join(APP_DIR, "cache", "covers")
        os.makedirs(folder, exist_ok=True)
        path = os.path.join(folder, "gpt_frame.png")
        data = self.project.to_dict()
        for track in data["tracks"]:
            if track["kind"] == "subs":
                track["clips"] = []              # субтитры ChatGPT не нужны — он рисует картинку
        data["watermark"] = dict(data["watermark"], on=False)
        data["cover"] = {"on": False, "path": ""}
        w, h = output_size(self.project, 0)

        def done(out: str) -> None:
            dialog = CoverGptDialog(self, out, cover_prompt(self.settings.prompt_cover, w, h), folder,
                                    self.extras.set_cover)
            if dialog.exec():
                self.statusBar().showMessage("Картинка из ChatGPT поставлена обложкой", 4000)

        self._render_still(t, path, "Кадр для ChatGPT", done, data)

    def _render_still(self, t: int, path: str, title: str, on_done, data: dict | None = None) -> None:
        """Один кадр в PNG — так, как он будет в готовом видео (нужен FFmpeg; умной заливке — нейросеть).
        data — свой вариант проекта (например, без субтитров); по умолчанию — проект как есть."""
        data = data if data is not None else self.project.to_dict()
        fps = self.project.fps or 30.0
        width, height = output_size(self.project, 0)

        def run() -> None:
            from .still import save_frame
            self.tasks.run(title, save_frame, find_ffmpeg(), data, t, width, height, fps, path, on_done=on_done)

        def start() -> None:
            smart = any(m.fill == "smart" and m.start <= t < m.end for m in self.project.masks)
            if smart:                            # умную заливку в кадре дорисовывает нейросеть — как при рендере
                self._with_models([LAMA], run, title)
            else:
                run()

        if find_ffmpeg() is None:
            if self._ask(f"Чтобы взять кадр таким, каким он будет в готовом видео, нужен FFmpeg "
                         f"({fmt_size(FFMPEG_SIZE)}). Скачать его один раз?", yes="Скачать"):
                self.downloads.run("FFmpeg", download_ffmpeg, then=(title, start))
            return
        start()

    # ---------- перенос, размер и поворот субтитра прямо на видео ----------
    def _sub_drag_start(self, item: SubtitleItem) -> None:
        self.transport.pause()
        self.bg.stop()                           # пока тянут мышью — фоновый рендер не отнимает процессор
        self._push_undo()
        if item.sub:
            keep = item.sub.id in self.timeline.multi and len(self.timeline.multi) > 1
            self.timeline.select(item.sub.id, keep_multi=keep)

    def _sub_drag(self, item: SubtitleItem, values: dict) -> None:
        sub = item.sub
        if "offset_x" in values and "margin" in values:          # перенос: показываем центр кадра и цепляемся за него
            values = self._snap_text(item, dict(values))
        grp = getattr(self, "_grp", None)
        if sub is not None and (grp is None or grp["primary"] is not sub):
            st = self.project.style_at(sub, self.transport.shown_t)
            self._grp_begin(sub, {"offset_x": float(st.get("offset_x", 0)), "margin": float(st.get("margin", 0)),
                                  "size": float(st.get("size", 56)), "rotation": float(st.get("rotation", 0))})
        self._sub_set(item, values)
        grp = getattr(self, "_grp", None)
        if grp and grp["others"]:                # выделено несколько: остальным — то же самое
            start, unit = grp["start"], self.project.height / 1080.0
            if "offset_x" in values and "margin" in values:
                self._grp_apply(("move", (values["offset_x"] - start["offset_x"]) * unit,
                                 -(values["margin"] - start["margin"]) * unit))
            elif "size" in values and start["size"]:
                k = float(values["size"]) / start["size"]
                self._grp_apply(("scale", k, k))
            elif "rotation" in values:
                self._grp_apply(("rot", float(values["rotation"]) - start["rotation"]))

    def _sub_set(self, item: SubtitleItem, values: dict) -> None:
        """Записать правку текста или картинки, сделанную мышью на видео (с ключами, если они есть)."""
        sub = item.sub
        t = self.transport.shown_t
        if sub is not None and (sub.keys or self._recording):   # ключевые кадры (или запись): ставим ключ на этом кадре
            rest = sub.base_part(t, values)             # оформление без записи и не на ключе — всей надписи, не в ключи
            keyed = {name: v for name, v in values.items() if name not in rest}
            if keyed:
                sub.set_key(t, self.project.style_for(sub), keyed)
            item.key_values = self._sub_values(sub, t)
            item.update()
            if not rest:
                return
            values = rest
        if sub is not None and sub.style is None:
            sub = self._split_twin(sub)
        if sub is not None and sub.style is None and ("warp" in values or "mesh" in values):     # перспектива и деформация — у одного текста, а не у всех
            sub.style = dict(self.project.style)
        target = sub.style if sub is not None and sub.style is not None else self.project.style
        target.update(values)
        if sub is not None and sub.attach:
            item.key_values = self._sub_values(sub, t)
        for it in self.sub_items:
            it.update()

    def _sub_values(self, sub: Sub, t: int) -> dict | None:
        """Что добавить к стилю текста в момент t: ключевые кадры и движение трекера, к которому он прицеплен."""
        values = sub.values_at(t)
        if sub.attach:
            post = self.project.style_at(sub, t).get("_post")
            if post:
                values = {**values, "_post": post}
        return values or None

    def _record_changed(self, on: bool) -> None:
        from . import project as project_module
        project_module.set_recording(on)
        self.statusBar().showMessage("Запись ключей включена: правка на любом кадре ставит ключ." if on
                                     else "Запись ключей выключена: правка на кадре без ключа сдвигает всё движение.", 5000)

    @property
    def _recording(self) -> bool:
        return self.act_record.isChecked()

    def _split_twin(self, sub: Sub) -> Sub:
        """Два текста с общим оформлением стоят в кадре точь-в-точь друг на друге, и двигать их можно только вместе.

        Поэтому тот, который тянут мышью (если на таймлайне выбран один из них — именно выбранный),
        получает свой стиль и дальше двигается один."""
        t = self.transport.shown_t
        twins = [s for s in self.project.subs_at(t) if s.style is None and not s.keys and not self.project.is_locked(s.id)]
        if len(twins) < 2 or sub not in twins:
            return sub
        chosen = next((s for s in twins if s.id == self.timeline.selected), sub)
        chosen.style = dict(self.project.style)
        self.timeline.select(chosen.id)
        self._show_sub_at(t)
        self.toast("Тексты стояли друг на друге. Этому включён «Свой стиль» — теперь он двигается отдельно.")
        return chosen

    def _view_snap(self) -> bool:
        """Прилипать ли к середине кадра, пока текст, картинку или маску тянут по видео. Как в Photoshop: зажатый
        во время переноса Ctrl на это время выключает магнит, а если магнит выключен кнопкой — включает."""
        held = bool(QApplication.keyboardModifiers() & Qt.KeyboardModifier.ControlModifier)
        return self.timeline.snap_on != held

    def _snap_text(self, item: SubtitleItem, values: dict) -> dict:
        """Текст тянут мышью: рядом с серединой кадра он встаёт ровно по центру, и там появляется линия."""
        p = self.project
        unit = p.height / 1080.0
        guides = []
        catch = 14 if self._view_snap() else 0               # выключенный магнит отключает и это прилипание
        if abs(values["offset_x"]) <= catch:
            values["offset_x"] = 0
            guides.append(("v", p.width / 2))
        height = item.text_rect.height() / unit if not item.text_rect.isEmpty() else 0
        middle = int(round((1080 - height) / 2))             # отступ снизу, при котором текст стоит по центру по высоте
        if height and abs(values["margin"] - middle) <= catch:
            values["margin"] = middle
            guides.append(("h", p.height / 2))
        self.view.set_guides(guides)
        return values

    # ---------- несколько выделенных объектов на видео ----------
    def _grp_begin(self, primary, start) -> None:
        """Начало правки на видео, когда выделено несколько объектов: запоминаем, где стоят остальные."""
        t = self.transport.shown_t
        others = []
        for obj in self._selected_objects():
            if obj is primary or not (obj.start <= t < obj.end) or self.project.is_locked(obj.id):
                continue
            if isinstance(obj, Mask):
                others.append(("mask", obj, list(self.project.mask_box(obj, t))))
            elif isinstance(obj, Sub):
                item = next((it for it in self.sub_items if it.sub is obj and it.text), None)
                if item is not None:
                    st = self.project.style_at(obj, t)
                    others.append(("sub", obj, {"item": item, "offset_x": float(st.get("offset_x", 0)),
                                                "margin": float(st.get("margin", 0)), "size": float(st.get("size", 56)),
                                                "rotation": float(st.get("rotation", 0))}))
        self._grp = {"primary": primary, "start": start, "others": others}

    def _grp_apply(self, op: tuple) -> None:
        """Сделать с остальными выделенными то же, что с тем, который тянут: ("move", dx, dy) — сдвиг в точках
        кадра; ("scale", kx, ky) — размер, каждый от своей середины; ("rot", градусы) — поворот вокруг своей середины."""
        grp = getattr(self, "_grp", None)
        if not grp or not grp["others"]:
            return
        W, H = self.project.width, self.project.height
        unit = H / 1080.0
        for kind, obj, start in grp["others"]:
            if kind == "mask":
                box = list(start)
                if op[0] == "move":
                    box[0], box[1] = start[0] + op[1] / W, start[1] + op[2] / H
                elif op[0] == "scale":
                    box[2], box[3] = max(1e-3, start[2] * op[1]), max(1e-3, start[3] * op[2])
                elif op[0] == "rot":
                    pts = [(x * W, y * H) for x, y in corners_of(start)]
                    cx, cy = sum(p[0] for p in pts) / 4, sum(p[1] for p in pts) / 4
                    a = math.radians(op[1])
                    ca, sa = math.cos(a), math.sin(a)
                    turned = [((cx + (x - cx) * ca - (y - cy) * sa) / W, (cy + (x - cx) * sa + (y - cy) * ca) / H)
                              for x, y in pts]
                    box = project_mod.move_outline(start, turned) if len(start) > 12 else project_mod.box_from_corners(turned)
                self._put_mask_box(obj, box)
            else:
                values = {}
                if op[0] == "move":
                    values = {"offset_x": int(round(start["offset_x"] + op[1] / unit)),
                              "margin": int(round(start["margin"] - op[2] / unit))}
                elif op[0] == "scale":
                    values = {"size": int(max(4, round(start["size"] * math.sqrt(op[1] * op[2]))))}
                elif op[0] == "rot":
                    values = {"rotation": round(start["rotation"] + op[1], 1)}
                if values:
                    self._sub_set(start["item"], values)
        self._update_masks()

    def _put_mask_box(self, mask: Mask, box: list) -> None:
        t = self.transport.shown_t
        if mask.attach:                         # маска едет за трекером: рамка — в её собственных координатах
            box = self.project.mask_box(mask, t, inverse=True, box=box)
        if self._recording and not mask.keys:
            mask.add_key(t)
        mask.set_box(t, box)

    def _sub_drag_end(self) -> None:
        self._grp = None
        self.view.set_guides([])
        self.dirty = True
        self._refresh_ui()

    # ---------- правки и отмена ----------
    def _push_undo(self) -> None:
        self.undo_stack.append(self.project.snapshot())
        del self.undo_stack[:-MAX_UNDO]
        self.redo_stack.clear()

    def _project_changed(self) -> None:
        self.dirty = True
        if hasattr(self, "bg"):
            self.bg.edited()
        self.transport.refresh()
        self._refresh_ui()

    def _swap_history(self, source: list[str], target: list[str]) -> None:
        if self.tasks.blocking:
            return
        current = self.project.snapshot()
        while source and source[-1] == current:     # пустые шаги (щёлкнул и ничего не изменил) пропускаем
            source.pop()
        if not source:
            self._refresh_ui()
            return
        self.transport.pause()
        target.append(current)
        restored = source.pop()
        self.project.restore(restored)
        self.timeline.select(None)
        self.timeline.selected_marker = None
        self._project_changed()
        self._flash_changes(current, restored)

    def _flash_changes(self, before: str, after: str) -> None:
        """После отмены или возврата то, что изменилось, коротко вспыхивает — на таймлайне и на видео."""
        def clips(snap) -> dict:
            if not isinstance(snap, str):         # снимок нового вида: у каждого клипа свой упакованный кусок
                return {cid: blob for _meta, track in snap[2] for cid, blob in track}
            try:
                data = json.loads(snap)
            except ValueError:
                return {}
            return {c.get("id"): json.dumps(c, sort_keys=True) for t in data.get("tracks", []) for c in t.get("clips", [])}
        old, new = clips(before), clips(after)
        changed = [cid for cid, text in new.items() if old.get(cid) != text]
        self.timeline.flash(changed)
        ids, shapes = set(changed), []
        for item in self.sub_items:              # тексты на видео
            sub = getattr(item, "sub", None)
            if sub is not None and sub.id in ids and item.isVisible():
                shapes.append(item.mapToScene(item.boundingRect()))
        for mask, box in self.mask_layer.active:  # маски на видео
            if mask.id in ids:
                shapes.append(QPolygonF(self.mask_layer._rect(box)))
        self.view.flash_shapes(shapes)

    def undo(self) -> None:
        self._swap_history(self.undo_stack, self.redo_stack)

    def redo(self) -> None:
        self._swap_history(self.redo_stack, self.undo_stack)

    def add_track_menu(self) -> None:
        menu = QMenu(self)
        menu.addAction("Видеодорожка", lambda: self.timeline.add_track("video"))
        menu.addAction("Звуковая дорожка", lambda: self.timeline.add_track("audio"))
        menu.addAction("Дорожка субтитров", lambda: self.timeline.add_track("subs"))
        menu.addAction("Дорожка масок", lambda: self.timeline.add_track("masks"))
        menu.addAction("Дорожка рисунка", lambda: self.timeline.add_track("draw"))
        menu.addAction("Дорожка картинок", lambda: self.timeline.add_track("images"))
        menu.exec(self.cursor().pos())

    # ---------- субтитры ----------
    def _ask(self, text: str, yes: str = "Да", no: str = "Отмена") -> bool:
        box = QMessageBox(self)
        box.setWindowTitle(APP_NAME)
        box.setText(text)
        ok = box.addButton(yes, QMessageBox.ButtonRole.AcceptRole)
        box.addButton(no, QMessageBox.ButtonRole.RejectRole)
        box.exec()
        return box.clickedButton() is ok

    def _sub_selected(self, sub_id: str) -> None:
        found = self.project.find(sub_id)
        if found:
            self.timeline.select(sub_id, notify=False)
            if not self.transport.playing:
                self.transport.seek(found[1].start)

    def _with_models(self, specs: list, then, label: str | None = "Продолжить") -> None:
        """Перед первым использованием функции предлагает скачать её модели.

        Качаются в фоне; когда готово, label — что предложить уведомлением (None — продолжить сразу самому).
        """
        size = missing_size(specs)
        if size == 0:
            then()
            return
        names = "\n".join("• " + s.title for s in specs if not s.ready)
        if self._ask(f"Для этой функции нужно один раз скачать модели ({fmt_size(size)}):\n{names}\n\n"
                     "После загрузки всё работает без интернета. Если связь оборвётся, загрузка продолжится с того же места.",
                     yes="Скачать"):
            self.downloads.run("Модели", prepare, list(specs), on_done=lambda _ok: self.models_box.refresh(),
                               then=(label, then))

    def remove_voice(self, clip_id: str) -> None:
        """«Убрать голос»: звук клипа делится на голос и фон (музыка и звуки) — чтобы поставить свою озвучку.

        Фон встаёт на место исходного звука, голос — на новую выключенную дорожку «Голос (оригинал)» под ним:
        включите её, если нужно свериться с оригиналом. Голос и фон вместе дают исходный звук точь-в-точь."""
        from .audio import cache_paths, ms_to_samples
        from .models import VOICE
        from .voice_sep import output_paths, separate
        found = self.project.find(clip_id)
        if not found:
            return
        _ti, clip = found
        if not os.path.exists(clip.path):
            self.toast("Файл этого звука не найден на диске.")
            return
        if not is_cached(clip.path):
            self.toast("Звук этого клипа ещё готовится — попробуйте через несколько секунд.")
            self._prepare_audio()
            return
        self.transport.pause()

        def start() -> None:
            current = self.project.find(clip_id)
            if not current:
                return
            c = current[1]
            try:
                voice_out, bg_out = output_paths(c.path, c.src_in, c.duration, c.src_duration)
            except RuntimeError as exc:
                self.toast(str(exc))
                return
            job = {"model": VOICE.path(), "pcm": cache_paths(c.path)[0], "start": ms_to_samples(c.src_in),
                   "count": ms_to_samples(c.duration), "voice_out": voice_out, "bg_out": bg_out,
                   "clip": c.id, "clip_start": c.start, "clip_src_in": c.src_in, "clip_duration": c.duration}
            self.tasks.run("Убираю голос", separate, job, on_done=self._voice_removed, background=True)

        self._with_models([VOICE], start)

    def _voice_removed(self, result: dict) -> None:
        """Голос и фон готовы: фон — на место исходного звука, голос — на выключенную дорожку под ним."""
        if not result:
            return
        found = self.project.find(result["clip"])
        same = found and (found[1].start, found[1].src_in, found[1].duration) == (
            result["clip_start"], result["clip_src_in"], result["clip_duration"])
        if not same:
            # пока считалось, клип удалили, сдвинули или подрезали — файлы сохранены, ставить их не угадываем
            QMessageBox.information(self, APP_NAME,
                                    "Пока шло разделение, клип изменили, поэтому на таймлайн ничего не поставлено.\n\n"
                                    f"Голос и фон сохранены:\n{result['voice_out']}\n{result['bg_out']}\n\n"
                                    "Их можно добавить как обычный звук.")
            return
        self._push_undo()
        ti, old = found
        p = self.project
        group = old.group or Clip(old.path, 0, 0, 1, 1).id
        bg = Clip(result["bg_out"], old.start, 0, old.duration, old.duration, link=old.link, group=group)
        voice = Clip(result["voice_out"], old.start, 0, old.duration, old.duration, group=group)
        track = p.tracks[ti]
        track.clips[track.clips.index(old)] = bg          # фон — на место исходного звука, сцепка с видео та же
        pair = p.partner(bg)
        if pair:
            pair[1].group = group                          # видео, фон и голос двигаются вместе
        voice_track = Track("Голос (оригинал)", "audio", hidden=True)
        p.tracks.insert(ti + 1, voice_track)
        voice_track.clips.append(voice)
        self.cache.forget()
        self._project_changed()
        self._prepare_audio()                              # волна и звук новых файлов
        where = {"CUDAExecutionProvider": "видеокартой", "DmlExecutionProvider": "видеокартой"}.get(
            result.get("provider", ""), "процессором")
        took = result.get("seconds", 0)
        self.statusBar().showMessage(
            f"Голос убран ({where}, {int(took // 60)} мин {int(took % 60)} с). Фон стоит на месте звука, "
            "голос — на выключенной дорожке «Голос (оригинал)»: включите её глазом, чтобы сверяться.", 12000)

    def auto_subs(self) -> None:
        # распознаём то, что слышно: звуковые клипы из видеофайлов (музыку и озвучку пропускаем)
        clips = sorted((c for c in self.project.audio_clips if is_video(c.path)), key=lambda c: c.start)
        if not clips:
            self.toast("На звуковых дорожках нет звука из видео.")
            return
        self.transport.pause()
        jobs = [(c.path, c.src_in, c.duration, c.start) for c in clips]
        if self.settings.asr_where == "groq":     # онлайн: компьютер не нагружается, модели не нужны
            if not self.settings.groq_key and not self._ask_groq_key():
                return
            from . import asr_online
            self.tasks.run("Автосубтитры онлайн (Groq)", asr_online.transcribe, self.settings.groq_key, jobs,
                           on_done=self._transcribed, background=True)
            return
        if self.settings.asr_where == "assembly":
            if not self.settings.assembly_key and not self._ask_assembly_key():
                return
            from . import asr_assembly
            self.tasks.run("Автосубтитры онлайн (AssemblyAI)", asr_assembly.transcribe, self.settings.assembly_key, jobs,
                           on_done=self._transcribed, background=True)
            return

        def start() -> None:
            self.tasks.run("Автосубтитры", transcribe_best, jobs, {}, on_done=self._transcribed, background=True)

        def with_gpu() -> None:
            # видеокарта NVIDIA: один раз предлагаем torch с CUDA — распознавание на ней в разы быстрее
            if torch_cuda.ready() or self.settings.asr_cuda_asked or not torch_cuda.possible():
                start()
                return
            self.settings.asr_cuda_asked = True
            self.settings.save()
            if self._ask("Автосубтитры можно считать на видеокарте NVIDIA — это в разы быстрее, чем процессором.\n\n"
                         "Для этого нужно один раз скачать дополнение (около 2 ГБ, на диске займёт около 4 ГБ). "
                         "Оно же ускоряет слежение по форме. Если связь оборвётся, загрузка продолжится с того же места.",
                         yes="Скачать", no="Считать процессором"):
                def installed(problem: str) -> None:
                    if problem:
                        self.toast("Дополнение CUDA не скачалось — автосубтитры посчитает процессор. " + humane.plain(problem))
                    self.models_box.refresh()

                self.downloads.run("Дополнение CUDA", torch_cuda.install_safe, on_done=installed,
                                   then=("Запустить автосубтитры", start))
            else:
                start()

        self._with_models([ASR, ALIGN, VAD], with_gpu, "Запустить автосубтитры")

    def _auto_where(self, where: str) -> None:
        """Меню у «Автосубтитров»: где распознавать, или ввести ключ Groq или AssemblyAI."""
        if where == "key":
            self._ask_groq_key()
            return
        if where == "key_assembly":
            self._ask_assembly_key()
            return
        if where == "groq" and not self.settings.groq_key and not self._ask_groq_key():
            return
        if where == "assembly" and not self.settings.assembly_key and not self._ask_assembly_key():
            return
        self.settings.asr_where = where
        self.settings.save()
        self.subs_panel.show_auto_where()
        self.toast({"groq": "Автосубтитры будут распознаваться онлайн через Groq.",
                    "assembly": "Автосубтитры будут распознаваться онлайн через AssemblyAI."}.get(
            where, "Автосубтитры будут распознаваться на этом компьютере."))

    def _ask_assembly_key(self) -> bool:
        """Окно для ключа AssemblyAI: где его взять и поле, куда вставить. True — ключ сохранён."""
        from PySide6.QtWidgets import QDialog, QDialogButtonBox, QVBoxLayout
        from . import asr_assembly
        dialog = QDialog(self)
        dialog.setWindowTitle("Ключ AssemblyAI")
        col = QVBoxLayout(dialog)
        col.setContentsMargins(18, 16, 18, 14)
        col.setSpacing(10)
        info = QLabel("AssemblyAI распознаёт речь у себя на сервере — компьютер не нагружается. Новому аккаунту дают "
                      "50 долларов без карты (это сотни часов звука), дальше — платно, за час звука.<br><br>"
                      f"1. Зарегистрируйтесь на <a href='{asr_assembly.SIGNUP_PAGE}'>assemblyai.com</a>."
                      f"<br>2. На <a href='{asr_assembly.KEY_PAGE}'>главной странице кабинета</a> скопируйте ключ (API key)."
                      "<br>3. Вставьте его сюда.")
        info.setWordWrap(True)
        info.setOpenExternalLinks(True)
        info.setTextFormat(Qt.TextFormat.RichText)
        col.addWidget(info)
        field = QLineEdit(self.settings.assembly_key)
        field.setPlaceholderText("ключ AssemblyAI")
        field.setEchoMode(QLineEdit.EchoMode.PasswordEchoOnEdit)
        col.addWidget(field)
        note = QLabel("Звук роликов уходит на серверы AssemblyAI. Распознавание идёт не сразу: звук загружается и "
                      "ждёт в очереди. Ключ хранится только в настройках программы на этом компьютере.")
        note.setObjectName("progressDetail")
        note.setWordWrap(True)
        col.addWidget(note)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Save | QDialogButtonBox.StandardButton.Cancel)
        buttons.button(QDialogButtonBox.StandardButton.Save).setText("Сохранить")
        buttons.button(QDialogButtonBox.StandardButton.Cancel).setText("Отмена")
        buttons.accepted.connect(dialog.accept)
        buttons.rejected.connect(dialog.reject)
        col.addWidget(buttons)
        dialog.resize(500, 0)
        if dialog.exec() != QDialog.DialogCode.Accepted or not field.text().strip():
            return False
        self.settings.assembly_key = field.text().strip()
        self.settings.asr_where = "assembly"
        self.settings.save()
        self.subs_panel.show_auto_where()
        return True

    def _ask_groq_key(self) -> bool:
        """Окно для ключа Groq: где его взять и поле, куда вставить. True — ключ сохранён."""
        from PySide6.QtWidgets import QDialog, QDialogButtonBox, QVBoxLayout
        from . import asr_online
        dialog = QDialog(self)
        dialog.setWindowTitle("Ключ Groq")
        col = QVBoxLayout(dialog)
        col.setContentsMargins(18, 16, 18, 14)
        col.setSpacing(10)
        info = QLabel("Groq распознаёт речь у себя на сервере — компьютер не нагружается. Бесплатно и без срока: "
                      "до 2 часов звука в час и 8 часов в сутки.<br><br>"
                      f"1. Зайдите на <a href='{asr_online.KEY_PAGE}'>console.groq.com/keys</a> (вход через Google)."
                      "<br>2. Нажмите «Create API Key» и скопируйте ключ.<br>3. Вставьте его сюда.")
        info.setWordWrap(True)
        info.setOpenExternalLinks(True)
        info.setTextFormat(Qt.TextFormat.RichText)
        col.addWidget(info)
        field = QLineEdit(self.settings.groq_key)
        field.setPlaceholderText("gsk_…")
        field.setEchoMode(QLineEdit.EchoMode.PasswordEchoOnEdit)
        col.addWidget(field)
        note = QLabel("Звук роликов уходит на серверы Groq. Ключ хранится только в настройках программы на этом компьютере.")
        note.setObjectName("progressDetail")
        note.setWordWrap(True)
        col.addWidget(note)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Save | QDialogButtonBox.StandardButton.Cancel)
        buttons.button(QDialogButtonBox.StandardButton.Save).setText("Сохранить")
        buttons.button(QDialogButtonBox.StandardButton.Cancel).setText("Отмена")
        buttons.accepted.connect(dialog.accept)
        buttons.rejected.connect(dialog.reject)
        col.addWidget(buttons)
        dialog.resize(480, 0)
        if dialog.exec() != QDialog.DialogCode.Accepted or not field.text().strip():
            return False
        self.settings.groq_key = field.text().strip()
        self.settings.asr_where = "groq"
        self.settings.save()
        self.subs_panel.show_auto_where()
        return True

    def _transcribed(self, result: dict) -> None:
        cues = result["cues"]
        where = "на " + result["device"]
        if result.get("gpu_failed"):
            self.toast("Видеокарта не справилась с автосубтитрами — посчитал процессором. Подробности в lassubbik-gpu.log.")
        if not cues:
            self.toast("Речь в видео не найдена.")
            return
        self._push_undo()
        subs = [Sub(c["start"], c["end"] - c["start"], c["text"]) for c in cues]
        if self.project.subs:                   # уже есть субтитры — новые ложатся на свою дорожку, старые не трогаем
            track = self.project.add_track("subs")
            names = {t.name for t in self.project.tracks}
            n = 1
            while (name := "Автосубтитры" if n == 1 else f"Автосубтитры {n}") in names:
                n += 1
            track.name = name
            track.clips = subs
            track.sort()
            note = f" · на новой дорожке «{name}»"
        else:
            self.project.set_subs(subs)
            note = ""
        self._project_changed()
        self.statusBar().showMessage(f"Создано субтитров: {len(cues)}{note} · распознано {where} за {result['seconds']:.0f} с", 15000)

    def translate_subs(self) -> None:
        """Перевод: ChatGPT вручную, DeepL через интернет или нейросеть на компьютере без интернета."""
        subs = list(self.project.subs)
        if not subs:
            return
        self.transport.pause()
        chooser = TranslateChooser(self, self.settings, sum(1 for s in subs if (s.source or s.text).strip()))
        if not chooser.exec():
            return
        ids = [s.id for s in subs]
        texts = [s.source or s.text for s in subs]     # повторный перевод всегда идёт с оригинала
        if chooser.choice == "chatgpt":
            dialog = TranslateDialog(self, texts, self.settings.prompt_translate)
            dialog.translated.connect(lambda found: self._translated({ids[i]: text for i, text in found.items()}))
            dialog.exec()
            return
        ass = self.project.subs_mode == "ass"
        parts = [split_ass(t) if ass else ("", t) for t in texts]
        bodies = [body for _lead, body in parts]

        def done(result: dict) -> None:
            found = {i: join_ass(parts[i][0], text) if ass else text for i, text in result["done"].items()}
            self._translated({ids[i]: text for i, text in found.items()})
            if result.get("device"):
                self.statusBar().showMessage(f"Переведено реплик: {len(found)} · нейросеть работала на {result['device']}", 8000)

        if chooser.choice == "deepl":
            from .deepl import NoInternet, translate as deepl_translate

            def run_deepl(report, key, items):
                try:
                    return deepl_translate(report, key, items)
                except NoInternet:
                    return {"offline": True}

            def after(result: dict) -> None:
                if result.get("offline"):
                    if self._ask("Нет связи с DeepL — похоже, интернета нет.\n\nПеревести нейросетью прямо на этом "
                                 "компьютере? Она работает без интернета.", yes="Перевести без интернета"):
                        self._translate_offline(self.settings.translate_offline or "", bodies, done)
                    return
                done(result)
            self.tasks.run("Перевод через DeepL", run_deepl, self.settings.deepl_key, bodies, on_done=after, background=True)
            return
        self._translate_offline(chooser.engine, bodies, done)

    def _translate_offline(self, engine: str, texts: list[str], done) -> None:
        from . import offline_mt
        engine = engine if engine in offline_mt.ENGINES else offline_mt.recommended()
        if not offline_mt.supported():
            self.toast("Перевод без интернета работает только в Windows.")
            return
        spec = offline_mt.ENGINES[engine][0]

        def run() -> None:
            self.tasks.run(f"Перевод без интернета · {offline_mt.ENGINES[engine][1]}", offline_mt.translate, engine, texts,
                           on_done=done, background=True)

        def with_model() -> None:
            self._with_models([spec], run, "Перевести")

        if offline_mt.runtime_ready():
            with_model()
        elif self._ask("Для перевода без интернета нужна программа llama.cpp, которая запускает нейросеть "
                       f"(~{offline_mt.LLAMA_SIZE // 2**20} МБ, скачивается один раз).", yes="Скачать"):
            self.downloads.run("llama.cpp", offline_mt.install_runtime, then=("Перевести", with_model))

    def _translated(self, by_id: dict[str, str]) -> None:
        self._push_undo()
        for sub_id, text in by_id.items():
            found = self.project.find(sub_id)
            if found:
                sub = found[1]
                sub.source = sub.source or sub.text
                sub.text = richtext.normalize(text)         # теги, которые ChatGPT оставил вокруг слов, — оформление
        self._project_changed()
        self.statusBar().showMessage(f"Переведено реплик: {len(by_id)}. Оригинал — серым под каждой строкой списка.", 6000)

    # ---------- показ анимации субтитров ----------
    def preview_animation(self, override: dict, total: int) -> None:
        """Проигрывает анимацию на субтитре, который сейчас виден. override — чем заменить стиль на время показа
        (одна примеряемая часть); пустой — всё, что выбрано: ввод, зацикленная, вывод."""
        if self.transport.playing:
            return                               # при проигрывании анимация видна и так
        pic = self.subs_panel.picture
        if not any(item.sub and (item.sub is pic if pic else not isinstance(item.sub, Picture)) for item in self.sub_items):
            self.statusBar().showMessage("Чтобы увидеть анимацию, поставьте курсор времени на " +
                                         ("картинку." if pic else "любой субтитр."), 5000)
            return
        if not total:                            # всё вместе: ввод, пауза на зацикленную, вывод
            from .project import anim_spec
            shown = next(item.sub for item in self.sub_items
                         if item.sub and (item.sub is pic if pic else not isinstance(item.sub, Picture)))
            kin, in_ms, kout, out_ms, loop, _speed = anim_spec(self.project.style_for(shown))
            total = (in_ms if kin != "none" else 0) + (out_ms if kout != "none" else 0) + (2000 if loop != "none" else 600)
        self._anim_show = {"override": dict(override or {}), "total": max(200, int(total)), "clock": time.perf_counter()}
        self._anim_timer.start()
        self._anim_tick()

    def _anim_tick(self) -> None:
        show = self._anim_show
        rel = int((time.perf_counter() - show["clock"]) * 1000) if show else 0
        done = show is None or rel >= show["total"] or self.transport.playing
        pic = self.subs_panel.picture
        for item in self.sub_items:
            if item.sub is not None and (item.sub is not pic if pic else isinstance(item.sub, Picture)):
                continue                         # показываем анимацию только у того, что правится в панели
            item.anim = None if done or not item.sub else (rel, show["total"])
            item.anim_override = None if done else show["override"]
            item.update()
        if done:
            self._anim_timer.stop()
            self._anim_show = None

    # ---------- меню шрифтов ----------
    def _font_target(self, where: str):
        """Чей шрифт выбирают: (поле, текущий шрифт, текст образца, примерка, применить)."""
        if where == "watermark":
            field = self.extras.wm_font
            return field, field.currentFont().family(), str(self.project.watermark.get("text", "")), None, self.extras.apply_font
        if where == "ass":
            field = self.subs_panel.ass_panel.font

            def apply(family: str) -> None:
                field.setCurrentFont(QFont(family))
            return field, field.currentFont().family(), "", None, apply
        from .richtext import plain
        field = self.subs_panel.font
        sub = self.subs_panel.current_sub()
        sample = plain(sub.text) if sub is not None and getattr(sub, "text", "") else ""
        return field, field.currentFont().family(), sample, self.subs_panel.font_try, self.subs_panel.apply_font

    def font_quick(self, where: str = "subs") -> None:
        """Щелчок по полю шрифта: недавние шрифты и «Все шрифты…»."""
        if getattr(self, "_font_menu_open", False):
            return
        self.transport.pause()
        field, current, _sample, on_try, apply = self._font_target(where)
        quick_menu(field, self.settings, current, apply, on_try, lambda: self.font_menu(where))

    def _word_fonts(self) -> list[str]:
        """Для кнопки «Шрифт» выделенных слов: недавние, потом избранные — только те, что есть на компьютере."""
        from PySide6.QtGui import QFontDatabase
        have = {f.casefold() for f in QFontDatabase.families()}
        names = [f for f in self.settings.font_recent + self.settings.font_favorites if f.casefold() in have]
        return list(dict.fromkeys(names))

    def _pick_word_font(self, parent=None) -> str | None:
        """Меню шрифтов для выделенных слов: возвращает выбранный шрифт (или None)."""
        if getattr(self, "_font_menu_open", False):
            return None

        def download(fonts: list, done, fail=None) -> None:
            self.downloads.run_now("Шрифты", download_fonts, fonts, on_done=done, on_fail=fail)

        dialog = FontsDialog(parent or self, self.settings, self.fonts, "", "", None, download)
        self._font_menu_open = True
        try:
            return dialog.family if dialog.exec() else None
        finally:
            self._font_menu_open = False

    def font_menu(self, where: str = "subs") -> None:
        """Окно со всеми шрифтами. where — чей шрифт выбирают: subs (оформление субтитров), watermark или ass."""
        if getattr(self, "_font_menu_open", False):
            return
        self.transport.pause()
        _field, current, sample, on_try, apply = self._font_target(where)

        def download(fonts: list, done, fail=None) -> None:
            self.downloads.run_now("Шрифты", download_fonts, fonts, on_done=done, on_fail=fail)

        dialog = FontsDialog(self, self.settings, self.fonts, current, sample, on_try, download)
        dialog.late_apply = apply                # окно закрыли, пока шрифт качался, — применим, когда скачается
        self._font_menu_open = True
        try:
            chosen = dialog.exec() and dialog.family
        finally:
            self._font_menu_open = False
        if chosen:
            apply(dialog.family)
            if where != "subs":                  # у текста предупреждает сама панель — здесь водяной знак и ASS
                self.subs_panel._warn_fixed(dialog.family)
            self.statusBar().showMessage(f"Шрифт «{dialog.family}» применён.", 4000)

    # ---------- рендер ----------
    def render_dialog(self) -> None:
        if self.project.duration <= 0:
            self.toast("Сначала добавьте видео.")
            return
        self.transport.pause()
        ready, total = self.bg.progress() if self.bg.enabled and not self.project.render_range() else (0, 0)
        dialog = RenderDialog(self, self.project, self.settings, ready / total if total else 0.0)
        if dialog.exec() and dialog.result_settings:
            settings = dialog.result_settings
            if os.path.exists(settings.path) and not self._ask(
                    f"Файл {os.path.basename(settings.path)} уже есть. Заменить?", yes="Заменить"):
                return
            def run() -> None:
                data = self.project.to_dict()        # берём проект на момент запуска: пока качалось, его могли поменять
                # Окно рендера появляется сразу. Пока фоновый кусок останавливается, в нём написано, чего ждём, —
                # раньше программа ждала молча, до 10 секунд, и казалось, что кнопка не нажалась.
                self.tasks.run("Рендер", render_after_background, self.bg, data, settings, on_done=self._rendered, background=True)

            def start() -> None:
                if any(m.fill == "smart" for m in self.project.masks):
                    self._with_models([LAMA], lambda: self._with_gpu(run, "Начать рендер"), "Начать рендер")  # без нейросети умную заливку не посчитать
                else:
                    run()

            if find_ffmpeg() is None and self._ask(
                    f"Для быстрого рендера нужен FFmpeg ({fmt_size(FFMPEG_SIZE)}), скачать его один раз?\n\n"
                    "Без него рендер тоже сработает, но в несколько раз медленнее.", yes="Скачать"):
                self.downloads.run("FFmpeg", download_ffmpeg, then=("Начать рендер", start))
            else:
                start()

    def _range_mark(self, side: str | None) -> None:
        """I, O и Ctrl+Shift+X: отрезок для рендера — кусок ролика, который можно отрендерить отдельно."""
        if side == "in":
            self.timeline.set_range_in()
        elif side == "out":
            self.timeline.set_range_out()
        else:
            self.timeline.clear_range()
            self.statusBar().showMessage("Отрезок для рендера убран", 3000)
            return
        span = self.project.render_range()
        if span:
            self.statusBar().showMessage(
                f"Отрезок для рендера: {fmt_time(span[0], tenths=False)} – {fmt_time(span[1], tenths=False)}. "
                "В окне «Рендер» — галочка «Только отрезок». Убрать — Ctrl+Shift+X", 6000)

    def _rendered(self, info: dict) -> None:
        guess = float(self.settings.render.get("size_guess", 0) or 0)
        if guess > 0 and info["encoder"] != "исходное видео":      # учимся: насколько прикидка размера промахнулась
            old = float(self.settings.render.get("size_k", 1.0) or 1.0)
            fresh = max(0.1, min(10.0, info["size"] / guess))
            self.settings.render["size_k"] = round(old * 0.4 + fresh * 0.6, 3) if "size_k" in self.settings.render else round(fresh, 3)
            self.settings.save()
        job = self.settings.render.get("speed_job") or {}
        took = float(info.get("seconds", 0) or 0)
        if (job.get("units", 0) > 0.5 and job.get("ready", 1) < 0.05 and took > 3
                and info["encoder"] != "исходное видео"):   # учимся скорости: только когда фон ничего не подготовил
            key = job["key"]
            from . import hardware
            if info["encoder"] and not info["encoder"].endswith(hardware.HW_SUFFIXES) and key.startswith("gpu"):
                key = "cpu" + key[3:]                         # видеокарта не завелась — это была скорость процессора
            speeds = dict(self.settings.render.get("speeds") or {})
            fresh = (took - 3) / job["units"]
            speeds[key] = round(speeds[key] * 0.4 + fresh * 0.6 if key in speeds else fresh, 5)
            self.settings.render["speeds"] = speeds
            self.settings.save()
        size = info["size"] / 2**20
        how = "видеокартой" if info["encoder"].endswith("_nvenc") else "процессором"
        if info["encoder"] == "исходное видео":
            how = "без пересжатия"
        took = info.get("seconds", 0)
        how += f". Рендер занял {int(took // 60)} мин {int(took % 60)} с" if took >= 60 else f". Рендер занял {took:.0f} с"
        if info.get("method"):
            how += f". Способ: {info['method'].lower()}"
        if info.get("gpu_note"):
            how += (".\n\nВидеокарта не помогла, поэтому видео сжимал процессор — оно получилось таким же, только медленнее. "
                    + humane.explain(info["gpu_note"], "Почему — программа не поняла: технические подробности под кнопкой "
                                                       "«Show Details…»."))
        elif info.get("notes"):
            how += (".\n\nБолее быстрый способ не сработал. Подробности записаны в файл lassubbik-render.log "
                    "в папке программы — пришлите его, чтобы это можно было починить.")
        if info.get("smart"):
            how += ".\n\n" + info["smart"][0].upper() + info["smart"][1:]
        box = QMessageBox(self)
        box.setWindowTitle(APP_NAME)
        box.setText(f"Видео готово: {os.path.basename(info['path'])}\n"
                    f"{info['width']}×{info['height']}, {info['fps']:g} кадр/с, {size:.1f} МБ. Кодировалось {how}.")
        if info.get("gpu_note"):
            box.setDetailedText(str(info["gpu_note"]))     # исходный текст ошибки — под кнопкой, для отчёта
        show = box.addButton("Показать в папке", QMessageBox.ButtonRole.AcceptRole)
        box.addButton("Закрыть", QMessageBox.ButtonRole.RejectRole)
        box.exec()
        if box.clickedButton() is show:
            if sys.platform == "win32":
                subprocess.Popen(["explorer", "/select,", os.path.normpath(info["path"])])
            else:
                QDesktopServices.openUrl(QUrl.fromLocalFile(os.path.dirname(info["path"])))

    def import_subs(self, path: str | None = None, offset: int = 0) -> None:
        """Загружает готовые субтитры из файла .srt, .vtt или .ass. offset — сдвиг всех реплик (видео стоит не с нуля)."""
        if not path:
            mask = " ".join("*" + e for e in SUB_EXT)
            path, _ = QFileDialog.getOpenFileName(self, "Загрузить субтитры", "", f"Субтитры ({mask});;Все файлы (*)")
        if not path:
            return
        if path.lower().endswith((".ass", ".ssa")) and (self.project.subs_mode == "ass" or not self.project.subs):
            if self._import_ass_mode(path, offset):   # .ass в пустой проект (или проект в режиме ASS) — как есть, через libass
                return
        styled = None
        try:
            if path.lower().endswith((".ass", ".ssa")):      # ASS: вместе с оформлением
                from .ass import read_ass
                from .subs_io import read_text
                styled = read_ass(read_text(path), self.project.width or 1920, self.project.height or 1080)
            cues = [(s, e, t) for s, e, t, _st, _k in styled["cues"]] if styled else load_subs(path)
        except OSError as exc:
            humane.message_box(self, APP_NAME, "Не удалось прочитать файл.", exc)
            return
        if not cues:
            self.toast("В этом файле не нашлось реплик с таймингами.")
            return
        on_top = False
        if self.project.subs:
            box = QMessageBox(self)
            box.setWindowTitle(APP_NAME)
            box.setText(f"В файле реплик: {len(cues)}. В проекте уже есть субтитры.")
            replace_btn = box.addButton("Заменить", QMessageBox.ButtonRole.AcceptRole)
            top_btn = box.addButton("Добавить поверх", QMessageBox.ButtonRole.ActionRole)
            box.addButton("Отмена", QMessageBox.ButtonRole.RejectRole)
            box.exec()
            if box.clickedButton() is top_btn:
                on_top = True
            elif box.clickedButton() is not replace_btn:
                return
        keep_look = False
        if styled and styled["styled"]:
            keep_look = self._ask("В файле есть своё оформление: шрифт, цвета, обводка, положение на кадре.\n\n"
                                  "Перенести его? Иначе реплики получат оформление проекта.", yes="Перенести", no="Не нужно")
        self.transport.pause()
        self._push_undo()
        if styled:
            if keep_look and not on_top:            # самое частое оформление файла становится общим стилем проекта
                self.project.style = {**self.project.style, **styled["main"]}
            base = self.project.style
            new = []
            for start, end, text, st, keys in styled["cues"]:
                own = {k: v for k, v in st.items() if base.get(k) != v} if keep_look else {}
                sub = Sub(start + offset, end - start, text, style={**base, **own} if own else None)    # своё оформление — полным стилем
                if keep_look and keys:
                    for key in keys:
                        if key["t"] < 0:
                            key["t"] = sub.duration
                    sub.keys = sorted(keys, key=lambda k: k["t"])
                new.append(sub)
            # надписи, идущие одновременно (вывеска вверху и реплика внизу), — на разные дорожки, а не обрезаются
            layers: list[list[Sub]] = []
            for sub in sorted(new, key=lambda x: x.start):
                layer = next((lay for lay in layers if lay[-1].end <= sub.start), None)
                if layer is None:
                    layer = []
                    layers.append(layer)
                layer.append(sub)
            if on_top:
                for layer in layers:
                    self.project.add_track("subs").clips = layer
            else:
                self.project.set_subs(layers[0])
                for layer in layers[1:]:
                    self.project.add_track("subs").clips = layer
            extra = f", дорожек: {len(layers)}" if len(layers) > 1 else ""
            self._project_changed()
            self.timeline.zoom_to_fit()
            self.statusBar().showMessage(f"Загружено реплик: {len(new)}{extra}" + (" — с оформлением файла" if keep_look else ""), 6000)
            return
        new = [Sub(start + offset, end - start, text) for start, end, text in cues]
        if self.project.subs_mode == "ass":               # в режиме ASS курсив и цвет слов — тегами, стиль — Default
            for sub in new:
                sub.text = richtext.to_ass(sub.text, {}).replace("\\N", "\n")
                sub.ass = {"style": "Default", "layer": 0, "name": "", "marginl": 0, "marginr": 0, "marginv": 0,
                           "effect": "", "over": {}}
        for a, b in zip(new, new[1:]):          # реплики одного файла не должны наезжать друг на друга
            a.duration = max(100, min(a.duration, b.start - a.start)) if b.start > a.start else a.duration
        if on_top:
            track = self.project.add_track("subs")
            track.clips = [s for i, s in enumerate(new) if i == 0 or s.start >= new[i - 1].end]
        else:
            self.project.set_subs([s for i, s in enumerate(new) if i == 0 or s.start >= new[i - 1].end])
        self._project_changed()
        self.timeline.zoom_to_fit()
        self.statusBar().showMessage(f"Загружено реплик: {len(cues)}", 5000)

    # ---------- проверка текста ----------
    def check_spelling(self) -> None:
        if not self.project.subs:
            self.toast("Нет реплик для проверки.")
            return
        self._finish_text_edit(save=True)
        from .spell_dialog import SpellDialog
        dialog = getattr(self, "_spell_dialog", None)
        if dialog is None:
            dialog = self._spell_dialog = SpellDialog(self, self.project, self.settings, self.tasks)
            dialog.aboutToChange.connect(self._push_undo)
            dialog.changed.connect(lambda: (setattr(self, "dirty", True), self._project_changed()))
            dialog.jump.connect(self._spell_jump)
        dialog.project = self.project
        dialog.show()
        dialog.raise_()
        dialog.run()

    def _spell_jump(self, sub_id: str) -> None:
        found = self.project.find(sub_id)
        if found:
            self.transport.pause()
            self.timeline.select(sub_id)
            self.transport.seek(found[1].start + min(200, found[1].duration // 2), sound=False)

    # ---------- режим ASS ----------
    def _import_ass_mode(self, path: str, offset: int = 0) -> bool:
        """Загрузка .ass в режиме ASS. False — libass недоступна, файл грузится обычным способом."""
        from . import ass_mode, libass
        from .subs_io import read_text
        ok, why = libass.available()
        if not ok:
            if self.project.subs_mode == "ass":
                humane.message_box(self, APP_NAME, "Не загрузилась библиотека libass, которая рисует субтитры ASS.", why,
                                   "Её файл повреждён или его не пропустил антивирус. Переустановите программу.")
                return True
            self.toast("libass не загрузилась — файл .ass открыт в обычном режиме.")
            return False
        try:
            text = read_text(path)
        except OSError as exc:
            humane.message_box(self, APP_NAME, "Не удалось прочитать файл.", exc)
            return True
        on_top = False
        if self.project.subs:
            box = QMessageBox(self)
            box.setWindowTitle(APP_NAME)
            box.setText("В проекте уже есть субтитры.")
            replace_btn = box.addButton("Заменить", QMessageBox.ButtonRole.AcceptRole)
            top_btn = box.addButton("Добавить поверх", QMessageBox.ButtonRole.ActionRole)
            box.addButton("Отмена", QMessageBox.ButtonRole.RejectRole)
            box.exec()
            if box.clickedButton() is top_btn:
                on_top = True
            elif box.clickedButton() is not replace_btn:
                return True
        self.transport.pause()
        self._push_undo()
        before = {s.id for s in self.project.subs}
        count = ass_mode.load_into(self.project, text, on_top)
        if offset:
            for sub in self.project.subs:
                if sub.id not in before:
                    sub.start += offset
        self._project_changed()
        self.timeline.zoom_to_fit()
        self.statusBar().showMessage(f"Загружено строк: {count} — режим ASS, показывает libass", 6000)
        QTimer.singleShot(300, self._check_ass_fonts)
        return True

    def _check_ass_fonts(self) -> None:
        """Шрифтов из файла нет на компьютере — libass молча подставила бы другие. Говорим какие."""
        r = self.ass_layer.renderer()
        if r is None:
            return
        wanted = {n.lower(): n for n in __import__("lassubbik.ass_mode", fromlist=["x"]).used_fonts(self.project)}
        del r
        from . import ass_mode
        probe = __import__("lassubbik.libass", fromlist=["x"]).AssRenderer()
        probe.set_script(ass_mode.build_script(self.project))
        missing = sorted({wanted[k] for k in wanted if k in {s.lower() for s in probe.missing_fonts([sub.start + 1 for sub in self.project.subs][:400])}})
        probe.close()
        if missing:
            self.toast("Нет шрифтов: " + ", ".join(missing) + ". Вместо них подставлены похожие — "
                       "поставьте эти шрифты или выберите другие в стилях.")

    # (служебное)
    def toggle_ass_mode(self) -> None:
        from . import ass_mode, libass
        self.act_ass_mode.setChecked(self.project.subs_mode == "ass")
        self.transport.pause()
        self._finish_text_edit(save=True)
        if self.project.subs_mode != "ass":
            ok, why = libass.available()
            if not ok:
                humane.message_box(self, APP_NAME, "Режим ASS не включить: не загрузилась библиотека libass.", why,
                                   "Её файл повреждён или его не пропустил антивирус. Переустановите программу.")
                return
            self._push_undo()
            ass_mode.to_ass(self.project)
            self.toast("Режим ASS: субтитры показывает и вшивает libass, все теги .ass работают.")
        else:
            lost = ass_mode.lossy_features(self.project)
            if lost and not self._ask("В обычном режиме пропадёт:\n\n• " + "\n• ".join(lost) +
                                      "\n\nПереключить всё равно? (Отменить можно через Ctrl+Z.)", yes="Переключить", no="Отмена"):
                return
            self._push_undo()
            ass_mode.to_plain(self.project)
            self.toast("Обычный режим субтитров.")
        self._project_changed()

    def _ass_press(self, sub) -> None:
        self.transport.pause()
        self._push_undo()
        self.timeline.select(sub.id)

    def _ass_move(self, sub, values: dict) -> None:
        """Мышь на видео: перенос (\\pos), кружок — поворот (\\frz), уголок — масштаб (\\fscx, \\fscy)."""
        from . import ass_mode
        rel = self.transport.shown_t - sub.start
        before = ass_mode.value_at(self.project, sub, rel, "pos")
        if sub.attach:                          # строка едет за трекером: обратно в её собственные значения
            values = ass_mode.attached_values(self.project, sub, rel, inverse=True, values=dict(values))
        if "pos" in values and "org" not in values and ass_mode.has_org(sub):   # перенос: центр поворота едет с текстом
            org = ass_mode.value_at(self.project, sub, rel, "org")
            values = {**values, "org": (round(org[0] + values["pos"][0] - before[0], 2),
                                        round(org[1] + values["pos"][1] - before[1], 2))}
        if self._recording and not sub.keys:    # запись ключей: первая правка превращает значения строки в ключ
            ass_mode.add_key(self.project, sub, rel)
        for prop, value in values.items():
            ass_mode.set_value(self.project, sub, rel, prop, value)
        self.ass_layer.refresh()

    def _ass_release(self, sub, moved: bool) -> None:
        if moved:
            self.dirty = True
            self._refresh_ui()

    def export_ass(self) -> None:
        """Субтитры отдельным файлом .ass — с нашим оформлением, плееры на libass покажут их почти как в ролике."""
        if not self.project.subs:
            return
        path, _ = QFileDialog.getSaveFileName(self, "Сохранить субтитры", "субтитры.ass", "Субтитры ASS (*.ass)")
        if path and self.project.subs_mode == "ass":          # режим ASS: сам скрипт, ключи — тегами
            from .ass_mode import build_script
            with open(path, "w", encoding="utf-8-sig") as f:
                f.write(build_script(self.project))
            self.statusBar().showMessage("Субтитры сохранены в .ass", 3000)
        elif path:
            from .ass import write_ass
            with open(path, "w", encoding="utf-8-sig") as f:
                f.write(write_ass(self.project.subs, self.project.style_for, self.project.width or 1920,
                                  self.project.height or 1080))
            self.statusBar().showMessage("Субтитры сохранены в .ass", 3000)

    def export_srt(self) -> None:
        if not self.project.subs:
            return
        path, _ = QFileDialog.getSaveFileName(self, "Сохранить субтитры", "субтитры.srt", "Субтитры SRT (*.srt)")
        if path:
            with open(path, "w", encoding="utf-8-sig") as f:
                f.write(to_srt(self.project.subs))
            self.statusBar().showMessage("Субтитры сохранены", 3000)

    # ---------- импорт ----------
    def import_dialog(self) -> None:
        paths, _ = QFileDialog.getOpenFileNames(self, "Импорт видео, звука и картинок", "", VIDEO_FILTER)
        self.import_files(paths)

    def import_files(self, paths: list[str]) -> None:
        pictures = [p for p in paths if is_image(p)]
        paths = [p for p in paths if not is_image(p)]
        if pictures:
            self.import_pictures(pictures)
        if paths:
            self.tasks.run("Импорт", self._import_task, list(paths), on_done=self._imported)

    def import_pictures(self, paths: list[str]) -> None:
        """Картинки ложатся на дорожку «Картинки» от курсора на 5 секунд, по центру кадра, не больше половины кадра."""
        from .subtitles import load_image
        p = self.project
        t = self.transport.t
        added, broken = [], []
        for path in paths:
            image = load_image(path)
            if image is None:
                from . import subtitles
                broken.append(f"{os.path.basename(path)} — {subtitles.last_image_error}")
                continue
            w, h = image.width() * 1080.0 / max(1, p.height), image.height() * 1080.0 / max(1, p.height)   # в единицах кадра 1080
            frame_w = 1080.0 * p.width / max(1, p.height)
            fit = min(1.0, frame_w * 0.5 / max(1.0, w), 540.0 / max(1.0, h))           # не больше половины кадра
            size = max(8, int(round(h * fit)))
            style = {**p.style, **PICTURE_STYLE, "size": size, "margin": int(round((1080 - size) / 2)), "offset_x": 0,
                     "rotation": 0, "opacity": 100, "scale_x": 100, "scale_y": 100, "anim": "none", "blend": "normal"}
            if not added:
                self._push_undo()
            end = max((c.end for tr in p.tracks if tr.kind == "video" for c in tr.clips), default=0)
            length = PICTURE_MS if end - t < 1000 else min(PICTURE_MS, end - t)   # не тянем ролик чёрным хвостом за конец видео
            pic = Picture(t, length, "", path=os.path.abspath(path), style=style)
            p.add_clip(p.track_for("images", t, length), pic)
            p.assign_numbers()                   # по одной: номера к одинаковым именам — в порядке добавления
            added.append(pic)
        if added:
            self._project_changed()
            self.timeline.select(added[-1].id)
            self._show_sub_at(self.transport.shown_t)
        if broken:
            self.toast("Не удалось открыть картинку: " + "; ".join(broken))

    @staticmethod
    def _import_task(report, paths: list[str]) -> list[dict]:
        """Читает сведения о файлах и распаковывает их звук для волны и воспроизведения."""
        infos = probe_files(lambda p, text="": report(p // 5, text), paths)
        files = [i["path"] for i in infos]
        heavy = bool(missing_proxies(files))        # большим видео делаем лёгкую копию для плавного просмотра
        build_cache(lambda p, text="": report(20 + p * (3 if heavy else 8) // 10, text), files)
        if heavy:
            build_proxies(lambda p, text="": report(50 + p // 2, text), files)
        report(100, "Готово")
        return infos

    def _prepare_audio(self) -> None:
        """После открытия проекта: распаковать звук файлов, у которых ещё нет служебной копии."""
        paths = sorted({c.path for c in self.project.audio_clips if os.path.exists(c.path) and not is_cached(c.path)})
        if paths:
            self.tasks.run("Подготовка звука", build_cache, paths, on_done=lambda _r: self._audio_ready())
        videos = missing_proxies(sorted({c.path for c in self.project.video_clips}))
        if videos:
            self.tasks.run("Подготовка просмотра", build_proxies, videos, on_done=lambda _r: self.transport.refresh())

    def _audio_ready(self) -> None:
        self.cache.forget()
        self.timeline.update()

    def _imported(self, infos: list[dict]) -> None:
        if not infos:
            return
        self._push_undo()
        was_empty = self.project.is_empty
        self.cache.forget()
        first_video = next((i for i in infos if i["kind"] == "video"), None)
        if first_video and not self.project.video_clips:
            self.project.width, self.project.height, self.project.fps = (
                first_video["width"], first_video["height"], first_video["fps"])
        p = self.project
        video_ti = max(i for i, t in enumerate(p.tracks) if t.kind == "video")      # нижняя видеодорожка
        embedded: list[tuple[dict, int]] = []
        for info in infos:
            path, length = info["path"], info["duration"]
            if info["kind"] == "audio":       # музыка или озвучка: на свободную звуковую дорожку, от курсора
                start = self.transport.t
                p.add_clip(p.track_for("audio", start, length), Clip(path, start, 0, length, length))
                continue
            start = p.tracks[video_ti].end
            if info.get("subs"):
                embedded.append((info, start))
            if not self.cache.has_sound(path):
                p.add_clip(video_ti, Clip(path, start, 0, length, length))
                continue
            link = Clip(path, 0, 0, 1, 1).id   # общая метка: видео и его звук двигаются вместе
            p.add_clip(video_ti, Clip(path, start, 0, length, length, link=link))
            p.add_clip(p.track_for("audio", start, length), Clip(path, start, 0, length, length, link=link))
        self._project_changed()
        if was_empty:
            self.timeline.zoom_to_fit()
            self.transport.seek(0, sound=False)
            self.set_mode(0)                     # видео добавлено — сразу открываем «Субтитры»
        if embedded:
            QTimer.singleShot(0, lambda: self._offer_embedded(embedded))

    LANGS = {"eng": "английский", "en": "английский", "rus": "русский", "ru": "русский", "ukr": "украинский",
             "uk": "украинский", "jpn": "японский", "ja": "японский", "ger": "немецкий", "deu": "немецкий", "de": "немецкий",
             "fre": "французский", "fra": "французский", "spa": "испанский", "es": "испанский", "chi": "китайский",
             "zho": "китайский", "kor": "корейский", "ita": "итальянский", "por": "португальский", "pol": "польский"}

    def _offer_embedded(self, embedded: list) -> None:
        """В файле видео есть свои дорожки субтитров (не вшитые в картинку) — предлагаем сразу вставить."""
        from PySide6.QtWidgets import QComboBox, QDialog, QDialogButtonBox, QLabel, QVBoxLayout
        options, pictures = [], 0
        for info, start in embedded:
            for st in info["subs"]:
                if not st["text"]:
                    pictures += 1
                    continue
                lang = self.LANGS.get(st["language"].lower(), st["language"] if st["language"] not in ("", "und") else "")
                kind = "ASS, с оформлением" if st["codec"] in ("ass", "ssa") else "текст"
                name = " · ".join(x for x in (lang.capitalize() or ("" if st["title"] else f"Дорожка {len(options) + 1}"),
                                              st["title"], kind) if x)
                if len(embedded) > 1:
                    name = os.path.basename(info["path"]) + " — " + name
                options.append((name, info["path"], st["index"], start))
        if not options:
            if pictures:
                self.toast("В видео есть субтитры картинками (PGS/VobSub) — вставить их как текст пока нельзя.")
            return
        dialog = QDialog(self)
        dialog.setWindowTitle(APP_NAME)
        box = QVBoxLayout(dialog)
        box.addWidget(QLabel("В файле видео есть свои субтитры. Вставить их?"))
        combo = QComboBox()
        for name, *_rest in options:
            combo.addItem(name)
        box.addWidget(combo)
        if pictures:
            note = QLabel(f"Ещё дорожек картинками (PGS/VobSub): {pictures} — их как текст не вставить.")
            note.setObjectName("progressDetail")
            box.addWidget(note)
        buttons = QDialogButtonBox()
        buttons.addButton("Вставить", QDialogButtonBox.ButtonRole.AcceptRole)
        buttons.addButton("Не нужно", QDialogButtonBox.ButtonRole.RejectRole)
        buttons.accepted.connect(dialog.accept)
        buttons.rejected.connect(dialog.reject)
        box.addWidget(buttons)
        if dialog.exec() != QDialog.DialogCode.Accepted:
            return
        _name, path, index, start = options[combo.currentIndex()]
        from .media import extract_subs
        try:
            ext, text = extract_subs(path, index)
        except Exception as exc:  # noqa: BLE001
            humane.message_box(self, APP_NAME, "Не удалось достать субтитры из видео.", exc)
            return
        folder = os.path.join(APP_DIR, "cache", "embedded")
        os.makedirs(folder, exist_ok=True)
        out = os.path.join(folder, f"{os.path.splitext(os.path.basename(path))[0]}.{index}.{ext}")
        with open(out, "w", encoding="utf-8-sig") as f:
            f.write(text)
        self.import_subs(out, offset=start)

    def dragEnterEvent(self, e) -> None:
        if e.mimeData().hasUrls():
            e.acceptProposedAction()

    def dropEvent(self, e) -> None:
        self._open_paths([u.toLocalFile() for u in e.mimeData().urls() if u.isLocalFile()])

    def _open_paths(self, paths: list[str]) -> None:
        projects = [p for p in paths if p.lower().endswith(".lassubbik")]
        subs = [p for p in paths if is_subs(p)]
        if projects:
            self.open_project(projects[0])
        elif subs:
            self.import_subs(subs[0])
        else:
            self.import_files([p for p in paths if is_video(p) or is_audio(p) or is_image(p)])

    # ---------- файл проекта ----------
    def _confirm_discard(self) -> bool:
        if not self.dirty:
            return True
        if self.settings.always_save and self.project.path:      # «Всегда сохранять» — без вопроса
            return self.save()
        box = QMessageBox(self)
        box.setWindowTitle(APP_NAME)
        box.setText("Сохранить изменения в проекте?")
        always = QCheckBox("Всегда сохранять, не спрашивать")
        always.setToolTip("Выключить можно в меню «Файл» → «Сохранять без вопроса».")
        box.setCheckBox(always)
        save = box.addButton("Сохранить", QMessageBox.ButtonRole.AcceptRole)
        discard = box.addButton("Не сохранять", QMessageBox.ButtonRole.DestructiveRole)
        box.addButton("Отмена", QMessageBox.ButtonRole.RejectRole)
        box.exec()
        if box.clickedButton() is save:
            if always.isChecked():
                self.settings.always_save = True
                self.settings.save()
            return self.save()
        return box.clickedButton() is discard

    def open_dialog(self) -> None:
        if self.tasks.busy:
            self.toast(f"Идёт «{self.tasks.title}». Другой проект можно открыть, когда она закончится.")
            return
        if not self._confirm_discard():
            return
        path, _ = QFileDialog.getOpenFileName(self, "Открыть проект", "", OPEN_FILTER)
        if path:
            self.open_project(path, confirmed=True)

    def open_project(self, path: str, confirmed: bool = False) -> None:
        if self.tasks.busy:                      # результат фоновой задачи лёг бы в чужой проект
            self.toast(f"Идёт «{self.tasks.title}». Другой проект можно открыть, когда она закончится.")
            return
        if not confirmed and not self._confirm_discard():
            return
        from . import bundle
        if bundle.is_bundle(path):               # собранный проект: сначала распаковываем, потом открываем, что внутри
            self.tasks.run("Распаковка проекта", bundle.unpack, path,
                           on_done=lambda inner: QTimer.singleShot(0, lambda: self.open_project(inner, confirmed=True)))
            return
        self.transport.pause()
        self._flush_saves()                      # прежний проект мог ещё дописываться на диск
        self._remember_view()                    # уходим из прежнего проекта — запоминаем, где в нём остановились
        if bundle.install_fonts(path, FONTS_DIR):    # шрифты, приехавшие с проектом, — до того как рисовать текст
            load_installed()
        backup = self.project.snapshot()
        try:
            self.project.load(path)
        except Exception as exc:  # noqa: BLE001
            self.project.restore(backup)
            humane.message_box(self, APP_NAME, "Не удалось открыть проект.", exc)
            return
        self.undo_stack.clear()
        self.redo_stack.clear()
        self.timeline.select(None)
        moved = self._migrate_meshes()           # деформации из первых сборок — в новый вид записи
        self._project_changed()
        self.dirty = moved
        self._refresh_ui()
        self.timeline.zoom_to_fit()
        self.view.reset_zoom()                   # другой проект — приближение видео сбрасывается
        self.transport.seek(0, sound=False)
        self._restore_view(path)                 # курсор, масштаб и прокрутка таймлайна — как при прошлом закрытии
        self.cache.forget()
        self._prepare_audio()
        self._remember_recent(path)
        missing = sorted({c.name for t in self.project.tracks for c in t.clips
                          if getattr(c, "path", None) and not os.path.exists(c.path)})
        added = bundle.merge_presets(getattr(self.project, "shared_presets", {}), self.settings.presets)
        if added:                                # стили из собранного проекта — в общий список пресетов
            self.settings.save()
            self.subs_panel._sync_preset_combo()
            self.toast("Добавлены стили из проекта: " + ", ".join(added))
        if missing:
            QMessageBox.warning(self, APP_NAME, "Не найдены исходные файлы:\n" + "\n".join(missing))

    # ---------- где остановились в проекте ----------
    VIEWS_KEPT = 40

    @staticmethod
    def _view_key(path: str) -> str:
        return os.path.normcase(os.path.abspath(path))

    def _remember_view(self) -> None:
        """Запоминает для открытого проекта курсор времени, масштаб и прокрутку таймлайна, режим и выбранный клип."""
        if not self.project.path or self.project.is_empty:
            return
        key = self._view_key(self.project.path)
        self.settings.views.pop(key, None)       # свежая запись — в конец: старые проекты вытесняются первыми
        self.settings.views[key] = {
            "t": int(self.transport.shown_t), "pps": round(float(self.timeline.pps), 4),
            "scroll": round(float(self.timeline.scroll), 1), "vscroll": round(float(self.timeline.vscroll), 1),
            "mode": int(self.tabs.currentIndex()), "selected": self.timeline.selected or ""}
        while len(self.settings.views) > self.VIEWS_KEPT:
            self.settings.views.pop(next(iter(self.settings.views)))

    def _restore_view(self, path: str) -> None:
        from .timeline import MAX_PPS, MIN_PPS
        view = self.settings.views.get(self._view_key(path))
        if not view:
            return
        try:
            timeline = self.timeline
            timeline.pps = max(MIN_PPS, min(MAX_PPS, float(view.get("pps", timeline.pps))))
            timeline.scroll = 0.0
            timeline.set_scroll(float(view.get("scroll", 0)))
            timeline.set_vscroll(float(view.get("vscroll", 0)))
            timeline.viewChanged.emit()
            timeline.update()
            mode = int(view.get("mode", 0))
            if mode in dict((i, t) for t, i in MODES):
                self.set_mode(mode)
            selected = view.get("selected")
            if selected and self.project.find(selected):
                timeline.select(selected)
            t = int(max(0, min(self.project.duration, int(view.get("t", 0)))))
            self.transport.seek(t, sound=False)
        except (TypeError, ValueError):
            pass                                 # запись испорчена — проект просто открывается с начала

    # ---------- кадр в картинку и проект в архив ----------
    def _file_stem(self) -> str:
        return os.path.splitext(os.path.basename(self.project.path))[0] if self.project.path else "проект"

    def save_frame(self) -> None:
        """Кадр под курсором времени — в PNG, в полном размере видео и со всем, что попадёт в рендер."""
        if self.project.duration <= 0:
            self.toast("Сначала добавьте видео.")
            return
        if self.tasks.busy:
            self.toast(f"Идёт «{self.tasks.title}». Кадр можно сохранить, когда она закончится.")
            return
        self.transport.pause()
        t = self.transport.shown_t
        stamp = fmt_time(t, millis=True).replace(":", "-").replace(".", "-")
        folder = self.settings.frame_dir if os.path.isdir(self.settings.frame_dir) else \
            (os.path.dirname(self.project.path) if self.project.path else "")
        path, _ = QFileDialog.getSaveFileName(self, "Сохранить кадр", os.path.join(folder, f"{self._file_stem()} {stamp}.png"),
                                              "Картинка PNG (*.png)")
        if not path:
            return
        if not path.lower().endswith(".png"):
            path += ".png"
        self.settings.frame_dir = os.path.dirname(path)
        self.settings.save()
        self._render_still(t, path, "Сохранение кадра", lambda out: self.toast(f"Кадр сохранён: {os.path.basename(out)}"))

    def bundle_project(self) -> None:
        """Проект со всеми файлами, шрифтами и стилями — в один архив для другого компьютера."""
        from . import bundle
        if self.project.is_empty:
            self.toast("В проекте пока ничего нет.")
            return
        if self.tasks.busy:
            self.toast(f"Идёт «{self.tasks.title}». Проект можно собрать, когда она закончится.")
            return
        data = self.project.to_dict()
        sources = bundle.media_paths(data)
        size = sum(os.path.getsize(p) for p in sources if os.path.isfile(p))
        folder = self.settings.bundle_dir if os.path.isdir(self.settings.bundle_dir) else \
            (os.path.dirname(self.project.path) if self.project.path else "")
        name = self._file_stem()
        path, _ = QFileDialog.getSaveFileName(self, f"Собрать проект в архив (примерно {fmt_size(size)})",
                                              os.path.join(folder, name + ".zip"), "Архив (*.zip)")
        if not path:
            return
        if not path.lower().endswith(".zip"):
            path += ".zip"
        self.settings.bundle_dir = os.path.dirname(path)
        self.settings.save()
        fonts = files_for(bundle.font_families(data))
        presets = bundle.used_presets(data, self.settings.presets)
        self.tasks.run("Сборка проекта", bundle.collect, data, name, path, fonts, presets,
                       on_done=self._bundled, background=True)

    def _bundled(self, info: dict) -> None:
        parts = [plural(info["files"], "файл", "файла", "файлов")]
        if info["fonts"]:
            parts.append(plural(info["fonts"], "шрифт", "шрифта", "шрифтов"))
        text = f"Проект собран: {os.path.basename(info['path'])}, {fmt_size(info['size'])} ({', '.join(parts)})."
        if info["missing"]:
            QMessageBox.warning(self, APP_NAME, text + "\n\nЭти файлы не найдены и в архив не попали:\n" + "\n".join(info["missing"]))
        else:
            self.toast(text + " Открывается через «Открыть проект».")
        self._notify("Проект собран", os.path.basename(info["path"]))

    def save(self) -> bool:
        return self._save_to(self.project.path) if self.project.path else self.save_as()

    def save_as(self) -> bool:
        path, _ = QFileDialog.getSaveFileName(self, "Сохранить проект", self.project.path or "проект.lassubbik", PROJECT_FILTER)
        if not path:
            return False
        if not path.lower().endswith(".lassubbik"):
            path += ".lassubbik"
        return self._save_to(path)

    def _save_to(self, path: str, quiet: bool = False) -> bool:
        try:
            snap = self.project.snapshot()
        except Exception:  # noqa: BLE001 — снимок не получился: сохраняем по-старому, сразу
            snap = None
        if snap is None:
            try:
                self.project.save(path)
            except OSError as exc:
                humane.message_box(self, APP_NAME, "Не удалось сохранить проект.", exc)
                return False
        else:
            # окно делает только снимок (миллисекунды), а текст файла и запись на диск — в фоне (saver.py)
            self.project.path = path
            self.saver.write(path, snap, lambda project: project.dumps())
        self.dirty = False
        self._drop_autosave()
        self._refresh_ui()
        if quiet:                                # автосохранение после каждого действия: без сообщений и лишней записи
            return True
        self._remember_view()                    # заодно — где остановились: не пропадёт, даже если программа вылетит
        self._remember_recent(path)
        self.statusBar().showMessage("Проект сохранён", 3000)
        return True

    def _save_failed(self, path: str, error: str) -> None:
        """Фоновая запись не удалась (нет места, диск отключён, файл занят)."""
        if not self.saver.claim(path):
            return                               # об этой ошибке уже сказали (см. _flush_saves)
        self._tell_save_failed(path, error)

    def _tell_save_failed(self, path: str, error: str) -> bool:
        if os.path.normcase(path) == os.path.normcase(AUTOSAVE_PATH):
            return False                         # автосохранение — служебное, о нём не шумим
        self.dirty = True
        self._refresh_ui()
        humane.message_box(self, APP_NAME, "Не удалось сохранить проект. Он остался несохранённым — сохраните его ещё раз, "
                           "можно в другое место («Файл» → «Сохранить как…»).", error)
        return True

    def _flush_saves(self) -> bool:
        """Дождаться, пока проект допишется на диск. True — всё записано; False — запись не удалась (об этом сказано)."""
        failed = False
        for path, error in self.saver.flush():
            failed = self._tell_save_failed(path, error) or failed
        return not failed

    # ---------- загрузки в фоне ----------
    def _dl_show(self) -> None:
        d = self.downloads
        if d.busy:
            more = len(d.titles()) - 1
            text = "Останавливаю загрузку…" if d.cancelling else f"⬇ {d.title} · {d.percent} %" + (f"  (+{more})" if more else "")
            self.status_dl.setText(text)
            self.status_dl.setToolTip((d.detail + "\n" if d.detail else "") + "Щелчок — отменить загрузку")
            self.status_dl.setProperty("ready", False)
        elif self._dl_ready:
            self.status_dl.setText(f"✓ Скачано · {self._dl_ready[1]} ▸")
            self.status_dl.setToolTip(f"{self._dl_ready[0]}: скачано. Щелчок — {self._dl_ready[1].lower()}")
            self.status_dl.setProperty("ready", True)
        self.status_dl.setVisible(d.busy or self._dl_ready is not None)
        self.status_dl.style().unpolish(self.status_dl)
        self.status_dl.style().polish(self.status_dl)

    def _dl_done(self, title: str, label, action) -> None:
        """Скачалось то, что было нужно для действия: предлагаем его продолжить (label None — продолжаем сами)."""
        if label is None:
            action()
            return
        self._dl_ready = (title, label, action)
        self._dl_show()
        self.toast_box.show_action(f"{title}: скачано.", label, self._dl_continue, seconds=30)

    def _dl_continue(self) -> None:
        ready, self._dl_ready = self._dl_ready, None
        self._dl_show()
        if ready is not None:
            ready[2]()

    def _dl_menu(self) -> None:
        menu = QMenu(self)
        if self.downloads.busy:
            for t in self.downloads.titles()[1:]:
                menu.addAction(f"В очереди: {t}").setEnabled(False)
            menu.addAction("Отменить загрузку", self.downloads.cancel)
        if self._dl_ready is not None:
            if self.downloads.busy:
                menu.addSeparator()
            menu.addAction(self._dl_ready[1], self._dl_continue)
            menu.addAction("Не нужно", lambda: (setattr(self, "_dl_ready", None), self._dl_show()))
        menu.exec(self.status_dl.mapToGlobal(self.status_dl.rect().topLeft()) - QPoint(0, menu.sizeHint().height()))

    def _subs_preview(self) -> None:
        """Стиль или текст изменены для показа (без шага отмены) — перерисовать текст на видео."""
        self._show_sub_at(self.transport.shown_t)     # заново берёт текст и стиль у реплик
        for item in self.sub_items:
            item.update()
        if self.project.subs_mode == "ass":
            self.ass_layer.refresh()

    def _task_failed(self, title: str, message: str) -> None:
        if self._away():                         # окно свёрнуто — об ошибке скажет и Windows
            self._notify(f"{APP_NAME}: {title} — не получилось", humane.plain(message)[:180], error=True)
        humane.message_box(self, APP_NAME, f"{title}: не получилось.", message)

    def closeEvent(self, e) -> None:
        if self.tasks.busy:
            self.tasks.restore()                 # свёрнутая задача: показываем её окно — там можно отменить
            e.ignore()
            return
        if self.downloads.busy:
            if not self._ask(f"Идёт загрузка: {self.downloads.title}. Прервать её и закрыть программу?\n\n"
                             "В следующий раз загрузка продолжится с того же места.", yes="Закрыть"):
                e.ignore()
                return
            self.downloads.cancel()
            self.downloads.wait(5000)
        self._flush_saves()                      # если недавняя запись не удалась — проект снова «изменён», ниже спросим
        if self._confirm_discard():
            if not self._flush_saves():          # проект не записался — программу не закрываем, чтобы не потерять работу
                e.ignore()
                return
            self.bg.set_enabled(False)
            self.bg.wait_idle(5)                 # фоновый кусок останавливается и отпускает FFmpeg и файлы
            self.transport.pause()
            self._finish_text_edit(save=False)
            self._drop_autosave()                # закрылись по-хорошему — восстанавливать нечего
            self._remember_view()
            self._remember_layout()
            self.settings.save()
            self.lag.stop()                      # журнал лагов дописывается на диск
            self.saver.flush()
            e.accept()
        else:
            e.ignore()
