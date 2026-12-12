"""Избранные шрифты: звёздочка в раскрытом списке шрифтов, избранные стоят в начале списка.

Подключается к любому QFontComboBox (оформление субтитров, ASS, водяной знак): щелчок по звёздочке справа
в строке списка добавляет шрифт в избранное или убирает. Список избранного общий, хранится в настройках.
"""
from __future__ import annotations

from PySide6.QtCore import QEvent, QObject, QRect, Qt, QTimer
from PySide6.QtGui import QColor, QFont, QGuiApplication
from PySide6.QtWidgets import QFontComboBox, QStyledItemDelegate

STAR_W = 30
_combos: list = []


class _StarDelegate(QStyledItemDelegate):
    """Рисует строку как обычно (образец шрифта), а справа — звёздочку: ★ избранный, ☆ — нет (видна при наведении)."""

    def __init__(self, inner, settings, parent) -> None:
        super().__init__(parent)
        self.inner, self.settings = inner, settings

    def sizeHint(self, option, index):
        return self.inner.sizeHint(option, index)

    def paint(self, painter, option, index) -> None:
        from PySide6.QtGui import QPalette
        from PySide6.QtWidgets import QStyleOptionViewItem
        option = QStyleOptionViewItem(option)        # цвета выбранной строки — свои, а не системные (там текст бывает чёрным)
        option.palette.setColor(QPalette.ColorRole.Highlight, QColor("#2d3a55"))
        option.palette.setColor(QPalette.ColorRole.HighlightedText, QColor("#ffffff"))
        self.inner.paint(painter, option, index)
        family = index.data()
        on = family in self.settings.font_favorites
        from PySide6.QtWidgets import QStyle
        hover = bool(option.state & QStyle.StateFlag.State_MouseOver) or bool(option.state & QStyle.StateFlag.State_Selected)
        if not on and not hover:
            return
        painter.save()
        f = QFont(painter.font())
        f.setPointSizeF(12)
        painter.setFont(f)
        painter.setPen(QColor("#ffcf4a") if on else QColor(255, 255, 255, 110))
        r = option.rect
        if not option.state & QStyle.StateFlag.State_Selected:   # длинное название не залезает под звёздочку
            painter.fillRect(QRect(r.right() - STAR_W + 4, r.top(), STAR_W - 4, r.height()), QColor(30, 30, 36, 235))
        painter.drawText(QRect(r.right() - STAR_W, r.top(), STAR_W - 6, r.height()),
                         Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignRight, "★" if on else "☆")
        painter.restore()


class _StarClicks(QObject):
    """Щелчок по звёздочке в раскрытом списке — в избранное / из избранного (список не закрывается)."""

    def __init__(self, combo, settings) -> None:
        super().__init__(combo)
        self.combo, self.settings = combo, settings

    def eventFilter(self, obj, e) -> bool:
        if e.type() in (QEvent.Type.MouseButtonPress, QEvent.Type.MouseButtonRelease) \
                and e.button() == Qt.MouseButton.LeftButton:
            view = self.combo.view()
            pos = e.position().toPoint()
            if pos.x() >= obj.width() - STAR_W:
                if e.type() == QEvent.Type.MouseButtonRelease:
                    index = view.indexAt(pos)
                    if index.isValid():
                        toggle(self.settings, index.data())
                        view.viewport().update()
                return True                      # щелчок по звёздочке шрифт не выбирает
        return False


def toggle(settings, family: str) -> None:
    favs = list(settings.font_favorites)
    if family in favs:
        favs.remove(family)
    else:
        favs.append(family)
    settings.font_favorites = favs
    try:
        settings.save()
    except OSError:
        pass
    for combo in list(_combos):
        reorder(combo, settings)


def reorder(combo: QFontComboBox, settings) -> None:
    """Избранные — в начало списка; выбранный шрифт при этом не меняется."""
    try:
        model = combo.model()
        names = model.stringList()
    except (RuntimeError, AttributeError):
        return
    favs = [f for f in settings.font_favorites if f in names]
    wanted = favs + sorted((n for n in names if n not in favs), key=str.casefold)
    if wanted == names:
        return
    current = combo.currentFont()
    combo.blockSignals(True)
    model.setStringList(wanted)
    combo.setCurrentFont(current)
    combo.blockSignals(False)


def install(combo: QFontComboBox, settings) -> None:
    """Подключает к списку шрифтов звёздочки избранного."""
    view = combo.view()
    view.setMouseTracking(True)
    view.setMinimumWidth(330)                    # названия рисуются своим шрифтом и в узкий список не влезают
    view.setItemDelegate(_StarDelegate(view.itemDelegate(), settings, view))
    view.viewport().installEventFilter(_StarClicks(combo, settings))
    combo.setToolTip((combo.toolTip() + "\n" if combo.toolTip() else "") +
                     "★ справа в списке — в избранное: избранные шрифты стоят в начале списка")
    _combos.append(combo)
    combo.destroyed.connect(lambda *_a, c=combo: c in _combos and _combos.remove(c))
    reorder(combo, settings)
    # программа подключила новые шрифты — QFontComboBox пересобирает список; возвращаем избранные наверх
    QGuiApplication.instance().fontDatabaseChanged.connect(lambda c=combo: QTimer.singleShot(0, lambda: reorder(c, settings)))
