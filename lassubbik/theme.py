"""Тёмная минималистичная тема."""

QSS = """
* { font-family: "Segoe UI", "Inter", sans-serif; font-size: 10pt; }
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
#segButton { background: transparent; border: none; border-radius: 5px; padding: 3px 9px; color: #a3a3b0; }
#segButton:hover { color: #ffffff; background: transparent; }
#segButton:checked { background: #3d62a8; color: #ffffff; font-weight: 600; }
#segButton:disabled { color: #55555f; background: transparent; }
#panelTitle { font-size: 11.5pt; font-weight: 600; color: #ffffff; }
#panelCount { color: #8a8a97; }
#card { background: #16161a; border: 1px solid #2a2a31; border-radius: 8px; }
#card QLabel { background: transparent; }
#linkButton { background: transparent; border: none; color: #9fb4dd; padding: 2px 4px; }
#linkButton:hover { color: #ffffff; background: transparent; }
#iconButton { background: transparent; border: none; border-radius: 6px; padding: 0; }
#iconButton:hover { background: #2a2a31; }
#iconButton:disabled { background: transparent; }
#topSep { background: #2a2a31; }
#statusInfo { color: #8a8a97; padding: 0 8px; }
QStatusBar::item { border: none; }
#bar { background: #1c1c21; border-top: 1px solid #2c2c33; border-bottom: 1px solid #2c2c33; }
#timecode { color: #f1f1f5; font-family: "Consolas", "Cascadia Mono", monospace; font-size: 9.5pt; padding: 0 4px; }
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
QTableWidget QLineEdit { background: #101014; color: #ffffff; border: 1px solid #4f7fd9; padding: 2px; }
QComboBox, QSpinBox, QLineEdit {
    background: #25252c; border: 1px solid #33333c; border-radius: 6px; padding: 3px 8px; min-height: 20px; color: #ececf1;
}
QSpinBox { border-color: transparent; font-family: "Consolas", "Cascadia Mono", monospace; }
QSpinBox:focus, QLineEdit:focus { border-color: #5b8be0; }
QComboBox:hover, QSpinBox:hover { border-color: #4a4a57; }
QComboBox QAbstractItemView { background: #1f1f25; selection-background-color: #2d4470; border: 1px solid #33333c; }
QCheckBox { background: transparent; spacing: 8px; }
QCheckBox::indicator { width: 15px; height: 15px; border: 1px solid #7a7a88; border-radius: 4px; background: #1f1f25; }
QCheckBox::indicator:hover { border-color: #8fb4ff; }
QCheckBox::indicator:checked { background: #5b8be0; border-color: #5b8be0; image: url(CHECK_MARK); }
QCheckBox::indicator:disabled { border-color: #3a3a44; background: #1b1b20; }
QCheckBox::indicator:checked:disabled { background: #3a4a6a; border-color: #3a4a6a; }
QCheckBox:disabled { color: #5a5a64; }
QScrollBar:vertical { background: transparent; width: 10px; border: none; }
QScrollBar::handle:vertical { background: #3a3a44; border-radius: 4px; min-height: 30px; margin: 2px; }
QToolTip { background: #1f1f25; color: #d6d6de; border: 1px solid #3a3a44; padding: 4px; }
QMenu { background: #1f1f25; border: 1px solid #3a3a44; padding: 4px; }
QMenu::item { padding: 5px 22px; border-radius: 4px; }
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
#railButton { background: transparent; border: none; border-radius: 7px; color: #a6a6b2; font-weight: 600; padding: 0; }
#railButton:hover { background: #2a2a31; color: #ffffff; }
#railButton:checked { background: #3d62a8; color: #ffffff; }
#sectionHeader { background: transparent; border: none; border-top: 1px solid #2c2c33; border-radius: 0; text-align: left; padding: 0; }
#sectionHeader:hover { background: #222228; }
#sectionCaption { font-weight: 600; color: #e8e8ee; }
#sectionSummary { color: #8a8a97; }
#toast { background: #2b3550; color: #ffffff; border: 1px solid #4f7fd9; border-radius: 9px; padding: 11px 14px; }
#textEditor { background: #101013; color: #ffffff; border: 2px solid #5b8be0; border-radius: 8px; padding: 6px; font-size: 13pt; }
#coverThumb { background: #101014; border: 1px solid #2c2c33; border-radius: 6px; color: #6f6f7a; }
#colorPopup { background: #1f1f25; border: 1px solid #3a3a44; border-radius: 8px; }
#colorPopup QLabel { background: transparent; }
#dropperButton { background: #2c2c33; border-radius: 5px; padding: 0; font-size: 12pt; }
#dropperButton:hover { background: #3a3a44; }
#addColorButton { background: #2c2c33; border: 1px solid #3a3a44; border-radius: 4px; padding: 0; font-weight: 600; }
#addColorButton:hover { background: #3a3a44; }
QDialog { background: #1b1b20; }
#dialogTitle { font-size: 11pt; font-weight: 600; color: #ffffff; }
QPlainTextEdit { background: #101014; color: #e6e6ee; border: 1px solid #33333c; border-radius: 6px; padding: 6px;
    font-family: "Consolas", "Cascadia Mono", monospace; }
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
    return QSS.replace("CHECK_MARK", path.replace("\\", "/"))
