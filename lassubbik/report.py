"""Отчёт для разбора неполадок: журналы, настройки и сведения о компьютере одним архивом."""
from __future__ import annotations

import json
import os
import platform
import subprocess
import sys
import time
import zipfile

from . import APP_NAME
from .paths import APP_DIR, LOG_PATH, MODELS_DIR, SETTINGS_PATH, TOOLS_DIR


def _run(cmd: list[str], timeout: float = 8.0) -> str:
    try:
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        done = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout, creationflags=flags, errors="replace")
        return (done.stdout or done.stderr or "").strip()
    except Exception as exc:  # noqa: BLE001 — команды может не быть, это тоже сведение
        return f"не получилось: {exc}"


def _versions() -> dict:
    out = {}
    for name in ("PySide6", "av", "numpy", "onnxruntime", "onnx_asr"):
        try:
            module = __import__(name)
            out[name] = getattr(module, "__version__", "?")
        except Exception as exc:  # noqa: BLE001
            out[name] = f"нет ({exc})"
    return out


def _folder(path: str) -> list[str]:
    """Что лежит в папке: имена и размеры, без содержимого."""
    lines = []
    for root, _dirs, files in os.walk(path):
        for name in sorted(files):
            full = os.path.join(root, name)
            try:
                lines.append(f"{os.path.relpath(full, path)}  {os.path.getsize(full) / 2**20:.1f} МБ")
            except OSError:
                pass
    return lines


def system_info(project_summary: dict) -> str:
    from .fast_render import find_ffmpeg
    from .gpu_runtime import DML_DIR, ready
    ffmpeg = find_ffmpeg()
    lines = [
        f"{APP_NAME} — отчёт от {time.strftime('%Y-%m-%d %H:%M:%S')}",
        f"Система: {platform.platform()}",
        f"Процессор: {platform.processor() or platform.machine()}, потоков {os.cpu_count()}",
        f"Python: {sys.version.split()[0]} ({sys.executable})",
        f"Библиотеки: {json.dumps(_versions(), ensure_ascii=False)}",
        f"Папка программы: {APP_DIR}",
        "",
        "Видеокарта (nvidia-smi):",
        _run(["nvidia-smi", "--query-gpu=name,driver_version,memory.total,memory.used", "--format=csv"]),
    ]
    if sys.platform == "win32":
        lines += ["", "Видеокарты по данным Windows:",
                  _run(["powershell", "-NoProfile", "-Command",
                        "Get-CimInstance Win32_VideoController | Select-Object Name,DriverVersion,AdapterRAM | Format-List"], 15)]
    from . import hardware
    lines += ["", "Что программа определила сама:", hardware.summary()]
    lines += ["", f"FFmpeg: {ffmpeg or 'не скачан'}"]
    if ffmpeg:
        lines.append(_run([ffmpeg, "-hide_banner", "-version"]).splitlines()[0] if ffmpeg else "")
        encoders = _run([ffmpeg, "-hide_banner", "-encoders"])
        names = [w for pair in hardware.HW_ENCODERS.values() for w in pair]
        lines.append("Кодировщики видеокарт в FFmpeg: " + (", ".join(w for w in names if w in encoders) or "нет"))
        lines.append("Видеокарты, которые программа видит: " + (", ".join(f"{a['name']} ({a['vendor']})" for a in hardware.adapters()) or "нет"))
        lines.append("Кодировщик видеокарты, который выбран: " + (hardware.hw_encoder(ffmpeg, "h264") or "нет — сжимает процессор"))
    from . import gpu_runtime
    lines += ["", f"Дополнение для видеокарты: DirectML {'есть' if gpu_runtime.dml_ready() else 'нет'}, "
                  f"CUDA {'есть' if gpu_runtime.cuda_ready() else 'нет'}",
              "", "Модели:"] + (_folder(MODELS_DIR) or ["нет"])
    lines += ["", "Инструменты:"] + (_folder(TOOLS_DIR)[:40] or ["нет"])
    lines += ["", "Открытый проект:", json.dumps(project_summary, ensure_ascii=False, indent=1)]
    return "\n".join(lines)


def _without_keys(data: bytes) -> bytes:
    """Настройки без ключей сервисов (DeepL, Groq, AssemblyAI…): отчёт отправляют другим людям."""
    try:
        settings = json.loads(data.decode("utf-8"))
    except (ValueError, UnicodeDecodeError):
        return b"{}"                               # не разобрали — лучше ничего, чем файл с ключами
    if isinstance(settings, dict):
        for name in list(settings):
            if "key" in name.lower() and isinstance(settings[name], str):
                settings[name] = "(есть, скрыт)" if settings[name] else ""
    return json.dumps(settings, ensure_ascii=False, indent=1).encode("utf-8")


def build_report(report, dest: str, project_summary: dict) -> str:
    """Фоновая задача: собирает архив-отчёт. Возвращает путь к нему."""
    from .fast_render import RENDER_LOG
    from .gpu_runtime import LOG as GPU_LOG
    report(10, "Собираю сведения о компьютере…")
    info = system_info(project_summary)
    report(70, "Упаковываю журналы…")
    with zipfile.ZipFile(dest, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("сведения.txt", info)
        from .lagwatch import LAG_PATH, PREVIOUS_PATH
        for path in (RENDER_LOG, GPU_LOG, LOG_PATH, SETTINGS_PATH, LAG_PATH, PREVIOUS_PATH):
            if os.path.exists(path):
                with open(path, "rb") as f:
                    data = f.read()
                if path == SETTINGS_PATH:                 # ключи сервисов в отчёт не кладём — только отметку, что они есть
                    data = _without_keys(data)
                z.writestr(os.path.basename(path), data[-2_000_000:])      # от очень длинного журнала берём конец
    report(100, "Готово")
    return dest
