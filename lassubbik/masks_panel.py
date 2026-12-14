"""Вкладка «Маски»: рисование новых масок, список и настройки выбранной."""
from __future__ import annotations

from PySide6.QtCore import QSize, Qt, Signal
from PySide6.QtGui import QColor
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QGridLayout, QHBoxLayout, QLabel, QListWidget, QListWidgetItem, QPushButton, QSpinBox,
    QVBoxLayout, QWidget,
)

from .icons import icon
from .widgets import SlideGroup, JumpSlider, Segmented, panel_header, plural, seg_box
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
TRACK_SHORT = {          # одной строкой под выбором способа; подробно — во всплывающей подсказке
    "object": "Едет, растёт и поворачивается вместе с объектом: люди, машины, предметы.",
    "plane": "Держит перспективу: вывески, экраны, листы. Сначала нажмите «Углы по отдельности» и поставьте углы по краям.",
    "shape": "Нейросеть повторяет точную форму объекта. Медленнее; один раз скачивается модель (~160 МБ).",
}
TILE_NOTES = {"blur": "размывает место", "smart": "стирает объект", "color": "закрашивает цветом",
              "tracker": "ничего не закрывает"}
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


class _Tile(QPushButton):
    """Плитка «что делает маска»: цветная метка, название и короткая подпись под ним."""

    def __init__(self, key: str, title: str, note: str) -> None:
        super().__init__()
        self.setObjectName("fillTile")
        self.setCheckable(True)
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        col = QVBoxLayout(self)
        col.setContentsMargins(10, 7, 8, 7)
        col.setSpacing(1)
        top = QHBoxLayout()
        top.setSpacing(6)
        dot = QLabel()
        dot.setPixmap(fill_icon(key).pixmap(10, 10))
        name = QLabel(title)
        name.setObjectName("tileTitle")
        top.addWidget(dot)
        top.addWidget(name, 1)
        col.addLayout(top)
        sub = QLabel(note)
        sub.setObjectName("tileNote")
        sub.setWordWrap(True)
        col.addWidget(sub)
        for label in (dot, name, sub):
            label.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents, True)
        self.setMinimumHeight(52)

    def sizeHint(self):
        hint = self.layout().sizeHint()
        return QSize(max(90, hint.width()), max(52, hint.height()))

    def minimumSizeHint(self):
        return QSize(70, 52)


class MasksPanel(QWidget):
    aboutToChange = Signal()
    changed = Signal()
    drawRequested = Signal(str)
    brushRequested = Signal(str)         # карандаш ("mbrush") или ластик ("merase") для выбранной маски
    brushSized = Signal(float)           # радиус кисти маски в единицах кадра 1080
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
        # 1) сверху — как сделать новую маску: обвести на видео или найти вшитые субтитры автоматически
        new_label = QLabel("Новая маска — обведите место на видео")
        new_label.setObjectName("progressDetail")
        root.addWidget(new_label)
        self.draw_buttons: dict[str, QPushButton] = {}
        tips = {"rect": "Зажмите мышь на видео и растяните прямоугольник",
                "ellipse": "Зажмите мышь на видео и растяните овал",
                "poly": "Щёлкайте по видео, ставя точки контура",
                "object": "Обведите предмет рамкой — нейросеть найдёт его точную форму"}
        for shape, text in (("rect", "Прямоугольник"), ("ellipse", "Овал"), ("poly", "Контур"), ("object", "По объекту")):
            btn = QPushButton(text)
            btn.setIcon(icon(shape))
            btn.setIconSize(QSize(16, 16))
            btn.setToolTip(tips[shape])
            btn.clicked.connect(lambda _=False, s=shape: self.drawRequested.emit(s))
            self.draw_buttons[shape] = btn
        shapes = seg_box(*self.draw_buttons.values())
        SlideGroup(shapes, self.draw_buttons.values())            # выбранная форма — плашка переезжает
        root.addWidget(shapes)
        # карандаш и ластик — поправить форму выбранной маски
        self.brush_buttons: dict[str, QPushButton] = {}
        brush_row = QHBoxLayout()
        brush_row.setSpacing(6)
        for tool, text, pic, tip in (
                ("mbrush", "Карандаш", "draw", "Дорисовать место к выбранной маске. Правая кнопка мыши — стирать. "
                                               "Shift+щелчок — ровная линия от конца прошлого штриха"),
                ("merase", "Ластик", "clean", "Стереть лишнее у выбранной маски. Shift+щелчок — ровная линия")):
            btn = QPushButton(text)
            btn.setIcon(icon(pic))
            btn.setIconSize(QSize(16, 16))
            btn.setCheckable(True)
            btn.setToolTip(tip)
            btn.clicked.connect(lambda _=False, t=tool: self.brushRequested.emit(t))
            self.brush_buttons[tool] = btn
        brushes = seg_box(*self.brush_buttons.values())
        brush_row.addWidget(brushes, 1)
        self.brush_size_label = QLabel("Кисть")
        self.brush_size_label.setObjectName("progressDetail")
        brush_row.addWidget(self.brush_size_label)
        self.brush_size = JumpSlider(Qt.Orientation.Horizontal)
        self.brush_size.setRange(2, 200)
        self.brush_size.setValue(int(getattr(settings, "mask_brush", 20)))
        self.brush_size.setFixedWidth(110)
        self.brush_size.setToolTip("Размер кисти")
        self.brush_size_value = QLabel(str(self.brush_size.value()))
        self.brush_size_value.setFixedWidth(28)
        self.brush_size.valueChanged.connect(self._brush_size_changed)
        brush_row.addWidget(self.brush_size)
        brush_row.addWidget(self.brush_size_value)
        root.addLayout(brush_row)
        self.draw_hint = QLabel()
        self.draw_hint.setObjectName("progressDetail")
        self.draw_hint.setWordWrap(True)
        root.addWidget(self.draw_hint)
        self.hard_open = QPushButton("  Найти вшитые субтитры и закрыть автоматически…")
        self.hard_open.setIcon(icon("subs"))
        self.hard_open.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.hard_open.setToolTip("Программа найдёт английские надписи в кадре, закроет каждую маской и создаст субтитры с их текстом")
        self.hard_open.clicked.connect(self.open_hardsubs)
        root.addWidget(self.hard_open)
        self.set_drawing(None)

        card = QWidget()                        # вшитые субтитры — своё окошко со своими настройками
        card.setObjectName("card")
        card.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        card_col = QVBoxLayout(card)
        card_col.setContentsMargins(12, 10, 12, 12)
        card_col.setSpacing(8)
        self.hard_card = card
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
        self.hard_go = self._button("Найти и закрыть", self._hard_go)
        self.hard_go.setObjectName("primaryButton")
        hard.addWidget(self.hard_where, 1)
        card_col.addLayout(hard)
        how = QHBoxLayout()
        self.hard_fill = QComboBox()            # чем закрыть найденные надписи — свой выбор у этого окошка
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
        self.hard_dialog = None

        # 2) список масок
        self.list = QListWidget()
        self.list.setObjectName("calmList")     # без рамки и линеек: меньше шума
        self.list.setFixedHeight(128)
        self.list.itemSelectionChanged.connect(self._row_selected)
        self.list.itemChanged.connect(self._row_checked)        # галочка в строке: показать или скрыть маску
        root.addWidget(self.list)

        # 3) выбранная маска — три шага: что делает, как двигается, что к ней прицепить
        self.box = QWidget()
        box_col = QVBoxLayout(self.box)
        box_col.setContentsMargins(0, 0, 0, 0)
        box_col.setSpacing(8)

        box_col.addLayout(self._step(1, "Что делает маска"))
        tiles = QHBoxLayout()
        tiles.setSpacing(6)
        self.fill_tiles: dict[str, QPushButton] = {}
        for key in ("blur", "smart", "color", "tracker"):
            tile = _Tile(key, FILLS[key], TILE_NOTES[key])
            tile.setToolTip(FILL_TIPS[key])
            tile.clicked.connect(lambda _=False, k=key: self._set_fill(k))
            tiles.addWidget(tile, 1)
            self.fill_tiles[key] = tile
        box_col.addLayout(tiles)
        grid = QGridLayout()
        grid.setHorizontalSpacing(8)
        grid.setVerticalSpacing(6)
        grid.setColumnStretch(1, 1)
        self.strength, self.strength_bar = self._slider(1, 400, (1, 120), "strength")
        self.feather, self.feather_bar = self._slider(0, 200, (0, 60), "feather")
        self.color = ColorButton("Цвет заливки", settings)
        self.color.editStarted.connect(lambda: setattr(self, "_merge", None))
        self.color.colorChanged.connect(lambda v: self._set("color", v, merge=True))
        self.strength_label, self.color_label = QLabel("Сила размытия"), QLabel("Цвет")
        for label in (self.strength_label, self.color_label):
            label.setFixedWidth(104)
        color_hint = QLabel("в окне цвета есть пипетка")
        color_hint.setObjectName("progressDetail")
        self.color_hint = color_hint
        grid.addWidget(self.strength_label, 0, 0)
        grid.addWidget(self.strength_bar, 0, 1)
        grid.addWidget(self.strength, 0, 2)
        grid.addWidget(self.color_label, 1, 0)
        grid.addWidget(self.color, 1, 1, Qt.AlignmentFlag.AlignLeft)
        grid.addWidget(color_hint, 1, 1, 1, 2, Qt.AlignmentFlag.AlignRight)
        self.smart_hint = QLabel("Фон дорисовывает нейросеть: на паузе — через пару секунд, рендер идёт дольше.")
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
        self.smart_area = QWidget()
        smart_col = QVBoxLayout(self.smart_area)
        smart_col.setContentsMargins(0, 0, 0, 0)
        smart_col.setSpacing(6)
        smart_col.addWidget(self.smart_hint)
        smart_col.addWidget(self.gpu_box)
        grid.addWidget(self.smart_area, 2, 0, 1, 3)
        self.tracker_hint = QLabel("Видео не закрывает — ведёт за собой то, что к ней прицеплено (шаг 3).")
        self.tracker_hint.setObjectName("progressDetail")
        self.tracker_hint.setWordWrap(True)
        grid.addWidget(self.tracker_hint, 3, 0, 1, 3)
        self.hides_box = QCheckBox("Прячет текст, маски и рисунки, которые на дорожках ниже")
        self.hides_box.setToolTip("Включено — то, что лежит на дорожках под трекером, в его области не видно "
                                  "(текст «уходит за» предмет).\nВыключено — трекер ничего не прячет, только ведёт "
                                  "прицепленное за собой.")
        self.hides_box.toggled.connect(lambda on: self._set("hides", bool(on)))
        grid.addWidget(self.hides_box, 5, 0, 1, 3)
        self.feather_label = QLabel("Мягкий край")
        self.feather_label.setFixedWidth(104)
        self.feather_label.setToolTip("Насколько плавно маска переходит в картинку по краю")
        grid.addWidget(self.feather_label, 4, 0)
        grid.addWidget(self.feather_bar, 4, 1)
        grid.addWidget(self.feather, 4, 2)
        box_col.addLayout(grid)

        box_col.addLayout(self._step(2, "Как маска двигается"))
        self.move_view = Segmented()
        for key, text, tip in (("still", "Стоит на месте", "Маска всё время на одном месте"),
                               ("keys", "Ключами вручную", "Ставите маску на разных кадрах — между ними она едет сама"),
                               ("track", "Следит сама", "Программа сама ведёт маску за объектом")):
            self.move_view.addItem(text, key, tip=tip)
        self.move_view.activated.connect(lambda _i: self._move_chosen(self.move_view.currentData()))
        box_col.addWidget(self.move_view)
        self._move_views: dict[str, str] = {}   # какой способ открыт у каждой маски

        self.still_page = QWidget()
        still = QHBoxLayout(self.still_page)
        still.setContentsMargins(0, 0, 0, 0)
        self.still_info = QLabel()
        self.still_info.setObjectName("progressDetail")
        self.still_info.setWordWrap(True)
        self.still_clear = self._button("Убрать все ключи", self.clear_keys)
        self.still_clear.setToolTip("Маска встанет на место, где она сейчас на этом кадре. Ctrl+Z вернёт")
        still.addWidget(self.still_info, 1)
        still.addWidget(self.still_clear)
        box_col.addWidget(self.still_page)

        self.keys_page = QWidget()
        keys_col = QVBoxLayout(self.keys_page)
        keys_col.setContentsMargins(0, 0, 0, 0)
        keys_col.setSpacing(6)
        keys = QHBoxLayout()
        self.key_add = self._button("◆  Ключ здесь", self.add_key)
        self.key_add.setToolTip("Поставить ключ на этом кадре")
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
        ease_label = QLabel("Плавность")
        ease_label.setObjectName("progressDetail")
        keys.addWidget(ease_label)
        keys.addWidget(self.ease_box)
        keys.addWidget(self.ease_all)
        keys_col.addLayout(keys)
        self.keys_hint = QLabel()
        self.keys_hint.setObjectName("progressDetail")
        self.keys_hint.setWordWrap(True)
        keys_col.addWidget(self.keys_hint)
        box_col.addWidget(self.keys_page)

        self.track_page = QWidget()
        track_col = QVBoxLayout(self.track_page)
        track_col.setContentsMargins(0, 0, 0, 0)
        track_col.setSpacing(6)
        self.track_mode = Segmented()
        for mode, text in TRACK_MODES.items():
            self.track_mode.addItem(text, mode, tip=TRACK_HINTS[mode])
        self.track_mode.setCurrentIndex(max(0, self.track_mode.findData(settings.track_mode)))
        self.track_mode.activated.connect(self._track_mode_changed)
        track_col.addWidget(self.track_mode)
        self.track_hint = QLabel()
        self.track_hint.setObjectName("progressDetail")
        self.track_hint.setWordWrap(True)
        track_col.addWidget(self.track_hint)
        # «Плоскость»: сначала углы маски — по углам вывески
        self.warp_btn = self._button("Углы по отдельности", self.toggle_warp)
        self.warp_btn.setCheckable(True)
        self.warp_btn.setToolTip("Четыре угла маски двигаются по отдельности: так маску можно положить на вывеску, "
                                 "экран или лист с перспективой. Повторное нажатие — снова обычная рамка")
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
        extra = QHBoxLayout()
        extra.addWidget(self.warp_btn)
        extra.addWidget(self.points_row, 1)
        extra.addStretch(0)
        track_col.addLayout(extra)
        tracks = QHBoxLayout()
        self.track_back = self._button("‹  Назад от курсора", lambda: self.trackRequested.emit(True))
        self.track_back.setToolTip("Вести маску от этого кадра к началу маски")
        self.track_fwd = self._button("Вперёд от курсора  ›", lambda: self.trackRequested.emit(False))
        self.track_fwd.setToolTip("Вести маску от этого кадра к концу маски")
        self.track_fwd.setObjectName("primaryButton")
        tracks.addWidget(self.track_back, 1)
        tracks.addWidget(self.track_fwd, 1)
        track_col.addLayout(tracks)
        box_col.addWidget(self.track_page)

        box_col.addLayout(self._step(3, "Прицепить к маске"))
        self.tracker_box = QCheckBox("За этой маской могут ездить текст, другие маски и рисунки")
        self.tracker_box.setToolTip("Маска закрывает как обычно, а ещё к ней можно прицепить текст, маску, рисунок или знак")
        self.tracker_box.toggled.connect(lambda on: self._set("tracker", bool(on)))
        box_col.addWidget(self.tracker_box)
        self.attach_hint = QLabel()
        self.attach_hint.setObjectName("progressDetail")
        self.attach_hint.setWordWrap(True)
        box_col.addWidget(self.attach_hint)

        self.delete_btn = self._button("Удалить маску", self.delete_selected)   # удаление — Delete или правой кнопкой
        self.delete_btn.hide()
        root.addWidget(self.box)
        root.addStretch(1)
        self.reload()

    def _step(self, number: int, title: str) -> QHBoxLayout:
        """Заголовок шага у выбранной маски: номер в кружке и название."""
        row = QHBoxLayout()
        row.setContentsMargins(0, 8, 0, 0)
        row.setSpacing(8)
        num = QLabel(str(number))
        num.setObjectName("stepNum")
        num.setAlignment(Qt.AlignmentFlag.AlignCenter)
        num.setFixedSize(20, 20)
        name = QLabel(title)
        name.setObjectName("stepTitle")
        row.addWidget(num)
        row.addWidget(name)
        row.addStretch(1)
        return row

    def open_hardsubs(self) -> None:
        """Окошко «Вшитые субтитры»: где искать, чем закрыть — и «Найти и закрыть»."""
        from PySide6.QtWidgets import QDialog
        if self.hard_dialog is None:
            dlg = QDialog(self.window())
            dlg.setWindowTitle("Вшитые субтитры")
            col = QVBoxLayout(dlg)
            col.setContentsMargins(14, 12, 14, 14)
            title = QLabel("Найти вшитые английские субтитры и закрыть")
            title.setObjectName("sectionTitle")
            col.addWidget(title)
            col.addWidget(self.hard_card)
            dlg.setMinimumWidth(460)
            self.hard_dialog = dlg
        self._hard_changed()
        self.hard_dialog.show()
        self.hard_dialog.raise_()
        self.hard_dialog.activateWindow()

    def _hard_go(self) -> None:
        if self.hard_dialog is not None:
            self.hard_dialog.hide()
        self.hardsubsRequested.emit(self.hard_where.currentData())

    def _move_chosen(self, view: str) -> None:
        mask = self.current()
        if mask is not None:
            self._move_views[mask.id] = view
        self.reload()

    def _move_view(self, mask: Mask) -> str:
        """Какой способ движения открыт у маски: выбранный раньше, а если не выбирали — по самой маске."""
        return self._move_views.get(mask.id) or ("keys" if mask.keys else "still")

    def clear_keys(self) -> None:
        """«Стоит на месте»: все ключи убираются, маска остаётся там, где она на этом кадре."""
        mask = self.current()
        if mask is None or not mask.keys:
            return
        self.aboutToChange.emit()
        t = min(max(self.playhead, mask.start), mask.end)
        mask.box = list(mask.box_at(t))
        mask.keys = []
        self.changed.emit()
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
    def _brush_size_changed(self, value: int) -> None:
        self.brush_size_value.setText(str(value))
        self.settings.mask_brush = value
        self.brushSized.emit(float(value))

    def set_drawing(self, tool: str | None) -> None:
        for shape, btn in self.draw_buttons.items():
            btn.setChecked(shape == tool)
        for name, btn in self.brush_buttons.items():
            btn.setChecked(name == tool)
        self.draw_hint.setVisible(tool is not None)       # подсказка нужна, только пока рисуешь
        self.draw_hint.setText({
            "mbrush": "Закрашивайте место, которое маска должна закрыть. Правая кнопка мыши — стереть, "
                      "Shift+щелчок — ровная линия. Esc — выключить карандаш.",
            "merase": "Стирайте лишнее у маски. Shift+щелчок — ровная линия. Esc — выключить ластик.",
            None: "Выберите форму и обведите место на видео — оно закроется размытием.",
            "rect": "Зажмите мышь на видео и растяните прямоугольник. Esc — отмена.",
            "ellipse": "Зажмите мышь на видео и растяните овал. Esc — отмена.",
            "object": "Обведите предмет рамкой — нейросеть найдёт его точную форму на этом кадре. Esc — отмена.",
            "poly": "Щёлкайте по видео, ставя точки контура. Двойной щелчок, Enter или щелчок по первой точке — замкнуть. Esc — отмена.",
        }[tool])

    def current(self) -> Mask | None:
        found = self.project.find(self.selected)
        return found[1] if found and isinstance(found[1], Mask) else None

    group: list = []                            # все маски, выделенные на таймлайне (если их несколько)

    def _targets(self) -> list[Mask]:
        """Выбранная маска и остальные выделенные на таймлайне — настройки меняются у всех сразу."""
        mask = self.current()
        if mask is None:
            return []
        return [mask] + [m for m in self.group if m is not mask]

    def _set_fill(self, fill: str) -> None:
        masks = self._targets()
        if self._loading or not masks or all(m.fill == fill for m in masks):
            return
        self.aboutToChange.emit()
        self._merge = None
        for mask in masks:
            if mask.fill != fill:
                self.project.set_fill(mask, fill)       # был трекер, за которым что-то ездит, — останется трекером
        self.changed.emit()
        self.reload()

    def _set(self, key: str, value, merge: bool = False) -> None:
        masks = self._targets()
        if self._loading or not masks or all(getattr(m, key) == value for m in masks):
            return
        if not (merge and self._merge == key):
            self.aboutToChange.emit()
        self._merge = key if merge else None
        for mask in masks:
            setattr(mask, key, value)
        self.changed.emit()

    def _track_mode_changed(self, _index: int = 0) -> None:
        self.settings.track_mode = self.track_mode.currentData()
        self.settings.save()
        self._track_hint()
        self.show_points()
        self.warp_btn.setVisible(self.settings.track_mode == "plane")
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
        self.track_hint.setText(TRACK_SHORT.get(self.settings.track_mode, ""))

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
            rows.append((mask.id, mask.fill, f"{mask.name}     {fmt_time(mask.start)} – {fmt_time(mask.end)}{tail}", mask.shape,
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
        self.box.setVisible(mask is not None)
        if mask:
            for key, tile in self.fill_tiles.items():
                tile.setChecked(key == mask.fill)
            blur, tracker = mask.fill == "blur", mask.fill == "tracker"
            self.smart_area.setVisible(mask.fill == "smart")
            self.tracker_hint.setVisible(tracker)
            self.hides_box.setVisible(tracker)
            self.hides_box.setChecked(bool(mask.hides))
            for widget in (self.feather, self.feather_bar, self.feather_label):
                widget.setVisible(not tracker)
            self.gpu_box.setVisible(mask.fill == "smart" and self.gpu_offer())
            self.strength.setValue(int(mask.strength))
            self.feather.setValue(int(mask.feather))
            self.color.set_color(mask.color)
            for widget in (self.strength, self.strength_bar, self.strength_label):
                widget.setVisible(blur)
            for widget in (self.color, self.color_label, self.color_hint):
                widget.setVisible(mask.fill == "color")

            view = self._move_view(mask)
            self.move_view.setCurrentIndex(max(0, self.move_view.findData(view)))
            self.still_page.setVisible(view == "still")
            self.keys_page.setVisible(view == "keys")
            self.track_page.setVisible(view == "track")
            count = len(mask.keys)
            if count:
                self.still_info.setText(f"У маски {plural(count, 'ключ', 'ключа', 'ключей')} — сейчас она двигается.")
            else:
                self.still_info.setText("Маска всё время на одном месте. Двигать её можно мышью на видео.")
            self.still_clear.setVisible(bool(count))
            inside = mask.start <= self.playhead <= mask.end
            on_key = mask.key_near(self.playhead) is not None
            self.key_add.setEnabled(inside and not on_key)
            self.key_remove.setEnabled(on_key)
            segment = segment_key(mask.keys, self.playhead - mask.start) if inside else None
            self.ease_box.setEnabled(segment is not None)
            self.ease_all.setEnabled(len(mask.keys) > 2 or segment is not None)
            if segment is not None:
                self.ease_box.setCurrentIndex(max(0, self.ease_box.findData(segment.get("ease", "linear"))))
            if not mask.keys:
                self.keys_hint.setText("Поставьте ключ, перейдите на другой кадр и сдвиньте маску — там встанет второй ключ, "
                                       "между ними маска поедет сама.")
            else:
                self.keys_hint.setText(f"Ключей: {count}. Сдвиньте маску на другом кадре — там появится новый ключ.")
            self.track_fwd.setEnabled(inside and self.playhead < mask.end - 40)
            self.track_back.setEnabled(inside and self.playhead > mask.start + 40)
            self.warp_btn.setChecked(mask.warped and not mask.outlined)
            self.warp_btn.setEnabled(not mask.outlined)          # у формы от нейросети углов нет
            self.warp_btn.setVisible(self.settings.track_mode == "plane")
            self._track_hint()
            self.show_points()

            self.tracker_box.setVisible(not tracker)
            self.tracker_box.setChecked(bool(mask.tracker))
            riders = sum(1 for t in self.project.tracks for c in t.clips
                         if (getattr(c, "attach", None) or {}).get("to") == mask.id) if mask.is_tracker else 0
            if tracker:
                self.attach_hint.setText("Эта маска — трекер. Правый щелчок по тексту, маске или рисунку на таймлайне → "
                                         "«Прицепить к трекеру»: они повторят её движение, поворот и размер."
                                         + (f" Уже прицеплено: {riders}." if riders else ""))
            elif mask.tracker:
                self.attach_hint.setText("Правый щелчок по тексту, маске или рисунку на таймлайне → «Прицепить к трекеру»."
                                         + (f" Уже прицеплено: {riders}." if riders else ""))
            else:
                self.attach_hint.setText("")
            self.attach_hint.setVisible(bool(self.attach_hint.text()))
        self._loading = False
