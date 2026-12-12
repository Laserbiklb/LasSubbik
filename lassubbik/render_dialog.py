"""Окно настроек рендера."""
from __future__ import annotations

import os

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QDialog, QFileDialog, QGridLayout, QHBoxLayout, QLabel, QLineEdit, QPushButton, QVBoxLayout,
)

from .project import Project, fmt_time
from .render import CODECS, FORMATS, FPS_CHOICES, HEIGHTS, QUALITY, RenderSettings, gpu_available, output_size
from .settings import Settings


def estimate_bytes(project: Project, height: int, fps: float, codec: str, crf: int, quick: bool, k: float = 1.0) -> int:
    """Примерный размер готового файла. Точно заранее не узнать — зависит от картинки; поправка k
    берётся из прошлых рендеров на этом компьютере (насколько настоящий размер отличался от прикидки)."""
    w, h = output_size(project, height)
    fps = fps or project.fps or 30.0
    seconds = project.duration / 1000.0
    bpp = 0.085 * 2 ** ((23 - crf) / 6.0)            # бит на пиксель кадра: каждые 6 единиц качества — вдвое
    if "265" in codec:
        bpp *= 0.6
    if quick:
        bpp *= 1.33
    video = w * h * fps * bpp * seconds / 8
    audio = 192_000 / 8 * seconds if project.audio_clips else 0
    return int(video * max(0.1, min(10.0, k)) + audio)


def size_text(size: int) -> str:
    mb = size / 2**20
    if mb >= 1024:
        return f"{mb / 1024:.1f} ГБ".replace(".", ",")
    return f"{max(1, round(mb / 5) * 5) if mb >= 20 else max(1, round(mb))} МБ"


def section(text: str) -> QLabel:
    label = QLabel(text)
    label.setObjectName("sectionTitle")
    return label


class RenderDialog(QDialog):
    def __init__(self, parent, project: Project, settings: Settings) -> None:
        super().__init__(parent)
        self.setWindowTitle("Рендер")
        self.setMinimumWidth(520)
        self.project, self.settings = project, settings
        saved = settings.render
        self.result_settings: RenderSettings | None = None

        root = QVBoxLayout(self)
        root.setContentsMargins(16, 14, 16, 14)
        root.setSpacing(10)
        root.addWidget(section("Видео"))
        grid = QGridLayout()
        grid.setHorizontalSpacing(12)
        grid.setVerticalSpacing(8)

        def combo(row: int, label: str, items, key: str) -> QComboBox:
            box = QComboBox()
            box.addItems(list(items))
            if saved.get(key) in items:
                box.setCurrentText(saved[key])
            grid.addWidget(QLabel(label), row, 0)
            grid.addWidget(box, row, 1)
            return box

        self.height_box = combo(0, "Разрешение", HEIGHTS, "height")
        self.fps_box = combo(1, "Кадров в секунду", FPS_CHOICES, "fps")
        self.format_box = combo(2, "Формат", FORMATS, "format")
        self.codec_box = combo(3, "Кодек", CODECS, "codec")
        self.quality_box = combo(4, "Качество", QUALITY, "quality")
        if "quality" not in saved:
            self.quality_box.setCurrentText("Обычное")
        grid.setColumnStretch(1, 1)
        root.addLayout(grid)

        self.subs_box = QCheckBox("Вшить субтитры в картинку (хардсабы)")
        self.subs_box.setChecked(saved.get("burn_subs", True))
        root.addWidget(self.subs_box)
        self.ass_exact = QCheckBox("Субтитры ASS — точно как в окне просмотра (медленнее)")
        self.ass_exact.setToolTip("Обычно субтитры .ass вшивает сам FFmpeg — это быстро, и выглядят они так же.\n"
                                  "С этой галочкой их рисует та же библиотека, что и окно просмотра, кадр за кадром:\n"
                                  "совпадение полное, но с анимацией рендер дольше.")
        self.ass_exact.setChecked(saved.get("ass_exact", False))
        self.ass_exact.setVisible(project.subs_mode == "ass")
        root.addWidget(self.ass_exact)
        self.gpu_box = QCheckBox("Кодировать видеокартой (обычно быстрее)")
        self.gpu_box.setVisible(gpu_available())
        self.gpu_box.setChecked(saved.get("use_gpu", True))
        self.gpu_box.setToolTip("NVIDIA, AMD или Intel — программа сама знает, какая видеокарта стоит. Если на этом "
                                "компьютере процессор окажется быстрее или видеокарта не подойдёт, программа сама "
                                "переключится на процессор.")
        root.addWidget(self.gpu_box)
        self.quick_box = QCheckBox("Быстрее, но файл больше")
        self.quick_box.setChecked(saved.get("quick", False))
        self.quick_box.setToolTip("Кодировщик работает в более быстром режиме: рендер быстрее, но сжимает он хуже, "
                                  "поэтому файл выходит больше (процессором — примерно на треть).")
        root.addWidget(self.quick_box)

        root.addSpacing(4)
        root.addWidget(section("Куда сохранить"))
        folder, name = os.path.split(os.path.splitext(self._default_path())[0])
        files = QGridLayout()
        files.setHorizontalSpacing(12)
        files.setVerticalSpacing(8)
        self.name = QLineEdit(name)
        self.name.setPlaceholderText("Название видео")
        self.name.textChanged.connect(self._update_info)
        self.folder = QLineEdit(folder)
        browse = QPushButton("Обзор…")
        browse.setAutoDefault(False)
        browse.clicked.connect(self._browse)
        files.addWidget(QLabel("Название файла"), 0, 0)
        files.addWidget(self.name, 0, 1, 1, 2)
        files.addWidget(QLabel("Папка"), 1, 0)
        files.addWidget(self.folder, 1, 1)
        files.addWidget(browse, 1, 2)
        files.setColumnStretch(1, 1)
        root.addLayout(files)

        self.info = QLabel()
        self.info.setObjectName("progressDetail")
        root.addWidget(self.info)

        row = QHBoxLayout()
        row.addStretch(1)
        cancel = QPushButton("Отмена")
        cancel.setAutoDefault(False)
        cancel.clicked.connect(self.reject)
        start = QPushButton("Начать рендер")
        start.setObjectName("primaryButton")
        start.setDefault(True)
        start.clicked.connect(self._start)
        row.addWidget(cancel)
        row.addWidget(start)
        root.addLayout(row)

        for box in (self.height_box, self.fps_box, self.format_box, self.codec_box, self.quality_box):
            box.currentTextChanged.connect(self._update_info)
        self.quick_box.toggled.connect(self._update_info)
        self._update_info()
        self.name.setFocus()
        self.name.selectAll()

    def _default_path(self) -> str:
        ext = FORMATS[self.format_box.currentText()]
        if self.settings.render.get("folder") and os.path.isdir(self.settings.render["folder"]):
            folder = self.settings.render["folder"]
        elif self.project.path:
            folder = os.path.dirname(self.project.path)
        elif self.project.video_clips:
            folder = os.path.dirname(self.project.video_clips[0].path)
        else:
            folder = os.path.expanduser("~")
        if self.project.path:
            name = os.path.splitext(os.path.basename(self.project.path))[0]
        elif self.project.video_clips:
            name = os.path.splitext(self.project.video_clips[0].name)[0] + "_ru"
        else:
            name = "видео"
        return os.path.join(folder, name + ext)

    def _clean_name(self) -> str:
        """Название без символов, которые Windows не допускает в именах файлов, и без расширения в конце."""
        name = "".join(ch for ch in self.name.text() if ch not in '\\/:*?"<>|' and ord(ch) >= 32).strip().rstrip(".")
        for ext in FORMATS.values():
            if name.lower().endswith(ext):
                name = name[: -len(ext)].rstrip(". ")
        return " ".join(name.split())

    def output_path(self) -> str:
        return os.path.join(self.folder.text().strip(), self._clean_name() + FORMATS[self.format_box.currentText()])

    def _browse(self) -> None:
        folder = QFileDialog.getExistingDirectory(self, "Папка для готового видео", self.folder.text())
        if folder:
            self.folder.setText(os.path.normpath(folder))

    def _update_info(self, *_args) -> None:
        w, h = output_size(self.project, HEIGHTS[self.height_box.currentText()])
        fps = FPS_CHOICES[self.fps_box.currentText()] or self.project.fps
        name = self._clean_name()
        file_name = (name + FORMATS[self.format_box.currentText()]) if name else "введите название"
        size = self._estimate()
        self.info.setTextFormat(Qt.TextFormat.RichText)
        self.info.setToolTip("Размер — прикидка: он зависит от самой картинки. После первых рендеров программа "
                             "подстраивает её под ваши ролики.")
        self.info.setText(f"Файл: {file_name} · <span style='color:#ececf1'>примерно {size_text(size)}</span><br>"
                          f"{w}×{h}, {fps:g} кадр/с, длина {fmt_time(self.project.duration, tenths=False)}")

    def _estimate(self) -> int:
        return estimate_bytes(self.project, HEIGHTS[self.height_box.currentText()], FPS_CHOICES[self.fps_box.currentText()],
                              self.codec_box.currentText(), QUALITY[self.quality_box.currentText()],
                              self.quick_box.isChecked(), float(self.settings.render.get("size_k", 1.0) or 1.0))

    def _start(self) -> None:
        if not self._clean_name():
            self.name.setFocus()
            return
        if not os.path.isdir(self.folder.text().strip()):
            self.info.setText("Такой папки нет. Выберите папку кнопкой «Обзор».")
            return
        path = self.output_path()
        self.settings.render = {
            "height": self.height_box.currentText(), "fps": self.fps_box.currentText(),
            "format": self.format_box.currentText(), "codec": self.codec_box.currentText(),
            "quality": self.quality_box.currentText(), "burn_subs": self.subs_box.isChecked(),
            "use_gpu": self.gpu_box.isChecked(), "quick": self.quick_box.isChecked(), "folder": os.path.dirname(path),
            "ass_exact": self.ass_exact.isChecked(),
            "size_k": float(self.settings.render.get("size_k", 1.0) or 1.0),
            "size_guess": self._estimate() / max(0.1, float(self.settings.render.get("size_k", 1.0) or 1.0)),
        }
        self.settings.save()
        self.result_settings = RenderSettings(
            path=path, height=HEIGHTS[self.height_box.currentText()], fps=FPS_CHOICES[self.fps_box.currentText()],
            codec=self.codec_box.currentText(), crf=QUALITY[self.quality_box.currentText()],
            burn_subs=self.subs_box.isChecked(), use_gpu=self.gpu_box.isVisible() and self.gpu_box.isChecked(),
            quick=self.quick_box.isChecked(), ass_exact=self.ass_exact.isChecked(),
        )
        self.accept()
