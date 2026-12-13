"""Вкладка «Субтитры» в режиме ASS: вместо нашего оформления — стили .ass с их настоящими полями, у строки — стиль,
слой и поля, а все свойства, которые ASS умеет анимировать, выставляются здесь и ставятся ключами."""
from __future__ import annotations

from PySide6.QtCore import Qt, Signal
from PySide6.QtWidgets import (
    QButtonGroup, QCheckBox, QComboBox, QDoubleSpinBox, QFontComboBox, QGridLayout, QHBoxLayout, QInputDialog, QLabel, QMenu,
    QPushButton, QSpinBox, QVBoxLayout, QWidget,
)
from PySide6.QtGui import QFont

from . import ass_mode
from .ass_mode import PROP_NAMES, PROPS, ass_to_hex, hex_to_ass
from .color_picker import ColorButton
from .fonts_menu import FontField
from .project import EASINGS
from .widgets import JumpSlider, Section, Segmented

# пределы ползунков для свойств строки
RANGES = {"fs": (4, 300), "fscx": (0, 400), "fscy": (0, 400), "fsp": (-50, 100), "frz": (-360, 360), "frx": (-180, 180),
          "fry": (-180, 180), "fax": (-2, 2), "fay": (-2, 2), "bord": (0, 40), "shad": (0, 40), "blur": (0, 40),
          "be": (0, 20), "opacity": (0, 100)}
STEP = {"fax": 0.05, "fay": 0.05}


def _ass_color_to_ours(value: str) -> str:
    color, alpha = ass_to_hex(value)
    return color + (f"{alpha:02x}" if alpha < 255 else "")


def _ours_to_ass(value: str) -> str:
    alpha = int(value[7:9], 16) if len(value) >= 9 else 255
    return hex_to_ass(value[:7], alpha)


class AssPanel(QWidget):
    fontMenuRequested = Signal()
    aboutToChange = Signal()
    changed = Signal()

    def __init__(self, project, settings) -> None:
        super().__init__()
        self.project, self.settings = project, settings
        self.sub = None
        self.playhead = 0
        self._loading = False
        self._merge: str | None = None
        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(8)

        # --- стиль строки ---
        row = QHBoxLayout()
        self.style_box = QComboBox()
        self.style_box.setToolTip("Стиль выбранной строки (без выбора — стиль, который правится ниже)")
        self.style_box.activated.connect(self._style_chosen)
        more = QPushButton("⋯")
        more.setFixedWidth(34)
        more.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        menu = QMenu(more)
        menu.addAction("Новый стиль…", self._new_style)
        menu.addAction("Копия этого стиля…", lambda: self._new_style(copy=True))
        menu.addAction("Переименовать…", self._rename_style)
        menu.addAction("Удалить стиль", self._delete_style)
        more.setMenu(menu)
        row.addWidget(QLabel("Стиль"))
        row.addWidget(self.style_box, 1)
        row.addWidget(more)
        root.addLayout(row)

        self.sections = {"style": Section("Стиль", True), "line": Section("Эта строка", False),
                         "props": Section("Свойства и ключи", True)}
        g = self.sections["style"].grid
        self.font = FontField()
        self.font.menuRequested.connect(lambda: self.fontMenuRequested.emit())
        self.font.currentFontChanged.connect(lambda f: self._style_set("fontname", f.family()))
        self.size = self._dspin(1, 500, lambda v: self._style_set("fontsize", _n(v)))
        g.addWidget(QLabel("Шрифт"), 0, 0)
        g.addWidget(self.font, 0, 1, 1, 2)
        g.addWidget(QLabel("Размер"), 1, 0)
        g.addWidget(self.size, 1, 1)
        flags = QHBoxLayout()
        self.flag_buttons = {}
        for key, label, field in (("b", "Ж", "bold"), ("i", "К", "italic"), ("u", "Ч", "underline"), ("s", "З", "strikeout")):
            btn = QPushButton(label)
            btn.setObjectName("formatButton")
            btn.setCheckable(True)
            btn.setFixedSize(30, 26)
            f = btn.font()
            f.setBold(key == "b")
            f.setItalic(key == "i")
            f.setUnderline(key == "u")
            f.setStrikeOut(key == "s")
            btn.setFont(f)
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            btn.toggled.connect(lambda on, fl=field: self._style_set(fl, "-1" if on else "0"))
            flags.addWidget(btn)
            self.flag_buttons[field] = btn
        flags.addStretch(1)
        g.addLayout(flags, 1, 2)
        colors = QHBoxLayout()
        self.colors = {}
        for field, title in (("primarycolour", "Текст"), ("secondarycolour", "Второй (караоке)"),
                             ("outlinecolour", "Обводка / плашка"), ("backcolour", "Тень")):
            btn = ColorButton(title, settings)
            btn.editStarted.connect(lambda: setattr(self, "_merge", None))
            btn.colorChanged.connect(lambda c, fl=field: self._style_set(fl, _ours_to_ass(c), merge=True))
            colors.addWidget(btn)
            self.colors[field] = btn
        colors.addStretch(1)
        g.addWidget(QLabel("Цвета"), 2, 0)
        g.addLayout(colors, 2, 1, 1, 2)
        self.border = Segmented()
        self.border.addItem("Обводка", "1")
        self.border.addItem("Плашка", "3")
        self.border.activated.connect(lambda _i: self._style_set("borderstyle", self.border.currentData()))
        g.addWidget(QLabel("Рамка"), 3, 0)
        g.addWidget(self.border, 3, 1, 1, 2)
        self.style_nums = {}
        for r, (field, title, lo, hi) in enumerate((("outline", "Толщина", 0, 50), ("shadow", "Тень", 0, 50),
                                                     ("scalex", "Ширина, %", 1, 500), ("scaley", "Высота, %", 1, 500),
                                                     ("spacing", "Между буквами", -50, 100), ("angle", "Поворот", -360, 360)), 4):
            spin = self._dspin(lo, hi, lambda v, fl=field: self._style_set(fl, _n(v), merge=True))
            g.addWidget(QLabel(title), r, 0)
            g.addWidget(spin, r, 1)
            self.style_nums[field] = spin
        align = QGridLayout()
        align.setSpacing(2)
        self.align_group = QButtonGroup(self)
        for an in range(1, 10):
            btn = QPushButton("•")
            btn.setCheckable(True)
            btn.setFixedSize(24, 20)
            btn.setObjectName("formatButton")
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            btn.setToolTip({7: "Слева вверху", 8: "Вверху", 9: "Справа вверху", 4: "Слева", 5: "По центру", 6: "Справа",
                            1: "Слева внизу", 2: "Внизу", 3: "Справа внизу"}[an])
            self.align_group.addButton(btn, an)
            align.addWidget(btn, 2 - (an - 1) // 3, (an - 1) % 3)
        self.align_group.idClicked.connect(lambda an: self._style_set("alignment", str(an)))
        g.addWidget(QLabel("Выравнивание"), 10, 0)
        g.addLayout(align, 10, 1, 1, 2, Qt.AlignmentFlag.AlignLeft)
        margins = QHBoxLayout()
        self.style_margins = {}
        for field in ("marginl", "marginr", "marginv"):
            spin = QSpinBox()
            spin.setRange(0, 5000)
            spin.setToolTip({"marginl": "Слева", "marginr": "Справа", "marginv": "Сверху / снизу"}[field])
            spin.valueChanged.connect(lambda v, fl=field: self._style_set(fl, str(v), merge=True))
            margins.addWidget(spin)
            self.style_margins[field] = spin
        g.addWidget(QLabel("Поля Л · П · В"), 11, 0)
        g.addLayout(margins, 11, 1, 1, 2)
        g.setColumnStretch(2, 1)

        # --- эта строка ---
        g = self.sections["line"].grid
        self.layer = QSpinBox()
        self.layer.setRange(0, 999)
        self.layer.setToolTip("Слой: строка с большим числом рисуется поверх")
        self.layer.valueChanged.connect(lambda v: self._line_set("layer", v))
        g.addWidget(QLabel("Слой"), 0, 0)
        g.addWidget(self.layer, 0, 1)
        line_margins = QHBoxLayout()
        self.line_margins = {}
        for field in ("marginl", "marginr", "marginv"):
            spin = QSpinBox()
            spin.setRange(0, 5000)
            spin.setSpecialValueText("стиля")
            spin.valueChanged.connect(lambda v, fl=field: self._line_set(fl, v, merge=True))
            line_margins.addWidget(spin)
            self.line_margins[field] = spin
        g.addWidget(QLabel("Поля Л · П · В"), 1, 0)
        g.addLayout(line_margins, 1, 1, 1, 2)
        self.actor = QComboBox()
        self.actor.setEditable(True)
        self.actor.setToolTip("Имя (кто говорит) — поле Name в .ass")
        self.actor.lineEdit().editingFinished.connect(lambda: self._line_set("name", self.actor.currentText().strip()))
        g.addWidget(QLabel("Кто говорит"), 2, 0)
        g.addWidget(self.actor, 2, 1, 1, 2)
        self.vertical = QCheckBox("Буквы столбиком (вертикальный текст)")
        self.vertical.toggled.connect(lambda on: self._line_set("vertical", bool(on)))
        g.addWidget(self.vertical, 3, 0, 1, 3)
        g.setColumnStretch(2, 1)

        # --- свойства и ключи ---
        g = self.sections["props"].grid
        self.anim = QComboBox()
        for kind, title in (("none", "Нет"), ("fade", "Плавно"), ("pop", "Увеличение"), ("slide", "Выезд снизу")):
            self.anim.addItem(title, kind)
        self.anim.activated.connect(lambda _i: self._line_set("anim", self.anim.currentData()))
        self.anim_ms = QSpinBox()
        self.anim_ms.setRange(40, 5000)
        self.anim_ms.setSuffix(" мс")
        self.anim_ms.valueChanged.connect(lambda v: self._line_set("anim_ms", v, merge=True))
        g.addWidget(QLabel("Появление"), 0, 0)
        g.addWidget(self.anim, 0, 1)
        g.addWidget(self.anim_ms, 0, 2)
        keys = QHBoxLayout()
        self.key_add = QPushButton("◆ Ключ на этом кадре")
        self.key_add.clicked.connect(self._add_key)
        self.key_remove = QPushButton("Убрать ключ")
        self.key_remove.clicked.connect(self._remove_key)
        for b in (self.key_add, self.key_remove):
            b.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            keys.addWidget(b)
        keys.addStretch(1)
        g.addLayout(keys, 1, 0, 1, 3)
        self.ease = QComboBox()
        for mode, text in EASINGS.items():
            self.ease.addItem(text, mode)
        self.ease.setToolTip("Плавность от ключа, где стоит курсор, к следующему (в .ass станет тегами \\t и \\move)")
        self.ease.activated.connect(lambda _i: self._set_ease(False))
        ease_all = QPushButton("Всем")
        ease_all.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        ease_all.clicked.connect(lambda: self._set_ease(True))
        g.addWidget(QLabel("Плавность"), 2, 0)
        g.addWidget(self.ease, 2, 1)
        g.addWidget(ease_all, 2, 2)
        self.key_hint = QLabel()
        self.key_hint.setObjectName("progressDetail")
        self.key_hint.setWordWrap(True)
        g.addWidget(self.key_hint, 3, 0, 1, 3)
        self.prop_labels: dict[str, QLabel] = {}
        self.prop_widgets: dict[str, object] = {}
        r = 4
        pos_row = QHBoxLayout()
        self.pos_x = self._dspin(-5000, 10000, lambda v: self._prop_set("pos", (v, self.pos_y.value())))
        self.pos_y = self._dspin(-5000, 10000, lambda v: self._prop_set("pos", (self.pos_x.value(), v)))
        pos_row.addWidget(self.pos_x)
        pos_row.addWidget(self.pos_y)
        self._prop_row(g, r, "pos", pos_row)
        r += 1
        for prop, kind in PROPS.items():
            if prop in ("pos", "org"):            # центр поворота меняется мышью (перспектива), не на панели
                continue
            if kind == "color":
                btn = ColorButton(PROP_NAMES[prop], settings)
                btn.editStarted.connect(lambda: setattr(self, "_merge", None))
                btn.colorChanged.connect(lambda c, p=prop: self._prop_set(p, c[:7], merge=True))
                self.prop_widgets[prop] = btn
                self._prop_row(g, r, prop, btn)
            else:
                lo, hi = RANGES[prop]
                spin = self._dspin(lo, hi, lambda v, p=prop: self._prop_set(p, v, merge=True), STEP.get(prop, 1))
                bar = JumpSlider(Qt.Orientation.Horizontal)
                scale = 1 / STEP.get(prop, 1)
                bar.setRange(int(lo * scale), int(hi * scale))
                bar.setFocusPolicy(Qt.FocusPolicy.NoFocus)
                bar.sliderPressed.connect(lambda: setattr(self, "_merge", None))
                bar.valueChanged.connect(lambda v, s=spin, k=scale: s.setValue(v / k))
                spin.valueChanged.connect(lambda v, b=bar, k=scale: (b.blockSignals(True), b.setValue(int(round(v * k))),
                                                                     b.blockSignals(False)))
                pair = QHBoxLayout()
                pair.addWidget(bar, 1)
                pair.addWidget(spin)
                self.prop_widgets[prop] = spin
                self._prop_row(g, r, prop, pair)
            r += 1
        g.setColumnStretch(1, 1)
        for section in self.sections.values():
            section.finish()
            root.addWidget(section)

    # ---------- конструкторы ----------
    def _dspin(self, lo, hi, slot, step: float = 1.0) -> QDoubleSpinBox:
        spin = QDoubleSpinBox()
        spin.setRange(lo, hi)
        spin.setDecimals(2 if step < 1 else 1)
        spin.setSingleStep(step)
        spin.setKeyboardTracking(False)
        spin.setFixedWidth(76)
        spin.setButtonSymbols(QDoubleSpinBox.ButtonSymbols.NoButtons)
        spin.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
        spin.valueChanged.connect(lambda v: None if self._loading else slot(v))
        return spin

    def _prop_row(self, grid: QGridLayout, r: int, prop: str, widget) -> None:
        label = QLabel(PROP_NAMES[prop])
        label.setToolTip(f"Тег \\{prop if prop not in ('opacity', 'pos') else ('alpha' if prop == 'opacity' else 'pos')}")
        grid.addWidget(label, r, 0)
        if isinstance(widget, QHBoxLayout):
            grid.addLayout(widget, r, 1, 1, 2)
        else:
            grid.addWidget(widget, r, 1, 1, 2, Qt.AlignmentFlag.AlignLeft)
        self.prop_labels[prop] = label

    # ---------- что правим ----------
    def set_target(self, sub, playhead: int) -> None:
        self.sub = sub if sub is not None and sub.ass is not None else None
        self.playhead = playhead
        self.reload()

    def current_style(self) -> dict:
        name = self.sub.ass.get("style", "Default") if self.sub else (self.style_box.currentText() or "Default")
        return ass_mode.style_by_name(self.project, name)

    def _change(self, key: str, merge: bool) -> None:
        if not (merge and self._merge == key):
            self.aboutToChange.emit()
        self._merge = key if merge else None

    def _style_set(self, field: str, value: str, merge: bool = False) -> None:
        if self._loading or not self.project.ass:
            return
        st = self.current_style()
        if str(st.get(field)) == str(value):
            return
        self._change("style:" + field, merge)
        st[field] = value
        self.changed.emit()

    def _line_set(self, field: str, value, merge: bool = False) -> None:
        if self._loading or self.sub is None:
            return
        if self.sub.ass.get(field) == value:
            return
        self._change("line:" + field, merge)
        self.sub.ass[field] = value
        self.changed.emit()

    def _prop_set(self, prop: str, value, merge: bool = False) -> None:
        if self._loading or self.sub is None:
            return
        self._change("prop:" + prop, merge)
        ass_mode.set_value(self.project, self.sub, self.playhead - self.sub.start, prop, value)
        self.changed.emit()

    def _style_chosen(self, _i: int) -> None:
        name = self.style_box.currentText()
        if self.sub is not None and self.sub.ass.get("style") != name:
            self._change("line:style", False)
            self.sub.ass["style"] = name
            self.changed.emit()
        else:
            self.reload()

    def _new_style(self, copy: bool = False) -> None:
        name, ok = QInputDialog.getText(self, "Стиль", "Название нового стиля:")
        name = name.strip().replace(",", " ")
        if not ok or not name or any(s["name"] == name for s in self.project.ass["styles"]):
            return
        self.aboutToChange.emit()
        base = dict(self.current_style()) if copy else dict(ass_mode.DEFAULT_STYLE)
        base["name"] = name
        self.project.ass["styles"].append(base)
        if self.sub is not None:
            self.sub.ass["style"] = name
        self.changed.emit()

    def _rename_style(self) -> None:
        st = self.current_style()
        name, ok = QInputDialog.getText(self, "Стиль", "Новое название:", text=st["name"])
        name = name.strip().replace(",", " ")
        if not ok or not name or name == st["name"] or any(s["name"] == name for s in self.project.ass["styles"]):
            return
        self.aboutToChange.emit()
        old = st["name"]
        st["name"] = name
        for sub in self.project.subs:
            if sub.ass and sub.ass.get("style") == old:
                sub.ass["style"] = name
        self.changed.emit()

    def _delete_style(self) -> None:
        if not self.project.ass:
            return
        styles = self.project.ass["styles"]
        st = self.current_style()
        if len(styles) <= 1:
            return
        self.aboutToChange.emit()
        styles.remove(st)
        fallback = styles[0]["name"]
        for sub in self.project.subs:
            if sub.ass and sub.ass.get("style") == st["name"]:
                sub.ass["style"] = fallback
        self.changed.emit()

    # ---------- ключи ----------
    def _add_key(self) -> None:
        if self.sub is None or not (self.sub.start <= self.playhead <= self.sub.end):
            return
        self.aboutToChange.emit()
        ass_mode.add_key(self.project, self.sub, self.playhead - self.sub.start)
        self.changed.emit()

    def _remove_key(self) -> None:
        if self.sub is None:
            return
        rel = self.playhead - self.sub.start
        near = [k for k in self.sub.keys if abs(k["t"] - rel) <= 60]
        if not near:
            return
        self.aboutToChange.emit()
        self.sub.keys.remove(min(near, key=lambda k: abs(k["t"] - rel)))
        self.changed.emit()

    def _set_ease(self, all_keys: bool) -> None:
        if self.sub is None or len(self.sub.keys) < 2:
            return
        mode = self.ease.currentData()
        rel = self.playhead - self.sub.start
        before = [k for k in self.sub.keys[:-1] if k["t"] <= rel] or self.sub.keys[:1]
        targets = self.sub.keys[:-1] if all_keys else [before[-1]]
        self.aboutToChange.emit()
        for k in targets:
            k["ease"] = mode
        self.changed.emit()

    # ---------- показ ----------
    def reload(self) -> None:
        if not self.project.ass:
            return
        self._loading = True
        names = [s["name"] for s in self.project.ass["styles"]]
        current = self.sub.ass.get("style", "Default") if self.sub else (self.style_box.currentText() or names[0])
        if [self.style_box.itemText(i) for i in range(self.style_box.count())] != names:
            self.style_box.clear()
            self.style_box.addItems(names)
        self.style_box.setCurrentText(current if current in names else names[0])
        st = self.current_style()
        self.font.setCurrentFont(QFont(st.get("fontname", "Arial")))
        self.size.setValue(_f(st.get("fontsize", 56)))
        for field, btn in self.flag_buttons.items():
            btn.setChecked(str(st.get(field, "0")) not in ("0", ""))
        for field, btn in self.colors.items():
            btn.set_color(_ass_color_to_ours(st.get(field, "&H00FFFFFF")))
        self.border.setCurrentIndex(1 if str(st.get("borderstyle", "1")) == "3" else 0)
        for field, spin in self.style_nums.items():
            spin.setValue(_f(st.get(field, 0)))
        btn = self.align_group.button(int(_f(st.get("alignment", 2))) or 2)
        if btn is not None:
            btn.setChecked(True)
        for field, spin in self.style_margins.items():
            spin.setValue(int(_f(st.get(field, 0))))
        has = self.sub is not None
        for section in ("line", "props"):
            self.sections[section].setEnabled(has)
        if has:
            meta = self.sub.ass
            self.layer.setValue(int(meta.get("layer", 0)))
            for field, spin in self.line_margins.items():
                spin.setValue(int(meta.get(field, 0)))
            actors = sorted({s.ass.get("name", "") for s in self.project.subs if s.ass and s.ass.get("name")})
            self.actor.clear()
            self.actor.addItems(actors)
            self.actor.setCurrentText(meta.get("name", ""))
            self.vertical.setChecked(bool(meta.get("vertical", False)))
            self.anim.setCurrentIndex(max(0, self.anim.findData(meta.get("anim", "none"))))
            self.anim_ms.setValue(int(meta.get("anim_ms", 250)))
            rel = self.playhead - self.sub.start
            _keys, moving = ass_mode.key_values(self.project, self.sub)
            keyed = {p for k in self.sub.keys for p in k if p in PROPS}
            pos = ass_mode.value_at(self.project, self.sub, rel, "pos")
            self.pos_x.setValue(pos[0])
            self.pos_y.setValue(pos[1])
            for prop, widget in self.prop_widgets.items():
                value = ass_mode.value_at(self.project, self.sub, rel, prop)
                if PROPS[prop] == "color":
                    widget.set_color(value)
                else:
                    widget.setValue(float(value))
            for prop, label in self.prop_labels.items():
                over = prop in meta.get("over", {})
                label.setText(PROP_NAMES[prop] + (" ◆" if prop in keyed else " •" if over else ""))
            inside = self.sub.start <= self.playhead <= self.sub.end
            near = any(abs(k["t"] - rel) <= 60 for k in self.sub.keys)
            self.key_add.setEnabled(inside and not near)
            self.key_remove.setEnabled(near)
            self.ease.setEnabled(len(self.sub.keys) >= 2)
            if len(self.sub.keys) >= 2:
                self.ease.setCurrentIndex(max(0, self.ease.findData(ass_mode.segment_ease(self.sub, rel))))
            self.key_hint.setText(
                f"Ключей: {len(self.sub.keys)}. Меняйте значения ниже или двигайте текст на видео — в этом месте "
                "поставится ключ. ◆ — свойство анимируется." if self.sub.keys else
                "Значения ниже — для всей строки (• — задано здесь). Поставьте ключ, перейдите на другой кадр и "
                "поменяйте значение — между ключами оно будет меняться само.")
        self.sections["style"].set_summary(f"{st.get('name')} · {st.get('fontname')} {_n(_f(st.get('fontsize', 0)))}")
        self._loading = False


def _f(v) -> float:
    try:
        return float(v)
    except (TypeError, ValueError):
        return 0.0


def _n(v: float) -> str:
    v = round(float(v), 2)
    return str(int(v)) if v == int(v) else f"{v:g}"
