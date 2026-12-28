"""Вышел LasSubbik 2: окно при запуске и кнопка внизу. Новую программу человек ставит сам — отсюда только ссылка."""
from __future__ import annotations

import os
import time

PAGE = "https://github.com/Laserbiklb/LasSubbik/releases/latest"
WEEK = 7 * 86400
PICTURE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "successor.png")


def installed() -> bool:
    """LasSubbik 2 уже стоит — напоминать незачем."""
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Microsoft\Windows\CurrentVersion\Uninstall\LasSubbik2") as key:
            return bool(winreg.QueryValueEx(key, "InstallLocation")[0])
    except (OSError, ImportError):
        return False


def due(settings, now: float | None = None) -> bool:
    """Пора показать окно: не просили молчать, и после «Позже» прошла неделя. Часы перевели назад — тоже пора."""
    now = time.time() if now is None else now
    return not settings.next_never and not settings.next_later <= now < settings.next_later + WEEK


def ask(parent) -> str:
    """Окно «Вышел LasSubbik 2». Ответ: page, later или never; закрыли крестиком — это «Позже»."""
    from PySide6.QtCore import Qt
    from PySide6.QtGui import QPixmap
    from PySide6.QtWidgets import QDialog, QFrame, QHBoxLayout, QLabel, QPushButton, QVBoxLayout

    from . import APP_NAME
    wide = 560
    dialog = QDialog(parent)
    dialog.setWindowTitle(APP_NAME)
    dialog.setFixedWidth(wide)
    col = QVBoxLayout(dialog)
    col.setContentsMargins(0, 0, 0, 0)
    col.setSpacing(0)
    ratio = dialog.devicePixelRatioF()
    picture = QPixmap(PICTURE)
    if not picture.isNull():
        picture = picture.scaledToWidth(round(wide * ratio), Qt.TransformationMode.SmoothTransformation)
        picture.setDevicePixelRatio(ratio)
        top = QLabel()
        top.setPixmap(picture)
        col.addWidget(top)
    body = QVBoxLayout()
    body.setContentsMargins(22, 18, 22, 18)
    body.setSpacing(12)
    col.addLayout(body)
    text = QLabel(
        "<p style='font-size:14pt; font-weight:700; color:#ffffff; margin:0 0 6px 0'>Вышел LasSubbik 2</p>"
        "<p style='margin:0'>Новая программа, написанная с нуля. Эта продолжит работать, но обновлений для неё больше не будет.</p>"
        "<ul style='margin:10px 0 0 -22px'><li style='margin-bottom:4px'>Быстро открывается, видео идёт без рывков</li>"
        "<li style='margin-bottom:4px'>Перевод и распознавание речи без интернета</li>"
        "<li>Стирает лишнее с видео и убирает вшитые субтитры</li></ul>")
    text.setTextFormat(Qt.TextFormat.RichText)
    text.setWordWrap(True)
    body.addWidget(text)
    card = QFrame()
    card.setObjectName("card")
    inner = QVBoxLayout(card)
    inner.setContentsMargins(13, 10, 13, 10)
    note = QLabel("<b style='color:#ececf1'>Стили, шрифты, клавиши и ключи перенесутся.</b> <span style='color:#a3a3b0'>Старые проекты "
                  "в новой не откроются: начатые ролики доделайте здесь.</span>")
    note.setWordWrap(True)
    inner.addWidget(note)
    body.addWidget(card)
    row = QHBoxLayout()
    row.setSpacing(8)
    chosen = {"key": "later"}

    def button(title: str, key: str, name: str = "") -> QPushButton:
        b = QPushButton(title)
        b.setAutoDefault(False)
        if name:
            b.setObjectName(name)
        b.clicked.connect(lambda _c=False: (chosen.update(key=key), dialog.accept()))
        return b
    row.addWidget(button("Больше не напоминать", "never", "linkButton"))
    row.addStretch(1)
    row.addWidget(button("Позже", "later"))
    main = button("Открыть страницу загрузки", "page", "primaryButton")
    main.setDefault(True)
    row.addWidget(main)
    body.addLayout(row)
    dialog.exec()
    return chosen["key"]


def open_page() -> bool:
    from PySide6.QtCore import QUrl
    from PySide6.QtGui import QDesktopServices
    return QDesktopServices.openUrl(QUrl(PAGE))
