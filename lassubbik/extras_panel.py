"""Разделы «Водяной знак» и «Обложка» в правой панели. Настройки появляются, когда включена галочка."""
from __future__ import annotations

import os

from PySide6.QtCore import Qt, Signal
from PySide6.QtGui import QFont, QPixmap
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QFontComboBox, QFileDialog, QGridLayout, QHBoxLayout, QLabel, QLineEdit, QPushButton, QSlider, QSpinBox, QVBoxLayout, QWidget,
)

from .widgets import JumpSlider, panel_header
from .color_picker import ColorButton
from .fonts_menu import FontField
from .project import Project, fmt_time
from .settings import Settings

IMAGE_FILTER = "Картинки (*.png *.jpg *.jpeg *.webp *.bmp);;Все файлы (*)"


class ExtrasPanel(QWidget):
    aboutToChange = Signal()
    changed = Signal()
    captureFrameRequested = Signal()
    coverGptRequested = Signal()             # «Нарисовать в ChatGPT» — по кадру под курсором
    fontMenuRequested = Signal()

    # галочка эффекта → поля, которые без неё серые
    EFFECTS = {"outline_on": ("outline", "outline_color"), "shadow": ("shadow_offset", "shadow_color"),
               "box": ("box_opacity", "box_color", "box_pad", "box_radius"), "glow": ("glow_strength", "glow_color", "glow_size")}

    def __init__(self, project: Project, settings: Settings) -> None:
        super().__init__()
        self.project, self.settings = project, settings
        self._loading = False
        self._merge: str | None = None      # правки одного поля подряд — один шаг отмены
        root = QVBoxLayout(self)
        root.setContentsMargins(12, 10, 12, 6)
        root.setSpacing(8)
        title = QLabel("Оформление ролика")             # теперь это раздел панели «Монтаж»
        title.setObjectName("sectionTitle")
        root.addWidget(title)
        title.hide()                                    # заголовок «Оформление» уже есть у самой панели
        self.count_label = QLabel()

        # ---------- водяной знак ----------
        self.wm_on = QCheckBox("Водяной знак")
        self.wm_on.clicked.connect(self._wm_toggled)
        root.addWidget(self.wm_on)
        self.wm_box = QWidget()
        grid = QGridLayout(self.wm_box)
        grid.setContentsMargins(0, 0, 0, 0)
        grid.setHorizontalSpacing(8)
        grid.setVerticalSpacing(6)
        self.wm_text = QLineEdit()
        self.wm_text.setPlaceholderText("Текст, например ссылка на канал")
        self.wm_text.textEdited.connect(lambda text: self._wm_set("text", text, top=True))
        self.wm_text.editingFinished.connect(lambda: setattr(self, "_merge", None))
        self.wm_size, size_bar = self._slider(8, 2000, (8, 200), lambda v, m: self._wm_set("size", v, merge=m))
        self.wm_opacity, opacity_bar = self._slider(0, 100, (0, 100), lambda v, m: self._wm_set("opacity", v, merge=m), " %")
        self.wm_color = ColorButton("Цвет водяного знака", settings)
        self.wm_color.editStarted.connect(lambda: setattr(self, "_merge", None))
        self.wm_color.colorChanged.connect(lambda v: self._wm_set("color", v, merge=True))
        grid.addWidget(QLabel("Текст"), 0, 0)
        grid.addWidget(self.wm_text, 0, 1, 1, 3)
        # шрифт и то же оформление, что у субтитров
        self.wm_font = FontField()
        self.wm_font.menuRequested.connect(lambda: self.fontMenuRequested.emit())
        self.wm_font.setEditable(False)
        self.wm_font.setSizeAdjustPolicy(QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon)
        self.wm_font.setMinimumContentsLength(8)
        # только выбор самим пользователем: список может сам сменить строку, когда в программу добавляются шрифты
        self.wm_font.activated.connect(lambda _i: self._wm_set("font", self.wm_font.currentFont().family(), merge=False))
        font_row = QHBoxLayout()
        font_row.addWidget(self.wm_font, 1)
        grid.addWidget(QLabel("Шрифт"), 1, 0)
        grid.addLayout(font_row, 1, 1, 1, 3)
        self.checks: dict[str, QCheckBox] = {}
        self.spins: dict[str, QSpinBox] = {}
        self.bars: dict[str, QSlider] = {}
        self.colors: dict[str, ColorButton] = {}
        self.labels: dict[str, QLabel] = {}

        def check(text: str, key: str) -> QCheckBox:
            box = self.checks[key] = QCheckBox(text)
            box.clicked.connect(lambda on, k=key: (self._wm_set(k, bool(on), merge=False), self._update_enabled()))
            return box

        def colour(title: str, key: str) -> ColorButton:
            btn = self.colors[key] = ColorButton(title, settings)
            btn.editStarted.connect(lambda: setattr(self, "_merge", None))
            btn.colorChanged.connect(lambda v, k=key: self._wm_set(k, v, merge=True))
            return btn

        def row(r: int, label, key: str, lo: int, hi: int, bar_range: tuple[int, int], suffix: str = "", extra=None) -> None:
            self.spins[key], self.bars[key] = self._slider(lo, hi, bar_range, lambda v, m, k=key: self._wm_set(k, v, merge=m), suffix)
            if isinstance(label, str):
                child = label.startswith(" ")          # подчинённая настройка — с отступом под названием главной
                label = self.labels[key] = QLabel(label.strip())
                if child:
                    label.setStyleSheet("padding-left: 26px;")
            grid.addWidget(label, r, 0)
            grid.addWidget(self.bars[key], r, 1)
            grid.addWidget(self.spins[key], r, 2)
            if extra is not None:
                grid.addWidget(extra, r, 3)

        flags = QHBoxLayout()
        flags.setSpacing(18)
        flags.addWidget(check("Жирный", "bold"))
        flags.addWidget(check("Курсив", "italic"))
        flags.addStretch(1)
        grid.addLayout(flags, 2, 1, 1, 3)
        grid.addWidget(QLabel("Размер"), 3, 0)
        grid.addWidget(size_bar, 3, 1)
        grid.addWidget(self.wm_size, 3, 2)
        grid.addWidget(self.wm_color, 3, 3)
        grid.addWidget(QLabel("Непрозрачность"), 4, 0)
        grid.addWidget(opacity_bar, 4, 1)
        grid.addWidget(self.wm_opacity, 4, 2)
        row(5, check("Обводка", "outline_on"), "outline", 0, 300, (0, 40), extra=colour("Цвет обводки", "outline_color"))
        row(6, check("Тень", "shadow"), "shadow_offset", 0, 300, (0, 40), extra=colour("Цвет тени", "shadow_color"))
        row(7, check("Фон", "box"), "box_opacity", 0, 100, (0, 100), " %", extra=colour("Цвет фона", "box_color"))
        row(8, "   поля", "box_pad", 0, 600, (0, 120))
        row(9, "   скругление", "box_radius", 0, 600, (0, 80))
        row(10, check("Сияние", "glow"), "glow_strength", 0, 100, (0, 100), " %", extra=colour("Цвет сияния", "glow_color"))
        row(11, "   ширина", "glow_size", 0, 500, (0, 80))
        row(12, "Между буквами", "letter_spacing", -50, 500, (-20, 100))
        row(13, "Поворот", "rotation", -180, 180, (-180, 180), "°")
        self.wm_corners = QCheckBox("Переходить из угла в угол каждые")
        self.wm_corners.setToolTip("Знак по очереди встаёт в правый нижний, левый нижний, левый верхний и правый верхний угол.")
        self.wm_corners.clicked.connect(lambda on: self._wm_set("corners", bool(on), top=True, merge=False))
        self.wm_every = QSpinBox()
        self.wm_every.setRange(1, 3600)
        self.wm_every.setSuffix(" с")
        self.wm_every.setFixedWidth(74)
        self.wm_every.setKeyboardTracking(False)
        self.wm_every.valueChanged.connect(lambda v: self._wm_set("every", int(v), top=True, merge=False))
        corner_row = QHBoxLayout()
        corner_row.addWidget(self.wm_corners)
        corner_row.addWidget(self.wm_every)
        corner_row.addStretch(1)
        grid.addLayout(corner_row, 14, 0, 1, 4)
        self.wm_hint = QLabel()
        self.wm_hint.setObjectName("progressDetail")
        self.wm_hint.setWordWrap(True)
        grid.addWidget(self.wm_hint, 15, 0, 1, 4)
        self.playhead = 0                       # курсор времени: от этого кадра знак повторяет движение трекера
        self.wm_tracker = QComboBox()
        self.wm_tracker.setToolTip("Знак едет, крутится и растёт вместе с трекером (маска «Трекер» на дорожке масок)")
        self.wm_tracker.activated.connect(self._wm_attach)
        grid.addWidget(QLabel("За трекером"), 16, 0)
        grid.addWidget(self.wm_tracker, 16, 1, 1, 3)
        grid.setColumnStretch(1, 1)
        for r in range(15):
            grid.setRowMinimumHeight(r, 28)
        root.addWidget(self.wm_box)

        # ---------- обложка ----------
        root.addSpacing(8)
        self.cover_on = QCheckBox("Обложка — первый кадр ролика")
        self.cover_on.clicked.connect(self._cover_toggled)
        root.addWidget(self.cover_on)
        self.cover_box = QWidget()
        col = QVBoxLayout(self.cover_box)
        col.setContentsMargins(0, 0, 0, 0)
        col.setSpacing(6)
        row = QHBoxLayout()
        from_file = QPushButton("Картинка с компьютера…")
        from_frame = QPushButton("Взять текущий кадр")
        from_frame.setToolTip("Кадр под курсором времени — таким, каким он будет в готовом видео: с субтитрами, масками и картинками")
        for btn in (from_file, from_frame):
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            row.addWidget(btn)
        from_file.clicked.connect(self._pick_image)
        from_frame.clicked.connect(self.captureFrameRequested.emit)
        col.addLayout(row)
        gpt = QPushButton("Нарисовать в ChatGPT…")
        gpt.setToolTip("Кадр под курсором времени (без субтитров) и готовый промт уходят в буфер обмена, открывается "
                       "ChatGPT. Нарисованную картинку можно сразу вставить обложкой.\nПромт меняется в настройках: "
                       "«Промты для ChatGPT».")
        gpt.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        gpt.clicked.connect(self.coverGptRequested.emit)
        col.addWidget(gpt)
        self.thumb = QLabel()
        self.thumb.setFixedHeight(112)
        self.thumb.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.thumb.setObjectName("coverThumb")
        col.addWidget(self.thumb)
        note = QLabel("Картинка встанет самым первым кадром готового видео — сайты обычно берут его как превью.")
        note.setObjectName("progressDetail")
        note.setWordWrap(True)
        col.addWidget(note)
        root.addWidget(self.cover_box)
        self.reload()

    def _slider(self, lo: int, hi: int, bar_range: tuple[int, int], apply, suffix: str = ""):
        spin = QSpinBox()
        spin.setRange(lo, hi)
        spin.setSuffix(suffix)
        spin.setFixedWidth(74)
        spin.setKeyboardTracking(False)
        bar = JumpSlider(Qt.Orientation.Horizontal)
        bar.setRange(*bar_range)
        bar.setFocusPolicy(Qt.FocusPolicy.NoFocus)

        def from_spin(value: int) -> None:
            bar.blockSignals(True)
            bar.setValue(value)
            bar.blockSignals(False)
            if not self._loading:
                apply(value, bar.isSliderDown())

        bar.sliderPressed.connect(lambda: setattr(self, "_merge", None))
        bar.valueChanged.connect(spin.setValue)
        spin.valueChanged.connect(from_spin)
        return spin, bar

    # ---------- водяной знак ----------
    def _default_position(self) -> None:
        """Первое включение: ставим знак в правый нижний угол."""
        style = self.project.watermark["style"]
        if style.get("offset_x", 0) == 0 and style.get("margin") == 30:
            half_width = self.project.width / max(1, self.project.height) * 1080 / 2
            style["offset_x"] = int(half_width - 240)

    def _wm_toggled(self, on: bool) -> None:
        self.aboutToChange.emit()
        self.project.watermark["on"] = on
        if on:
            self._default_position()
        self.changed.emit()
        if on and not self.project.watermark["text"]:
            self.wm_text.setFocus()

    def _wm_set(self, key: str, value, merge: bool | None = None, top: bool = False) -> None:
        """merge=True — правки подряд одного поля считаются одним шагом отмены (ползунок, набор текста)."""
        if self._loading:
            return
        target = self.project.watermark if top else self.project.watermark["style"]
        if target.get(key) == value:
            return
        if merge is None:
            merge = top
        if not (merge and self._merge == key):
            self.aboutToChange.emit()
        self._merge = key if merge else None
        target[key] = value
        self.changed.emit()

    def _wm_attach(self, _index: int = 0) -> None:
        tracker_id = self.wm_tracker.currentData()
        wm = self.project.watermark
        if (wm.get("attach") or {}).get("to") == tracker_id:
            return
        self.aboutToChange.emit()
        self._merge = None
        if tracker_id:
            self.project.attach_to(wm, tracker_id, self.playhead)
        else:
            wm["attach"] = None
        self.changed.emit()

    def apply_font(self, family: str) -> None:
        """Шрифт из меню шрифтов."""
        self._wm_set("font", family, merge=False)
        self.reload()

    def _update_enabled(self) -> None:
        style = self.project.watermark["style"]
        for switch, keys in self.EFFECTS.items():
            on = bool(style.get(switch, True))
            for key in keys:
                for widget in (self.spins.get(key), self.bars.get(key), self.colors.get(key), self.labels.get(key)):
                    if widget is not None:
                        widget.setEnabled(on)

    # ---------- обложка ----------
    def _cover_toggled(self, on: bool) -> None:
        self.aboutToChange.emit()
        self.project.cover["on"] = on
        self.changed.emit()

    def _pick_image(self) -> None:
        path, _ = QFileDialog.getOpenFileName(self, "Картинка для обложки", "", IMAGE_FILTER)
        if path:
            self.set_cover(path)

    def set_cover(self, path: str) -> None:
        self.aboutToChange.emit()
        self.project.cover = {"on": True, "path": os.path.abspath(path)}
        self.changed.emit()

    # ---------- показ ----------
    def reload(self) -> None:
        self._loading = True
        wm, style = self.project.watermark, self.project.watermark["style"]
        self.wm_on.setChecked(wm["on"])
        self.wm_box.setVisible(wm["on"])
        if self.wm_text.text() != wm["text"] and not self.wm_text.hasFocus():
            self.wm_text.setText(wm["text"])
        self.wm_size.setValue(int(style["size"]))
        self.wm_opacity.setValue(int(style.get("opacity", 100)))
        self.wm_color.set_color(style["color"])
        self.wm_font.setCurrentFont(QFont(style["font"]))
        for key, box in self.checks.items():
            box.setChecked(bool(style.get(key, False)))
        for key, spin in self.spins.items():
            spin.setValue(int(style.get(key, 0)))
        for key, btn in self.colors.items():
            btn.set_color(style.get(key, "#000000"))
        self._update_enabled()
        self.wm_corners.setChecked(wm["corners"])
        self.wm_every.setValue(int(wm["every"]))
        self.wm_every.setEnabled(wm["corners"])
        self.wm_tracker.clear()
        self.wm_tracker.addItem("Не прицеплен", None)
        for tr in self.project.trackers:
            self.wm_tracker.addItem(f"⌖ {fmt_time(tr.start)} – {fmt_time(tr.end)}" + (f" · {tr.base_name}" if tr.fill != "tracker" else ""), tr.id)
        self.wm_tracker.setCurrentIndex(max(0, self.wm_tracker.findData((wm.get("attach") or {}).get("to"))))
        self.wm_tracker.setEnabled(not wm["corners"])
        self.wm_hint.setText("Положение выбирается само, оформление берётся из настроек выше." if wm["corners"] else
                             "Положение: перетащите надпись прямо на видео. За углы меняется размер, за кружок — поворот.")
        cover = self.project.cover
        self.cover_on.setChecked(cover["on"])
        self.cover_box.setVisible(cover["on"])
        # картинка обложки (часто кадр 4K) — с диска и уменьшается только когда она другая: панель обновляется после
        # каждой правки, и раньше обложка каждый раз заново читалась и сжималась (100–200 мс на любое движение)
        path = cover["path"]
        try:
            stamp = (path, os.path.getmtime(path), os.path.getsize(path)) if path else (path,)
        except OSError:
            stamp = (path, None)
        if stamp != getattr(self, "_thumb_for", None):
            self._thumb_for = stamp
            pixmap = QPixmap(path) if path and stamp[1] is not None else QPixmap()
            if pixmap.isNull():
                self.thumb.setPixmap(QPixmap())
                self.thumb.setText("Картинка не выбрана" if not path else "Файл картинки не найден")
            else:
                self.thumb.setText("")
                self.thumb.setPixmap(pixmap.scaled(320, 108, Qt.AspectRatioMode.KeepAspectRatio,
                                                   Qt.TransformationMode.SmoothTransformation))
        self._loading = False
