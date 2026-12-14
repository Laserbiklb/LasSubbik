"""Окно «Обложка через ChatGPT»: кадр и промт — в буфер, ChatGPT рисует, готовая картинка — обратно обложкой."""
from __future__ import annotations

import os

from PySide6.QtCore import Qt, QUrl
from PySide6.QtGui import QDesktopServices, QGuiApplication, QImage, QPixmap
from PySide6.QtWidgets import QDialog, QHBoxLayout, QLabel, QPushButton, QVBoxLayout

CHATGPT_URL = "https://chatgpt.com/"

# Можно поменять в настройках («Промты для ChatGPT»).
DEFAULT_COVER_PROMPT = (
    "Нарисуй обложку (превью) для видео по прикреплённому кадру.\n"
    "- Сохрани персонажей и стиль рисовки с кадра.\n"
    "- Яркая и цепляющая: крупный главный персонаж, выразительная эмоция, насыщенные цвета, чёткие контуры.\n"
    "- Без текста, надписей и логотипов.\n"
)


def aspect_text(w: int, h: int) -> str:
    """«16:9» — как у видео; необычные размеры — просто ширина×высота."""
    from math import gcd
    g = gcd(w, h) or 1
    a, b = w // g, h // g
    return f"{a}:{b}" if a <= 32 and b <= 32 else f"{w}×{h}"


def cover_prompt(custom: str, w: int, h: int) -> str:
    text = (custom or DEFAULT_COVER_PROMPT).rstrip()
    return f"{text}\n- Соотношение сторон как у кадра: {aspect_text(w, h)} ({w}×{h}).\n"


class CoverGptDialog(QDialog):
    def __init__(self, parent, frame_path: str, prompt: str, save_dir: str, on_cover) -> None:
        super().__init__(parent)
        self.setWindowTitle("Обложка через ChatGPT")
        self.setMinimumWidth(520)
        self.frame = QImage(frame_path)
        self.prompt, self.save_dir, self.on_cover = prompt, save_dir, on_cover

        root = QVBoxLayout(self)
        root.setContentsMargins(16, 14, 16, 14)
        root.setSpacing(10)
        thumb = QLabel()
        thumb.setAlignment(Qt.AlignmentFlag.AlignCenter)
        if not self.frame.isNull():
            thumb.setPixmap(QPixmap.fromImage(self.frame).scaled(
                480, 200, Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation))
        root.addWidget(thumb)

        def step(text: str, button: str, slot, primary: bool = False) -> QPushButton:
            row = QHBoxLayout()
            label = QLabel(text)
            label.setWordWrap(True)
            row.addWidget(label, 1)
            btn = QPushButton(button)
            btn.setAutoDefault(False)
            if primary:
                btn.setObjectName("primaryButton")
            btn.clicked.connect(slot)
            row.addWidget(btn)
            root.addLayout(row)
            return btn

        step("1. Кадр уже скопирован. Откройте ChatGPT и вставьте его в чат (Ctrl+V).", "Открыть ChatGPT",
             self._open, True)
        step("2. Скопируйте промт и вставьте его в тот же чат, отправьте.", "Скопировать промт", self._copy_prompt)
        step("3. Когда ChatGPT нарисует: правый клик по картинке → «Копировать изображение», потом сюда.",
             "Вставить как обложку", self._paste)
        again = QPushButton("Скопировать кадр ещё раз")
        again.setAutoDefault(False)
        again.clicked.connect(self._copy_frame)
        self.status = QLabel()
        self.status.setObjectName("progressDetail")
        self.status.setWordWrap(True)
        root.addWidget(self.status)
        row = QHBoxLayout()
        row.addWidget(again)
        row.addStretch(1)
        close = QPushButton("Закрыть")
        close.setAutoDefault(False)
        close.clicked.connect(self.reject)
        row.addWidget(close)
        root.addLayout(row)
        self._copy_frame()

    def _copy_frame(self) -> None:
        if self.frame.isNull():
            self.status.setText("Кадр не получился — попробуйте ещё раз из раздела «Обложка».")
            return
        QGuiApplication.clipboard().setImage(self.frame)
        self.status.setText("Кадр в буфере обмена — вставьте его в чат ChatGPT.")

    def _open(self) -> None:
        self._copy_frame()
        QDesktopServices.openUrl(QUrl(CHATGPT_URL))

    def _copy_prompt(self) -> None:
        QGuiApplication.clipboard().setText(self.prompt)
        self.status.setText("Промт в буфере обмена — вставьте его в чат и отправьте. Кадр, если ещё не вставлен, "
                            "можно снова скопировать кнопкой внизу.")

    def _paste(self) -> None:
        image = QGuiApplication.clipboard().image()
        if image.isNull():
            self.status.setText("В буфере нет картинки. В ChatGPT нажмите правой кнопкой по нарисованной картинке → "
                                "«Копировать изображение» и нажмите кнопку ещё раз. Или сохраните картинку и выберите "
                                "её кнопкой «Картинка с компьютера…».")
            return
        os.makedirs(self.save_dir, exist_ok=True)
        n = 1
        while os.path.exists(os.path.join(self.save_dir, f"cover_gpt_{n}.png")):
            n += 1
        path = os.path.join(self.save_dir, f"cover_gpt_{n}.png")
        if not image.save(path, "PNG"):
            self.status.setText("Не получилось сохранить картинку. Попробуйте ещё раз.")
            return
        self.on_cover(path)
        self.accept()
