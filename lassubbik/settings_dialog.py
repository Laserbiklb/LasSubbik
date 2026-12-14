"""Окно «Настройки» (Файл → «Настройки…»): разделы слева, справа — карточки со строками.

В каждой строке слева название и серая подсказка, справа переключатель, список, поле или кнопка.
Всё применяется сразу, кнопки «Сохранить» нет. Раскладка — как в Transbik, цвета — LasSubbik.
"""
from __future__ import annotations

import os
import threading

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
    _disk_done = Signal(dict)                # размеры служебных папок посчитаны (считаем в стороне)

    def __init__(self, window) -> None:
        super().__init__(window)
        self.win = window
        self.settings = window.settings
        self.setWindowTitle("Настройки")
        self.resize(920, 640)
        self._disk_done.connect(self._show_disk)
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
        # таблица клавиш — сотни кнопок; строится, когда раздел впервые открывают, а не при открытии настроек
        self.keys_editor = None
        self._keys_holder = QWidget()
        hold = QVBoxLayout(self._keys_holder)
        hold.setContentsMargins(0, 0, 0, 0)
        self._add("keys", "Горячие клавиши", self._keys_holder)
        self._add("spell", "Словарь проверки", self._page_spell())
        self._add("disk", "Место на диске", self._page_disk())
        self._add("translate", "Перевод и автосубтитры", self._page_translate())
        self._add("prompts", "Промты для ChatGPT", self._page_prompts())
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
        changed = self.pages.currentIndex() != self.page_index[key]
        self.pages.setCurrentIndex(self.page_index[key])
        if changed and self.isVisible():
            from .widgets import nudge_in
            nudge_in(self.pages.currentWidget())    # раздел встаёт на место коротким движением
        self.settings.sections["settings_page"] = key
        if key == "keys":
            if self.keys_editor is None:
                self._keys_holder.layout().addWidget(self._page_keys())
            self.keys_editor.reload()
        if key == "project":
            self._sync_project()
        if key == "disk":
            self._count_disk()
        if key == "spell":
            self._show_words()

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

    def _animations(self, on: bool) -> None:
        from . import widgets
        self._set("animations", on)
        widgets.ANIMATE = on

    def _set(self, name: str, value) -> None:
        setattr(self.settings, name, value)
        self.settings.save()

    def _page_general(self) -> QWidget:
        w = self.win
        self.sw_save = self._switch(self.settings.always_save, lambda on: self._set("always_save", on))
        self.sw_pad = self._switch(self.settings.touchpad, self._touchpad)
        self.sw_bg = self._switch(self.settings.bg_render, lambda on: w.act_bg.isChecked() != on and w.act_bg.trigger())
        self.sw_anim = self._switch(self.settings.animations, self._animations)

        def ripple(name: str):
            def flip(on: bool) -> None:
                self._set(name, on)
                setattr(w.timeline, name, on)
            return flip
        self.sw_ripple_start = self._switch(self.settings.ripple_start, ripple("ripple_start"))
        self.sw_ripple_gap = self._switch(self.settings.ripple_gap, ripple("ripple_gap"))
        self.toast_box = QComboBox()
        places = {"tl": "Слева сверху", "tr": "Справа сверху", "bl": "Слева снизу", "br": "Справа снизу",
                  "c": "Посередине окна"}
        for key, text in places.items():
            self.toast_box.addItem(text, key)
        self.toast_box.activated.connect(lambda _i: w._set_toast_pos(self.toast_box.currentData()))
        self.sw_notify = self._switch(self.settings.notify_on, lambda on: self._set("notify_on", on))
        self.autosave_box = QComboBox()
        self.autosave_box.addItem("после каждого действия", 0)
        for minutes in (1, 2, 5, 30, 60):
            self.autosave_box.addItem("раз в минуту" if minutes == 1 else "раз в час" if minutes == 60 else f"раз в {minutes} мин",
                                      minutes)
        self.autosave_box.activated.connect(lambda _i: self._autosave_chosen())
        return self._page(
            "Общее", "Как ведёт себя программа. Действует на все проекты.",
            card(row("Сохранять без вопроса", "При закрытии программы или открытии другого проекта изменения "
                                              "сохраняются сами.", self.sw_save),
                 row("Фоновый рендер", "Пока вы работаете, программа заранее рендерит куски ролика — кнопке «Рендер» "
                                       "остаётся их склеить.", self.sw_bg),
                 row("Тачпад", "Свайп вверх-вниз листает дорожки, влево-вправо — время. Колесо мыши тогда листает "
                               "только дорожки, время — Shift+колесо.", self.sw_pad),
                 row("Где показывать сообщения", "Короткие сообщения внутри окна: углы или середина.", self.toast_box),
                 row("Анимация интерфейса", "Плашки переезжают, блоки раскрываются плавно. Выключите, если движение "
                                            "мешает или компьютер слабый.", self.sw_anim)),
            card(row("Сдвигать к началу", "Удалили кусок видео в начале — ролик съезжает к нулю, а с ним субтитры, маски "
                                          "и всё остальное, чтобы ничего не разошлось.", self.sw_ripple_start),
                 row("Закрывать дырки", "Удалили кусок видео из середины — всё, что правее, подъезжает влево вплотную. "
                                        "Что лежало над удалённым куском, убирается вместе с ним.", self.sw_ripple_gap)),
            card(row("Уведомления Windows", "Сообщать, когда долгая задача закончилась или не получилась, а окно "
                                            "LasSubbik свёрнуто или закрыто другим окном.", self.sw_notify),
                 row("Проверить", "Показать пробное уведомление.",
                     button("Показать", lambda: w._notify("LasSubbik", "Так выглядит уведомление о готовой задаче.",
                                                          force=True)))),
            card(row("Автосохранение", "Как часто откладывать несохранённую работу на случай сбоя или отключения света — "
                                       "сам файл проекта при этом не меняется. «После каждого действия» — проект "
                                       "сохраняется прямо в свой файл после любой правки.", self.autosave_box)))

    def _autosave_chosen(self) -> None:
        self._set("autosave_min", self.autosave_box.currentData())
        self.win._autosave.setInterval(self.win.autosave_interval())

    # ---------- словарь проверки ----------
    def _page_spell(self) -> QWidget:
        from PySide6.QtWidgets import QListWidget
        self.words = QListWidget()
        self.words.setSelectionMode(QListWidget.SelectionMode.ExtendedSelection)
        self.words.setMinimumHeight(260)
        self.words_note = QLabel("")
        self.words_note.setObjectName("progressDetail")
        self.word_new = QLineEdit()
        self.word_new.setPlaceholderText("Новое слово")
        self.word_new.returnPressed.connect(self._add_word)
        line = QWidget()
        lay = QHBoxLayout(line)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.addWidget(self.word_new, 1)
        lay.addWidget(button("Добавить", self._add_word))
        lay.addWidget(button("Убрать выбранные", self._remove_words))
        return self._page("Словарь проверки",
                          "Слова, которые проверка текста не считает ошибками: имена, сленг, названия. Сюда попадает "
                          "всё, что вы отметили «это не ошибка».",
                          self.words, line, self.words_note)

    def _show_words(self) -> None:
        self.words.clear()
        self.words.addItems(sorted(self.settings.spell_ignore))
        count = len(self.settings.spell_ignore)
        self.words_note.setText(f"Слов в словаре: {count}." if count else "Словарь пуст.")

    def _save_words(self, words) -> None:
        self.settings.spell_ignore = sorted({w.strip().lower() for w in words if w.strip()})
        self.settings.save()
        self.win._spell_words_changed()
        self._show_words()

    def _add_word(self) -> None:
        word = self.word_new.text().strip()
        if word:
            self.word_new.clear()
            self._save_words(list(self.settings.spell_ignore) + [word])

    def _remove_words(self) -> None:
        gone = {item.text() for item in self.words.selectedItems()}
        if gone:
            self._save_words([w for w in self.settings.spell_ignore if w not in gone])

    # ---------- место на диске ----------
    def _disk_parts(self) -> list:
        from . import audio, chunks, prep_cache, proxy
        return [("render", "Заготовки рендера", "Готовые куски ролика от фонового рендера: кнопке «Рендер» остаётся их "
                                               "склеить. Без них первый рендер пройдёт целиком.", [chunks.CACHE_DIR, prep_cache.ROOT]),
                ("proxy", "Видео для просмотра", "Облегчённые копии тяжёлых роликов, чтобы окно просмотра не тормозило. "
                                                 "Создаются заново при открытии проекта. Копии роликов, не открывавшихся месяц, удаляются сами.", [proxy.PROXY_DIR]),
                ("audio", "Звук", "Распакованный звук роликов для таймлайна и просмотра. Создаётся заново при открытии "
                                  "проекта. Звук роликов, не открывавшихся месяц, удаляется сам.", [audio.CACHE_DIR])]

    def _page_disk(self) -> QWidget:
        self.disk_sizes: dict[str, QLabel] = {}
        rows = []
        for key, title, hint, _dirs in self._disk_parts():
            size = QLabel("…")
            size.setObjectName("panelCount")
            self.disk_sizes[key] = size
            rows.append(row(title, hint, size, button("Очистить", lambda _=False, k=key: self._clear_disk(k))))
        self.limit_box = QComboBox()
        for gb in (5, 12, 30):
            self.limit_box.addItem(f"до {gb} ГБ", gb)
        self.limit_box.activated.connect(lambda _i: self._limit_chosen())
        self.disk_note = QLabel("")
        self.disk_note.setObjectName("progressDetail")
        self.disk_note.setWordWrap(True)
        return self._page("Место на диске",
                          "Служебные файлы, которые программа создаёт сама, чтобы работать быстрее. Их можно удалить — "
                          "проекты, настройки и скачанные модели не пострадают.",
                          card(*rows),
                          card(row("Сколько места можно занять заготовками рендера",
                                   "Когда места больше — самые давние заготовки удаляются сами.", self.limit_box)),
                          self.disk_note)

    def _limit_chosen(self) -> None:
        from . import chunks
        self._set("cache_gb", self.limit_box.currentData())
        chunks.CACHE_LIMIT = self.settings.cache_gb * 2**30
        threading.Thread(target=lambda: (chunks.trim_cache(), self._disk_done.emit(self._measure())), daemon=True).start()

    def _measure(self) -> dict:
        from .models_box import folder_size
        return {key: sum(folder_size(d) for d in dirs if os.path.isdir(d)) for key, _t, _h, dirs in self._disk_parts()}

    def _count_disk(self) -> None:
        threading.Thread(target=lambda: self._disk_done.emit(self._measure()), daemon=True).start()

    def _show_disk(self, sizes: dict) -> None:
        from .models import fmt_size
        for key, label in self.disk_sizes.items():
            label.setText(fmt_size(sizes.get(key, 0)) if sizes.get(key) else "пусто")

    def _clear_disk(self, key: str) -> None:
        """Удаляет служебные файлы. Занятые прямо сейчас (открытый ролик) Windows удалить не даст — они останутся."""
        import shutil
        w = self.win
        if w.tasks.busy:
            w.toast("Сейчас идёт задача — очистить можно, когда она закончится.")
            return
        w.bg.stop()                              # фоновый рендер как раз пишет в эти папки
        dirs = next(d for k, _t, _h, d in self._disk_parts() if k == key)

        def work() -> None:
            for folder in dirs:
                if not os.path.isdir(folder):
                    continue
                for name in os.listdir(folder):
                    path = os.path.join(folder, name)
                    try:
                        shutil.rmtree(path) if os.path.isdir(path) else os.remove(path)
                    except OSError:
                        pass                     # файл занят открытым проектом — пропускаем
            self._disk_done.emit(self._measure())
        self.disk_sizes[key].setText("…")
        self.disk_note.setText("Если что-то осталось — эти файлы заняты открытым проектом. Они освободятся, "
                               "когда проект будет закрыт.")
        threading.Thread(target=work, daemon=True).start()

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

    def _page_prompts(self) -> QWidget:
        """Тексты, которые программа отдаёт в ChatGPT: перевод субтитров и обложка. Пустое поле — обычный текст."""
        from PySide6.QtWidgets import QPlainTextEdit
        from .cover_gpt import DEFAULT_COVER_PROMPT
        from .translate import DEFAULT_RULES

        def block(title: str, note: str, field: str, default: str) -> QWidget:
            box = QWidget()
            col = QVBoxLayout(box)
            col.setContentsMargins(0, 0, 0, 0)
            col.setSpacing(6)
            head = QLabel(title)
            head.setObjectName("sectionTitle")
            col.addWidget(head)
            hint = QLabel(note)
            hint.setObjectName("progressDetail")
            hint.setWordWrap(True)
            col.addWidget(hint)
            edit = QPlainTextEdit(getattr(self.settings, field) or default)
            edit.setMinimumHeight(150)

            def save() -> None:
                text = edit.toPlainText().strip()
                self._set(field, "" if not text or text == default.strip() else text)

            edit.textChanged.connect(save)
            col.addWidget(edit)
            row = QHBoxLayout()
            row.addStretch(1)
            reset = QPushButton("Вернуть как было")
            reset.setAutoDefault(False)
            reset.clicked.connect(lambda: edit.setPlainText(default))
            row.addWidget(reset)
            col.addLayout(row)
            return box

        return self._page(
            "Промты для ChatGPT",
            "Эти тексты программа копирует для ChatGPT. Меняйте как удобно — сохраняется сразу.",
            block("Перевод субтитров",
                  "Как переводить. Правила про номера реплик и формат ответа программа добавляет сама — "
                  "без них она не разберёт ответ, поэтому их здесь нет.",
                  "prompt_translate", DEFAULT_RULES),
            block("Обложка («Нарисовать в ChatGPT» в разделе «Обложка»)",
                  "Что рисовать по кадру. Соотношение сторон видео программа добавляет сама.",
                  "prompt_cover", DEFAULT_COVER_PROMPT),
        )

    def _page_translate(self) -> QWidget:
        from . import asr_assembly, asr_online, offline_mt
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
        self.where.addItem("Онлайн через AssemblyAI", "assembly")
        self.assembly = QLineEdit(self.settings.assembly_key)
        self.assembly.setPlaceholderText("ключ AssemblyAI")
        self.assembly.setEchoMode(QLineEdit.EchoMode.PasswordEchoOnEdit)
        self.assembly.setFixedWidth(230)
        self.assembly.editingFinished.connect(self._assembly_saved)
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
            card(row("Где распознавать автосубтитры", "Онлайн компьютер не нагружается, но звук роликов уходит "
                                                     "на серверы выбранного сервиса.", self.where),
                 row("Ключ Groq", f"Бесплатно: до 2 часов звука в час. Ключ — на "
                                  f"<a style='color:#9fb4dd' href='{asr_online.KEY_PAGE}'>console.groq.com/keys</a> (вход через Google), "
                                  "«Create API Key».", self.groq),
                 row("Ключ AssemblyAI", f"Новому аккаунту — 50 долларов без карты, дальше платно за час звука. Ключ — в "
                                        f"<a style='color:#9fb4dd' href='{asr_assembly.KEY_PAGE}'>кабинете AssemblyAI</a> "
                                        "после регистрации.", self.assembly)))

    def _assembly_saved(self) -> None:
        self._set("assembly_key", self.assembly.text().strip())
        self.win.subs_panel.show_auto_where()

    def _groq_saved(self) -> None:
        self._set("groq_key", self.groq.text().strip())
        self.win.subs_panel.show_auto_where()

    def _where(self, where: str) -> None:
        if where == "groq" and not self.settings.groq_key:
            self.where.setCurrentIndex(0)
            self.groq.setFocus()
            self.win.toast("Сначала вставьте ключ Groq — строкой ниже.")
            return
        if where == "assembly" and not self.settings.assembly_key:
            self.where.setCurrentIndex(0)
            self.assembly.setFocus()
            self.win.toast("Сначала вставьте ключ AssemblyAI — строкой ниже.")
            return
        self._set("asr_where", where)
        self.win.subs_panel.show_auto_where()

    def _page_models(self) -> QWidget:
        self.models_box = self.win.models_box        # список живёт в главном окне, здесь он только показан
        return self._page("Модели и ускорение", "Какие нейросети скачаны, сколько места занимают и на чём считают.",
                          self.models_box)

    def _page_help(self) -> QWidget:
        from . import __version__, shown
        w = self.win
        self.sw_update = self._switch(self.settings.auto_update, lambda on: self._set("auto_update", on))
        self.sw_lag = self._switch(self.settings.lag_log, w.set_lag_log)
        author = QLabel(f"LasSubbik beta {__version__} · By Laserbik")      # подпись автора — мелко под разделом
        author.setObjectName("progressDetail")
        author.setAlignment(Qt.AlignmentFlag.AlignRight)
        author.setStyleSheet("font-size: 8.5pt;")
        return self._page(
            "Помощь", "Если что-то сломалось или работает не так.",
            card(row("Отчёт о неполадке", "Журналы, настройки и сведения о компьютере в одном файле — его можно "
                                          "просто отправить. Ключи туда не попадают.", button("Собрать…", w.make_report)),
                 row("Журнал лагов", "Программа записывает, когда окно замирает дольше 50 мс и на чём, и как ровно "
                                     "идут кадры при проигрывании. Только названия действий и цифры — без текста и "
                                     "имён файлов. Попадает в отчёт о неполадке.", self.sw_lag),
                 row("Файл журнала лагов", "Что уже записано: сверху — где тормозит чаще всего.",
                     button("Открыть", w.show_lag_log)),
                 row("Что программа знает о компьютере", "Видеокарта, процессор и что из этого программа выбрала.",
                     button("Показать", w.show_hardware)),
                 row("Обновления", f"Установлена версия {shown()}.",
                     button("Проверить", lambda: w.check_updates(manual=True))),
                 row("Проверять обновления автоматически", "При запуске и раз в час. Выключено — только кнопкой "
                                                          "«Проверить».", self.sw_update),
                 row("Что нового", "История версий.", button("Открыть", w.show_history))),
            author)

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
        self.autosave_box.setCurrentIndex(max(0, self.autosave_box.findData(s.autosave_min)))
        self.limit_box.setCurrentIndex(max(0, self.limit_box.findData(s.cache_gb)))
        for sw, on in ((self.sw_save, s.always_save), (self.sw_pad, s.touchpad), (self.sw_bg, s.bg_render),
                       (self.sw_anim, s.animations), (self.sw_ripple_start, s.ripple_start), (self.sw_ripple_gap, s.ripple_gap),
                       (self.sw_notify, s.notify_on), (self.sw_update, s.auto_update),
                       *(((self.sw_lag, s.lag_log),) if hasattr(self, "sw_lag") else ())):
            sw.blockSignals(True)
            sw.setChecked(on)
            sw.blockSignals(False)
            sw.update()
        self.toast_box.setCurrentIndex(max(0, self.toast_box.findData(s.toast_pos)))
        self.deepl.setText(s.deepl_key)
        self.groq.setText(s.groq_key)
        self.assembly.setText(s.assembly_key)
        self.where.setCurrentIndex(max(0, self.where.findData(s.asr_where)))
        self.offline.setCurrentIndex(max(0, self.offline.findData(s.translate_offline or "")))
        self.models_box.refresh()
        self._sync_project()
