"""Правая панель: список субтитров, оформление и пресеты."""
from __future__ import annotations

from PySide6.QtCore import QEvent, QObject, QSize, Qt, QTimer, Signal
from PySide6.QtGui import QAbstractTextDocumentLayout, QColor, QFont, QPainter, QPalette, QTextDocument
from PySide6.QtWidgets import (
    QAbstractItemView, QAbstractSpinBox, QApplication, QCheckBox, QComboBox, QFrame, QLineEdit, QScrollArea, QFontComboBox, QGridLayout, QHBoxLayout,
    QHeaderView, QInputDialog, QLabel, QMenu, QPushButton, QSlider, QSpinBox, QTableWidget, QTableWidgetItem,
    QStyle, QStyledItemDelegate, QStyleOptionViewItem, QToolButton, QVBoxLayout, QWidget,
)

from . import widgets as _widgets
from .fonts_menu import FontField
from .widgets import SlideGroup, FitScroll, JumpSlider, Section, nudge_in, panel_header, plural, seg_box, smooth_scroll, tween_height, Segmented
from .color_picker import ColorButton
from .project import ANIM_IN, ANIM_LOOP, ANIM_OUT, ANIM_TEXT_ONLY, BLENDS, DEFAULT_STYLE, EASINGS, EXTRA_PROPS, KEY_PROPS, Picture, Project, Sub, fmt_time, segment_key
from .settings import Settings
from .richtext import plain, to_html

NO_PRESET = "Свой стиль"


class NoWheel(QObject):
    """Колёсико мыши не меняет значение ползунка, числа или списка — оно прокручивает панель."""

    def eventFilter(self, _obj, event) -> bool:
        if event.type() == QEvent.Type.Wheel:
            parent = _obj.parent() if isinstance(_obj, QWidget) else None
            while parent is not None and not isinstance(parent, QScrollArea):
                parent = parent.parent()
            if parent is not None:              # прокручиваем панель сами, значение под мышью не трогаем
                bar = parent.verticalScrollBar()
                bar.setValue(bar.value() - event.angleDelta().y())
            event.accept()
            return True
        return False

    def protect(self, root: QWidget) -> None:
        for kind in (QSlider, QAbstractSpinBox, QComboBox):
            for widget in root.findChildren(kind):
                widget.installEventFilter(self)
                for child in widget.findChildren(QLineEdit):
                    child.installEventFilter(self)


class Grip(QWidget):
    """Полоска под списком субтитров: за неё список тянут вниз или вверх, меняя его высоту."""

    dragged = Signal(int)       # на сколько пикселей сдвинули
    released = Signal()

    def __init__(self) -> None:
        super().__init__()
        self.setFixedHeight(12)
        self.setCursor(Qt.CursorShape.SizeVerCursor)
        self.setToolTip("Потяните, чтобы изменить высоту списка")
        self._last: float | None = None
        self._hover = False

    def paintEvent(self, _e) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(QColor("#8fb4ff" if self._hover or self._last is not None else "#4a4a57"))
        p.drawRoundedRect(self.width() / 2 - 22, self.height() / 2 - 2, 44, 4, 2, 2)

    def enterEvent(self, _e) -> None:
        self._hover = True
        self.update()

    def leaveEvent(self, _e) -> None:
        self._hover = False
        self.update()

    def mousePressEvent(self, e) -> None:
        self._last = e.globalPosition().y()
        self.update()

    def mouseMoveEvent(self, e) -> None:
        if self._last is not None:
            y = e.globalPosition().y()
            self.dragged.emit(int(y - self._last))
            self._last = y

    def mouseReleaseEvent(self, _e) -> None:
        self._last = None
        self.released.emit()
        self.update()


MARKUP = Qt.ItemDataRole.UserRole + 1
SOURCE = Qt.ItemDataRole.UserRole + 2      # оригинал (английский) под переводом — чтобы сверять


class RowGlow(QWidget):
    """Подсветка строк списка, которые только что появились или изменились: светлеют и гаснут за 1,2 с."""

    def __init__(self, table) -> None:
        super().__init__(table.viewport())
        self.table = table
        self.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents)
        self.ids: set[str] = set()
        self.t0 = 0.0
        self.timer = QTimer(self)
        self.timer.setInterval(30)
        self.timer.timeout.connect(self._tick)
        self.hide()

    def start(self, ids) -> None:
        import time
        if not _widgets.ANIMATE:
            return
        self.ids, self.t0 = set(ids), time.monotonic()
        self.setGeometry(self.table.viewport().rect())
        self.show()
        self.raise_()
        self.timer.start()

    def _tick(self) -> None:
        import time
        if time.monotonic() - self.t0 > 1.2:
            self.timer.stop()
            self.hide()
            return
        self.setGeometry(self.table.viewport().rect())
        self.update()

    def paintEvent(self, _e) -> None:
        import time
        k = min(1.0, (time.monotonic() - self.t0) / 1.2)
        alpha = int(90 * (1 - k) ** 2)
        if alpha <= 0:
            return
        p = QPainter(self)
        colour = QColor(120, 170, 255, alpha)
        for row in range(self.table.rowCount()):
            cell = self.table.item(row, 0)
            if cell is None or cell.data(Qt.ItemDataRole.UserRole) not in self.ids:
                continue
            rect = self.table.visualRect(self.table.model().index(row, 0))
            if rect.bottom() < 0 or rect.top() > self.height():
                continue
            p.fillRect(0, rect.top(), self.width(), rect.height(), colour)


def source_hint(editor, source: str):
    """Плашка с оригиналом (английским) под полем ввода: исчезает вместе с полем."""
    hint = getattr(editor, "_source_hint", None)
    if hint is None:
        from PySide6.QtWidgets import QLabel
        hint = QLabel(editor.parentWidget())
        hint.setObjectName("sourceHint")
        hint.setWordWrap(True)
        hint.setTextFormat(Qt.TextFormat.PlainText)
        hint.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents)
        hint.setStyleSheet("#sourceHint { background: #101013; color: #b9c0d0; border: 1px solid #2c3140; border-top: none;"
                           " border-bottom-left-radius: 8px; border-bottom-right-radius: 8px; padding: 4px 8px; }")
        editor._source_hint = hint
        editor.destroyed.connect(hint.deleteLater)
    hint.setText(source)
    hint.ensurePolished()                  # иначе высота считается без отступов из стиля
    return hint


def parse_time(text: str) -> int | None:
    """«01:05.700», «1:05,7», «65.7», «1:01:05.700» — в миллисекунды. None — не время."""
    text = text.strip().replace(",", ".")
    if not text:
        return None
    try:
        parts = text.split(":")
        if len(parts) > 3:
            return None
        seconds = float(parts[-1])
        minutes = int(parts[-2]) if len(parts) >= 2 else 0
        hours = int(parts[-3]) if len(parts) == 3 else 0
    except ValueError:
        return None
    if seconds < 0 or minutes < 0 or hours < 0:
        return None
    return int(round(((hours * 60 + minutes) * 60 + seconds) * 1000))


class RichDelegate(QStyledItemDelegate):
    """Текст реплики в списке — с курсивом, жирным и цветом слов; правка — тем же полем, что и на видео."""

    def __init__(self, settings, parent=None) -> None:
        super().__init__(parent)
        self.settings = settings
        self.ass_mode = False
        self.on_live = None          # (строка, разметка) — текст на видео меняется сразу, пока печатаешь

    def _doc(self, index, option) -> QTextDocument:
        doc = QTextDocument()
        doc.setDefaultFont(option.font)
        doc.setDocumentMargin(2)
        if self.ass_mode:
            from html import escape
            doc.setHtml(escape(index.data(Qt.ItemDataRole.DisplayRole) or "").replace("\n", "<br>"))
        else:
            doc.setHtml(to_html(index.data(MARKUP) or index.data(Qt.ItemDataRole.DisplayRole) or ""))
        doc.setTextWidth(max(10, option.rect.width() - 8))
        return doc

    def _src_doc(self, index, option) -> QTextDocument | None:
        """Оригинал под переводом — мельче и серым. None — оригинала нет или показ выключен."""
        source = (index.data(SOURCE) or "").strip()
        if not source or not getattr(self.settings, "show_source", True):
            return None
        from html import escape
        doc = QTextDocument()
        font = QFont(option.font)
        font.setPointSizeF(max(7.0, font.pointSizeF() * 0.86))
        doc.setDefaultFont(font)
        doc.setDocumentMargin(2)
        doc.setHtml(escape(source).replace("\n", "<br>"))
        doc.setTextWidth(max(10, option.rect.width() - 8))
        return doc

    def paint(self, painter, option, index) -> None:
        opt = QStyleOptionViewItem(option)
        self.initStyleOption(opt, index)
        opt.text = ""
        style = opt.widget.style() if opt.widget else QApplication.style()
        style.drawControl(QStyle.ControlElement.CE_ItemViewItem, opt, painter, opt.widget)
        doc = self._doc(index, opt)
        self._underline(doc, index.data(Qt.ItemDataRole.DisplayRole) or "")
        selected = bool(opt.state & QStyle.StateFlag.State_Selected)
        # в выделенной строке текст всегда белый: системный цвет выделенного текста на Windows бывает чёрным
        colour = QColor("#ffffff") if selected else opt.palette.color(QPalette.ColorRole.Text)
        ctx = QAbstractTextDocumentLayout.PaintContext()
        ctx.palette.setColor(QPalette.ColorRole.Text, colour)
        src = self._src_doc(index, opt)
        total = doc.size().height() + (src.size().height() if src is not None else 0)
        painter.save()
        painter.translate(opt.rect.left() + 4, opt.rect.top() + max(0, (opt.rect.height() - total) / 2))
        doc.documentLayout().draw(painter, ctx)
        if src is not None:
            painter.translate(0, doc.size().height())
            grey = QAbstractTextDocumentLayout.PaintContext()
            muted = QColor(colour)
            muted.setAlpha(150)
            grey.palette.setColor(QPalette.ColorRole.Text, muted)
            src.documentLayout().draw(painter, grey)
        painter.restore()

    @staticmethod
    def _underline(doc: QTextDocument, shown: str) -> None:
        """Ошибки, которые нашла проверка на лету, — волнистой чертой прямо в списке."""
        from .rich_edit import OTHER, SPELLING, live_issues
        found = live_issues(shown)
        if not found or doc.toPlainText() != shown:
            return
        from PySide6.QtGui import QTextCharFormat, QTextCursor
        for x in found:
            cursor = QTextCursor(doc)
            cursor.setPosition(x["offset"])
            cursor.setPosition(min(len(shown), x["offset"] + x["length"]), QTextCursor.MoveMode.KeepAnchor)
            fmt = QTextCharFormat()
            fmt.setUnderlineStyle(QTextCharFormat.UnderlineStyle.SpellCheckUnderline)
            fmt.setUnderlineColor(SPELLING if x["spelling"] else OTHER)
            cursor.mergeCharFormat(fmt)

    def sizeHint(self, option, index):
        # Высота строки зависит только от текста, оригинала, ширины колонки и шрифта. Считать её дорого (раскладка
        # текста), а спрашивают на каждую строку при любой вставке и удалении — поэтому готовые ответы запоминаем.
        view = option.widget
        width = view.columnWidth(index.column()) if view is not None and hasattr(view, "columnWidth") else option.rect.width()
        show = getattr(self.settings, "show_source", True)
        key = (self.ass_mode, index.data(MARKUP) or index.data(Qt.ItemDataRole.DisplayRole) or "",
               (index.data(SOURCE) or "") if show else "", width, option.font.key())
        sizes = self.__dict__.setdefault("_sizes", {})
        known = sizes.get(key)
        if known is not None:
            return QSize(known)
        opt = QStyleOptionViewItem(option)
        self.initStyleOption(opt, index)
        opt.rect.setWidth(width)
        doc = self._doc(index, opt)
        src = self._src_doc(index, opt)
        extra = src.size().height() if src is not None else 0
        size = QSize(int(doc.idealWidth()) + 8, int(doc.size().height() + extra) + 6)
        if len(sizes) > 6000:
            sizes.clear()
        sizes[key] = size
        return QSize(size)

    def createEditor(self, parent, option, index):
        from .rich_edit import AssEdit, FormatBar, RichEdit
        editor = AssEdit(parent, self.settings.show_ass_tags) if self.ass_mode else RichEdit(parent)
        editor.setVerticalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        editor.bar = None
        if not self.ass_mode:
            # кнопки оформления выделенных слов (Ж К Ч З, цвет, шрифт, размер, маркер) — внутри поля, над текстом:
            # так щелчок по ним не уводит фокус из поля и правка не закрывается
            bar = FormatBar(editor, self.settings, editor)
            bar.adjustSize()
            editor.setViewportMargins(0, bar.height(), 0, 0)
            bar.move(0, 0)
            bar.show()
            editor.bar = bar
        editor.installEventFilter(self)
        row = index.row()
        editor.textChanged.connect(lambda: self.on_live and self.on_live(row, editor.markup().strip()))
        return editor

    def setEditorData(self, editor, index) -> None:
        # Только когда поле открылось. Потом Qt зовёт это снова при любой перемене строки списка (например, проверка
        # орфографии дописала подсказку) — и поле сбрасывалось к старому тексту посреди правки: пропадало
        # напечатанное и оформление слов.
        if getattr(editor, "_filled", False):
            return
        editor._filled = True
        editor.set_markup(index.data(MARKUP) or index.data(Qt.ItemDataRole.DisplayRole) or "")
        editor.selectAll()

    def setModelData(self, editor, model, index) -> None:
        text = editor.markup().strip()
        if text:
            if self.ass_mode:
                from .ass_mode import plain_text
                model.setData(index, plain_text(text), Qt.ItemDataRole.DisplayRole)
            else:
                model.setData(index, plain(text), Qt.ItemDataRole.DisplayRole)
            model.setData(index, text, MARKUP)

    def updateEditorGeometry(self, editor, option, index) -> None:
        bar = getattr(editor, "bar", None)
        rect = option.rect.adjusted(0, 0, 0, bar.height() if bar is not None else 0)
        if bar is not None:
            bar.setFixedWidth(max(bar.minimumSizeHint().width(), rect.width()))
            bar.refresh()
        source = (index.data(SOURCE) or "").strip() if getattr(self.settings, "show_source", True) else ""
        if not source:
            editor.setGeometry(rect.adjusted(0, 0, 0, max(0, 56 - rect.height())))
            return
        # под переводом в строке стоит оригинал — поле ввода его закрывало. Оригинал показываем сразу под полем:
        # с ним и сверяют то, что печатают
        hint = source_hint(editor, source)
        height = max(56, rect.height() - hint.heightForWidth(rect.width()))
        editor.setGeometry(rect.x(), rect.y(), rect.width(), height)
        hint.setGeometry(rect.x(), rect.y() + height, rect.width(), hint.heightForWidth(rect.width()))
        hint.show()
        hint.raise_()

    def eventFilter(self, editor, event) -> bool:
        if event.type() == QEvent.Type.FocusOut and getattr(editor, "busy", False):
            return True                          # открыто меню или окно оформления слов — правка продолжается
        # Enter — готово, Shift+Enter — новая строка, Esc — отмена
        if event.type() == QEvent.Type.KeyPress and event.key() in (Qt.Key.Key_Return, Qt.Key.Key_Enter) \
                and not event.modifiers() & Qt.KeyboardModifier.ShiftModifier:
            self.commitData.emit(editor)
            self.closeEditor.emit(editor, QStyledItemDelegate.EndEditHint.NoHint)
            return True
        return super().eventFilter(editor, event)


class SubsPanel(QWidget):
    preview = Signal()          # стиль временно изменён для показа (без шага отмены) — нужно перерисовать видео
    aboutToChange = Signal()
    changed = Signal()
    subSelected = Signal(str)
    autoRequested = Signal()
    autoWhereRequested = Signal(str)     # «local» / «groq» / «assembly» / «key» / «key_assembly» — меню у «Автосубтитров»
    translateRequested = Signal()
    spellRequested = Signal()
    readTextRequested = Signal()      # прочитать текст с кадра рамкой
    exportSrtRequested = Signal()
    exportAssRequested = Signal()
    importSubsRequested = Signal()
    fontMenuRequested = Signal()             # щёлкнули по полю шрифта — открыть меню шрифтов
    perspClearRequested = Signal()       # убрать перспективу у выбранного текста
    perspRequested = Signal()            # включить ручки перспективы у выбранного текста на видео
    animPreview = Signal(object, int)    # показать анимацию на видео: чем заменить стиль на время показа и сколько мс показывать

    def __init__(self, project: Project, settings: Settings) -> None:
        super().__init__()
        self.project = project
        self.settings = settings
        self._loading = False
        self._merge_key: str | None = None    # пока открыт выбор цвета, все его изменения — один шаг отмены
        self.sliders: dict[str, QSlider] = {}
        self.resets: dict[str, QToolButton] = {}     # ↺ у ползунков: вернуть исходное значение
        self.row_labels: dict[str, QLabel] = {}
        self.playhead = 0

        # всё содержимое лежит в прокручиваемой области: если окно низкое, появляется полоса прокрутки,
        # а поля не сплющиваются и не наезжают друг на друга
        scroll = FitScroll(self)
        self.scroll = scroll
        body = QWidget()
        scroll.setWidget(body)
        outer = QVBoxLayout(self)
        outer.setContentsMargins(0, 0, 0, 0)
        outer.addWidget(scroll)
        root = QVBoxLayout(body)
        root.setContentsMargins(14, 12, 14, 12)
        root.setSpacing(8)

        # --- заголовок панели и главные действия режима ---
        head, self.count_label = panel_header("Субтитры")
        root.addLayout(head)
        row = QHBoxLayout()
        row.setSpacing(8)
        self.btn_auto = self._button("Автосубтитры", self.autoRequested.emit, "primaryButton")
        self.btn_auto.setToolTip("Распознать речь в видео и расставить субтитры по времени")
        self.btn_translate = self._button("Перевести", self.translateRequested.emit)
        self.btn_translate.setToolTip("Перевод на русский: ChatGPT вручную, DeepL через интернет или нейросеть без интернета")
        # ошибки ищутся сами; здесь — только сколько их и переход к списку (появляется, когда ошибки есть)
        self.btn_spell = self._button("", self.spellRequested.emit)
        self.btn_spell.setObjectName("errorsLink")
        self.btn_spell.setToolTip("Реплики проверяются сами: ошибки подчёркнуты в списке и в поле правки "
                                  "(красным — орфография, оранжевым — грамматика и запятые). Правый щелчок по "
                                  "подчёркнутому слову при правке — варианты. Эта кнопка открывает все ошибки списком.")
        self.btn_spell.setVisible(False)
        head.addWidget(self.btn_spell)
        self.btn_file = QPushButton("Файл…")
        self.btn_file.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.btn_file.setToolTip("Загрузить готовые субтитры или сохранить их в .srt или .ass")
        file_menu = QMenu(self.btn_file)
        file_menu.addAction("Прочитать текст с кадра (обвести рамкой)…", self.readTextRequested.emit)
        file_menu.addSeparator()
        file_menu.addAction("Загрузить субтитры…", self.importSubsRequested.emit)
        file_menu.addAction("Сохранить в .srt…", self.exportSrtRequested.emit)
        file_menu.addAction("Сохранить в .ass (с оформлением)…", self.exportAssRequested.emit)
        self.btn_file.setMenu(file_menu)
        # стрелка рядом: где распознавать — на этом компьютере или онлайн через Groq (бесплатно)
        self.btn_auto_where = QPushButton("▾")
        self.btn_auto_where.setObjectName("primaryButton")
        self.btn_auto_where.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.btn_auto_where.setFixedWidth(28)
        self.btn_auto_where.setToolTip("Где распознавать речь, а также загрузить или сохранить субтитры файлом")
        where_menu = QMenu(self.btn_auto_where)
        self._where_acts = {}
        for key, text in (("local", "На этом компьютере"), ("groq", "Онлайн — Groq (бесплатно, компьютер не нагружается)"),
                          ("assembly", "Онлайн — AssemblyAI (50 $ бесплатно, дальше платно)")):
            act = where_menu.addAction(text, lambda k=key: self.autoWhereRequested.emit(k))
            act.setCheckable(True)
            self._where_acts[key] = act
        where_menu.addSeparator()
        where_menu.addAction("Ключ Groq…", lambda: self.autoWhereRequested.emit("key"))
        where_menu.addAction("Ключ AssemblyAI…", lambda: self.autoWhereRequested.emit("key_assembly"))
        where_menu.addSeparator()                # всё остальное про субтитры — здесь же, а не отдельной кнопкой
        where_menu.addAction("Прочитать текст с кадра (обвести рамкой)…", self.readTextRequested.emit)
        where_menu.addAction("Загрузить субтитры из файла…", self.importSubsRequested.emit)
        where_menu.addAction("Сохранить в .srt…", self.exportSrtRequested.emit)
        where_menu.addAction("Сохранить в .ass (с оформлением)…", self.exportAssRequested.emit)
        where_menu.aboutToShow.connect(self.show_auto_where)
        self.btn_auto_where.setMenu(where_menu)
        auto_pair = QHBoxLayout()
        auto_pair.setSpacing(2)
        auto_pair.addWidget(self.btn_auto)
        auto_pair.addWidget(self.btn_auto_where)
        # одна главная кнопка на панель; «Перевести» — тихой ссылкой справа
        self.btn_translate.setObjectName("linkButton")
        self.btn_file.hide()
        row.addLayout(auto_pair)
        row.addStretch(1)
        row.addWidget(self.btn_translate)
        root.addLayout(row)

        # --- список ---
        self.table = QTableWidget(0, 2)
        self.table.setHorizontalHeaderLabels(["Время", "Текст"])
        self.table.horizontalHeader().hide()
        self.table.horizontalHeader().setSectionResizeMode(0, QHeaderView.ResizeMode.ResizeToContents)
        self.table.horizontalHeader().setSectionResizeMode(1, QHeaderView.ResizeMode.Stretch)
        self.table.verticalHeader().hide()
        self.table.setSelectionBehavior(QAbstractItemView.SelectionBehavior.SelectRows)
        self.table.setSelectionMode(QAbstractItemView.SelectionMode.SingleSelection)
        self.table.setEditTriggers(QAbstractItemView.EditTrigger.DoubleClicked | QAbstractItemView.EditTrigger.EditKeyPressed)
        self.table.setWordWrap(True)
        self.table.setShowGrid(False)
        self.table.setVerticalScrollMode(QAbstractItemView.ScrollMode.ScrollPerPixel)   # прокрутка по точкам: список едет плавно
        self.table.verticalScrollBar().setSingleStep(24)
        self.table.setObjectName("calmList")     # без рамки и линеек между строками
        self.table.setFixedHeight(self.settings.list_height)
        self.table.setContextMenuPolicy(Qt.ContextMenuPolicy.CustomContextMenu)
        self.table.customContextMenuRequested.connect(self._table_menu)
        delegate = RichDelegate(self.settings, self.table)
        delegate.on_live = self._live_text
        delegate.closeEditor.connect(lambda *_a: self._live_end())
        self.table.setItemDelegateForColumn(1, delegate)
        self._live_orig: dict[str, str] = {}   # id реплики → текст до начала правки (пока правка в списке открыта)
        self._row_glow = RowGlow(self.table)
        self.table.itemChanged.connect(self._item_changed)
        self.table.cellPressed.connect(self._time_pressed)
        self.table.cellDoubleClicked.connect(lambda r, c: c == 0 and self.edit_times(r))
        # ширина колонки текста поменялась (панель шире или уже) — высоты строк пересчитываются: раньше они
        # оставались прежними, и длинная реплика вылезала на соседние строки
        self._reflow = QTimer(self)
        self._reflow.setSingleShot(True)
        self._reflow.setInterval(120)
        self._reflow.timeout.connect(self.table.resizeRowsToContents)
        self.table.horizontalHeader().sectionResized.connect(
            lambda i, old, new: i == 1 and abs(old - new) > 0 and self._reflow.start())
        self.table.itemSelectionChanged.connect(self._row_selected)
        root.addWidget(self.table)
        self.grip = Grip()
        self.grip.dragged.connect(self._resize_list)
        self.grip.released.connect(self.settings.save)
        root.addWidget(self.grip)

        # под списком: что выбрано и кнопка «добавить»
        row = QHBoxLayout()
        self.current_label = QLabel()
        self.current_label.setObjectName("sectionTitle")
        self.current_time = QLabel()
        self.current_time.setObjectName("panelCount")
        self.current_time.setCursor(Qt.CursorShape.PointingHandCursor)
        self.current_time.setToolTip("Щёлкните, чтобы поправить начало и конец реплики")
        self.current_time.mousePressEvent = lambda _e: self.edit_times()
        add_btn = self._button("+ Субтитр", self.add_sub, "linkButton")
        add_btn.setToolTip("Новый субтитр на месте курсора времени")
        row.addWidget(self.current_label)
        row.addWidget(self.current_time)
        row.addStretch(1)
        row.addWidget(add_btn)
        root.addLayout(row)

        # --- оформление: стиль, «только эта строка» и редкие действия в меню ---
        row = QHBoxLayout()
        row.setSpacing(8)
        self.preset = QComboBox()
        self.preset.setToolTip("Стиль оформления субтитров")
        self.preset.setSizeAdjustPolicy(QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon)
        self.preset.setMinimumContentsLength(8)
        self.preset.activated.connect(self._preset_chosen)
        self.own_box = QPushButton("Только эта строка")
        self.own_box.setCheckable(True)
        self.own_box.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.own_box.setToolTip("Выключено: оформление общее для всех субтитров.\n"
                                "Включено: всё, что вы меняете ниже и двигаете на видео, касается только выбранной строки.")
        self.own_box.clicked.connect(self._own_toggled)
        more = QPushButton("⋯")
        more.setFixedWidth(34)
        more.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        more.setToolTip("Сохранить или удалить стиль, выбрать стиль для новых субтитров")
        more_menu = QMenu(more)
        more_menu.addAction("Сохранить как стиль…", self.save_preset)
        more_menu.addAction("Удалить этот стиль", self.delete_preset)
        more_menu.addSeparator()
        self.default_box = more_menu.addAction("Новые субтитры создавать в этом стиле")
        self.default_box.setCheckable(True)
        self.default_box.setToolTip("Доступно, когда выбран сохранённый стиль.")
        self.default_box.triggered.connect(self._default_toggled)
        more.setMenu(more_menu)
        row.addWidget(self.preset, 1)
        row.addWidget(self.own_box)
        row.addWidget(more)
        root.addLayout(row)
        self._plain_widgets = [self.preset, self.own_box, more]
        # режим ASS: стили .ass, поля строки, свойства и ключи — своя панель на месте обычного оформления
        from .ass_panel import AssPanel
        self.ass_panel = AssPanel(project, settings)
        self.ass_panel.aboutToChange.connect(self.aboutToChange)
        self.ass_panel.changed.connect(self.changed)
        self.ass_panel.hide()
        root.addWidget(self.ass_panel)
        # движение текста по ключевым кадрам
        keys = QHBoxLayout()
        self.key_add = QPushButton("◆ Ключ на этом кадре")
        self.key_remove = QPushButton("Убрать ключ")
        for btn in (self.key_add, self.key_remove):
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            keys.addWidget(btn)
        keys.addStretch(1)
        self.ease_box = QComboBox()
        for mode, text in EASINGS.items():
            self.ease_box.addItem(text, mode)
        self.ease_box.setToolTip("Плавность: как текст едет от ключа, где стоит курсор, к следующему.\n"
                                 "Ровно — с одной скоростью; Плавно — трогается и останавливается мягко;\n"
                                 "Разгон — сначала медленно; Торможение — к ключу замедляется; Скачком — стоит и перескакивает")
        self.ease_box.activated.connect(lambda _i: self._set_ease(all_keys=False))
        self.ease_all = QPushButton("Всем")
        self.ease_all.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.ease_all.setToolTip("Эту плавность — всем отрезкам текста")
        self.ease_all.clicked.connect(lambda: self._set_ease(all_keys=True))
        ease_row = QHBoxLayout()                 # плавность — своей строкой, чтобы ряд кнопок не распирал панель
        ease_row.addWidget(self.ease_box, 1)
        ease_row.addWidget(self.ease_all)
        self.key_add.setToolTip("Движение текста: поставьте ключ, перейдите на другой кадр и передвиньте текст на видео —\n"
                                "там появится второй ключ, и между ними текст поедет сам. Так же меняются размер,\n"
                                "поворот и прозрачность.")
        self.key_add.clicked.connect(self._add_key)
        self.key_remove.clicked.connect(self._remove_key)
        self.key_hint = QLabel()
        self.key_hint.setObjectName("progressDetail")
        self.key_hint.setWordWrap(True)

        # оформление разложено по сворачиваемым разделам: открыт только тот, с которым работают
        opened = settings.sections
        self.sections = {
            "font": Section("Шрифт", opened.get("font", True)),
            "edge": Section("Обводка и тень", opened.get("edge", False)),
            "back": Section("Фон и сияние", opened.get("back", False)),
            "place": Section("Положение и поворот", opened.get("place", False)),
            "anim": Section("Анимация", opened.get("anim", False)),
            "keys": Section("Ключи", opened.get("keys", False)),
            "fx": Section("Эффекты", False),
        }
        for name, section in self.sections.items():
            section.toggled.connect(lambda on, n=name: self._section_toggled(n, on))
        grid = self.sections["font"].grid
        self.font = FontField()              # щелчок открывает меню шрифтов; колесо и стрелки листают прямо в поле
        self.font.setEditable(False)
        self._font_before: str | None = None  # шрифт до открытия меню, пока идёт примерка
        self.font.currentFontChanged.connect(self._font_chosen)
        self.font.menuRequested.connect(lambda: self.fontMenuRequested.emit())
        # у каждого числа — ползунок и поле. Ползунок ходит в обычных пределах,
        # а в поле можно вписать значение больше руками
        self.size = self._spin(8, 2000, "size", slider=(8, 500))
        self.bold = self._toggle("Жирный", "bold")
        self.italic = self._toggle("Курсив", "italic")
        self.vertical = self._toggle("Столбиком", "vertical")
        self.vertical.setToolTip("Вертикальный текст: буквы стоят прямо, одна под другой")
        self.color = self._color("Цвет текста", "color")
        self.outline_on = self._check("Обводка", "outline_on")
        self.outline = self._spin(0, 300, "outline", slider=(0, 40))
        self.outline_color = self._color("Цвет обводки", "outline_color")
        self.grad_on = self._check("Градиент", "grad_on")
        self.grad_on.setToolTip("Буквы переливаются от цвета текста ко второму цвету. Ползунок — угол: 0° слева направо, 90° сверху вниз")
        self.grad_angle = self._spin(0, 360, "grad_angle", suffix="°", slider=(0, 360))
        self.grad_color = self._color("Второй цвет градиента", "grad_color")
        self.outline_grad_on = self._check("Градиент", "outline_grad_on")
        self.outline_grad_on.setToolTip("Обводка переливается от цвета обводки ко второму цвету. Ползунок — угол")
        self.outline_grad_angle = self._spin(0, 360, "outline_grad_angle", suffix="°", slider=(0, 360))
        self.outline_grad_color = self._color("Второй цвет обводки", "outline_grad_color")
        self.shadow = self._check("Тень", "shadow")
        self.shadow_offset = self._spin(0, 300, "shadow_offset", slider=(0, 40))
        self.shadow_color = self._color("Цвет тени", "shadow_color")
        self.shadow_blur = self._spin(0, 300, "shadow_blur", slider=(0, 60))
        self.box = self._check("Фон", "box")
        self.box_opacity = self._spin(0, 100, "box_opacity", suffix=" %", slider=(0, 100))
        self.box_color = self._color("Цвет фона", "box_color")
        self.box_pad = self._spin(0, 600, "box_pad", slider=(0, 120))
        self.box_radius = self._spin(0, 600, "box_radius", slider=(0, 80))
        self.glow = self._check("Сияние", "glow")
        self.glow_strength = self._spin(0, 100, "glow_strength", suffix=" %", slider=(0, 100))
        self.glow_color = self._color("Цвет сияния", "glow_color")
        self.glow_size = self._spin(0, 500, "glow_size", slider=(0, 80))
        self.letter_spacing = self._spin(-50, 500, "letter_spacing", slider=(-20, 100))
        self.scale_y = self._spin(5, 1000, "scale_y", suffix=" %", slider=(20, 300))
        self.scale_x = self._spin(5, 1000, "scale_x", suffix=" %", slider=(20, 300))
        self.scale_y.setToolTip("Высота букв: больше 100 % — вытянутые, меньше — приплюснутые.\nНа видео: Shift и тянуть угол рамки")
        self.scale_x.setToolTip("Ширина букв: больше 100 % — широкие, меньше — узкие.\nНа видео: Shift и тянуть угол рамки")
        self.line_spacing = self._spin(10, 500, "line_spacing", suffix=" %", slider=(50, 300))
        self.margin = self._spin(-2000, 4000, "margin", slider=(-100, 1080))
        self.offset_x = self._spin(-6000, 6000, "offset_x", slider=(-960, 960))
        self.rotation = self._spin(-180, 180, "rotation", suffix="°", slider=(-180, 180))
        self.opacity = self._spin(0, 100, "opacity", suffix=" %", slider=(0, 100))
        self.pic_size = self._spin(8, 6000, "pic_size", slider=(8, 2160))       # высота картинки (только для картинок)
        self.blend = QComboBox()
        for key, title in BLENDS.items():
            self.blend.addItem(title, key)
        self.blend.setToolTip("Как надпись ложится на видео. «Перекрытие» и «Мягкий свет» — как краска на стене: "
                              "сквозь буквы видны швы и фактура. «Умножение» — только темнее, «Осветление» — только светлее.\n"
                              "Такой текст рендерится покадрово — заметно дольше. В режиме ASS недоступно.")
        self.blend.activated.connect(lambda _i: self._set("blend", self.blend.currentData()))
        self.wear = self._spin(0, 100, "wear", suffix=" %", slider=(0, 100))
        self.wear.setToolTip("Потёртость: краска местами стёрта, края букв неровные")
        self.sliders["wear"].setToolTip(self.wear.toolTip())
        self.wear_seed = QPushButton("Узор")
        self.wear_seed.setToolTip("Другой узор потёртости")
        self.wear_seed.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.wear_seed.clicked.connect(lambda: self._set("wear_seed", int(self.target_style().get("wear_seed", 1)) % 997 + 1))
        # три анимации, как в CapCut: ввод, вывод и зацикленная. Вкладка выбирает, какую настраиваем; плитки — её виды
        self.anim_in_ms = self._spin(50, 5000, "anim_in_ms", suffix=" мс", slider=(50, 2000))
        self.anim_out_ms = self._spin(50, 5000, "anim_out_ms", suffix=" мс", slider=(50, 2000))
        self.anim_loop_speed = self._spin(10, 500, "anim_loop_speed", suffix=" %", slider=(25, 300))
        self.anim_loop_speed.setToolTip("Скорость зацикленной анимации: 100 % — обычная")
        for spin in (self.anim_in_ms, self.anim_out_ms, self.anim_loop_speed):
            spin.valueChanged.connect(lambda _v: None if self._loading else self._anim_show(None))
        self.anim_tab = Segmented()
        for key, title in (("in", "Ввод"), ("out", "Вывод"), ("loop", "Зациклено")):
            self.anim_tab.addItem(title, key)
        self.anim_tab.setCurrentIndex(0)
        self.anim_tab.activated.connect(lambda _i: self._anim_tab_changed())
        self.anim_tiles = QWidget()
        self.anim_grid = QGridLayout(self.anim_tiles)
        self.anim_grid.setContentsMargins(0, 0, 0, 0)
        self.anim_grid.setSpacing(4)
        self._anim_buttons: dict = {}
        self.anim_play = QPushButton("▶")
        self.anim_play.setFixedWidth(34)
        self.anim_play.setToolTip("Показать на видео всё вместе: ввод, зацикленную и вывод")
        self.anim_play.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.anim_play.clicked.connect(lambda: self.animPreview.emit({}, 0))

        self._child_labels: list = []

        def add(r: int, label: str | QWidget, key: str, extra: QWidget | None = None, to: str = "font") -> None:
            target = self.sections[to].grid
            if isinstance(label, str):
                child = label.startswith(" ")          # подчинённая настройка — с отступом под названием главной
                label = self.row_labels[key] = QLabel(label.strip())
                if child:
                    label.setStyleSheet("padding-left: 26px;")
                    self._child_labels.append(label)
            target.addWidget(label, r, 0)
            target.addWidget(self.sliders[key], r, 1)
            spin = getattr(self, key)
            cell = QWidget()
            cell_row = QHBoxLayout(cell)
            cell_row.setContentsMargins(0, 0, 0, 0)
            cell_row.setSpacing(2)
            cell_row.addWidget(spin)
            if key in DEFAULT_STYLE:                 # маленький ↺: вернуть исходное значение (виден, только если изменено)
                reset = QToolButton()
                reset.setObjectName("resetValue")
                reset.setText("↺")
                reset.setFocusPolicy(Qt.FocusPolicy.NoFocus)
                reset.setToolTip(f"Вернуть исходное: {DEFAULT_STYLE[key]}{spin.suffix()}")
                reset.clicked.connect(lambda _=False, sp=spin, k=key: sp.setValue(int(DEFAULT_STYLE[k])))
                policy = reset.sizePolicy()
                policy.setRetainSizeWhenHidden(True)  # место под значок остаётся — ряд не прыгает
                reset.setSizePolicy(policy)
                cell_row.addWidget(reset)
                self.resets[key] = reset
                spin.valueChanged.connect(lambda v, b=reset, k=key: b.setVisible(v != int(DEFAULT_STYLE[k])))
            target.addWidget(cell, r, 2)
            if extra is not None:
                target.addWidget(extra, r, 3)

        grid.addWidget(QLabel("Шрифт"), 0, 0)
        font_row = QHBoxLayout()
        font_row.setSpacing(6)
        self.font.setSizeAdjustPolicy(QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon)
        self.font.setMinimumContentsLength(8)      # иначе список шрифтов требует ширину по самому длинному названию
        font_row.addWidget(self.font, 1)
        grid.addLayout(font_row, 0, 1, 1, 3)
        grid.addWidget(QLabel("Начертание"), 1, 0)
        grid.addWidget(seg_box(self.bold, self.italic, self.vertical), 1, 1, 1, 3)
        add(2, "Размер", "size", self.color)
        add(3, self.grad_on, "grad_angle", self.grad_color)
        add(4, "Высота букв", "scale_y")
        add(5, "Ширина букв", "scale_x")
        add(6, "Между буквами", "letter_spacing")
        add(7, "Между строками", "line_spacing")
        add(0, self.outline_on, "outline", self.outline_color, to="edge")
        add(1, self.outline_grad_on, "outline_grad_angle", self.outline_grad_color, to="edge")
        add(2, self.shadow, "shadow_offset", self.shadow_color, to="edge")
        add(3, "   размытие", "shadow_blur", to="edge")
        add(0, self.box, "box_opacity", self.box_color, to="back")
        add(1, "   поля", "box_pad", to="back")
        add(2, "   скругление", "box_radius", to="back")
        add(3, self.glow, "glow_strength", self.glow_color, to="back")
        add(4, "   ширина", "glow_size", to="back")
        add(0, "Отступ снизу", "margin", to="place")
        add(1, "Сдвиг вбок", "offset_x", to="place")
        add(2, "Поворот", "rotation", to="place")
        add(3, "Непрозрачность", "opacity", to="place")
        add(4, "Размер", "pic_size", to="place")
        fx = self.sections["fx"].grid
        fx.addWidget(QLabel("Наложение"), 0, 0)
        fx.addWidget(self.blend, 0, 1, 1, 2)
        add(1, "Потёртость", "wear", self.wear_seed, to="fx")
        fx.addWidget(QLabel("Перспектива"), 2, 0)
        self.persp_btn = QPushButton("Тянуть углы на видео")
        self.persp_btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.persp_btn.setToolTip("Текст ложится на стену, вывеску, экран: на видео появятся ручки на углах.\n"
                                  "Без кнопки: Ctrl и тянуть угол рамки. Ctrl+Alt+Shift — ровная перспектива")
        self.persp_btn.clicked.connect(self.perspRequested.emit)
        fx.addWidget(self.persp_btn, 2, 1, 1, 2)
        self.persp_clear = QPushButton("Сбросить")
        self.persp_clear.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.persp_clear.setToolTip("Убрать перспективу: текст снова ровный, как до растягивания углов")
        self.persp_clear.clicked.connect(self.perspClearRequested.emit)
        fx.addWidget(self.persp_clear, 2, 3)
        fx.addWidget(QLabel("Прицепить к"), 3, 0)
        self.attach_box = QComboBox()            # трекер, за которым ездит выбранный текст или картинка
        self.attach_box.setToolTip("Текст или картинка повторяет движение, поворот и размер трекера.\n"
                                   "Трекер — это маска со способом «Трекер» в «Чистке кадра».")
        self.attach_box.activated.connect(self._attach_chosen)
        fx.addWidget(self.attach_box, 3, 1, 1, 3)
        motion = self.sections["anim"].grid
        anim_head = QHBoxLayout()
        anim_head.setSpacing(6)
        anim_head.addWidget(self.anim_tab, 1)
        anim_head.addWidget(self.anim_play)
        motion.addLayout(anim_head, 0, 0, 1, 4)
        motion.addWidget(self.anim_tiles, 1, 0, 1, 4)
        add(2, "Длительность", "anim_in_ms", to="anim")
        add(3, "Длительность", "anim_out_ms", to="anim")
        add(4, "Скорость", "anim_loop_speed", to="anim")
        key_grid = self.sections["keys"].grid          # ключи — своей вкладкой: под плитками анимаций их было не видно
        key_grid.addLayout(keys, 0, 0, 1, 4)
        key_grid.addWidget(QLabel("Плавность"), 1, 0)
        key_grid.addLayout(ease_row, 1, 1, 1, 3)
        key_grid.addWidget(self.key_hint, 2, 0, 1, 4)
        self._anim_tab_changed()
        # разделы — вкладками: видно один, без длинной гармошки, которую надо листать
        tabs = QHBoxLayout()
        tabs.setSpacing(0)
        self.tab_buttons: dict[str, QPushButton] = {}
        names = {"font": "Шрифт", "edge": "Обводка", "back": "Фон", "place": "Место", "anim": "Анимация", "keys": "Ключи",
                 "fx": "Эффекты"}
        for name, title in names.items():
            btn = QPushButton(title)
            btn.setObjectName("tabButton")
            btn.setCheckable(True)
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            btn.clicked.connect(lambda _=False, n=name: self.open_section(n))
            self.tab_buttons[name] = btn
            tabs.addWidget(btn)
        tabs.addStretch(1)
        self.tab_row = QWidget()
        self.tab_row.setObjectName("tabRow")
        self.tab_row.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        self.tab_row.setLayout(tabs)
        tabs.setContentsMargins(0, 0, 0, 0)
        self.less_btn = QPushButton("▴")              # обратно к короткому виду; значком — чтобы панель не становилась шире
        self.less_btn.setToolTip("Свернуть: оставить шрифт, начертание, размер и обводку")
        self.less_btn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.less_btn.setObjectName("linkButton")
        self.less_btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.less_btn.clicked.connect(lambda: self.set_full(False))
        tabs.addWidget(self.less_btn)
        SlideGroup(self.tab_row, self.tab_buttons.values(), "line")      # полоска переезжает под выбранную вкладку
        root.addWidget(self.tab_row)
        for section in self.sections.values():
            section.finish()
            root.addWidget(section)
        # короткий вид: только шрифт, начертание и размер с цветом; остальное — за этой строкой
        self.more_btn = QPushButton()
        self.more_btn.setObjectName("foldRow")
        self.more_btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.more_btn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.more_btn.clicked.connect(lambda: self.set_full(True))
        root.addWidget(self.more_btn)
        # в коротком виде под «Размером» стоит обводка: её строка переезжает сюда из вкладки «Обводка» и обратно
        self.place_row = self.sections["font"].grid.rowCount()
        self._outline_short = False
        self.full = bool(settings.sections.get("subs_full", False))
        # ширина панели одна и та же в коротком и полном виде: строка вкладок задаёт её заранее, видео не прыгает
        margins = root.contentsMargins()
        body.setMinimumWidth(self.tab_row.sizeHint().width() + margins.left() + margins.right())
        self.tab = next((n for n in names if settings.sections.get("tab_" + n)), "font")
        self._show_tab()

        root.addStretch(1)
        self.no_wheel = NoWheel(self)
        self.no_wheel.protect(self)
        self.reload()

    # ---------- мелкие конструкторы ----------
    def _button(self, text: str, slot, name: str | None = None) -> QPushButton:
        btn = QPushButton(text)
        btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        btn.clicked.connect(lambda: slot())
        if name:
            btn.setObjectName(name)
        return btn

    def _spin(self, lo: int, hi: int, key: str, suffix: str = "", slider: tuple[int, int] | None = None) -> QSpinBox:
        spin = QSpinBox()
        spin.setRange(lo, hi)
        spin.setSuffix(suffix)
        spin.setFixedWidth(66)
        spin.setKeyboardTracking(False)        # число применяется по Enter, а не на каждой цифре: один шаг отмены
        bar = JumpSlider(Qt.Orientation.Horizontal)
        bar.setRange(*(slider or (lo, hi)))
        bar.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        bar.setMinimumWidth(70)
        self.sliders[key] = bar

        def from_spin(value: int) -> None:
            bar.blockSignals(True)
            bar.setValue(value)                 # если в поле число больше предела ползунка, он просто стоит у края
            bar.blockSignals(False)
            self._set(key, value, merge=bar.isSliderDown())

        bar.sliderPressed.connect(lambda: setattr(self, "_merge_key", None))   # одно движение ползунка — один шаг отмены
        bar.valueChanged.connect(spin.setValue)
        spin.valueChanged.connect(from_spin)
        return spin

    def _toggle(self, text: str, key: str) -> QPushButton:
        """Кнопка-переключатель для плашки из нескольких вариантов (ведёт себя как галочка)."""
        btn = QPushButton(text)
        btn.setCheckable(True)
        btn.toggled.connect(lambda v: self._set(key, v))
        return btn

    def _check(self, text: str, key: str) -> QCheckBox:
        box = QCheckBox(text)
        box.toggled.connect(lambda v: self._set(key, v))
        return box

    def _color(self, title: str, key: str) -> ColorButton:
        btn = ColorButton(title, self.settings)
        btn.editStarted.connect(lambda: setattr(self, "_merge_key", None))
        btn.colorChanged.connect(lambda v: self._set(key, v, merge=True))
        return btn

    # ---------- оформление ----------
    def _resize_list(self, delta: int) -> None:
        height = max(90, min(1500, self.table.height() + delta))
        self.table.setFixedHeight(height)
        self.settings.list_height = height

    def _fit_list(self) -> None:
        """Список не выше своих строк: при паре реплик под ним не висит пустое поле. Ручка задаёт наибольшую высоту."""
        rows = sum(self.table.rowHeight(r) for r in range(min(self.table.rowCount(), 60)))
        content = rows + 2 * self.table.frameWidth() + 4
        want = max(64, min(self.settings.list_height, content))
        # в коротком виде панель не должна прокручиваться из-за пары лишних точек: уступает список, у него своя прокрутка
        if not getattr(self, "full", True) and hasattr(self, "more_btn") and self.scroll.viewport().height() > 100:
            body = self.scroll.widget()
            others = body.layout().minimumSize().height() - self.table.height()
            room = self.scroll.viewport().height() - others
            want = max(64, min(want, room))
        if want != self.table.height():
            self.table.setFixedHeight(want)
        self._fit_sections()

    # ---------- высокая панель: несколько разделов сразу ----------
    def _stack(self, main: str) -> list[str]:
        """Какие разделы показать разом: выбранная вкладка и столько других, сколько влезает по высоте без прокрутки.
        На небольшом экране это одна вкладка, как раньше; на высоком — несколько друг под другом, остальные остаются
        вкладками."""
        if not getattr(self, "full", True) or self._ass_view() or not hasattr(self, "scroll") or not self.isVisible():
            return [main]
        view = self.scroll.viewport().height()
        layout = self.scroll.widget().layout()
        if view < 100 or layout is None:
            return [main]
        layout.activate()
        gap = max(0, layout.spacing())

        def tall(section, titled: bool) -> int:
            return section.body.sizeHint().height() + (section.TITLE if titled else 0)

        # всё остальное на панели (список, шапка, вкладки) считаем по самим блокам: общая высота раскладки
        # обновляется с опозданием, и сразу после смены вида по ней выходило бы неверно
        margins = layout.contentsMargins()
        others = margins.top() + margins.bottom()
        for i in range(layout.count()):
            item = layout.itemAt(i)
            widget = item.widget()
            if widget is not None and (widget.isHidden() or widget in self.sections.values()):
                continue
            if widget is not None:
                fixed = widget.minimumHeight() == widget.maximumHeight()
                others += (widget.height() if fixed else widget.sizeHint().height()) + gap
            elif item.spacerItem() is not None:
                others += item.minimumSize().height()
            else:
                others += item.sizeHint().height() + gap
        room = view - others - tall(self.sections[main], False) - gap - 8
        room -= self.sections[main].TITLE          # как только разделов несколько, подпись получает и выбранный
        stack = [main]
        allowed = self.PICTURE_TABS if self.picture is not None else tuple(self.sections)
        for name in self.sections:
            need = tall(self.sections[name], True) + gap
            if name != main and name in allowed and need <= room:
                stack.append(name)
                room -= need
        return stack

    def _mark_stacked(self, stack: list[str]) -> None:
        """Вкладки разделов, которые сейчас видны ниже выбранного, тоже подсвечены (бледнее выбранной)."""
        for name, btn in self.tab_buttons.items():
            on = name in stack and name != self.tab
            if btn.property("stacked") != on:
                btn.setProperty("stacked", on)
                btn.style().unpolish(btn)
                btn.style().polish(btn)

    def _fit_sections(self) -> None:
        """Высота панели или её содержимого изменилась — пересчитать, сколько разделов открыто."""
        if not hasattr(self, "more_btn") or not getattr(self, "full", True) or self._ass_view():
            return
        stack = self._stack(self.tab)
        now = [name for name, sec in self.sections.items() if not sec.isHidden()]
        if sorted(stack) != sorted(now) or any(self.sections[n].header.isHidden() == (len(stack) > 1) for n in stack):
            top = next((n for n in self.sections if n in stack), None)
            for name, section in self.sections.items():
                section.as_tab(name in stack, titled=len(stack) > 1, first=name == top)
            self._mark_stacked(stack if len(stack) > 1 else [])

    def resizeEvent(self, event) -> None:
        super().resizeEvent(event)
        self._fit_list()

    def showEvent(self, event) -> None:
        super().showEvent(event)
        if not getattr(self, "_children_aligned", False):
            self._children_aligned = True
            # «размытие», «поля» и другие подчинённые подписи встают ровно под текстом строки с галочкой: отступ
            # берём из настоящего места текста у галочки, поэтому он верен при любом масштабе экрана
            from PySide6.QtWidgets import QStyle, QStyleOptionButton
            option = QStyleOptionButton()
            self.outline_on.initStyleOption(option)
            left = self.outline_on.style().subElementRect(QStyle.SubElement.SE_CheckBoxContents, option, self.outline_on).left()
            if left > 0:
                for label in self._child_labels:
                    label.setStyleSheet(f"padding-left: {left}px;")

    _warned_fixed: set = set()
    group_subs: list = []                       # все тексты, выделенные на таймлайне (если их несколько)

    def _warn_fixed(self, family: str) -> None:
        """Выбрали точечный шрифт (вроде Fixedsys из Windows) — сразу объясняем, почему текст не будет расти."""
        from .fonts_menu import fixed_size, fixed_size_advice
        if not fixed_size(family) or family in self._warned_fixed:
            return
        self._warned_fixed.add(family)              # один раз за запуск, чтобы не надоедать
        from PySide6.QtCore import QTimer
        from PySide6.QtWidgets import QMessageBox
        QTimer.singleShot(0, lambda: QMessageBox.information(self.window(), "Шрифт не увеличивается",
                                                             fixed_size_advice(family)))

    # ---------- шрифт: примерка прямо на видео, пока шрифт выбирают в меню шрифтов ----------
    def font_try(self, family: str | None) -> None:
        """Меню шрифтов показывает шрифт на видео, ничего не записывая; None — вернуть как было."""
        if self._loading:
            return
        style = self.target_style()
        if family is None:
            if self._font_before is not None:
                style["font"], self._font_before = self._font_before, None
                self.preview.emit()
            return
        if self._font_before is None:
            self._font_before = style["font"]
        style["font"] = family
        self.preview.emit()

    def _font_chosen(self, font: QFont) -> None:
        if self._font_before is None:           # выбор прямо в поле (колесом, клавишами)
            self._set("font", font.family())

    # какие настройки принадлежат какой галочке: пока она выключена, они серые и не меняются
    EFFECTS = {
        "outline_on": ("outline", "outline_color", "outline_grad_on"),
        "grad_on": ("grad_angle", "grad_color"),
        "outline_grad_on": ("outline_grad_angle", "outline_grad_color"),
        "shadow": ("shadow_offset", "shadow_color", "shadow_blur"),
        "box": ("box_opacity", "box_color", "box_pad", "box_radius"),
        "glow": ("glow_strength", "glow_color", "glow_size"),
    }

    def _update_enabled(self) -> None:
        style = self.target_style()
        keyed = self._keyed_sub()
        if keyed is not None:                   # переключатели могут быть записаны в ключи
            style = {**style, **keyed.values_at(self.playhead)}
        for switch, keys in self.EFFECTS.items():
            on = bool(style.get(switch, DEFAULT_STYLE.get(switch, True)))
            for key in keys:
                for widget in (getattr(self, key), self.sliders.get(key), self.row_labels.get(key)):
                    if widget is not None:
                        widget.setEnabled(on)
        self._anim_sync(style)

    # ---------- анимация: ввод, вывод, зациклено ----------
    ANIM_PARTS = {"in": ("anim_in", "anim_in_ms", ANIM_IN), "out": ("anim_out", "anim_out_ms", ANIM_OUT),
                  "loop": ("anim_loop", "anim_loop_speed", ANIM_LOOP)}

    def _anim_tab_changed(self) -> None:
        """Плитки и ползунок — для выбранной вкладки: у ввода и вывода длительность, у зацикленной скорость."""
        part = self.anim_tab.currentData() or "in"
        key, _value_key, titles = self.ANIM_PARTS[part]
        while self.anim_grid.count():
            item = self.anim_grid.takeAt(0)
            if item.widget() is not None:
                item.widget().hide()
                item.widget().setParent(None)
                item.widget().deleteLater()
        self._anim_buttons = {}
        kinds = [k for k in titles if not (self.picture is not None and k in ANIM_TEXT_ONLY)]
        for n, kind in enumerate(kinds):
            btn = QPushButton(titles[kind])
            btn.setObjectName("animTile")
            btn.setCheckable(True)
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            btn.setCursor(Qt.CursorShape.PointingHandCursor)
            btn.setToolTip("Наведите мышь — анимация проиграется на видео. Щелчок — выбрать.")
            btn.clicked.connect(lambda _=False, k=kind: self._anim_pick(k))
            btn.installEventFilter(self)
            btn.setProperty("animKind", kind)
            self.anim_grid.addWidget(btn, n // 3, n % 3)
            self._anim_buttons[kind] = btn
        for name, (_k, value_key, _t) in self.ANIM_PARTS.items():
            for widget in (self.sliders.get(value_key), self.row_labels.get(value_key)):
                if widget is not None:
                    widget.setVisible(name == part)
            cell = getattr(self, value_key).parentWidget()
            if cell is not None and cell is not self:
                cell.setVisible(name == part)
        self._anim_sync(self._anim_style())
        from PySide6.QtCore import QTimer
        QTimer.singleShot(0, lambda: hasattr(self, "more_btn") and self._fit_list())    # плиток стало больше или меньше

    def _anim_style(self) -> dict:
        try:
            return self.target_style()
        except Exception:                        # панель ещё собирается
            return dict(DEFAULT_STYLE)

    def _anim_sync(self, style: dict) -> None:
        """Какая плитка нажата и доступен ли ползунок — по стилю (прежняя одна анимация читается как ввод и вывод)."""
        from .project import anim_spec
        kin, _a, kout, _b, loop, _speed = anim_spec(style)
        part = self.anim_tab.currentData() or "in"
        now = {"in": kin, "out": kout, "loop": loop}[part]
        for kind, btn in self._anim_buttons.items():
            btn.setChecked(kind == now)
        value_key = self.ANIM_PARTS[part][1]
        for widget in (getattr(self, value_key), self.sliders.get(value_key), self.row_labels.get(value_key)):
            if widget is not None:
                widget.setEnabled(now != "none")

    def _anim_own(self) -> None:
        """Прежняя одна анимация (anim) становится вводом и выводом — дальше их правят по отдельности."""
        from .project import anim_spec
        style = self.target_style()
        if style.get("anim", "none") != "none":
            kin, in_ms, kout, out_ms, _loop, _speed = anim_spec(style)
            style.update({"anim": "none", "anim_in": kin, "anim_in_ms": in_ms, "anim_out": kout, "anim_out_ms": out_ms})

    def _anim_pick(self, kind: str) -> None:
        if self._loading:
            return
        key = self.ANIM_PARTS[self.anim_tab.currentData() or "in"][0]
        self._anim_own()
        self._set(key, kind)
        self._anim_sync(self.target_style())
        self._update_summaries(self.target_style())
        self._anim_show(kind)

    def _anim_show(self, kind: str | None) -> None:
        """Проиграть на видео одну часть — ту, что на вкладке: kind — примерка плитки, None — то, что уже выбрано."""
        from .project import anim_spec
        part = self.anim_tab.currentData() or "in"
        style = self.target_style()
        kin, in_ms, kout, out_ms, loop, _speed = anim_spec(style)
        kind = kind if kind is not None else {"in": kin, "out": kout, "loop": loop}[part]
        quiet = {"anim": "none", "anim_in": "none", "anim_out": "none", "anim_loop": "none"}
        if part == "in":
            ms = self.anim_in_ms.value()
            self.animPreview.emit({**quiet, "anim_in": kind, "anim_in_ms": ms}, ms + 600)
        elif part == "out":
            ms = self.anim_out_ms.value()
            self.animPreview.emit({**quiet, "anim_out": kind, "anim_out_ms": ms}, ms + 500)
        else:
            self.animPreview.emit({**quiet, "anim_loop": kind, "anim_loop_speed": self.anim_loop_speed.value()}, 2500)

    def eventFilter(self, obj, event) -> bool:
        if event.type() == QEvent.Type.Enter and obj.property("animKind") is not None and not self._loading:
            self._anim_show(obj.property("animKind"))        # навёл мышь на плитку — анимация проигрывается на видео
        return super().eventFilter(obj, event)

    picture: Picture | None = None       # выбранная картинка: панель правит её (без шрифта, обводки и фона)
    PICTURE_TABS = ("place", "anim", "keys", "fx")

    def current_sub(self) -> Sub | None:
        found = self.project.find(self.selected_id())
        if found and isinstance(found[1], Sub):
            return found[1]
        return self.picture

    def _ass_view(self) -> bool:
        """Панель в виде ASS: только для субтитров. Картинку всегда правим обычными вкладками."""
        return self.project.subs_mode == "ass" and self.picture is None

    def set_picture(self, picture: Picture | None) -> None:
        """Выбрана картинка (или выбор снят): вкладки, которые к ней не относятся, выключаются."""
        if picture is not None and self.project.find(picture.id) is None:
            picture = None
        self.picture = picture
        self._apply_mode()
        self._apply_focus()
        self._show_target_style()

    def _apply_focus(self) -> None:
        pic = self.picture is not None
        for name, btn in self.tab_buttons.items():       # у картинки нет букв: вкладки про текст просто убираем
            btn.setVisible(not pic or name in self.PICTURE_TABS)
        ass = self.project.subs_mode == "ass"
        for w in self._plain_widgets:                      # стили и «Только эта строка» — тоже только для текста
            w.setVisible(not pic and not ass)
        for widget in (self.pic_size, self.sliders["pic_size"], self.row_labels.get("pic_size"), self.resets.get("pic_size")):
            if widget is not None:
                widget.setVisible(pic)
        if getattr(self, "_anim_for_picture", None) != pic:      # у картинки нет анимаций по буквам — плитки свои
            self._anim_for_picture = pic
            self._anim_tab_changed()
        if pic and self.tab not in self.PICTURE_TABS:
            self.tab = "place"
        elif not pic:
            self.tab = next((n for n in self.sections if self.settings.sections.get("tab_" + n)), self.tab)
        self._show_tab()

    def target_style(self) -> dict:
        """Стиль, который сейчас правится: свой у выбранной строки или общий."""
        sub = self.current_sub()
        return sub.style if sub is not None and sub.style is not None else self.project.style

    def _own_toggled(self, on: bool) -> None:
        sub = self.current_sub()
        if sub is None:
            return
        self.aboutToChange.emit()
        sub.style = dict(self.project.style) if on else None
        self.changed.emit()

    def apply_font(self, family: str) -> None:
        """Шрифт из меню шрифтов: примерку снимаем и применяем его одним шагом отмены."""
        self.font_try(None)
        self._set("font", family)
        self.reload()

    def _section_toggled(self, name: str, on: bool) -> None:
        self.settings.sections[name] = on
        self.settings.save()

    def open_section(self, name: str) -> None:
        if not getattr(self, "full", True):         # просят конкретную вкладку — раскрываем полный вид
            self.full = True
            self.settings.sections["subs_full"] = True
        before = self._shown_section()
        self.tab = name
        for n in self.sections:
            self.settings.sections["tab_" + n] = n == name      # какая вкладка открыта — помним до следующего запуска
        self.settings.save()
        self._show_tab()
        now = self._shown_section()
        if now is not None and now is not before:
            nudge_in(now)                           # содержимое вкладки встаёт на место вслед за полоской

    BASIC_ROWS = 3          # в коротком виде от вкладки «Шрифт» видны гарнитура, начертание и размер с цветом

    def set_full(self, on: bool) -> None:
        """Короткий вид оформления (самое частое) или полный — все вкладки, как раньше. Выбор запоминается."""
        shown = self._shown_section()
        old = shown.height() if shown is not None else 0
        self.full = on
        self.settings.sections["subs_full"] = on
        self.settings.save()
        self._show_tab()
        if on:
            self._fit_list()                     # список сразу встаёт на свою высоту — без кадра, где всё наезжает
        elif _widgets.ANIMATE and self.isVisible():
            # пока блок доезжает вверх, панель на миг выше окна — полосу прокрутки на это время не показываем
            policy = self.scroll.verticalScrollBarPolicy()
            self.scroll.setVerticalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
            from PySide6.QtCore import QTimer
            QTimer.singleShot(230, lambda: self.scroll.setVerticalScrollBarPolicy(policy))
        now = self._shown_section()
        if now is not None and now is shown:     # тот же раздел раскрылся или свернулся — высота доезжает плавно
            tween_height(now, old)
        elif now is not None:
            nudge_in(now)
        self._settle()

    def _settle(self) -> None:
        """Панель сразу принимает новую высоту — без кадра, в котором блоки наезжают друг на друга."""
        from PySide6.QtCore import QCoreApplication
        body = self.scroll.widget()
        body.layout().invalidate()
        body.layout().activate()
        QCoreApplication.sendEvent(self.scroll, QEvent(QEvent.Type.LayoutRequest))

    def _shown_section(self):
        return next((sec for sec in self.sections.values() if sec.isVisible()), None)

    def _move_outline(self, short: bool) -> None:
        """Строка «Обводка» (галочка, ползунок, число, цвет): в коротком виде — под «Размером», в полном — на своей вкладке."""
        if short == self._outline_short:
            return
        self._outline_short = short
        font, edge = self.sections["font"].grid, self.sections["edge"].grid
        src, dst = (edge, font) if short else (font, edge)
        row_from, row_to = (0, self.place_row) if short else (self.place_row, 0)
        for col in range(src.columnCount()):
            item = src.itemAtPosition(row_from, col)
            if item is not None and item.widget() is not None:
                widget = item.widget()
                src.removeWidget(widget)
                dst.addWidget(widget, row_to, col)
                widget.setVisible(True)

    def _show_tab(self) -> None:
        ass = self._ass_view()
        pic = self.picture is not None
        full = getattr(self, "full", True)
        first = "place" if pic else "font"          # что видно в коротком виде
        shown_tab = self.tab if full else first
        stack = self._stack(shown_tab)
        top = next((n for n in self.sections if n in stack), None)
        for name, section in self.sections.items():
            section.as_tab(name in stack and not ass, titled=len(stack) > 1, first=name == top)
            self.tab_buttons[name].setChecked(name == self.tab)
        self._mark_stacked(stack if len(stack) > 1 and full and not ass else [])
        if not hasattr(self, "more_btn"):
            return
        self.tab_row.setVisible(full and not ass)
        self.more_btn.setVisible(not full and not ass)
        self.more_btn.setText(("Анимация · Ключи · Эффекты" if pic else "Тень · Фон · Место · Анимация · Ключи · ещё") + "   ▸")
        self._move_outline(not full)
        grid = self.sections["font"].grid           # в коротком виде прячем редкие строки шрифта (градиент, интервалы…)
        for i in range(grid.count()):
            item = grid.itemAt(i)
            row = grid.getItemPosition(i)[0]
            if item.widget() is not None:
                item.widget().setVisible(not full if row == self.place_row else full or row < self.BASIC_ROWS)
        for r in range(self.BASIC_ROWS, grid.rowCount()):   # у спрятанных строк не остаётся и пустого места
            grid.setRowMinimumHeight(r, 28 if full else 0)
        grid.setVerticalSpacing(6 if full else 0)
        for r in (*range(self.BASIC_ROWS), self.place_row):
            grid.setRowMinimumHeight(r, 28 if full else 30)
        grid.setRowMinimumHeight(self.place_row, 0 if full else 30)
        from PySide6.QtCore import QTimer
        QTimer.singleShot(0, self._fit_list)         # вид сменился — список заново подстраивается под место

    def _update_summaries(self, s: dict) -> None:
        """Краткая сводка в заголовке свёрнутого раздела: что там сейчас выставлено."""
        sub = self.current_sub()
        self.sections["font"].set_summary(f"{s['font']} · {int(s['size'])}")
        edge = [name for on, name in ((s.get("outline_on", True), f"обводка {int(s['outline'])}"), (s["shadow"], "тень")) if on]
        self.sections["edge"].set_summary(" · ".join(edge) or "выкл")
        back = [name for on, name in ((s["box"], "фон"), (s.get("glow"), "сияние")) if on]
        self.sections["back"].set_summary(" · ".join(back) or "выкл")
        centred = abs(int(s.get("offset_x", 0))) < 10 and not int(s.get("rotation", 0))
        self.sections["place"].set_summary("внизу по центру" if centred and int(s["margin"]) < 200 else "своё место")
        from .project import anim_spec
        kin, _a, kout, _b, loop, _speed = anim_spec(s)
        motion = [text for on, text in ((kin != "none", "ввод"), (kout != "none", "вывод"), (loop != "none", "цикл")) if on]
        self.sections["anim"].set_summary(" · ".join(motion) or "нет")
        self.sections["keys"].set_summary(f"ключей: {len(sub.keys)}" if sub is not None and sub.keys else "нет")

    def set_playhead(self, t: int) -> None:
        if t != self.playhead and self._ass_view():
            self.playhead = t
            self.ass_panel.set_target(self.current_sub(), t)
            return
        if t != self.playhead:
            self.playhead = t
            sub = self.current_sub()
            if sub is not None:
                self._update_keys()
                if sub.keys:                    # у текста с ключами значения в полях зависят от момента времени
                    self._show_target_style()

    def _keyed_sub(self) -> Sub | None:
        """Выбранный субтитр, если у него есть ключевые кадры и курсор времени стоит на нём."""
        sub = self.current_sub()
        return sub if sub is not None and sub.keys and sub.start <= self.playhead <= sub.end else None

    def _add_key(self) -> None:
        sub = self.current_sub()
        if sub is not None and sub.start <= self.playhead <= sub.end and not sub.key_near(self.playhead):
            self.aboutToChange.emit()
            sub.set_key(self.playhead, self.project.style_for(sub))
            self.changed.emit()

    def _remove_key(self) -> None:
        sub = self.current_sub()
        if sub is not None and sub.key_near(self.playhead):
            self.aboutToChange.emit()
            sub.remove_key(self.playhead)
            self.changed.emit()

    def _set_ease(self, all_keys: bool) -> None:
        sub = self.current_sub()
        mode = self.ease_box.currentData()
        if sub is None or len(sub.keys) < 2:
            return
        targets = sub.keys[:-1] if all_keys else [segment_key(sub.keys, self.playhead - sub.start)]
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

    def _update_keys(self) -> None:
        sub = self.current_sub()
        inside = sub is not None and sub.start <= self.playhead <= sub.end
        on_key = inside and sub.key_near(self.playhead) is not None
        self.key_add.setEnabled(inside and not on_key)
        self.key_remove.setEnabled(bool(on_key))
        segment = segment_key(sub.keys, self.playhead - sub.start) if inside else None
        self.ease_box.setEnabled(segment is not None)
        self.ease_all.setEnabled(sub is not None and len(sub.keys) >= 2)
        if segment is not None:
            self.ease_box.blockSignals(True)
            self.ease_box.setCurrentIndex(max(0, self.ease_box.findData(segment.get("ease", "linear"))))
            self.ease_box.blockSignals(False)
        if sub is None:
            self.key_hint.setText("Движение текста: выберите субтитр, поставьте ключ, перейдите на другой кадр и передвиньте текст.")
        elif not sub.keys:
            self.key_hint.setText("У этой картинки нет ключей — она стоит на месте." if isinstance(sub, Picture)
                                  else "У этого текста нет ключей — он стоит на месте.")
        else:
            self.key_hint.setText(f"Ключей: {len(sub.keys)}. Запись ключей включена — правка на любом кадре ставит ключ. "
                                  "Выключена — на кадре с ключом правится он, на другом сдвигается всё движение. "
                                  "В ключи идёт и оформление: цвета, обводка, тень, шрифт — числа и цвета меняются "
                                  "плавно, переключатели и шрифт — сразу на ключе.")

    def _set(self, key: str, value, merge: bool = False) -> None:
        if key.startswith("anim_") and not self._loading:
            self._anim_own()
        if key == "font" and not self._loading:
            self._warn_fixed(value)
        if key == "pic_size":                   # размер картинки — это её "size", просто с другим пределом
            if self.picture is None:
                return
            key = "size"
        keyed = self._keyed_sub() if key in KEY_PROPS or key in EXTRA_PROPS else None
        if keyed is not None and keyed.base_part(self.playhead, {key: value}):
            keyed = None                        # оформление без записи и не на ключе — меняется у надписи целиком
        if keyed is not None:                   # это свойство у текста анимировано: правка ставит ключ на текущем кадре
            shown = {**self.project.style_for(keyed), **keyed.values_at(self.playhead)}
            if self._loading or shown.get(key) == value:
                return
            if not (merge and self._merge_key == key):
                self.aboutToChange.emit()
            self._merge_key = key if merge else None
            keyed.set_key(self.playhead, self.project.style_for(keyed), {key: value})
            if key in self.EFFECTS:
                self._update_enabled()
            self.changed.emit()
            return
        mates = [m for m in self.group_subs if m is not self.current_sub()] if self.current_sub() is not None else []
        if self._loading or (self.target_style().get(key) == value
                             and all(self.project.style_for(m).get(key) == value for m in mates)):
            return
        if not (merge and self._merge_key == key):
            self.aboutToChange.emit()
        self._merge_key = key if merge else None
        from .subtitles import scale_warp
        styles = [self.target_style()]
        for mate in mates:                      # выделено несколько текстов на таймлайне — меняются все
            if mate.style is None:
                if self.target_style() is self.project.style:
                    continue                    # у него общий стиль — уже поменялся вместе с этим
                mate.style = dict(self.project.style)
            if all(st is not mate.style for st in styles):
                styles.append(mate.style)
        for style in styles:
            old = style.get(key)
            style[key] = value
            if key == "size":                   # перспектива растёт и уменьшается вместе с текстом, иначе он перекашивается
                scaled = scale_warp(style.get("warp"), old, value)
                if scaled is not None:
                    style["warp"] = scaled
        if key in self.EFFECTS:
            self._update_enabled()
        self._sync_preset_combo()
        self.changed.emit()

    def _show_attach(self) -> None:
        """Список трекеров для выбранной строки или картинки; без выбора — выключен."""
        sub = self.current_sub()
        box = self.attach_box
        box.blockSignals(True)
        box.clear()
        trackers = self.project.trackers
        if sub is None:
            box.addItem("сначала выберите строку", None)
        elif not trackers:
            box.addItem("трекеров пока нет", None)
        else:
            box.addItem("нет", None)
            for tr in trackers:
                box.addItem(f"⌖ {tr.name.replace('⌖ ', '').replace(' ◆', '')} · {fmt_time(tr.start)} – {fmt_time(tr.end)}", tr.id)
            box.setCurrentIndex(max(0, box.findData((sub.attach or {}).get("to"))))
        box.setEnabled(sub is not None and bool(trackers))
        box.blockSignals(False)

    def _attach_chosen(self, _index: int) -> None:
        sub = self.current_sub()
        tracker_id = self.attach_box.currentData()
        if sub is None or (sub.attach or {}).get("to") == tracker_id:
            return
        self.aboutToChange.emit()
        if tracker_id is None:
            sub.attach = None
        else:
            self.project.attach_to(sub, tracker_id, self.playhead)
        self.changed.emit()

    def _load_style(self) -> None:
        self._show_attach()
        s = self.target_style()
        sub = self.current_sub()
        keyed = self._keyed_sub()
        if keyed is not None:
            s = {**s, **keyed.values_at(self.playhead)}
        self._update_keys()
        self.own_box.setEnabled(sub is not None and self.picture is None)
        self.own_box.setChecked(sub is not None and sub.style is not None)
        self.font.setCurrentFont(QFont(s["font"]))
        for key in ("size", "outline", "shadow_offset", "shadow_blur", "box_opacity", "box_pad", "box_radius", "glow_strength",
                    "glow_size", "letter_spacing", "line_spacing", "margin", "offset_x", "rotation", "opacity",
                    "grad_angle", "outline_grad_angle", "wear", "scale_x", "scale_y"):
            getattr(self, key).setValue(int(s.get(key, DEFAULT_STYLE.get(key, 0))))
        self.pic_size.setValue(int(s.get("size", 300)))
        from .project import anim_spec
        _kin, in_ms, _kout, out_ms, _loop, speed = anim_spec(s)
        self.anim_in_ms.setValue(in_ms)
        self.anim_out_ms.setValue(out_ms)
        self.anim_loop_speed.setValue(speed)
        self.blend.setCurrentIndex(max(0, self.blend.findData(s.get("blend", "normal"))))
        for key in ("bold", "italic", "vertical", "outline_on", "shadow", "box", "glow", "grad_on", "outline_grad_on"):
            getattr(self, key).setChecked(bool(s.get(key, DEFAULT_STYLE.get(key))))
        for key in ("color", "outline_color", "shadow_color", "box_color", "glow_color", "grad_color", "outline_grad_color"):
            getattr(self, key).set_color(s.get(key, DEFAULT_STYLE.get(key)))
        self._update_summaries(s)
        self._update_enabled()

    def _matching_preset(self) -> str | None:
        return next((n for n, st in self.settings.presets.items() if st == self.target_style()), None)

    def _sync_preset_combo(self) -> None:
        was, self._loading = self._loading, True
        self.preset.clear()
        self.preset.addItem(NO_PRESET)
        self.preset.addItems(sorted(self.settings.presets))
        match = self._matching_preset()
        self.preset.setCurrentText(match or NO_PRESET)
        self.default_box.setEnabled(match is not None)
        self.default_box.setChecked(match is not None and match == self.settings.default_preset)
        self._loading = was

    def _own_key(self) -> str:
        """Чей стиль сейчас правится: своей строки или общий — для них «свой стиль» запоминается отдельно."""
        sub = self.current_sub()
        return sub.id if sub is not None and sub.style is not None else "all"

    def _preset_chosen(self, _index: int) -> None:
        name = self.preset.currentText()
        target = self.target_style()
        kept = self.__dict__.setdefault("_own_styles", {})       # «свой стиль», каким он был до выбора пресета
        if name in self.settings.presets and self.settings.presets[name] != target:
            if self._matching_preset() is None:      # сейчас стоит своё оформление — запоминаем, чтобы к нему вернуться
                kept[self._own_key()] = dict(target)
            self.aboutToChange.emit()
            target.clear()
            target.update(self.settings.presets[name])
            self.changed.emit()
        elif name == NO_PRESET and self._own_key() in kept and kept[self._own_key()] != target:
            self.aboutToChange.emit()                # снова «Свой стиль» — возвращаем оформление, которое было до пресета
            target.clear()
            target.update(kept[self._own_key()])
            self.changed.emit()
        else:
            self._sync_preset_combo()

    def save_preset(self) -> None:
        current = self._matching_preset() or ""
        name, ok = QInputDialog.getText(self, "Пресет", "Название пресета:", text=current)
        name = name.strip()
        if ok and name and name != NO_PRESET:
            self.settings.presets[name] = dict(self.target_style())
            if not self.settings.default_preset:
                self.settings.default_preset = name
            self.settings.save()
            self._sync_preset_combo()

    def delete_preset(self) -> None:
        name = self.preset.currentText()
        if name in self.settings.presets:
            del self.settings.presets[name]
            if self.settings.default_preset == name:
                self.settings.default_preset = None
            self.settings.save()
            self._sync_preset_combo()

    def _default_toggled(self, on: bool) -> None:
        name = self._matching_preset()
        self.settings.default_preset = name if on and name else None
        self.settings.save()

    # ---------- список субтитров ----------
    def _apply_mode(self) -> None:
        ass = self._ass_view()
        if getattr(self, "_shown_mode", None) != ass:
            self._shown_mode = ass
            for w in self._plain_widgets:
                w.setVisible(not ass)
            self._show_tab()
            self.ass_panel.setVisible(ass)
            self.table.itemDelegateForColumn(1).ass_mode = ass
        if ass:
            self.ass_panel.set_target(self.current_sub(), self.playhead)

    def spell_refresh(self) -> None:
        """Проверка на лету что-то нашла: перерисовать подчёркивания, подсказки строк и счётчик ошибок."""
        from . import live_spell
        from .rich_edit import live_issues
        live = live_spell.LIVE
        stamp = (getattr(self, "_rows_gen", 0), self.table.rowCount(), getattr(live, "version", 0),
                 tuple(sorted(live.ignore)) if live is not None else ())
        if stamp == getattr(self, "_spell_stamp", None):
            return                               # ни реплики, ни результаты проверки не менялись — пересчитывать нечего
        self._spell_stamp = stamp
        total = 0
        by_id = {sub.id: sub for sub in self.project.subs}      # один проход вместо поиска реплики на каждую строку
        tips = self.__dict__.setdefault("_row_tips", {})
        for r in range(self.table.rowCount()):
            item = self.table.item(r, 1)
            if item is None:
                continue
            text = item.text()
            found = live_issues(text) or []
            total += len(found)
            sub = by_id.get(self.table.item(r, 0).data(Qt.ItemDataRole.UserRole) or "")
            tip = ["Оригинал: " + sub.source] if sub is not None and sub.source else []
            for x in found[:6]:
                word = text[x["offset"]:x["offset"] + x["length"]]
                fix = f" → {', '.join(x['replacements'][:3])}" if x["replacements"] else ""
                tip.append(f"«{word}»: {x['message']}{fix}")
            tip = "\n".join(tip)
            if tips.get(id(item)) != tip:            # подсказку ставим, только если она изменилась
                tips[id(item)] = tip
                item.setToolTip(tip)
        if len(tips) > 4 * max(1, self.table.rowCount()) + 200:
            tips.clear()
        self.btn_spell.setText(f"⚠ {plural(total, 'ошибка', 'ошибки', 'ошибок')}")
        self.btn_spell.setVisible(total > 0)
        self.table.viewport().update()

    def reload(self) -> None:
        """Перечитывает всё из проекта. Вызывается после любой правки."""
        if self.picture is not None:            # после отмены картинка — уже другой объект с тем же id
            found = self.project.find(self.picture.id)
            self.picture = found[1] if found and isinstance(found[1], Picture) else None
            if self.picture is None:
                self._apply_focus()
        self._apply_mode()
        self._loading = True
        selected = self.selected_id()
        subs = self.project.subs
        # список перестраиваем только там, где строки действительно изменились: полная перестройка
        # на каждое движение ползунка заметно тормозила программу при сотнях реплик
        rows = [(sub.id, sub.start, sub.end, sub.text, sub.source, sub.style is not None) for sub in subs]
        old = getattr(self, "_rows", [])
        if old and rows != old:                   # новые и изменённые строки (автосубтитры, перевод, отмена) коротко подсветятся
            before = {r[0]: r[3] for r in old}
            fresh = [r[0] for r in rows if (r[0] not in before or before[r[0]] != r[3]) and r[0] not in self._live_orig]
            if fresh and len(fresh) <= 2000:
                self._row_glow.start(fresh)
        if rows != old:
            self.table.setUpdatesEnabled(False)
            self.table.setRowCount(len(subs))
            reflow = len(rows) != len(old)
            retyped = []                          # строки, где сменился текст: высоту пересчитываем только у них
            for r, sub in enumerate(subs):
                if r < len(old) and old[r] == rows[r]:
                    continue
                if r >= len(old) or old[r][3] != sub.text:
                    retyped.append(r)
                time_item = QTableWidgetItem(fmt_time(sub.start, millis=True) + (" ✎" if sub.style is not None else ""))
                time_item.setToolTip(f"{fmt_time(sub.start, millis=True)} — {fmt_time(sub.end, millis=True)}")
                time_item.setFlags(Qt.ItemFlag.ItemIsSelectable | Qt.ItemFlag.ItemIsEnabled)
                time_item.setData(Qt.ItemDataRole.UserRole, sub.id)
                if sub.ass is not None:                       # режим ASS: в списке текст без тегов, правка — с тегами
                    from .ass_mode import plain_text
                    text_item = QTableWidgetItem(plain_text(sub.text))
                    text_item.setData(MARKUP, sub.text)
                else:
                    text_item = QTableWidgetItem(plain(sub.text))
                    text_item.setData(MARKUP, sub.text)      # с оформлением — его рисует и правит RichDelegate
                if sub.source and sub.source.strip() != plain(sub.text).strip():
                    text_item.setToolTip("Оригинал: " + sub.source)
                    text_item.setData(SOURCE, plain(sub.source) if sub.ass is None else sub.source)
                self.table.setItem(r, 0, time_item)
                self.table.setItem(r, 1, text_item)
            if reflow or len(retyped) > 20:
                self.table.resizeRowsToContents()
            else:
                for r in retyped:
                    self.table.resizeRowToContents(r)
            self.table.setUpdatesEnabled(True)
            self._rows = rows
            self._rows_gen = getattr(self, "_rows_gen", 0) + 1
            self._fit_list()
        self.btn_translate.setEnabled(bool(subs))
        self.spell_refresh()
        self.count_label.setText(plural(len(subs), "реплика", "реплики", "реплик") if subs else "пока нет")
        self._loading = False
        self.select(selected, scroll=False)
        self._show_target_style()
        self._show_resets()

    def _show_resets(self) -> None:
        for key, btn in self.resets.items():
            btn.setVisible(getattr(self, key).value() != int(DEFAULT_STYLE[key]))

    def _show_current(self) -> None:
        """Под списком: какая реплика выбрана и когда она на экране."""
        sub = self.current_sub()
        if sub is None:
            self.current_label.setText("Оформление всех субтитров")
            self.current_time.setText("")
            return
        if isinstance(sub, Picture):
            self.current_label.setText("Картинка: " + sub.base_name)
            self.current_time.setText(f"{fmt_time(sub.start, millis=True)} – {fmt_time(sub.end, millis=True)}")
            return
        subs = self.project.subs
        number = subs.index(sub) + 1 if sub in subs else 0
        self.current_label.setText(f"Реплика {number}")
        self.current_time.setText(f"{fmt_time(sub.start, millis=True)} – {fmt_time(sub.end, millis=True)}")

    def _show_target_style(self) -> None:
        QTimer.singleShot(0, self._show_resets)      # ↺ — у тех, что отличаются от исходного (после загрузки значений)
        if self._ass_view():
            self._show_current()
            self.ass_panel.set_target(self.current_sub(), self.playhead)
            return
        self._show_current()
        was, self._loading = self._loading, True
        self._load_style()
        self._sync_preset_combo()
        self._loading = was

    def selected_id(self) -> str | None:
        rows = self.table.selectionModel().selectedRows() if self.table.selectionModel() else []
        item = self.table.item(rows[0].row(), 0) if rows else None
        return item.data(Qt.ItemDataRole.UserRole) if item else None

    def select(self, sub_id: str | None, scroll: bool = True, edit: bool = False) -> None:
        was, self._loading = self._loading, True
        # Эту функцию зовут после каждой правки, чаще всего с той же строкой. Снять выделение и поставить его
        # обратно — значит дважды перезаполнить всю панель оформления (сначала общим стилем, потом стилем строки)
        # и дважды её перерисовать. Поэтому выделение трогаем, только если оно действительно меняется.
        chosen = {index.row() for index in self.table.selectedIndexes()}
        wanted = next((r for r in range(self.table.rowCount())
                       if sub_id and self.table.item(r, 0).data(Qt.ItemDataRole.UserRole) == sub_id), None)
        if chosen != ({wanted} if wanted is not None else set()):
            blocked = self.table.blockSignals(wanted is not None)   # промежуточное «ничего не выбрано» никому не шлём
            self.table.clearSelection()
            self.table.blockSignals(blocked)
        for r in ([wanted] if wanted is not None else []):
            if True:
                bar = self.table.verticalScrollBar()
                before = bar.value()
                if chosen != {wanted}:
                    self.table.selectRow(r)
                if scroll:
                    self.table.scrollToItem(self.table.item(r, 0))
                    goal = bar.value()
                    if goal != before and self.table.isVisible():     # список доезжает до строки, а не перескакивает
                        bar.setValue(before)
                        smooth_scroll(bar, goal)
                else:
                    bar.setValue(before)
                if edit:
                    self.table.editItem(self.table.item(r, 1))
                break
        self._loading = was
        self._show_target_style()

    def _row_selected(self) -> None:
        if self.picture is not None and self.selected_id():     # выбрали строку — панель снова про текст
            self.picture = None
            self._apply_mode()
            self._apply_focus()
        self._show_target_style()
        sub_id = self.selected_id()
        if not self._loading and sub_id:
            self.subSelected.emit(sub_id)

    def show_auto_where(self) -> None:
        where = self.settings.asr_where
        for key, act in self._where_acts.items():
            act.setChecked(key == where)
        self.btn_auto.setToolTip("Распознать речь в видео и расставить субтитры по времени — "
                                 + {"groq": "онлайн через Groq", "assembly": "онлайн через AssemblyAI"}.get(where, "на этом компьютере"))

    def _live_text(self, row: int, text: str) -> None:
        """Пока печатаешь в списке, текст на видео меняется сразу (без шага отмены — он будет один, по Enter)."""
        cell = self.table.item(row, 0)
        found = self.project.find(cell.data(Qt.ItemDataRole.UserRole)) if cell else None
        if not found or not text:
            return
        self._live_orig.setdefault(found[1].id, found[1].text)
        if found[1].text != text:
            found[1].text = text
            self.preview.emit()

    def _time_pressed(self, row: int, col: int) -> None:
        """Щелчок по времени уже выбранной реплики — правка её начала и конца."""
        if col == 0 and row == getattr(self, "_time_row", -1):
            QTimer.singleShot(0, lambda: self.edit_times(row))
        self._time_row = row

    def edit_times(self, row: int | None = None) -> None:
        """Окошко: начало и конец реплики числами. Enter — записать, Esc — закрыть."""
        if row is not None:
            cell = self.table.item(row, 0)
            found = self.project.find(cell.data(Qt.ItemDataRole.UserRole)) if cell else None
            sub = found[1] if found else None
            where = self.table.viewport().mapToGlobal(self.table.visualItemRect(cell).bottomLeft()) if cell else None
        else:
            sub = self.current_sub()
            where = self.current_time.mapToGlobal(self.current_time.rect().bottomLeft())
        if sub is None or self.project.is_locked(sub.id):
            return
        from PySide6.QtWidgets import QGridLayout, QLineEdit
        pop = QFrame(self, Qt.WindowType.Popup)
        pop.setObjectName("card")
        pop.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        grid = QGridLayout(pop)
        grid.setContentsMargins(12, 10, 12, 10)
        grid.setHorizontalSpacing(8)
        fields = []
        for r, (label, ms) in enumerate((("Начало", sub.start), ("Конец", sub.end))):
            grid.addWidget(QLabel(label), r, 0)
            edit = QLineEdit(fmt_time(ms, millis=True))
            edit.setFixedWidth(110)
            edit.setToolTip("Минуты:секунды.миллисекунды, например 01:05.700")
            grid.addWidget(edit, r, 1)
            fields.append(edit)
        note = QLabel("Enter — записать, Esc — закрыть")
        note.setObjectName("progressDetail")
        grid.addWidget(note, 2, 0, 1, 2)

        def apply() -> None:
            start, end = parse_time(fields[0].text()), parse_time(fields[1].text())
            if start is None or end is None:
                note.setText("Не понял время — пример: 01:05.700")
                return
            found = self.project.find(sub.id)
            if not found:
                pop.close()
                return
            ti = found[0]
            lo, hi = self.project.neighbours(ti, sub)
            start = max(start, lo or 0)
            if hi is not None:
                end = min(end, hi)
            if end - start < 50:
                note.setText("Конец должен быть позже начала")
                return
            if (start, end) != (sub.start, sub.end):
                self.aboutToChange.emit()
                shift = start - sub.start
                for key in getattr(sub, "keys", []) or []:   # ключи остаются на своих местах таймлайна
                    key["t"] = key["t"] - shift
                sub.start, sub.duration = start, end - start
                self.changed.emit()
                self.reload()
            pop.close()

        for edit in fields:
            edit.returnPressed.connect(apply)
        pop.adjustSize()
        if where is not None:
            pop.move(where)
        pop.show()
        fields[0].setFocus()
        fields[0].selectAll()

    def _live_end(self) -> None:
        """Правку закрыли без сохранения (Esc) — на видео возвращается прежний текст."""
        orig, self._live_orig = self._live_orig, {}
        for sub_id, text in orig.items():
            found = self.project.find(sub_id)
            if found and found[1].text != text:
                found[1].text = text
                self.preview.emit()

    def _item_changed(self, item: QTableWidgetItem) -> None:
        if self._loading or item.column() != 1:
            return
        row = item.row()                        # после правки список перестраивается — строку запоминаем заранее
        found = self.project.find(self.table.item(row, 0).data(Qt.ItemDataRole.UserRole))
        text = (item.data(MARKUP) or item.text()).strip()
        if found:
            before = self._live_orig.pop(found[1].id, found[1].text)
            if text and before != text:
                found[1].text = before          # шаг отмены запоминает текст до правки
                self.aboutToChange.emit()
                found[1].text = text
                self.changed.emit()
        # строка стала длиннее или короче — её высота тоже
        QTimer.singleShot(0, lambda r=row: r < self.table.rowCount() and self.table.resizeRowToContents(r))

    def _table_menu(self, pos) -> None:
        """Правая кнопка по строке списка: изменить текст или удалить субтитр."""
        item = self.table.itemAt(pos)
        if item is None:
            return
        row = item.row()
        self.table.selectRow(row)
        sub_id = self.table.item(row, 0).data(Qt.ItemDataRole.UserRole)
        menu = QMenu(self)
        menu.addAction("Изменить текст", lambda: self.table.editItem(self.table.item(row, 1)))
        found = self.project.find(sub_id)
        if found and (found[1].source or "").strip():
            source = found[1].source.strip()
            menu.addAction("Скопировать оригинал", lambda: QApplication.clipboard().setText(source))
        if found and self.project.subs_mode != "ass":
            own = menu.addAction("Своё оформление — только эта строка")
            own.setCheckable(True)
            own.setChecked(found[1].style is not None)
            own.setToolTip(self.own_box.toolTip())
            own.toggled.connect(lambda on: (self.select(sub_id, scroll=False), self._own_toggled(on)))
        if any(sub.source for sub in self.project.subs):
            shown = menu.addAction("Показывать оригинал под переводом")
            shown.setCheckable(True)
            shown.setChecked(self.settings.show_source)
            shown.toggled.connect(self._toggle_source)
        menu.addSeparator()
        menu.addAction("Удалить", lambda: self.delete_sub(sub_id))
        menu.exec(self.table.viewport().mapToGlobal(pos))

    def _toggle_source(self, on: bool) -> None:
        self.settings.show_source = on
        self.settings.save()
        self.table.resizeRowsToContents()
        self.table.viewport().update()

    def delete_sub(self, sub_id: str) -> None:
        if self.project.find(sub_id):
            self.aboutToChange.emit()
            self.project.remove(sub_id)
            self.changed.emit()

    def add_sub(self) -> None:
        start, duration = self.playhead, 2000
        self.aboutToChange.emit()
        sub = Sub(start, duration, "Текст")
        if self.project.subs_mode != "ass":
            # Субтитр, добавленный вручную, сразу со своим оформлением («Только эта строка»): его шрифт и цвета
            # меняются отдельно и не трогают остальные. Автосубтитры и загруженные из файла — на общем стиле.
            sub.style = dict(self.project.style)
        # если в этом месте уже есть субтитр, новый ложится на дорожку выше — поверх него
        self.project.add_clip(self.project.track_for("subs", start, duration), sub)
        self.changed.emit()
        self.select(sub.id, edit=True)
