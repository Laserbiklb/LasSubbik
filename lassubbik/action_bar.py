"""Полоска действий над выделенным на видео: перспектива, трекер, ключ, заливка, копия, удаление.

Раньше всё это пряталось в правом щелчке, и о многих возможностях никто не знал. Полоска появляется над
выделенным субтитром, маской или рисунком, когда видео стоит на паузе, и уходит, когда выделение снято.
"""
from __future__ import annotations

from PySide6.QtCore import QPoint, QRect, Qt
from PySide6.QtWidgets import QHBoxLayout, QMenu, QPushButton, QWidget


class ActionBar(QWidget):
    def __init__(self, parent: QWidget) -> None:
        super().__init__(parent)
        self.setObjectName("actionBar")
        self.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        self.row = QHBoxLayout(self)
        self.row.setContentsMargins(4, 4, 4, 4)
        self.row.setSpacing(2)
        self.key = None                        # что сейчас показано — чтобы не пересобирать кнопки на каждом кадре
        self.hide()

    def set_buttons(self, key, buttons: list) -> None:
        """buttons: (текст, действие или QMenu, особый вид) — или None для разделителя."""
        if key == self.key:
            return
        self.key = key
        while self.row.count():
            item = self.row.takeAt(0)
            if item.widget():
                item.widget().deleteLater()
        for spec in buttons:
            if spec is None:
                line = QWidget()
                line.setObjectName("actionSep")
                line.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
                line.setFixedSize(1, 18)
                self.row.addWidget(line)
                continue
            text, target, kind = spec
            btn = QPushButton(text)
            btn.setObjectName("actionDanger" if kind == "danger" else "actionButton")
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            if isinstance(target, QMenu):
                target.setParent(btn, target.windowFlags())
                btn.clicked.connect(lambda _=False, b=btn, m=target: m.exec(b.mapToGlobal(QPoint(0, b.height()))))
            else:
                btn.setCheckable(kind == "toggle-on" or kind == "toggle-off")
                btn.setChecked(kind == "toggle-on")
                btn.clicked.connect(lambda _=False, f=target: f())
            self.row.addWidget(btn)
        self.adjustSize()

    def place(self, rect: QRect) -> None:
        """Ставит полоску над рамкой выделенного (в координатах окна просмотра); не влезает сверху — под ней."""
        area = self.parentWidget().rect()
        self.adjustSize()
        w, h = self.width(), self.height()
        x = rect.center().x() - w // 2
        y = rect.top() - h - 10
        if y < 6:
            y = rect.bottom() + 10
        if y + h > area.bottom() - 6:
            y = max(6, rect.top() + 6)
        x = max(6, min(x, area.width() - w - 6))
        self.move(x, y)
        self.show()
        self.raise_()

    def clear(self) -> None:
        self.hide()
