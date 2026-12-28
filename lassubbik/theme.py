"""Тёмная минималистичная тема."""

import os

UI_FONT = "Inter"
UI_FONT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "ui_fonts")


def load_ui_font(app) -> None:
    """Шрифт интерфейса Inter едет вместе с программой: одинаково на любом компьютере.
    Цифры одной ширины (tnum) — таймкод и числа в полях не прыгают при смене значения."""
    from PySide6.QtGui import QFont, QFontDatabase
    loaded = False
    for name in sorted(os.listdir(UI_FONT_DIR)) if os.path.isdir(UI_FONT_DIR) else []:
        if name.lower().endswith((".ttf", ".otf")):
            loaded |= QFontDatabase.addApplicationFont(os.path.join(UI_FONT_DIR, name)) >= 0
    font = QFont(UI_FONT if loaded else "Segoe UI", 10)
    try:
        font.setFeature(QFont.Tag("tnum"), 1)
    except (AttributeError, TypeError):
        pass
    app.setFont(font)


QSS = """
* { font-family: "Inter", "Segoe UI", sans-serif; font-size: 10pt; }
QMainWindow, QWidget { background: #1c1c21; color: #dcdce4; }
QToolBar { background: #1c1c21; border: none; border-bottom: 1px solid #2c2c33; padding: 4px 6px; spacing: 4px; }
QToolButton, QPushButton {
    background: #25252c; color: #ececf1; border: 1px solid #33333c;
    border-radius: 6px; padding: 4px 11px;
}
QToolButton:hover, QPushButton:hover { background: #2d2d35; border-color: #40404b; }
QToolButton:pressed, QPushButton:pressed { background: #33333c; }
QToolButton:checked, QPushButton:checked { background: #3d62a8; border-color: #3d62a8; color: #ffffff; }
QToolButton:disabled, QPushButton:disabled { color: #5a5a64; background: #202026; border-color: #2a2a31; }
QPushButton::menu-indicator { image: none; width: 0; }
#seg { background: #101013; border-radius: 7px; }
#zoomBox { background: #1f1f25; border: 1px solid #34343d; border-radius: 10px; }
#animTile { background: #1d1d23; border: 1px solid #2c2c36; border-radius: 6px; padding: 6px 2px; color: #b9bcc8; }
#animTile:hover { background: #26262e; color: #ffffff; border-color: #44485a; }
#animTile:checked { background: #26324c; border: 1px solid #5b8be0; color: #ffffff; font-weight: 600; }
#animTile:disabled { color: #5a5c66; }
#segButton { background: transparent; border: none; border-radius: 5px; padding: 3px 9px; color: #a3a3b0; }
#segButton:hover { color: #ffffff; background: #2a2a33; }
#segButton:checked { background: #3d62a8; color: #ffffff; font-weight: 600; }
#segButton:checked:hover { background: #4a72c0; }
#segButton[slid="true"]:checked { background: transparent; }
#tabButton[slid="true"]:checked { border-bottom-color: transparent; }
#segButton:disabled { color: #55555f; background: transparent; }
#panelTitle { font-size: 11.5pt; font-weight: 600; color: #ffffff; }
#panelCount { color: #8a8a97; }
#card { background: #16161a; border: 1px solid #2a2a31; border-radius: 8px; }
#setNav { background: #18181d; border-right: 1px solid #2a2a31; }
#setGroup { color: #7c7c88; font-size: 8.5pt; padding: 8px 10px 4px 10px; background: transparent; }
#setNavButton { text-align: left; background: transparent; border: none; border-radius: 6px; padding: 7px 10px; color: #c9c9d2; }
#setNavButton:hover { background: #24242b; color: #ffffff; }
#setNavButton:checked { background: #2a3a5c; color: #ffffff; font-weight: 600; }
#setTitle { font-weight: 600; color: #ececf1; background: transparent; }
#setLine { background: #2a2a31; border: none; }
#card QLabel { background: transparent; }
#segLabel { color: #8a8a97; background: transparent; padding: 0 8px 0 7px; }
#foldRow { background: transparent; border: none; border-top: 1px solid #2a2a31; border-radius: 0; text-align: left;
           color: #9a9aa6; padding: 9px 2px 5px 2px; }
#foldRow:hover { color: #ffffff; background: transparent; }
#foldRow:checked { color: #dcdce4; background: transparent; border-color: #2a2a31; }
#fillTile { background: #1d1d23; border: 1px solid #2c2c36; border-radius: 8px; padding: 0; text-align: left; }
#fillTile:hover { background: #24242c; border-color: #44485a; }
#fillTile:checked { background: #26324c; border: 1px solid #5b8be0; }
#tileTitle { color: #ececf1; font-weight: 600; background: transparent; }
#tileNote { color: #8a8a97; font-size: 8.5pt; background: transparent; }
#fillTile:checked #tileNote { color: #b4c3e2; }
#stepNum { background: #2c2c36; color: #dcdce4; border-radius: 10px; font-size: 8.5pt; font-weight: 600; }
#stepTitle { color: #ececf1; font-weight: 600; background: transparent; }
#calmList { background: transparent; border: none; }
#calmList::item { border: none; border-radius: 6px; padding: 6px 8px; }
#calmList::item:selected, #calmList::item:selected:hover, #calmList::item:selected:active, #calmList::item:selected:!active
    { background: #26324c; color: #ffffff; }
#calmList::item:hover:!selected { background: #202026; }
QTableWidget#calmList { selection-background-color: #26324c; selection-color: #ffffff; }
QTableWidget#calmList::item { border-radius: 0; }
#linkButton { background: transparent; border: none; color: #9fb4dd; padding: 2px 4px; }
#linkButton:hover { color: #ffffff; background: transparent; }
#iconButton { background: transparent; border: none; border-radius: 6px; padding: 0; }
#iconButton:hover { background: #2a2a31; }
#iconButton:disabled { background: transparent; }
#topSep { background: #2a2a31; }
#statusInfo { color: #8a8a97; padding: 0 8px; }
QStatusBar::item { border: none; }
#bar { background: #1c1c21; border-top: 1px solid #2c2c33; border-bottom: 1px solid #2c2c33; }
#timeEdit { background: #101013; border: 1px solid #4a74c4; border-radius: 5px; color: #ffffff; font-size: 11pt; padding: 0 4px; }
#timecode { color: #f1f1f5; font-size: 10pt; font-weight: 600; padding: 0 4px; }
#playButton { background: #2d4470; color: #ffffff; min-width: 26px; padding: 2px 6px; font-size: 9pt; }
#playRound { background: #4a74c4; border: none; border-radius: 14px; padding: 0; }
#playRound:hover { background: #5b87da; }
#playRound:pressed { background: #3d62a8; }
#barIcon { background: transparent; border: none; border-radius: 6px; padding: 0; }
#barIcon:hover { background: #2a2a31; }
#barIcon:pressed { background: #33333c; }
#barInfo { color: #8d8d98; font-size: 9pt; background: transparent; }
#barSep { background: #2c2c33; }
#barButton { background: transparent; border: 1px solid transparent; color: #c9c9d2; padding: 2px 8px; font-size: 9pt; }
#barButton:hover { background: #2a2a31; color: #ffffff; }
#playButton:hover { background: #38548a; }
QSplitter::handle { background: #2c2c33; height: 1px; }
QScrollBar:horizontal { background: #141417; height: 12px; border: none; }
QScrollBar::handle:horizontal { background: #3a3a44; border-radius: 4px; min-width: 30px; margin: 2px; }
QScrollBar::handle:horizontal:hover { background: #4a4a57; }
QScrollBar::add-line, QScrollBar::sub-line, QScrollBar::add-page, QScrollBar::sub-page { background: none; width: 0; }
QStatusBar { background: #1c1c21; color: #a3a3b0; border-top: 1px solid #2c2c33; }
QMessageBox, QFileDialog { background: #1d1d22; }
#primaryButton { background: #3d62a8; border: 1px solid #3d62a8; color: #ffffff; font-weight: 600; padding: 5px 12px; }
#primaryButton:hover { background: #4a74c4; border-color: #4a74c4; }
#primaryButton:checked { background: #5b87da; border-color: #8fb4ff; }
#primaryButton:disabled { background: #23232a; border-color: #2a2a31; color: #5a5a64; }
#cancelButton { background: #2c2c33; padding: 5px 16px; }
#cancelButton:hover { background: #3a3a44; }
#sectionTitle { color: #ececf1; font-weight: 600; padding-top: 6px; }
QLabel { background: transparent; }
QScrollArea, QScrollArea > QWidget > QWidget { background: #1c1c21; }
QTableWidget { background: #16161a; border: 1px solid #2a2a31; border-radius: 8px; outline: none; }
QTableWidget::item { padding: 5px 8px; border-bottom: 1px solid #222228; }
QTableWidget::item:selected { background: #2d4470; color: #ffffff; }
QHeaderView::section { background: #1b1b20; color: #8d8d98; border: none; border-bottom: 1px solid #2c2c33; padding: 4px 6px; }
QLineEdit, QTextEdit, QPlainTextEdit, QAbstractSpinBox { selection-background-color: #3d62a8; selection-color: #ffffff; }
QTableWidget QTextEdit { background: #101014; color: #ffffff; border: 1px solid #4f7fd9; border-radius: 4px; }
QTableWidget QLineEdit { background: #101014; color: #ffffff; border: 1px solid #4f7fd9; padding: 2px; }
QComboBox, QSpinBox, QLineEdit {
    background: #25252c; border: 1px solid #33333c; border-radius: 6px; padding: 3px 8px; min-height: 20px; color: #ececf1;
}
QSpinBox { border-color: transparent; }
QSpinBox:focus, QLineEdit:focus { border-color: #5b8be0; }
QSpinBox:hover { border-color: #4a4a57; }
/* выпадающий список: тонкая стрелка вместо серого квадрата, раскрытый — карточкой с отметкой выбранного */
QComboBox { border-radius: 8px; padding: 4px 8px 4px 12px; min-height: 22px; }
QComboBox:hover { background: #2a2a32; border-color: #4a4a57; color: #ffffff; }
QComboBox:on { border-color: #5b8be0; color: #ffffff; }
QComboBox::drop-down { subcontrol-origin: padding; subcontrol-position: center right; width: 22px; border: none; background: transparent; }
QComboBox::down-arrow { image: url(CHEVRON_DOWN); width: 12px; height: 12px; }
QComboBox::down-arrow:hover { image: url(CHEVRON_HOVER); }
QComboBox::down-arrow:on { image: url(CHEVRON_UP); }
QComboBox::down-arrow:disabled { image: url(CHEVRON_OFF); }
QComboBox QAbstractItemView { background: #1f1f25; border: 1px solid #33333c; border-radius: 10px; padding: 5px; outline: none;
    selection-background-color: transparent; color: #dcdce4; }
QComboBoxPrivateContainer { background: transparent; border: none; }
QCheckBox { background: transparent; spacing: 8px; }
QListWidget::indicator { width: 14px; height: 14px; border: 1px solid #7a7a88; border-radius: 4px; background: #1f1f25; }
QListWidget::indicator:hover { border-color: #8fb4ff; }
QListWidget::indicator:checked { background: #5b8be0; border-color: #5b8be0; image: url(CHECK_MARK); }
QCheckBox::indicator { width: 15px; height: 15px; border: 1px solid #7a7a88; border-radius: 4px; background: #1f1f25; }
QCheckBox::indicator:hover { border-color: #8fb4ff; }
QCheckBox::indicator:checked { background: #5b8be0; border-color: #5b8be0; image: url(CHECK_MARK); }
QCheckBox::indicator:disabled { border-color: #3a3a44; background: #1b1b20; }
QCheckBox::indicator:checked:disabled { background: #3a4a6a; border-color: #3a4a6a; }
QCheckBox:disabled { color: #5a5a64; }
QRadioButton { spacing: 8px; }
QPushButton#errorsLink { background: transparent; border: none; color: #ffb347; padding: 2px 4px; font-weight: 600; }
QPushButton#errorsLink:hover { color: #ffd08a; text-decoration: underline; }
QRadioButton::indicator { width: 15px; height: 15px; border: 1px solid #7a7a88; border-radius: 8px; background: #1f1f25; }
QRadioButton::indicator:hover { border-color: #8fb4ff; }
QRadioButton::indicator:checked { border: 4px solid #5b8be0; background: #ffffff; width: 9px; height: 9px; border-radius: 8px; }
QRadioButton:disabled { color: #5a5a64; }
QScrollBar:vertical { background: transparent; width: 10px; border: none; }
QScrollBar::handle:vertical { background: #3a3a44; border-radius: 4px; min-height: 30px; margin: 2px; }
QToolTip { background: #1f1f25; color: #d6d6de; border: 1px solid #3a3a44; padding: 4px; }
QMenu { background: #1f1f25; border: 1px solid #3a3a44; padding: 6px; }
QMenu::item { padding: 6px 24px 6px 14px; border-radius: 5px; }
QMenu::separator { height: 1px; background: #44444f; margin: 7px 6px; }
#menuSection { color: #7f7f8c; font-size: 8pt; font-weight: 600; padding: 6px 22px 2px 22px; background: transparent; letter-spacing: 1px; }
QMenu::item:selected { background: #2d4470; color: #ffffff; }
QMenu::item:disabled { color: #5a5a64; }
QSlider::groove:horizontal { height: 4px; background: #33333c; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #5b8be0; border-radius: 2px; }
QSlider::handle:horizontal { width: 12px; margin: -5px 0; border-radius: 6px; background: #d6d6de; }
QSlider::sub-page:horizontal:disabled { background: #33333c; }
QSlider::handle:horizontal:disabled { background: #4a4a57; }
QSpinBox:disabled, QComboBox:disabled { color: #5a5a64; background: #1b1b20; border-color: #26262c; }
QLabel:disabled { color: #5a5a64; }
QTabWidget::pane { border: none; }
QTabBar::tab { background: transparent; color: #8d8d98; padding: 7px 14px; border: none; border-bottom: 2px solid transparent; }
QTabBar::tab:hover { color: #d6d6de; }
QTabBar::tab:selected { color: #ffffff; border-bottom: 2px solid #5b8be0; }
QListWidget { background: #16161a; border: 1px solid #2a2a31; border-radius: 8px; outline: none; }
QListWidget::item { padding: 6px 10px; border-bottom: 1px solid #222228; }
QListWidget::item:selected { background: #2d4470; color: #ffffff; }
#logo { font-size: 11pt; font-weight: 600; color: #ffffff; padding: 0 10px 0 6px; }
#projectName { color: #ececf1; padding-left: 4px; }
#projectState { color: #8a8a97; padding-left: 2px; }
#flatButton { background: transparent; border: 1px solid transparent; padding: 6px 10px; }
#flatButton:hover { background: #2a2a31; }
#flatButton:disabled { color: #5c5c66; }
#flatButton::menu-indicator { image: none; width: 0; }
#modes { background: #101013; border-radius: 9px; }
#modeButton { background: transparent; border: none; border-radius: 6px; padding: 6px 14px; color: #a6a6b2; }
#modeButton:hover { color: #ffffff; }
#modeButton:checked { background: transparent; color: #ffffff; }
#rail { background: #1b1b20; border-right: 1px solid #2c2c33; }
#recordButton, #toolToggle { background: transparent; border: 1px solid #33333c; border-radius: 7px; padding: 3px 9px; color: #dcdce4; }
#recordButton:hover, #toolToggle:hover { background: #2a2a31; }
#recordButton:checked { background: #3a1d20; border-color: #e5484d; color: #ffb3b5; font-weight: 600; }
#toolToggle:checked { background: #2d4470; border-color: #3d62a8; color: #ffffff; }
#actionBar { background: #25252c; border: 1px solid #3a3a45; border-radius: 9px; }
#actionButton, #actionDanger { background: transparent; border: none; border-radius: 6px; padding: 5px 9px; color: #ececf1; }
#actionButton:hover, #actionDanger:hover { background: #33333c; }
#actionButton:checked { background: #3d62a8; color: #ffffff; }
#actionDanger { color: #ff8b8f; }
#actionSep { background: #3a3a45; }
#tabRow { border-bottom: 1px solid #2c2c33; }
#tabButton { background: transparent; border: none; border-bottom: 2px solid transparent; border-radius: 0; padding: 7px 7px; color: #a3a3b0; }
#tabRow #tabButton { padding: 7px 3px; }
#tabButton:hover { color: #ffffff; background: transparent; }
#tabButton:checked { color: #ffffff; border-bottom-color: #4a74c4; background: transparent; }
#dangerLink { background: transparent; border: none; color: #ff8b8f; padding: 2px 4px; }
#dangerLink:hover { color: #ffffff; background: transparent; }
#deviceChip { background: #1d3326; color: #c9f0d8; border-radius: 6px; padding: 6px 9px; }
#resetValue { background: transparent; border: none; color: #8d8d99; padding: 0 2px; font-size: 13px; }
#resetValue:hover { color: #ffffff; }
#doneChip { background: #1d3326; color: #8fe0b0; border-radius: 8px; padding: 1px 9px; }
#updChip { background: #3a2f12; color: #ffd98a; border: none; border-radius: 8px; padding: 1px 9px; }
#updChip:hover { background: #4a3c17; }
#nextChip { background: #26324c; color: #ffffff; border: 1px solid #5b8be0; border-radius: 6px; padding: 1px 9px; font-weight: 600; }
#nextChip:hover { background: #2f3f61; }
#dlChip { background: #23324f; color: #cfe0ff; border: none; border-radius: 8px; padding: 1px 9px; }
#dlChip:hover { background: #2c3e62; }
#dlChip[ready="true"] { background: #1d3326; color: #8fe0b0; }
#dlChip[ready="true"]:hover { background: #24402f; }
#gpuChip { background: #1d3326; color: #8fe0b0; border-radius: 8px; padding: 1px 8px; }
#statusProgress { background: #33333c; border: none; border-radius: 3px; }
#statusProgress::chunk { background: #36b37e; border-radius: 3px; }
#fillTile { background: #25252c; border: 1px solid #33333c; border-radius: 8px; padding: 9px 10px; text-align: left; color: #ececf1; }
#fillTile:hover { background: #2d2d35; }
#fillTile:checked { background: #22304d; border: 1.5px solid #4a74c4; color: #ffffff; font-weight: 600; }
#fillPicker { background: #25252c; border: 1px solid #33333c; border-radius: 7px; padding: 5px 10px; text-align: left; color: #ececf1; }
#fillPicker:hover { background: #2d2d35; }
#fillPicker::menu-indicator { image: none; width: 0; }
#railButton { background: transparent; border: none; border-radius: 7px; color: #a6a6b2; font-weight: 600; padding: 0; }
#railButton:hover { background: #2a2a31; color: #ffffff; }
#railButton:checked { background: #3d62a8; color: #ffffff; }
#sectionHeader { background: transparent; border: none; border-top: 1px solid #2c2c33; border-radius: 0; text-align: left; padding: 0; }
#sectionHeader:hover { background: #222228; }
#sectionCaption { font-weight: 600; color: #e8e8ee; }
#sectionHeader[stacked="next"] { border-top: 1px solid #45455a; }
#sectionHeader[stacked="first"] { border-top: none; }
#sectionCaption[stacked="true"] { color: #8fb0ee; font-size: 11px; font-weight: 700; letter-spacing: 1px; }
#tabRow #tabButton[stacked="true"] { color: #e8e8ee; border-bottom-color: #34466b; }
#sectionSummary { color: #8a8a97; }
#toast { background: #2b3550; color: #ffffff; border: 1px solid #4f7fd9; border-radius: 9px; padding: 11px 14px; }
#textEditor { background: #101013; color: #ffffff; border: 2px solid #5b8be0; border-radius: 8px; padding: 6px; font-size: 13pt; }
#formatBar { background: #1f1f25; border: 1px solid #3a3a44; border-radius: 8px; }
#formatButton { background: transparent; border: none; border-radius: 5px; padding: 0; color: #dcdce4; font-size: 10.5pt; }
#formatButton:hover { background: #2d2d35; }
#formatButton:checked { background: #3d62a8; color: #ffffff; }
#coverThumb { background: #101014; border: 1px solid #2c2c33; border-radius: 6px; color: #6f6f7a; }
#colorPopup { background: #1f1f25; border: 1px solid #3a3a44; border-radius: 8px; }
#colorPopup QLabel { background: transparent; }
#dropperButton { background: #2c2c33; border-radius: 5px; padding: 0; font-size: 12pt; }
#dropperButton:hover { background: #3a3a44; }
#addColorButton { background: #2c2c33; border: 1px solid #3a3a44; border-radius: 4px; padding: 0; font-weight: 600; }
#addColorButton:hover { background: #3a3a44; }
QDialog { background: #1b1b20; }
#dialogTitle { font-size: 11pt; font-weight: 600; color: #ffffff; }
QPlainTextEdit { background: #101014; color: #e6e6ee; border: 1px solid #33333c; border-radius: 6px; padding: 6px; }
#progressCard { background: #1f1f25; border: 1px solid #3a3a44; border-radius: 12px; }
#progressTitle { font-size: 12pt; font-weight: 600; color: #ffffff; background: transparent; }
#progressDetail { color: #8a8a97; background: transparent; }
#progressPercent { color: #ffffff; font-size: 11pt; background: transparent; }
QProgressBar { background: #2c2c33; border: none; border-radius: 4px; }
QProgressBar::chunk { background: #5b8be0; border-radius: 4px; }
"""


def build_qss() -> str:
    """Стиль программы. Галочку для флажков рисуем сами: в тёмной теме стандартная почти не видна."""
    import os
    import tempfile

    from PySide6.QtCore import QPointF, Qt
    from PySide6.QtGui import QColor, QImage, QPainter, QPen

    path = os.path.join(tempfile.gettempdir(), "lassubbik_check.png")
    image = QImage(30, 30, QImage.Format.Format_ARGB32)
    image.fill(Qt.GlobalColor.transparent)
    painter = QPainter(image)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    painter.setPen(QPen(QColor("#ffffff"), 4, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
    painter.drawPolyline([QPointF(7, 16), QPointF(13, 22), QPointF(23, 9)])
    painter.end()
    image.save(path)
    qss = QSS.replace("CHECK_MARK", path.replace("\\", "/"))
    # стрелки выпадающего списка: обычная, при наведении, раскрытая (вверх, синяя), выключенная
    for name, colour, up in (("CHEVRON_DOWN", "#9a9aa8", False), ("CHEVRON_HOVER", "#dcdce4", False),
                             ("CHEVRON_UP", "#8fb4ff", True), ("CHEVRON_OFF", "#55555f", False)):
        file = os.path.join(tempfile.gettempdir(), f"lassubbik_{name.lower()}.png")
        image = QImage(36, 36, QImage.Format.Format_ARGB32)
        image.fill(Qt.GlobalColor.transparent)
        painter = QPainter(image)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(QPen(QColor(colour), 4.2, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
        points = [QPointF(8, 22), QPointF(18, 12), QPointF(28, 22)] if up else [QPointF(8, 13), QPointF(18, 23), QPointF(28, 13)]
        painter.drawPolyline(points)
        painter.end()
        image.save(file)
        qss = qss.replace(name, file.replace("\\", "/"))
    return qss


def style_combos(app) -> None:
    """Раскрытые списки: строки со скруглённой подсветкой и галочкой у выбранного пункта, как на макете.

    Стандартный список Qt рисует строки сам и стилям не поддаётся, поэтому каждому новому выпадающему списку
    (кроме списка шрифтов — у него свои строки с образцами) ставим свою отрисовку строк."""
    from PySide6.QtCore import QEvent, QObject, QPointF, QRectF, Qt
    from PySide6.QtGui import QColor, QPainter, QPainterPath, QPen
    from PySide6.QtWidgets import QComboBox, QFontComboBox, QListView, QStyle, QStyledItemDelegate

    class Rows(QStyledItemDelegate):
        def __init__(self, combo: QComboBox) -> None:
            super().__init__(combo)
            self.combo = combo

        def sizeHint(self, option, index):
            size = super().sizeHint(option, index)
            size.setHeight(max(30, size.height()))
            return size

        def paint(self, p: QPainter, option, index) -> None:
            p.save()
            p.setRenderHint(QPainter.RenderHint.Antialiasing)
            r = QRectF(option.rect).adjusted(0, 1, 0, -1)
            chosen = index.row() == self.combo.currentIndex()
            hover = bool(option.state & QStyle.StateFlag.State_MouseOver) or bool(option.state & QStyle.StateFlag.State_Selected)
            enabled = bool(index.flags() & Qt.ItemFlag.ItemIsEnabled)
            if chosen or hover:
                path = QPainterPath()
                path.addRoundedRect(r, 6, 6)
                p.fillPath(path, QColor("#2d3a55" if chosen else "#2a2a32"))
            if chosen:                                    # галочка у выбранного
                p.setPen(QPen(QColor("#8fb4ff"), 1.8, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
                cy = r.center().y()
                p.drawPolyline([QPointF(r.left() + 10, cy), QPointF(r.left() + 13.5, cy + 3.5), QPointF(r.left() + 20, cy - 4)])
            p.setPen(QColor("#ffffff" if chosen or hover else "#dcdce4") if enabled else QColor("#5a5a64"))
            p.setFont(option.font)
            text = index.data(Qt.ItemDataRole.DisplayRole) or ""
            icon = index.data(Qt.ItemDataRole.DecorationRole)
            left = r.left() + 30
            if icon is not None and not icon.isNull():
                icon.paint(p, int(left), int(r.center().y() - 8), 16, 16)
                left += 22
            p.drawText(QRectF(left, r.top(), r.right() - left - 8, r.height()),
                       int(Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft), text)
            p.restore()

    class Watcher(QObject):
        def eventFilter(self, obj, event, PRESS=QEvent.Type.MouseButtonPress, KEY=QEvent.Type.KeyPress,
                        POLISH=QEvent.Type.Polish):
            kind = event.type()                      # фильтр видит каждое событие программы — лишнего не считаем
            if kind != PRESS and kind != KEY and kind != POLISH:
                return False
            if kind != POLISH and isinstance(obj, QComboBox) \
                    and obj.property("_rows"):
                # список шире самой кнопки, если пункты длиннее: слева место под галочку, справа — поле
                metrics = obj.view().fontMetrics()
                widest = 0
                for i in range(obj.count()):
                    extra = 22 if not obj.itemIcon(i).isNull() else 0
                    widest = max(widest, metrics.horizontalAdvance(obj.itemText(i)) + extra)
                obj.view().setMinimumWidth(widest + 30 + 14 + 14)
            if kind == POLISH and isinstance(obj, QComboBox) and not isinstance(obj, QFontComboBox) \
                    and not obj.property("_rows"):
                obj.setProperty("_rows", True)
                view = QListView()
                view.setMouseTracking(True)
                obj.setView(view)
                obj.setItemDelegate(Rows(obj))
                popup = view.window()
                popup.setWindowFlag(Qt.WindowType.NoDropShadowWindowHint, False)
                popup.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
            return False

    app._combo_watcher = Watcher(app)          # держим ссылку, иначе фильтр удалится
    app.installEventFilter(app._combo_watcher)
