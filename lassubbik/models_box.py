"""Блок «Модели и ускорение» в панели «Монтаж»: что скачано, сколько занимает, скачать или удалить.

Раньше нейросети и дополнения для видеокарты предлагались окнами в разных местах, а посмотреть, что лежит
на диске, можно было только в папках программы. Теперь всё видно в одном месте.
"""
from __future__ import annotations

import os
import shutil
import threading

from PySide6.QtCore import QObject, Qt, Signal
from PySide6.QtWidgets import QGridLayout, QLabel, QPushButton, QVBoxLayout, QWidget

from . import gpu_runtime, torch_cuda
from .models import ALIGN, ASR, LAMA, OCR, SAM2, SAM2V, VAD, VIT, fmt_size
from .offline_mt import GEMMA, HY_BIG, HY_SMALL

# (название, модели)
GROUPS = (("Автосубтитры (Qwen3-ASR)", (ASR, ALIGN, VAD)),
          ("Умная заливка (LaMa)", (LAMA,)),
          ("Маска по объекту (SAM 2)", (SAM2,)),
          ("Слежение по форме (SAM 2 видео)", (SAM2V,)),
          ("Слежение за быстрым объектом (VitTrack)", (VIT,)),
          ("Чтение текста (PP-OCR)", (OCR,)),
          ("Перевод: Hy-MT2 1.8B", (HY_SMALL,)),
          ("Перевод: Hy-MT2 7B", (HY_BIG,)),
          ("Перевод: TranslateGemma 4B", (GEMMA,)))


def folder_size(path: str) -> int:
    total = 0
    for root, _dirs, files in os.walk(path):
        for name in files:
            try:
                total += os.path.getsize(os.path.join(root, name))
            except OSError:
                pass
    return total


def addons() -> list[tuple[str, str, bool]]:
    """Дополнения для видеокарты: (ключ, название, стоит ли)."""
    out = []
    if gpu_runtime.supported():
        if gpu_runtime.cuda_ready() or gpu_runtime.cuda_possible():
            out.append(("cuda", "Видеокарта NVIDIA: умная заливка и поиск надписей (CUDA)", gpu_runtime.cuda_ready()))
        out.append(("dml", "Видеокарта: умная заливка и поиск надписей (DirectML)", gpu_runtime.dml_ready()))
        if torch_cuda.ready() or torch_cuda.possible():
            out.append(("torch", "Видеокарта NVIDIA: автосубтитры и слежение по форме", torch_cuda.ready()))
    return out


ADDON_DIRS = {"cuda": gpu_runtime.CUDA_DIR, "dml": gpu_runtime.DML_DIR, "torch": torch_cuda.DIR}
ADDON_SIZES = {"cuda": gpu_runtime.CUDA_SIZE, "dml": gpu_runtime.SIZE, "torch": torch_cuda.SIZE}


class _Sizes(QObject):
    done = Signal(dict)


class ModelsBox(QWidget):
    downloadRequested = Signal(object)      # список моделей
    addonRequested = Signal(str)            # "cuda", "dml" или "torch"
    removeRequested = Signal(str, object)   # ("model", модели) или ("addon", ключ)

    def __init__(self) -> None:
        super().__init__()
        self.setObjectName("card")
        self.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
        col = QVBoxLayout(self)
        col.setContentsMargins(12, 10, 12, 12)
        col.setSpacing(8)
        head = QGridLayout()
        title = QLabel("Модели и ускорение")
        title.setObjectName("sectionTitle")
        self.total = QLabel()
        self.total.setObjectName("panelCount")
        head.addWidget(title, 0, 0)
        head.addWidget(self.total, 0, 1, Qt.AlignmentFlag.AlignRight)
        col.addLayout(head)
        self.device = QLabel()
        self.device.setObjectName("deviceChip")
        self.device.setWordWrap(True)
        col.addWidget(self.device)
        self.grid = QGridLayout()
        self.grid.setHorizontalSpacing(10)
        self.grid.setVerticalSpacing(4)
        self.grid.setColumnStretch(0, 1)
        col.addLayout(self.grid)
        self._sizes: dict = {}
        self._signal = _Sizes()
        self._signal.done.connect(self._sizes_ready)
        self._counting = False

    # ---------- обновление ----------
    def refresh(self) -> None:
        """Перестраивает строки сразу, а размеры папок досчитывает в стороне (их может быть тысячи файлов)."""
        self._build()
        if not self._counting:
            self._counting = True
            threading.Thread(target=self._count, daemon=True).start()

    def _count(self) -> None:
        sizes = {spec.folder: folder_size(spec.dir) for _t, specs in GROUPS for spec in specs if os.path.isdir(spec.dir)}
        sizes.update({"addon:" + key: folder_size(path) for key, path in ADDON_DIRS.items() if os.path.isdir(path)})
        self._signal.done.emit(sizes)

    def _sizes_ready(self, sizes: dict) -> None:
        self._counting = False
        self._sizes = sizes
        self._build()

    def _build(self) -> None:
        while self.grid.count():
            item = self.grid.takeAt(0)
            if item.widget():
                item.widget().deleteLater()
        row = 0
        for title, specs in GROUPS:
            have = sum(self._sizes.get(s.folder, 0) for s in specs)
            ready = all(s.ready for s in specs)
            partial = not ready and any(os.path.isdir(s.dir) and os.listdir(s.dir) for s in specs)
            need = sum(size for s in specs for _n, size in s.files)
            size = fmt_size(have) if (ready or partial) and have else ("" if ready else fmt_size(need))
            self._row(row, title, size, ready,
                      ("Удалить", lambda _=False, s=specs: self.removeRequested.emit("model", s)) if ready or partial else
                      ("Скачать", lambda _=False, s=specs: self.downloadRequested.emit(list(s))),
                      dim=not ready)
            if partial:
                self._button(row, 3, "Докачать", lambda _=False, s=specs: self.downloadRequested.emit(list(s)))
            row += 1
        extra = addons()
        if extra:
            line = QWidget()
            line.setObjectName("barSep")
            line.setAttribute(Qt.WidgetAttribute.WA_StyledBackground, True)
            line.setFixedHeight(1)
            self.grid.addWidget(line, row, 0, 1, 4)
            row += 1
        for key, title, ready in extra:
            have = self._sizes.get("addon:" + key, 0)
            size = fmt_size(have) if ready and have else ("" if ready else "≈ " + fmt_size(ADDON_SIZES[key]))
            self._row(row, title, size, ready,
                      ("Удалить", lambda _=False, k=key: self.removeRequested.emit("addon", k)) if ready else
                      ("Скачать", lambda _=False, k=key: self.addonRequested.emit(k)), dim=not ready)
            row += 1
        total = sum(self._sizes.values())
        self.total.setText(f"на диске {fmt_size(total)}" if total else "")
        self.device.setText(self._device_text())

    def _row(self, row: int, title: str, size: str, ready: bool, action: tuple, dim: bool) -> None:
        name = QLabel(title)
        name.setWordWrap(True)
        if dim:
            name.setObjectName("progressDetail")
        amount = QLabel(size)
        amount.setObjectName("panelCount")
        self.grid.addWidget(name, row, 0)
        self.grid.addWidget(amount, row, 1, Qt.AlignmentFlag.AlignRight)
        self._button(row, 2, *action, danger=action[0] == "Удалить")

    def _button(self, row: int, column: int, text: str, slot, danger: bool = False) -> None:
        btn = QPushButton(text)
        btn.setObjectName("dangerLink" if danger else "linkButton")
        btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        btn.clicked.connect(slot)
        self.grid.addWidget(btn, row, column)

    @staticmethod
    def _device_text() -> str:
        from . import hardware
        name = (hardware.gpu_known() or {}).get("name") or next(
            (a.get("name") for a in hardware.adapters_known() if a.get("name")), "")
        if gpu_runtime.cuda_ready():
            how = "видеокарта (CUDA)"
        elif gpu_runtime.dml_ready():
            how = "видеокарта (DirectML), если она быстрее процессора"
        else:
            how = "процессор"
        text = f"Нейросети считает: {how}"
        return text + (f"\nВидеокарта: {name}" if name else "")
