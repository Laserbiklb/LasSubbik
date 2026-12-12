"""Окно «Настройки» (Файл → «Настройки…»): разделы слева, справа — карточки со строками.

В каждой строке слева название и серая подсказка, справа переключатель, список, поле или кнопка.
Всё применяется сразу, кнопки «Сохранить» нет. Раскладка — как в Transbik, цвета — LasSubbik.
"""
from __future__ import annotations

from PySide6.QtCore import QRectF, QSize, Qt, QUrl, Signal
from PySide6.QtGui import QColor, QDesktopServices, QPainter
from PySide6.QtWidgets import (
    QAbstractButton, QComboBox, QDialog, QFrame, QHBoxLayout, QLabel, QLineEdit, QPushButton, QScrollArea,
    QStackedWidget, QVBoxLayout, QWidget,
)


class Switch(QAbstractButton):
    """Переключатель «вкл/выкл» вместо галочки: синий — включено."""

    def __init__(self, on: bool = False, parent=None) -> None:
        super().__init__(parent)
        self.setCheckable(True)
        self.setChecked(on)
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)

    def sizeHint(self) -> QSize:
        return QSize(40, 22)

    def paintEvent(self, _e) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        r = QRectF(1, 1, self.width() - 2, self.height() - 2)
        on = self.isChecked()
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(QColor("#3d62a8" if on else "#3a3a44"))
        p.drawRoundedRect(r, r.height() / 2, r.height() / 2)
        d = r.height() - 6
        x = r.right() - d - 3 if on else r.left() + 3
        p.setBrush(QColor("#ffffff" if on else "#b9b9c4"))
        p.drawEllipse(QRectF(x, r.top() + 3, d, d))
        p.end()


def card(*rows: QWidget) -> QWidget:
    box = QWidget()
    box.setObjectName("card")
    box.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
    col = QVBoxLayout(box)
    col.setContentsMargins(0, 0, 0, 0)
    col.setSpacing(0)
    for n, row in enumerate(rows):
        if n:
            line = QFrame()
            line.setObjectName("setLine")
            line.setFixedHeight(1)
            col.addWidget(line)
        col.addWidget(row)
    return box


def row(title: str, hint: str, *controls: QWidget) -> QWidget:
    """Строка настройки: название и подсказка слева, управление справа."""
    holder = QWidget()
    holder.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
    line = QHBoxLayout(holder)
    line.setContentsMargins(16, 11, 16, 11)
    line.setSpacing(18)
    text = QVBoxLayout()
    text.setSpacing(3)
    name = QLabel(title)
    name.setObjectName("setTitle")
    text.addWidget(name)
    if hint:
        sub = QLabel(hint)
        sub.setObjectName("progressDetail")
        sub.setWordWrap(True)
        sub.setTextFormat(Qt.TextFormat.RichText)
        sub.setOpenExternalLinks(True)
        text.addWidget(sub)
    line.addLayout(text, 1)
    for c in controls:
        line.addWidget(c, 0, Qt.AlignmentFlag.AlignVCenter)
    return holder


def button(text: str, slot) -> QPushButton:
    btn = QPushButton(text)
    btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
    btn.clicked.connect(slot)
    return btn


class SettingsDialog(QDialog):
    """Создаётся один раз и живёт вместе с окном: блок «Модели и ускорение» обновляется и когда окно закрыто."""

    projectChanged = Signal()

    def __init__(self, window) -> None:
        super().__init__(window)
        self.win = window
        self.settings = window.settings
        self.setWindowTitle("Настройки")
        self.resize(920, 640)
        grid = QHBoxLayout(self)
        grid.setContentsMargins(0, 0, 0, 0)
        grid.setSpacing(0)
        nav = QWidget()
        nav.setObjectName("setNav")
        nav.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        nav.setFixedWidth(230)
        self.nav_col = QVBoxLayout(nav)
        self.nav_col.setContentsMargins(8, 12, 8, 12)
        self.nav_col.setSpacing(2)
        grid.addWidget(nav)
        self.pages = QStackedWidget()
        grid.addWidget(self.pages, 1)
        self.nav: dict[str, QPushButton] = {}
        self.page_index: dict[str, int] = {}

        self._group("Программа · для всех проектов")
        self._add("general", "Общее", self._page_general())
        self._add("keys", "Горячие клавиши", self._page_keys())
        self._add("translate", "Перевод и автосубтитры", self._page_translate())
        self._add("models", "Модели и ускорение", self._page_models())
        self._add("help", "Помощь", self._page_help())
        self._group("Открытый проект")
        self._add("project", "Проект", self._page_project())
        self.nav_col.addStretch(1)
        self.show_section(self.settings.sections.get("settings_page") or "general")

    # ---------- каркас ----------
    def _group(self, text: str) -> None:
        label = QLabel(text)
        label.setObjectName("setGroup")
        self.nav_col.addSpacing(6 if self.nav else 0)
        self.nav_col.addWidget(label)

    def _add(self, key: str, title: str, page: QWidget) -> None:
        btn = QPushButton(title)
        btn.setObjectName("setNavButton")
        btn.setCheckable(True)
        btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        btn.clicked.connect(lambda _=False, k=key: self.show_section(k))
        self.nav_col.addWidget(btn)
        self.nav[key] = btn
        self.page_index[key] = self.pages.addWidget(page)

    def _page(self, title: str, lead: str, *parts: QWidget, scroll: bool = True) -> QWidget:
        body = QWidget()
        col = QVBoxLayout(body)
        col.setContentsMargins(24, 18, 24, 18)
        col.setSpacing(12)
        head = QLabel(title)
        head.setObjectName("panelTitle")
        col.addWidget(head)
        if lead:
            sub = QLabel(lead)
            sub.setObjectName("progressDetail")
            sub.setWordWrap(True)
            col.addWidget(sub)
        for part in parts:
            col.addWidget(part)
        if not scroll:
            return body
        col.addStretch(1)
        area = QScrollArea()
        area.setWidgetResizable(True)
        area.setFrameShape(QFrame.Shape.NoFrame)
        area.setWidget(body)
        return area

    def show_section(self, key: str) -> None:
        if key not in self.nav:
            key = "general"
        for k, btn in self.nav.items():
            btn.setChecked(k == key)
        self.pages.setCurrentIndex(self.page_index[key])
        self.settings.sections["settings_page"] = key
        if key == "keys":
            self.keys_editor.reload()
        if key == "project":
            self._sync_project()

    def open_at(self, section: str | None = None) -> None:
        """Показать окно (section — сразу на нужном разделе)."""
        self._sync()
        if section:
            self.show_section(section)
        self.show()
        self.raise_()
        self.activateWindow()

    def done(self, result: int) -> None:
        self.settings.save()
        super().done(result)

    # ---------- разделы ----------
    def _switch(self, on: bool, slot) -> Switch:
        sw = Switch(on)
        sw.toggled.connect(slot)
        return sw

    def _set(self, name: str, value) -> None:
        setattr(self.settings, name, value)
        self.settings.save()

    def _page_general(self) -> QWidget:
        w = self.win
        self.sw_save = self._switch(self.settings.always_save, lambda on: self._set("always_save", on))
        self.sw_pad = self._switch(self.settings.touchpad, self._touchpad)
        self.sw_bg = self._switch(self.settings.bg_render, lambda on: w.act_bg.isChecked() != on and w.act_bg.trigger())
        self.toast_box = QComboBox()
        places = {"tl": "Слева сверху", "tr": "Справа сверху", "bl": "Слева снизу", "br": "Справа снизу",
                  "c": "Посередине окна"}
        for key, text in places.items():
            self.toast_box.addItem(text, key)
        self.toast_box.activated.connect(lambda _i: w._set_toast_pos(self.toast_box.currentData()))
        return self._page(
            "Общее", "Как ведёт себя программа. Действует на все проекты.",
            card(row("Сохранять без вопроса", "При закрытии программы или открытии другого проекта изменения "
                                              "сохраняются сами.", self.sw_save),
                 row("Фоновый рендер", "Пока вы работаете, программа заранее рендерит куски ролика — кнопке «Рендер» "
                                       "остаётся их склеить.", self.sw_bg),
                 row("Тачпад", "Свайп вверх-вниз листает дорожки, влево-вправо — время. Колесо мыши тогда листает "
                               "только дорожки, время — Shift+колесо.", self.sw_pad),
                 row("Где показывать сообщения", "Короткие сообщения внутри окна: углы или середина.", self.toast_box)))

    def _touchpad(self, on: bool) -> None:
        self._set("touchpad", on)
        self.win.timeline.touchpad = on

    def _page_keys(self) -> QWidget:
        from .hotkeys import HotkeysEditor
        self.keys_editor = HotkeysEditor(self.settings, hint=False)

        def saved() -> None:
            self.keys_editor.save()
            self.win.apply_hotkeys()
        self.keys_editor.changed.connect(saved)
        return self._page("Горячие клавиши",
                          "Щёлкните по клавише и нажмите новую. ✕ — убрать клавишу: без клавиш команда отключена. "
                          "↺ — вернуть как было. Русская и английская раскладка — одно и то же.",
                          self.keys_editor, scroll=False)

    def _page_translate(self) -> QWidget:
        from . import asr_online, offline_mt
        from .deepl import KEYS_URL
        self.deepl = QLineEdit(self.settings.deepl_key)
        self.deepl.setPlaceholderText("xxxxxxxx-xxxx-…:fx")
        self.deepl.setEchoMode(QLineEdit.EchoMode.PasswordEchoOnEdit)
        self.deepl.setFixedWidth(230)
        self.deepl.editingFinished.connect(lambda: self._set("deepl_key", self.deepl.text().strip()))
        self.groq = QLineEdit(self.settings.groq_key)
        self.groq.setPlaceholderText("gsk_…")
        self.groq.setEchoMode(QLineEdit.EchoMode.PasswordEchoOnEdit)
        self.groq.setFixedWidth(230)
        self.groq.editingFinished.connect(self._groq_saved)
        self.where = QComboBox()
        self.where.addItem("На этом компьютере", "local")
        self.where.addItem("Онлайн через Groq", "groq")
        self.where.activated.connect(lambda _i: self._where(self.where.currentData()))
        self.offline = QComboBox()
        best = offline_mt.recommended()
        for key, (_spec, name, hint) in offline_mt.ENGINES.items():
            self.offline.addItem(name + (" ★" if key == best else ""), key)
            self.offline.setItemData(self.offline.count() - 1, hint, Qt.ItemDataRole.ToolTipRole)
        self.offline.activated.connect(lambda _i: self._set("translate_offline", self.offline.currentData()))
        return self._page(
            "Перевод и автосубтитры", "Ключи сервисов и чем распознавать и переводить. Ключи хранятся только "
                                      "в настройках на этом компьютере.",
            card(row("Ключ DeepL", "Бесплатный тариф «DeepL API Free» — 500 000 знаков в месяц. При оформлении "
                                   "попросят адрес проживания — подойдёт любой, можно придумать.",
                     self.deepl, button("Где взять", lambda: QDesktopServices.openUrl(QUrl(KEYS_URL)))),
                 row("Перевод без интернета", "Нейросеть на этом компьютере. ★ — подходит этому компьютеру. "
                                              "Скачивается при первом переводе.", self.offline)),
            card(row("Где распознавать автосубтитры", "Онлайн через Groq компьютер не нагружается, но звук "
                                                     "роликов уходит на серверы Groq.", self.where),
                 row("Ключ Groq", f"Бесплатно: до 2 часов звука в час. Ключ — на "
                                  f"<a style='color:#9fb4dd' href='{asr_online.KEY_PAGE}'>console.groq.com/keys</a> (вход через Google), "
                                  "«Create API Key».", self.groq)))

    def _groq_saved(self) -> None:
        self._set("groq_key", self.groq.text().strip())
        self.win.subs_panel.show_auto_where()

    def _where(self, where: str) -> None:
        if where == "groq" and not self.settings.groq_key:
            self.where.setCurrentIndex(0)
            self.groq.setFocus()
            self.win.toast("Сначала вставьте ключ Groq — строкой ниже.")
            return
        self._set("asr_where", where)
        self.win.subs_panel.show_auto_where()

    def _page_models(self) -> QWidget:
        from .models_box import ModelsBox
        self.models_box = ModelsBox()
        return self._page("Модели и ускорение", "Какие нейросети скачаны, сколько места занимают и на чём считают.",
                          self.models_box)

    def _page_help(self) -> QWidget:
        w = self.win
        return self._page(
            "Помощь", "Если что-то сломалось или работает не так.",
            card(row("Отчёт о неполадке", "Журналы, настройки и сведения о компьютере в одном файле — его можно "
                                          "просто отправить. Ключи туда не попадают.", button("Собрать…", w.make_report)),
                 row("Что программа знает о компьютере", "Видеокарта, процессор и что из этого программа выбрала.",
                     button("Показать", w.show_hardware)),
                 row("Обновления", "Программа и так проверяет их при запуске и раз в час.",
                     button("Проверить", lambda: w.check_updates(manual=True))),
                 row("Что нового", "История версий.", button("Открыть", w.show_history)),
                 row("Список клавиш", "Все горячие клавиши такими, какие они сейчас.", button("Показать", w.show_keys))))

    def _page_project(self) -> QWidget:
        self.sw_ass = Switch(False)
        self.sw_ass.toggled.connect(self._ass_toggled)
        self.project_name = QLabel("")
        self.project_name.setObjectName("progressDetail")
        return self._page(
            "Проект", "Настройки только этого проекта — сохраняются вместе с ним.",
            self.project_name,
            card(row("Субтитры в режиме ASS (libass)", "Вкладка «Субтитры» работает с настоящим .ass: стили по имени, "
                                                       "все теги, показ и рендер через libass.", self.sw_ass)))

    def _ass_toggled(self, on: bool) -> None:
        if self._syncing:
            return
        w = self.win
        if w.act_ass_mode.isChecked() != on:
            w.act_ass_mode.trigger()                # там же вопрос и пересчёт — как было в меню «Файл»
        self._sync_project()

    _syncing = False

    def _sync_project(self) -> None:
        self._syncing = True
        self.sw_ass.setChecked(self.win.act_ass_mode.isChecked())
        self.project_name.setText(self.win.project_label.text())
        self._syncing = False

    def _sync(self) -> None:
        """Перед показом: значения могли поменяться в других местах программы."""
        s = self.settings
        for sw, on in ((self.sw_save, s.always_save), (self.sw_pad, s.touchpad), (self.sw_bg, s.bg_render)):
            sw.blockSignals(True)
            sw.setChecked(on)
            sw.blockSignals(False)
            sw.update()
        self.toast_box.setCurrentIndex(max(0, self.toast_box.findData(s.toast_pos)))
        self.deepl.setText(s.deepl_key)
        self.groq.setText(s.groq_key)
        self.where.setCurrentIndex(max(0, self.where.findData(s.asr_where)))
        self.offline.setCurrentIndex(max(0, self.offline.findData(s.translate_offline or "")))
        self.models_box.refresh()
        self._sync_project()
