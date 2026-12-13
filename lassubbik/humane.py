"""Тексты ошибок для человека. Программа получает ошибки от FFmpeg, Python, нейросетей и сайтов — на английском и
с техническими подробностями. Пользователю показываем, что случилось и что сделать, своими словами, а исходный
текст прячем под кнопку «Show Details» / «Подробнее» (он нужен, чтобы прислать разработчику).
"""
from __future__ import annotations

import os
import re

REPORT_HINT = "Если повторится — соберите отчёт: «Файл» → «Собрать отчёт о неполадке…» и пришлите его."

# (что искать в тексте ошибки — в нижнем регистре, что сказать). Порядок важен: сверху — более точные.
_RULES: list[tuple[tuple[str, ...], str]] = [
    (("nvcuda.dll", "could not dynamically load cuda", "device type cuda needed", "cuda_error_no_device",
      "no cuda-capable device", "cuinit"),
     "На этом компьютере нет видеокарты NVIDIA или не установлен её драйвер, поэтому ускорение через NVIDIA (CUDA) "
     "здесь не работает."),
    (("cuda out of memory", "cuda_error_out_of_memory", "out of memory on device", "failed to allocate memory",
      "e_outofmemory", "887a0005", "dxgi_error_device_removed", "device removed"),
     "Видеокарте не хватило памяти или она перестала отвечать. Закройте игры и другие тяжёлые программы — "
     "или выберите видео меньшего размера."),
    (("openencodesessionex", "no capable devices found", "no nvenc capable", "nvenc", "initializeencoder",
      "cannot load libnvidia-encode", "re:\\b(?:h264|hevc|av1)_(?:amf|qsv|nvenc)\\b", "mfx session"),
     "Видеокарта отказалась сжимать видео: драйвер видеокарты устарел, она занята другой программой "
     "или не умеет такой размер и формат. Обновите драйвер видеокарты."),
    (("no space left", "errno 28", "not enough space", "disk full", "недостаточно места"),
     "На диске закончилось место. Освободите место или сохраните в другую папку."),
    (("memoryerror", "bad_alloc", "cannot allocate memory", "not enough memory", "unable to allocate"),
     "Компьютеру не хватило оперативной памяти. Закройте лишние программы и попробуйте ещё раз."),
    (("permission denied", "access is denied", "errno 13", "winerror 5", "отказано в доступе",
      "being used by another process", "winerror 32"),
     "Нет доступа к файлу: он открыт в другой программе (например, в проигрывателе) или папка защищена. "
     "Закройте файл в другой программе или выберите другую папку."),
    (("moov atom not found", "invalid data found when processing input", "end of file", "truncated",
      "corrupt", "error while decoding", "invalid nal unit"),
     "Файл видео повреждён или ещё не докачался до конца. Попробуйте скачать или сохранить его заново."),
    (("decoder not found", "unknown decoder", "unknown codec", "codec not currently supported", "unsupported codec", "not supported"),
     "Этот формат видео или звука программа не умеет читать. Перекодируйте файл в обычный MP4 (H.264)."),
    (("jsondecodeerror", "expecting value", "unterminated string", "extra data"),
     "Файл повреждён: в нём не то, что программа ожидала. Возьмите резервную копию проекта, если она есть."),
    (("re:\\b(?:http error |ошибкой )?40[13]\\b(?![0-9a-f])", "unauthorized", "forbidden", "invalid api key", "invalid_api_key", "wrong key", "authorization"),
     "Сервис не принял ключ. Проверьте ключ в настройках — он мог закончиться или быть скопирован не целиком."),
    (("re:\\b429\\b", "too many requests", "rate limit", "quota"),
     "Сервис временно не принимает запросы: исчерпан лимит. Подождите немного или проверьте лимит своего ключа."),
    (("getaddrinfo", "name or service not known", "nodename nor servname", "urlopen error", "timed out",
      "timeout", "connection reset", "connection aborted", "connection refused", "network is unreachable",
      "remote end closed", "ssl", "certificate", "нет связи", "winerror 10060", "winerror 10054"),
     "Нет связи с интернетом или сайт не отвечает. Проверьте интернет и попробуйте ещё раз."),
    (("dmlexecutionprovider", "directml", "onnxruntime", "80070057", "887a"),
     "Видеокарта не смогла запустить нейросеть. Программа посчитает процессором — это медленнее, но результат тот же."),
]

_PATH = re.compile(r"""(?:[A-Za-z]:\\|/)[^\n'"|]+?\.[A-Za-z0-9]{2,5}\b""")


def _missing_file(raw: str) -> str | None:
    low = raw.lower()
    if not any(k in low for k in ("no such file or directory", "filenotfounderror", "cannot find the file",
                                  "не удается найти", "winerror 2", "winerror 3", "error opening input")):
        return None
    found = _PATH.search(raw)
    name = re.split(r"[\\/]", found.group(0).strip())[-1] if found else ""
    where = f"«{name}»" if name else "нужный файл"
    return (f"Не найден файл {where}: его переместили, переименовали или удалили, либо диск или флешка с ним "
            "отключены. Верните файл на место или укажите, где он теперь.")


def explain(raw, fallback: str = "") -> str:
    """Что случилось — понятными словами. raw — исходный текст ошибки (или само исключение)."""
    text = str(raw or "")
    low = text.lower()
    missing = _missing_file(text)
    if missing:
        return missing
    for keys, said in _RULES:
        if any(re.search(k[3:], low) if k.startswith("re:") else k in low for k in keys):
            return said
    if _readable(text):                  # программа уже сама объяснила по-русски — так и показываем
        return text.strip()
    return fallback or "Что-то пошло не так, и программа не смогла понять, что именно."


def _readable(text: str) -> bool:
    """Текст ошибки — уже человеческий русский (свои сообщения программы), а не вывод FFmpeg или Python."""
    letters = [c for c in text if c.isalpha()]
    if not letters or len(text) > 600:
        return False
    cyr = sum(1 for c in letters if "а" <= c.lower() <= "я" or c.lower() == "ё")
    return cyr / len(letters) > 0.75 and not any(m in text for m in ("Traceback", "@ 0x", "Errno", "Error:"))


def known(raw) -> bool:
    """Ошибку удалось объяснить (или она уже понятная) — совет прислать отчёт не нужен."""
    text = str(raw or "")
    return explain(text, "\0") != "\0"


def plain(raw, fallback: str = "") -> str:
    """Короткая понятная фраза для всплывающих подсказок и строки состояния (без совета собрать отчёт)."""
    return explain(raw, fallback or "Что-то пошло не так.")


def message_box(parent, title: str, lead: str, raw, fallback: str = "", warn: bool = True):
    """Окно с ошибкой: сначала что делали (lead), потом понятное объяснение. Исходный текст — под «Подробнее»."""
    from PySide6.QtWidgets import QMessageBox
    box = QMessageBox(parent)
    box.setIcon(QMessageBox.Icon.Warning if warn else QMessageBox.Icon.Information)
    box.setWindowTitle(title)
    said = explain(raw, fallback)
    body = f"{lead}\n\n{said}" if lead else said
    if not known(raw):
        body += "\n\n" + REPORT_HINT
    box.setText(body)
    details = str(raw or "").strip()
    if details:
        box.setDetailedText(details)
    box.addButton("Понятно", QMessageBox.ButtonRole.AcceptRole)
    box.exec()
    return box
