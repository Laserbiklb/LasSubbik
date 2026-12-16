"""Блок «Модели и ускорение» в окне «Настройки»: что скачано, сколько занимает, скачать или удалить.

Раньше нейросети и дополнения для видеокарты предлагались окнами в разных местах, а посмотреть, что лежит
на диске, можно было только в папках программы. Теперь всё видно в одном месте.
"""
from __future__ import annotations

import os
import threading

from PySide6.QtCore import QObject, Qt, Signal
from PySide6.QtWidgets import QGridLayout, QHBoxLayout, QLabel, QPushButton, QVBoxLayout, QWidget

from . import gpu_runtime, torch_cuda
from .models import ALIGN, ASR, LAMA, OCR, SAM2, SAM2V, VAD, VIT, VOICE, fmt_size
from .offline_mt import GEMMA, HY_BIG, HY_SMALL

# (название, модели, ключ совета)
# (название, техническое имя — серым рядом, модели, ключ для совета, раздел)
GROUPS = (("Автосубтитры", "Qwen3-ASR", (ASR, ALIGN, VAD), "asr", "Субтитры"),
          ("Чтение текста с кадра", "PP-OCR", (OCR,), "ocr", "Субтитры"),
          ("Убрать голос", "BandIt v2", (VOICE,), "voice", "Субтитры"),
          ("Умная заливка", "LaMa", (LAMA,), "lama", "Чистка кадра"),
          ("Маска по объекту", "SAM 2", (SAM2,), "sam", "Чистка кадра"),
          ("Слежение по форме", "SAM 2 видео", (SAM2V,), "samv", "Чистка кадра"),
          ("Слежение за быстрым объектом", "VitTrack", (VIT,), "vit", "Чистка кадра"),
          ("Hy-MT2 1.8B", "", (HY_SMALL,), "hy-small", "Перевод без интернета"),
          ("Hy-MT2 7B", "", (HY_BIG,), "hy-big", "Перевод без интернета"),
          ("TranslateGemma 4B", "", (GEMMA,), "gemma", "Перевод без интернета"))

GOOD, SLOW, SKIP = "good", "slow", "skip"
MARKS = {SLOW: ("●", "#d9a35b"), SKIP: ("✕", "#7c7c88")}      # подходящие — без значка: отмечаем только «но»


def advice(key: str) -> tuple[str, str]:
    """Стоит ли качать это на ЭТОТ компьютер: (оценка, одна строка почему). Оценка: GOOD, SLOW, SKIP или ""."""
    from . import hardware, offline_mt
    card = hardware.gpu_known() or {}
    nvidia = bool(card) or gpu_runtime.cuda_possible()
    vram = int(card.get("total", 0) or 0)                 # МБ; 0 — NVIDIA нет или драйвер ещё не ответил
    any_card = nvidia or any(a.get("name") for a in hardware.adapters_known())
    best = offline_mt.recommended()
    if key == "asr":
        if nvidia and vram >= 6000:
            return GOOD, ""
        if nvidia:                                        # памяти видеокарты может не хватить — тогда считает процессор
            have = f"здесь {vram / 1024:.0f} ГБ" if vram else "сколько здесь — неизвестно"
            return GOOD, f"памяти видеокарты может не хватить ({have}) — тогда считает процессор"
        return \
            (SLOW, "без видеокарты NVIDIA медленно — проще онлайн через Groq")
    if key == "samv":
        return (GOOD, "") if nvidia else \
            (SLOW, "без видеокарты NVIDIA — секунды на каждый кадр")
    if key == "lama":
        if nvidia:
            return GOOD, ""
        return (GOOD, "на встроенной видеокарте скорость как у процессора") if any_card else \
            (SLOW, "без видеокарты на длинных масках долго")
    if key in ("sam", "vit", "ocr"):
        return GOOD, ""
    if key == "voice":                                    # процессором — примерно минута на минуту звука
        return (GOOD, "") if any_card else (GOOD, "без видеокарты — около минуты на минуту звука")
    if key == "hy-small":
        return (GOOD, "") if best == "hy-small" else \
            ("", "быстрее, но переводит проще, чем 7B")
    if key == "hy-big":
        if best == "hy-big":
            return GOOD, ""
        have = f"здесь {vram / 1024:.0f} ГБ" if vram else "такой здесь нет"
        return SKIP, f"нужна видеокарта NVIDIA от 8 ГБ ({have})"
    if key == "gemma":
        return "", "если перевод Hy-MT2 не нравится"
    if key == "cuda":
        return GOOD, ""
    if key == "torch":
        return GOOD, ""
    if key == "dml":
        return (SKIP, "не нужно — для NVIDIA есть CUDA") if nvidia else \
            (GOOD, "для AMD и Intel; на встроенной выигрыша может не быть")
    return "", ""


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
            out.append(("cuda", "Умная заливка и поиск надписей|CUDA · NVIDIA", gpu_runtime.cuda_ready()))
        out.append(("dml", "Умная заливка и поиск надписей|DirectML", gpu_runtime.dml_ready()))
        if torch_cuda.ready() or torch_cuda.possible():
            out.append(("torch", "Автосубтитры и слежение по форме|NVIDIA", torch_cuda.ready()))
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
        self.device = QLabel()
        self.device.setObjectName("deviceChip")
        self.device.setWordWrap(True)
        self.total = QLabel()
        self.total.setObjectName("panelCount")
        head.addWidget(self.device, 0, 0)
        head.addWidget(self.total, 0, 1, Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignTop)
        head.setColumnStretch(0, 1)
        col.addLayout(head)
        self.grid = QGridLayout()
        self.grid.setHorizontalSpacing(10)
        self.grid.setVerticalSpacing(4)
        self.grid.setColumnStretch(1, 1)             # 0 — значок, 1 — название с пояснением, дальше размер и кнопки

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
        sizes = {spec.folder: folder_size(spec.dir) for _t, _n, specs, _k, _g in GROUPS for spec in specs if os.path.isdir(spec.dir)}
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
                item.widget().hide()             # старые строки не просвечивают, пока их не убрали
                item.widget().deleteLater()
        self._names = []
        row = 0
        section = None
        for title, tech, specs, key, group in GROUPS:
            if group != section:
                section = group
                row = self._heading(row, group)
            have = sum(self._sizes.get(s.folder, 0) for s in specs)
            ready = all(s.ready for s in specs)
            partial = not ready and any(os.path.isdir(s.dir) and os.listdir(s.dir) for s in specs)
            need = sum(size for s in specs for _n, size in s.files)
            size = fmt_size(have) if (ready or partial) and have else ("" if ready else fmt_size(need))
            self._row(row, title, size, ready,
                      ("Удалить", lambda _=False, s=specs: self.removeRequested.emit("model", s)) if ready or partial else
                      ("Скачать", lambda _=False, s=specs: self.downloadRequested.emit(list(s))),
                      dim=not ready, note=advice(key), tech=tech)
            if partial:
                self._button(row, 4, "Докачать", lambda _=False, s=specs: self.downloadRequested.emit(list(s)))
            row += 1
        extra = addons()
        if extra:
            row = self._heading(row, "Ускорение на видеокарте")
        for key, title, ready in extra:
            title, _sep, tech = title.partition("|")
            have = self._sizes.get("addon:" + key, 0)
            size = fmt_size(have) if ready and have else ("" if ready else "≈ " + fmt_size(ADDON_SIZES[key]))
            self._row(row, title, size, ready,
                      ("Удалить", lambda _=False, k=key: self.removeRequested.emit("addon", k)) if ready else
                      ("Скачать", lambda _=False, k=key: self.addonRequested.emit(k)), dim=not ready, note=advice(key), tech=tech)
            row += 1
        total = sum(self._sizes.values())
        self.total.setText(f"на диске {fmt_size(total)}" if total else "")
        self.device.setText(self._device_text())
        self._fit_rows()
        from PySide6.QtCore import QTimer
        QTimer.singleShot(0, self._fit_rows)

    def _fit_rows(self) -> None:
        """Строке с переносами даём высоту под её настоящую ширину — иначе последняя строчка пояснения обрезается."""
        for label in getattr(self, "_names", []):
            try:
                if label.width() > 50:
                    label.setMinimumHeight(0)
                    label.setMinimumHeight(label.heightForWidth(label.width()))
            except RuntimeError:
                pass

    def resizeEvent(self, event) -> None:
        super().resizeEvent(event)
        from PySide6.QtCore import QTimer
        QTimer.singleShot(0, self._fit_rows)         # ширина строк меняется чуть позже самого окна

    def _heading(self, row: int, text: str) -> int:
        """Заголовок раздела списка: тихая подпись с воздухом сверху."""
        label = QLabel(text.upper())
        label.setStyleSheet("color: #6f6f7b; font-size: 8pt; letter-spacing: 1px; background: transparent;"
                            f" padding: {12 if row else 2}px 0 2px 20px;")
        self.grid.addWidget(label, row, 0, 1, 5)
        return row + 1

    def _row(self, row: int, title: str, size: str, ready: bool, action: tuple, dim: bool,
             note: tuple[str, str] = ("", ""), tech: str = "") -> None:
        from html import escape
        kind, why = note
        mark, colour = MARKS.get(kind, ("", ""))
        # значок — в своей узкой колонке рядом с названием: перенесённые строки не уезжают под него
        sign = QLabel(mark)
        sign.setFixedWidth(12)
        sign.setAlignment(Qt.AlignmentFlag.AlignHCenter)
        sign.setStyleSheet(f"color: {colour or '#7c7c88'}; background: transparent;")
        text = f"<span style='color:{'#9a9aa6' if dim else '#ececf1'}'>{escape(title)}</span>"
        if tech:
            text += f"&nbsp;&nbsp;<span style='color:#63636e; font-size:8.5pt'>{escape(tech).replace(' ', '&nbsp;')}</span>"
        if why:                                  # пояснение есть только там, где есть «но»: у точно подходящих его нет
            text += f"<br><span style='color:{colour or '#7c7c88'}; font-size:8.5pt'>{escape(why)}</span>"
        name = QLabel(text)
        name.setTextFormat(Qt.TextFormat.RichText)
        name.setWordWrap(True)
        amount = QLabel(size)
        amount.setObjectName("panelCount")
        self._names.append(name)
        cell = QWidget()
        cell.setObjectName("plainCell")
        cell.setStyleSheet("#plainCell { background: transparent; }")
        pair = QHBoxLayout(cell)
        pair.setContentsMargins(0, 0, 0, 0)
        pair.setSpacing(8)
        pair.addWidget(sign, 0, Qt.AlignmentFlag.AlignTop)
        pair.addWidget(name, 1)
        self.grid.addWidget(cell, row, 0, 1, 2)
        self.grid.addWidget(amount, row, 2, Qt.AlignmentFlag.AlignRight)
        self._button(row, 3, *action, danger=action[0] == "Удалить")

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
