"""Вкладка «Маски»: рисование новых масок, список и настройки выбранной."""
from __future__ import annotations

from PySide6.QtCore import QSize, Qt, Signal
from PySide6.QtGui import QColor
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QGridLayout, QHBoxLayout, QLabel, QListWidget, QListWidgetItem, QMenu, QPushButton, QSlider, QSpinBox,
    QVBoxLayout, QWidget,
)

from .icons import icon
from .widgets import SlideGroup, JumpSlider, Segmented, panel_header, plural, seg_box, tween_height
from .color_picker import ColorButton
from .project import EASINGS, Mask, Project, fmt_time, full_box, segment_key
from .settings import Settings

SHAPES = {"rect": "Прямоугольник", "ellipse": "Овал", "poly": "Контур"}
TRACK_MODES = {"object": "Объект", "plane": "Плоскость", "shape": "Форма"}
TRACK_HINTS = {
    "object": "Маска едет за объектом, растёт и уменьшается вместе с ним и поворачивается, если он поворачивается.",
    "plane": "Для вывесок, экранов, листов бумаги: маска держится за плоскость и меняет перспективу вместе с ней. "
             "Сначала включите «Углы» и поставьте четыре угла маски точно по углам вывески.",
    "shape": "Обведите объект рамкой — нейросеть SAM 2 поймёт, что это за объект, и будет следить за его точной формой, "
             "даже если он мнётся, поворачивается, смазан или ненадолго закрыт. Если берёт не то (тень, фон) — "
             "«Точки»: щёлкните по объекту, Ctrl+щелчок по лишнему, и «Проверить на кадре». Один раз скачивается модель (~160 МБ). "
             "На процессоре — около секунды на кадр, на видеокарте NVIDIA — в разы быстрее.",
}
FILLS = {"smart": "Умная заливка", "blur": "Размытие", "color": "Цвет", "tracker": "Трекер"}
# цвет каждого способа — один и тот же в списке, в выборе и на таймлайне: сразу видно, что есть что
FILL_TIPS = {"blur": "Размыть то, что под маской", "smart": "Нейросеть дорисует фон на месте объекта",
             "color": "Закрасить одним цветом", "tracker": "Ничего не закрывает: за ним ездят текст, маски, рисунки"}
FILL_COLORS = {"smart": "#b8742a", "blur": "#4a6fb0", "color": "#6b6b78", "tracker": "#a8467f"}


_FILL_ICONS: dict = {}


def fill_icon(fill: str):
    if fill not in _FILL_ICONS:                  # значков всего четыре — рисуем по одному разу
        _FILL_ICONS[fill] = _fill_icon(fill)
    return _FILL_ICONS[fill]


def _fill_icon(fill: str):
    from PySide6.QtGui import QColor, QIcon, QPainter, QPixmap
    pix = QPixmap(12, 12)
    pix.fill(QColor(0, 0, 0, 0))
    p = QPainter(pix)
    p.setRenderHint(QPainter.RenderHint.Antialiasing)
    p.setPen(QColor(0, 0, 0, 0))
    p.setBrush(QColor(FILL_COLORS.get(fill, "#888888")))
    p.drawRoundedRect(1, 1, 10, 10, 3, 3)
    p.end()
    icon = QIcon()
    for mode in (QIcon.Mode.Normal, QIcon.Mode.Selected, QIcon.Mode.Active):   # в выбранной строке цвет значка не меняется
        icon.addPixmap(pix, mode)
    return icon


class MasksPanel(QWidget):
    aboutToChange = Signal()
    changed = Signal()
    drawRequested = Signal(str)
    maskSelected = Signal(str)
    trackRequested = Signal(bool)        # True — следить назад, к началу маски
    pointsToggled = Signal(bool)         # «Точки»: щелчками по видео подсказать «Форме», что обвести
    pointsCleared = Signal()
    pointsCheck = Signal()               # «Проверить»: найти форму по подсказкам только на этом кадре
    hardsubsRequested = Signal(str)      # где искать вшитые субтитры: bottom, full или draw
    gpuRequested = Signal()              # скачать дополнение, чтобы умная заливка считалась видеокартой

    def __init__(self, project: Project, settings: Settings) -> None:
        super().__init__()
        self.project, self.settings = project, settings
        self.playhead = 0
        self.selected: str | None = None
        self._loading = False
        self._merge: str | None = None
        root = QVBoxLayout(self)
        root.setContentsMargins(14, 12, 14, 12)
        root.setSpacing(8)

        head, self.count_label = panel_header("Чистка кадра")
        root.addLayout(head)
        self.draw_hint = QLabel()
        self.draw_hint.setObjectName("progressDetail")
        self.draw_hint.setWordWrap(True)
        root.addWidget(self.draw_hint)
        # наверху — только формы: новая маска всегда размытие (так все и начинают — видно, где она стоит);
        # чем закрыть — меняется у выбранной маски во вкладке «Вид»
        row = QHBoxLayout()
        row.setSpacing(8)
        self.fill_btn = QPushButton()
        self.fill_btn.setObjectName("fillPicker")
        self.fill_btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.fill_btn.setIconSize(QSize(10, 10))
        self.fill_btn.setMinimumWidth(150)
        self.fill_btn.setToolTip("Чем закрыть эту маску")
        fill_menu = QMenu(self.fill_btn)
        for key in ("blur", "smart", "color", "tracker"):
            act = fill_menu.addAction(fill_icon(key), FILLS[key], lambda k=key: self._fill_chosen(k))
            act.setToolTip(FILL_TIPS[key])
        fill_menu.setToolTipsVisible(True)
        self.fill_btn.setMenu(fill_menu)
        self.draw_buttons: dict[str, QPushButton] = {}
        tips = {"rect": "Прямоугольник", "ellipse": "Овал", "poly": "Контур по точкам",
                "object": "По объекту: обведите предмет рамкой — нейросеть найдёт его точную форму"}
        for shape, name in (("rect", "rect"), ("ellipse", "ellipse"), ("poly", "poly"), ("object", "object")):
            btn = QPushButton()
            btn.setIcon(icon(name))
            btn.setIconSize(QSize(18, 18))
            btn.setToolTip(tips[shape])
            btn.clicked.connect(lambda _=False, s=shape: self.drawRequested.emit(s))
            self.draw_buttons[shape] = btn
        shapes = seg_box(*self.draw_buttons.values())
        shapes_label = QLabel("Обвести")                          # тихая подпись в самой полосе: что делают значки
        shapes_label.setObjectName("segLabel")
        shapes.layout().insertWidget(0, shapes_label)
        SlideGroup(shapes, self.draw_buttons.values())            # выбранная форма — плашка переезжает
        row.addWidget(shapes, 1)
        root.addLayout(row)
        self.set_drawing(None)

        card = QWidget()                        # вшитые субтитры — отдельный блок со своей главной кнопкой
        card.setObjectName("card")
        card.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        card_col = QVBoxLayout(card)
        card_col.setContentsMargins(12, 10, 12, 12)
        card_col.setSpacing(8)
        self.hard_card = card                   # блок живёт во вкладке «Вшитые надписи» под списком масок
        hard_title = QLabel("Вшитые английские субтитры")
        hard_title.setObjectName("sectionTitle")
        hard_title.setStyleSheet("padding-top: 0;")
        card_col.addWidget(hard_title)
        hard = QHBoxLayout()
        where_label = QLabel("Где искать")
        where_label.setFixedWidth(92)
        hard.addWidget(where_label)
        self.hard_where = QComboBox()
        for key, text in (("bottom", "Нижняя половина кадра"), ("full", "Весь кадр"),
                          ("draw", "Обвести место мышью")):
            self.hard_where.addItem(text, key)
        self.hard_where.setSizeAdjustPolicy(QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon)
        self.hard_where.setMinimumWidth(140)
        self.hard_go = self._button("Найти и закрыть", lambda: self.hardsubsRequested.emit(self.hard_where.currentData()))
        self.hard_go.setObjectName("primaryButton")
        hard.addWidget(self.hard_where, 1)
        card_col.addLayout(hard)
        # чем закрыть найденные надписи — задаётся заранее
        how = QHBoxLayout()
        self.hard_fill = QComboBox()            # чем закрыть найденные надписи — свой выбор у этого блока
        for key in ("smart", "blur", "color"):
            self.hard_fill.addItem(fill_icon(key), FILLS[key], key)
            self.hard_fill.setItemData(self.hard_fill.count() - 1, FILL_TIPS[key], Qt.ItemDataRole.ToolTipRole)
        self.hard_fill.setCurrentIndex(max(0, self.hard_fill.findData(settings.hard_fill)))
        self.hard_fill.activated.connect(lambda _i: self._hard_changed())
        self.hard_strength = QSpinBox()
        self.hard_strength.setRange(1, 400)
        self.hard_strength.setFixedWidth(74)
        self.hard_strength.setValue(settings.hard_strength)
        self.hard_strength.setToolTip("Сила размытия")
        self.hard_bar = JumpSlider(Qt.Orientation.Horizontal)
        self.hard_bar.setRange(1, 120)
        self.hard_bar.setValue(settings.hard_strength)
        self.hard_bar.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.hard_bar.valueChanged.connect(self.hard_strength.setValue)
        self.hard_strength.valueChanged.connect(self._hard_changed)
        self.hard_color = ColorButton("Цвет, которым закрыть надписи", settings)
        self.hard_color.set_color(settings.hard_color)
        self.hard_color.colorChanged.connect(lambda _v: self._hard_changed())
        how_label = QLabel("Чем закрыть")
        how_label.setFixedWidth(92)
        how.addWidget(how_label)
        how.addWidget(self.hard_fill, 1)
        card_col.addLayout(how)
        detail = QHBoxLayout()                  # сила размытия или цвет — только для выбранного способа
        self.hard_detail = QLabel()
        self.hard_detail.setFixedWidth(92)
        detail.addWidget(self.hard_detail)
        detail.addWidget(self.hard_bar, 1)
        detail.addWidget(self.hard_strength)
        detail.addWidget(self.hard_color)
        detail.addStretch(0)
        card_col.addLayout(detail)
        card_col.addWidget(self.hard_go)
        self.hard_device = QLabel()
        self.hard_device.setObjectName("progressDetail")
        card_col.addWidget(self.hard_device)
        self._hard_changed()
        hard_hint = QLabel("Программа найдёт надписи, закроет каждую маской выбранным способом и создаст субтитр "
                           "с её текстом. Останется нажать «Перевести».")
        hard_hint.setObjectName("progressDetail")
        hard_hint.setWordWrap(True)
        card_col.addWidget(hard_hint)

        self.list_title = QLabel("Маски")
        self.list_title.setObjectName("sectionTitle")
        root.addWidget(self.list_title)
        self.list_title.hide()                  # сколько масок — уже написано в заголовке панели
        self.list = QListWidget()
        self.list.setObjectName("calmList")     # без рамки и линеек: меньше шума
        self.list.setFixedHeight(128)
        self.list.itemSelectionChanged.connect(self._row_selected)
        self.list.itemChanged.connect(self._row_checked)        # галочка в строке: показать или скрыть маску
        root.addWidget(self.list)

        # настройки выбранной маски — вкладками, как оформление субтитров: Вид · Ключи · Слежение
        self.box = QWidget()
        box_col = QVBoxLayout(self.box)
        box_col.setContentsMargins(0, 0, 0, 0)
        box_col.setSpacing(8)
        tab_row = QWidget()
        tab_row.setObjectName("tabRow")
        tab_row.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        tabs = QHBoxLayout(tab_row)
        tabs.setContentsMargins(0, 0, 0, 0)
        tabs.setSpacing(0)
        box_col.addWidget(tab_row)
        tab_row.hide()                          # вкладок больше нет: «Вид» всегда на виду, остальное сворачивается
        self.mask_tabs: dict[str, tuple[QPushButton, QWidget]] = {}
        grids = {}
        for name, title in (("look", "Вид"), ("keys", "Ключи"), ("track", "Слежение"), ("hard", "Вшитые надписи")):
            btn = QPushButton(title)
            btn.setObjectName("tabButton")
            btn.setCheckable(True)
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            btn.clicked.connect(lambda _=False, n=name: self._open_tab(n))
            tabs.addWidget(btn)
            page = QWidget()
            g = QGridLayout(page)
            g.setContentsMargins(0, 4, 0, 0)
            g.setHorizontalSpacing(8)
            g.setVerticalSpacing(6)
            g.setColumnStretch(1, 1)
            box_col.addWidget(page)
            self.mask_tabs[name] = (btn, page)
            grids[name] = g
        tabs.addStretch(1)
        SlideGroup(tab_row, [b for b, _p in self.mask_tabs.values()], "line")   # полоска переезжает под выбранную вкладку
        grids["hard"].addWidget(self.hard_card, 0, 0, 1, 3)
        grid = grids["look"]
        self.fill = Segmented()
        for key, text in FILLS.items():
            self.fill.addItem(text, key)
            dot = self.fill._group.button(self.fill.count() - 1)
            dot.setIcon(fill_icon(key))
            dot.setIconSize(QSize(10, 10))
        self.fill.activated.connect(lambda _i: self._set_fill(self.fill.currentData()))
        self.strength, self.strength_bar = self._slider(1, 400, (1, 120), "strength")
        self.feather, self.feather_bar = self._slider(0, 200, (0, 60), "feather")
        self.color = ColorButton("Цвет заливки", settings)
        self.color.editStarted.connect(lambda: setattr(self, "_merge", None))
        self.color.colorChanged.connect(lambda v: self._set("color", v, merge=True))
        self.strength_label, self.color_label = QLabel("Сила размытия"), QLabel("Цвет")
        color_hint = QLabel("в окне цвета есть пипетка")
        color_hint.setObjectName("progressDetail")
        self.color_hint = color_hint
        self.fill.hide()
        grid.addWidget(QLabel("Чем закрыть"), 0, 0)
        grid.addWidget(self.fill_btn, 0, 1, 1, 2, Qt.AlignmentFlag.AlignLeft)   # список «Размытие ▾» — здесь, у маски
        grid.addWidget(self.strength_label, 1, 0)
        grid.addWidget(self.strength_bar, 1, 1)
        grid.addWidget(self.strength, 1, 2)
        grid.addWidget(self.color_label, 2, 0)
        grid.addWidget(self.color, 2, 1, Qt.AlignmentFlag.AlignLeft)
        grid.addWidget(color_hint, 2, 1, 1, 2, Qt.AlignmentFlag.AlignRight)
        self.smart_hint = QLabel("Фон на месте объекта дорисовывает нейросеть. В окне просмотра результат появляется "
                                 "на паузе через пару секунд. Рендер с такой маской идёт заметно дольше.")
        self.smart_hint.setObjectName("progressDetail")
        self.smart_hint.setWordWrap(True)
        # умная заливка считается процессором, а видеокарта может — даём ускорить одной кнопкой
        self.gpu_box = QWidget()
        self.gpu_box.setObjectName("card")
        self.gpu_box.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        gpu_row = QHBoxLayout(self.gpu_box)
        gpu_row.setContentsMargins(10, 8, 10, 8)
        self.gpu_note = QLabel("Сейчас считается процессором — это в разы медленнее.")
        self.gpu_note.setWordWrap(True)
        self.gpu_btn = QPushButton("Ускорить видеокартой")
        self.gpu_btn.setObjectName("primaryButton")
        self.gpu_btn.setToolTip("Скачать дополнение (около 25 МБ, один раз), с которым умная заливка и автосубтитры считаются на видеокарте")
        self.gpu_btn.clicked.connect(self.gpuRequested.emit)
        gpu_row.addWidget(self.gpu_note, 1)
        gpu_row.addWidget(self.gpu_btn)
        self.smart_area = QWidget()             # пояснение умной заливки и кнопка ускорения — на месте силы и цвета
        smart_col = QVBoxLayout(self.smart_area)
        smart_col.setContentsMargins(0, 0, 0, 0)
        smart_col.setSpacing(6)
        smart_col.addWidget(self.smart_hint)
        smart_col.addWidget(self.gpu_box)
        grid.addWidget(self.smart_area, 1, 0, 2, 3)
        self.tracker_hint = QLabel("Трекер ничего не закрывает — за ним ездят другие объекты. Обведите им предмет "
                                   "и нажмите «Следить вперёд»; затем правый щелчок по тексту, маске или рисунку на таймлайне "
                                   "→ «Прицепить к трекеру». Они повторят его движение, поворот и размер. "
                                   "Знак цепляется на его панели.")
        self.tracker_hint.setObjectName("progressDetail")
        self.tracker_hint.setWordWrap(True)
        grid.addWidget(self.tracker_hint, 1, 0, 2, 3)
        self.feather_label = QLabel("Мягкий край")
        grid.addWidget(self.feather_label, 3, 0)
        grid.addWidget(self.feather_bar, 3, 1)
        grid.addWidget(self.feather, 3, 2)
        self.tracker_box = QCheckBox("Трекер — за маской могут ездить другие")
        self.tracker_box.setToolTip("Маска закрывает как обычно, а ещё к ней можно прицепить текст, маску, рисунок или знак:\n"
                                    "правый щелчок по ним → «Прицепить к трекеру». Они повторят её движение, поворот и размер.")
        self.tracker_box.toggled.connect(lambda on: self._set("tracker", bool(on)))
        grid.addWidget(self.tracker_box, 4, 0, 1, 3)
        grid.setColumnStretch(1, 1)

        grid = grids["keys"]
        keys = QHBoxLayout()
        self.key_add = self._button("◆  Ключ на этом кадре", self.add_key)
        self.key_remove = self._button("Убрать ключ", self.remove_key)
        keys.addWidget(self.key_add)
        keys.addWidget(self.key_remove)
        keys.addStretch(1)
        self.ease_box = QComboBox()
        for mode, text in EASINGS.items():
            self.ease_box.addItem(text, mode)
        self.ease_box.setToolTip("Плавность: как маска едет от ключа, где стоит курсор, к следующему.\n"
                                 "Ровно — с одной скоростью; Плавно — трогается и останавливается мягко;\n"
                                 "Разгон — сначала медленно; Торможение — к ключу замедляется; Скачком — стоит и перескакивает")
        self.ease_box.activated.connect(lambda _i: self._set_ease(all_keys=False))
        self.ease_all = self._button("Всем", lambda: self._set_ease(all_keys=True))
        self.ease_all.setToolTip("Эту плавность — всем отрезкам маски")
        ease_row = QHBoxLayout()                 # плавность — своей строкой, чтобы ряд кнопок не распирал панель
        ease_row.addWidget(QLabel("Плавность"))
        ease_row.addWidget(self.ease_box, 1)
        ease_row.addWidget(self.ease_all)
        keys_col = QVBoxLayout()
        keys_col.setSpacing(6)
        keys_col.addLayout(keys)
        keys_col.addLayout(ease_row)
        grid.addLayout(keys_col, 0, 0, 1, 3)
        self.keys_hint = QLabel()
        self.keys_hint.setObjectName("progressDetail")
        self.keys_hint.setWordWrap(True)
        grid.addWidget(self.keys_hint, 1, 0, 1, 3)
        grid.setRowStretch(2, 1)
        grid = grids["track"]
        self.track_mode = Segmented()
        for mode, text in TRACK_MODES.items():
            self.track_mode.addItem(text, mode)
        self.track_mode.setCurrentIndex(max(0, self.track_mode.findData(settings.track_mode)))
        self.track_mode.activated.connect(self._track_mode_changed)
        grid.addWidget(self.track_mode, 0, 0, 1, 3)
        tracks = QHBoxLayout()
        self.track_back = self._button("‹  Следить назад", lambda: self.trackRequested.emit(True))
        self.track_fwd = self._button("Следить вперёд  ›", lambda: self.trackRequested.emit(False))
        tracks.addWidget(self.track_back)
        tracks.addWidget(self.track_fwd)
        tracks.addStretch(1)
        self.warp_btn = self._button("Углы", self.toggle_warp)
        self.warp_btn.setCheckable(True)
        self.warp_btn.setToolTip("Четыре угла маски двигаются по отдельности: так маску можно положить на вывеску, "
                                 "экран или лист с перспективой. Повторное нажатие — снова обычная рамка")
        tracks.addWidget(self.warp_btn)
        grid.addLayout(tracks, 1, 0, 1, 3)
        # «Форма»: точками подсказать, что именно в рамке — объект (иначе нейросеть может взять тень или фон)
        self.points_row = QWidget()
        prow = QHBoxLayout(self.points_row)
        prow.setContentsMargins(0, 0, 0, 0)
        self.points_btn = self._button("Точки", lambda: self.pointsToggled.emit(self.points_btn.isChecked()))
        self.points_btn.setCheckable(True)
        self.points_btn.setToolTip("Подсказать нейросети, что обвести: щелчок по объекту — «это он» (зелёная точка), "
                                   "Ctrl+щелчок — «это не он» (красная). Щелчок по точке убирает её.")
        self.points_check = self._button("Проверить на кадре", self.pointsCheck.emit)
        self.points_check.setToolTip("Найти форму только на этом кадре — видно, то ли обведётся, до слежения по всему ролику")
        self.points_clear = self._button("Убрать точки", self.pointsCleared.emit)
        self.points_info = QLabel()
        self.points_info.setObjectName("progressDetail")
        for w in (self.points_btn, self.points_check, self.points_clear):
            prow.addWidget(w)
        prow.addWidget(self.points_info, 1)
        grid.addWidget(self.points_row, 2, 0, 1, 3)
        self.track_hint = QLabel()
        self.track_hint.setObjectName("progressDetail")
        self.track_hint.setWordWrap(True)
        grid.addWidget(self.track_hint, 3, 0, 1, 3)
        grid.setRowStretch(4, 1)
        delete = self._button("Удалить маску", self.delete_selected)
        box_col.addWidget(delete, 0, Qt.AlignmentFlag.AlignLeft)
        self.delete_btn = delete
        delete.hide()                           # удаление — клавишей Delete или правой кнопкой по маске
        # редкое свёрнуто в две строки-раскрывашки; что раскрыто — помним
        self.fold_more = self._fold("Ключи · Слежение", "mask_more")
        self.fold_hard = self._fold("Найти вшитые надписи", "mask_hard")
        self.keys_title, self.track_title = QLabel("Ключи"), QLabel("Слежение")
        for label in (self.keys_title, self.track_title):
            label.setObjectName("sectionTitle")
        box_col.insertWidget(box_col.indexOf(self.mask_tabs["keys"][1]), self.fold_more)
        box_col.insertWidget(box_col.indexOf(self.mask_tabs["keys"][1]), self.keys_title)
        box_col.insertWidget(box_col.indexOf(self.mask_tabs["track"][1]), self.track_title)
        box_col.insertWidget(box_col.indexOf(self.mask_tabs["hard"][1]), self.fold_hard)
        self.mask_tab = "look"
        self._show_tab()
        root.addWidget(self.box)
        root.addStretch(1)
        self.reload()

    def _hard_changed(self, *_a) -> None:
        """Настройки «чем закрыть вшитые субтитры» запоминаются и показывают только нужные поля."""
        fill = self.hard_fill.currentData() or "smart"
        self.hard_bar.blockSignals(True)
        self.hard_bar.setValue(self.hard_strength.value())
        self.hard_bar.blockSignals(False)
        for widget in (self.hard_bar, self.hard_strength):
            widget.setVisible(fill == "blur")
        self.hard_color.setVisible(fill == "color")
        self.hard_detail.setText({"blur": "Сила", "color": "Цвет"}.get(fill, ""))
        self.hard_detail.setVisible(fill != "smart")
        self.settings.hard_fill, self.settings.hard_strength = fill, self.hard_strength.value()
        self.settings.hard_color = self.hard_color.color
        self.settings.save()
        if hasattr(self, "hard_device"):
            from .ocr import choose_device
            self.hard_device.setText("Ищет видеокарта — так на этом компьютере быстрее." if choose_device() != "cpu"
                                     else "Ищет процессор.")

    def _button(self, text: str, slot) -> QPushButton:
        btn = QPushButton(text)
        btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        btn.clicked.connect(lambda: slot())
        return btn

    def gpu_offer(self) -> bool:
        """Есть видеокарта NVIDIA, а подходящего дополнения для неё ещё нет — тогда предлагаем ускорение."""
        from . import gpu_runtime
        kind = gpu_runtime.offer()
        if kind == "cuda":
            if gpu_runtime.dml_ready():
                self.gpu_note.setText("Видеокарта NVIDIA может считать заливку в разы быстрее, чем сейчас.")
            else:
                self.gpu_note.setText("Сейчас считается процессором — это в разы медленнее.")
            self.gpu_btn.setToolTip("Скачать дополнение CUDA для видеокарт NVIDIA (около 1,3 ГБ, один раз). "
                                    "Если не заведётся — программа сама его удалит и будет считать как раньше")
        elif kind == "dml":
            self.gpu_note.setText("Сейчас считает процессор. Видеокарта может оказаться быстрее — программа "
                                  "сама проверит и будет считать там, где быстрее.")
            self.gpu_btn.setToolTip("Скачать дополнение (около 25 МБ, один раз), с которым умная заливка "
                                    "и автосубтитры считаются на видеокарте")
        return bool(kind)

    def _slider(self, lo: int, hi: int, bar_range: tuple[int, int], key: str):
        spin = QSpinBox()
        spin.setRange(lo, hi)
        spin.setFixedWidth(74)
        spin.setKeyboardTracking(False)
        bar = JumpSlider(Qt.Orientation.Horizontal)
        bar.setRange(*bar_range)
        bar.setFocusPolicy(Qt.FocusPolicy.NoFocus)

        def from_spin(value: int) -> None:
            bar.blockSignals(True)
            bar.setValue(value)
            bar.blockSignals(False)
            self._set(key, value, merge=bar.isSliderDown())

        bar.sliderPressed.connect(lambda: setattr(self, "_merge", None))
        bar.valueChanged.connect(spin.setValue)
        spin.valueChanged.connect(from_spin)
        return spin, bar

    # ---------- рисование ----------
    def set_drawing(self, tool: str | None) -> None:
        for shape, btn in self.draw_buttons.items():
            btn.setChecked(shape == tool)
        self.draw_hint.setVisible(tool is not None)       # подсказка нужна, только пока рисуешь
        self.draw_hint.setText({
            None: "Выберите форму и обведите место на видео — оно закроется размытием.",
            "rect": "Зажмите мышь на видео и растяните прямоугольник. Esc — отмена.",
            "ellipse": "Зажмите мышь на видео и растяните овал. Esc — отмена.",
            "object": "Обведите предмет рамкой — нейросеть найдёт его точную форму на этом кадре. Esc — отмена.",
            "poly": "Щёлкайте по видео, ставя точки контура. Двойной щелчок, Enter или щелчок по первой точке — замкнуть. Esc — отмена.",
        }[tool])

    def _fold(self, title: str, key: str) -> QPushButton:
        """Строка-раскрывашка: щелчок показывает или прячет блок под ней."""
        btn = QPushButton()
        btn.setObjectName("foldRow")
        btn.setCheckable(True)
        btn.setChecked(bool(self.settings.sections.get(key, False)))
        btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        btn.setCursor(Qt.CursorShape.PointingHandCursor)
        btn.setProperty("title", title)

        def toggled(on: bool) -> None:
            self.settings.sections[key] = on
            self.settings.save()
            self._show_tab()
        btn.toggled.connect(toggled)
        return btn

    def _open_tab(self, name: str, save: bool = True) -> None:
        """Раскрыть блок по имени прежней вкладки (так его открывают остальные части программы)."""
        if name in ("keys", "track"):
            self.fold_more.setChecked(True)
        elif name == "hard":
            self.fold_hard.setChecked(True)
        self._show_tab()

    def _show_tab(self) -> None:
        """Настройки маски («Вид») видны, когда маска выбрана; ключи со слежением и поиск надписей — по раскрывашкам."""
        has_mask = self.current() is not None
        old = self.box.height() if self.box.isVisible() else 0
        more, hard = self.fold_more.isChecked(), self.fold_hard.isChecked()
        for btn in (self.fold_more, self.fold_hard):
            btn.setText(f"{btn.property('title')}   {'▾' if btn.isChecked() else '▸'}")
        self.mask_tabs["look"][1].setVisible(has_mask)
        self.fold_more.setVisible(has_mask)
        for widget in (self.keys_title, self.mask_tabs["keys"][1], self.track_title, self.mask_tabs["track"][1]):
            widget.setVisible(has_mask and more)
        self.mask_tabs["hard"][1].setVisible(hard)
        mask = self.current()
        state = (has_mask, more, hard, mask.fill if mask is not None else None)
        if state != getattr(self, "_shown_state", None):    # плавно — только когда блоки открылись или закрылись;
            self._shown_state = state                       # на обычной правке (ползунок, перенос) ничего не пересчитываем
            tween_height(self.box, old)

    def _fill_chosen(self, fill: str) -> None:
        """«Чем закрыть» во вкладке «Вид»: меняется у выбранной маски."""
        mask = self.current()
        if mask is not None and mask.fill != fill:
            self._set("fill", fill)
        self.reload()

    def _show_tiles(self) -> None:
        mask = self.current()
        chosen = mask.fill if mask is not None else "blur"
        self.fill_btn.setIcon(fill_icon(chosen))
        self.fill_btn.setText("  " + FILLS.get(chosen, chosen) + "  ▾")

    # ---------- выбранная маска ----------
    def current(self) -> Mask | None:
        found = self.project.find(self.selected)
        return found[1] if found and isinstance(found[1], Mask) else None

    def _set_fill(self, fill: str) -> None:
        mask = self.current()
        if self._loading or mask is None or mask.fill == fill:
            return
        self.aboutToChange.emit()
        self._merge = None
        self.project.set_fill(mask, fill)       # был трекер, за которым что-то ездит, — останется трекером
        self.changed.emit()
        self.reload()

    def _set(self, key: str, value, merge: bool = False) -> None:
        mask = self.current()
        if self._loading or mask is None or getattr(mask, key) == value:
            return
        if not (merge and self._merge == key):
            self.aboutToChange.emit()
        self._merge = key if merge else None
        setattr(mask, key, value)
        self.changed.emit()

    def _track_mode_changed(self, _index: int = 0) -> None:
        self.settings.track_mode = self.track_mode.currentData()
        self.settings.save()
        self._track_hint()
        self.show_points()
        if self.settings.track_mode != "shape" and self.points_btn.isChecked():
            self.points_btn.setChecked(False)
            self.pointsToggled.emit(False)

    def show_points(self, picking: bool | None = None) -> None:
        """Ряд «Точки» — только у «Формы»; сколько точек стоит и на каком кадре."""
        mask = self.current()
        self.points_row.setVisible(self.settings.track_mode == "shape" and mask is not None)
        if picking is not None:
            self.points_btn.setChecked(picking)
        prompt = mask.prompt if mask is not None else None
        pts = (prompt or {}).get("points") or []
        self.points_clear.setEnabled(bool(pts))
        self.points_check.setEnabled(bool(pts))
        yes = sum(1 for p in pts if p[2])
        self.points_info.setText(f"«это он» {yes} · «не он» {len(pts) - yes}" if pts else
                                 ("щёлкайте по объекту на видео" if self.points_btn.isChecked() else ""))

    def _track_hint(self) -> None:
        self.track_hint.setText(TRACK_HINTS.get(self.settings.track_mode, "")
                                + " Ключи расставятся сами — от этого кадра до конца (или начала) маски.")

    def toggle_warp(self) -> None:
        """Включает и выключает отдельные углы (перспективу) у выбранной маски — на всех её ключах сразу."""
        mask = self.current()
        if mask is None:
            return
        self.aboutToChange.emit()
        if mask.warped:                           # обратно в обычную рамку: описанный прямоугольник остаётся
            mask.box = list(mask.box[:4])
            for key in mask.keys:
                key["box"] = list(key["box"][:4])
        else:
            mask.box = full_box(mask.box)
            for key in mask.keys:
                key["box"] = full_box(key["box"])
        self.changed.emit()
        self.reload()

    def _set_ease(self, all_keys: bool) -> None:
        mask = self.current()
        mode = self.ease_box.currentData()
        if mask is None or len(mask.keys) < 2:
            return
        targets = mask.keys[:-1] if all_keys else [segment_key(mask.keys, self.playhead - mask.start)]
        targets = [k for k in targets if k is not None and k.get("ease", "linear") != mode]
        if not targets:
            return
        self.aboutToChange.emit()
        for key in targets:
            if mode == "linear":
                key.pop("ease", None)
            else:
                key["ease"] = mode
        self.changed.emit()

    def add_key(self) -> None:
        mask = self.current()
        if mask and mask.start <= self.playhead <= mask.end and not mask.key_near(self.playhead):
            self.aboutToChange.emit()
            mask.add_key(self.playhead)
            self.changed.emit()

    def remove_key(self) -> None:
        mask = self.current()
        if mask and mask.key_near(self.playhead):
            self.aboutToChange.emit()
            mask.remove_key(self.playhead)
            self.changed.emit()

    def delete_selected(self) -> None:
        if self.current():
            self.aboutToChange.emit()
            self.project.remove(self.selected)
            self.selected = None
            self.changed.emit()

    def select(self, mask_id: str | None) -> None:
        self.selected = mask_id if mask_id and isinstance((self.project.find(mask_id) or (0, None))[1], Mask) else None
        self.reload()

    def _row_checked(self, item) -> None:
        if self._loading:
            return
        mask = next((m for m in self.project.masks if m.id == item.data(Qt.ItemDataRole.UserRole)), None)
        off = item.checkState() != Qt.CheckState.Checked
        if mask is None or mask.off == off:
            return
        self.aboutToChange.emit()
        mask.off = off
        self.changed.emit()
        self.reload()

    def _row_selected(self) -> None:
        items = self.list.selectedItems()
        if not self._loading and items:
            self.selected = items[0].data(Qt.ItemDataRole.UserRole)
            self.reload()
            self.maskSelected.emit(self.selected)

    def reload(self) -> None:
        self._loading = True
        masks = self.project.masks
        if self.selected and not self.current():
            self.selected = None
        riders: dict = {}
        if any(m.is_tracker for m in masks):
            for t in self.project.tracks:
                for c in t.clips:
                    to = (getattr(c, "attach", None) or {}).get("to")
                    if to:
                        riders[to] = riders.get(to, 0) + 1
        rows = []
        for mask in masks:
            tail = "   · за трекером" if getattr(mask, "attach", None) else ""
            if mask.is_tracker and riders.get(mask.id):
                tail += f"   · прицеплено: {riders[mask.id]}"
            length = f"{(mask.end - mask.start) / 1000:.1f}".replace(".", ",")
            rows.append((mask.id, mask.fill, f"{fmt_time(mask.start, millis=True)}    {mask.name}    {length} с{tail}", mask.shape,
                         mask.off))
        if rows != getattr(self, "_rows", None) or self.list.count() != len(rows):
            self._rows = rows                    # список пересобираем, только когда строки изменились
            self.list.clear()
            for mask_id, fill, text, shape, off in rows:
                item = QListWidgetItem(fill_icon(fill), text)
                item.setData(Qt.ItemDataRole.UserRole, mask_id)
                if fill == "tracker":                # трекер ничего не закрывает — скрывать нечего
                    item.setToolTip(SHAPES.get(shape, ""))
                else:
                    item.setFlags(item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
                    item.setCheckState(Qt.CheckState.Unchecked if off else Qt.CheckState.Checked)
                    item.setToolTip("Галочка: маска работает. Снимите — маска скрыта: её нет ни в окне, ни в готовом видео.")
                    if off:
                        item.setForeground(QColor("#7d7d86"))
                self.list.addItem(item)
        for i in range(self.list.count()):
            item = self.list.item(i)
            chosen = item.data(Qt.ItemDataRole.UserRole) == self.selected
            if item.isSelected() != chosen:
                item.setSelected(chosen)
            if chosen:
                self.list.scrollToItem(item)
        rows = sum(self.list.sizeHintForRow(i) for i in range(min(self.list.count(), 6)))
        self.list.setFixedHeight(min(160, max(40, rows + 2 * self.list.frameWidth() + 4)))   # не выше своих строк
        self.list.setVisible(bool(masks))
        self.count_label.setText(plural(len(masks), "маска", "маски", "масок") if masks else "масок пока нет")
        mask = self.current()
        self._show_tiles()
        self._show_tab()
        if mask:
            blur = mask.fill == "blur"
            self.smart_area.setVisible(mask.fill == "smart")
            self.tracker_hint.setVisible(mask.fill == "tracker")
            self.tracker_box.setVisible(mask.fill != "tracker")
            self.tracker_box.setChecked(bool(mask.tracker))
            for widget in (self.feather, self.feather_bar, self.feather_label):
                widget.setVisible(mask.fill != "tracker")
            self.gpu_box.setVisible(mask.fill == "smart" and self.gpu_offer())
            self.fill.setCurrentIndex(self.fill.findData(mask.fill))
            self.strength.setValue(int(mask.strength))
            self.feather.setValue(int(mask.feather))
            self.color.set_color(mask.color)
            for widget in (self.strength, self.strength_bar, self.strength_label):
                widget.setVisible(blur)
            for widget in (self.color, self.color_label, self.color_hint):
                widget.setVisible(mask.fill == "color")
            inside = mask.start <= self.playhead <= mask.end
            on_key = mask.key_near(self.playhead) is not None
            self.key_add.setEnabled(inside and not on_key)
            self.key_remove.setEnabled(on_key)
            segment = segment_key(mask.keys, self.playhead - mask.start) if inside else None
            self.ease_box.setEnabled(segment is not None)
            self.ease_all.setEnabled(len(mask.keys) > 2 or segment is not None)
            if segment is not None:
                self.ease_box.setCurrentIndex(max(0, self.ease_box.findData(segment.get("ease", "linear"))))
            self.track_fwd.setEnabled(inside and self.playhead < mask.end - 40)
            self.track_back.setEnabled(inside and self.playhead > mask.start + 40)
            self.warp_btn.setChecked(mask.warped and not mask.outlined)
            self.warp_btn.setEnabled(not mask.outlined)          # у формы от нейросети углов нет
            self._track_hint()
            self.show_points()
            if not mask.keys:
                self.keys_hint.setText("Маска стоит на месте. Чтобы она двигалась: поставьте ключ, перейдите на другой кадр "
                                       "и перетащите маску — там появится второй ключ, между ними она поедет сама.")
            else:
                self.keys_hint.setText(f"Ключей: {len(mask.keys)}. Запись ключей включена — перенос на любом кадре ставит ключ. "
                                       "Выключена — на кадре с ключом правится он, на другом сдвигается всё движение.")
        self._loading = False
