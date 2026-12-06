"""Что умеет этот компьютер: какая видеокарта, работает ли на ней сжатие видео, сколько кусков рендерить сразу.

Ничего не задаётся заранее под конкретную модель. Программа спрашивает у системы, что стоит, один раз проверяет
делом, работает ли кодировщик видеокарты, а число одновременных кусков подбирает по собственным замерам скорости:
пробует соседние значения и оставляет то, при котором кадров в секунду выходит больше.
"""
from __future__ import annotations

import json
import os
import sys
import subprocess
import threading
import time

from .paths import APP_DIR

STORE = os.path.join(APP_DIR, "cache", "hardware.json")
NEED = 3                       # столько замеров нужно, чтобы верить скорости при данном числе одновременных кусков
_lock = threading.Lock()
_gpu: dict | None = None
_gpu_at = 0.0
_refreshing = False
_probes: dict[str, bool] = {}


def _run(cmd: list[str], timeout: float) -> tuple[int, str]:
    try:
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        done = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout, creationflags=flags, errors="replace")
        return done.returncode, (done.stdout or "") + (done.stderr or "")
    except Exception as exc:  # noqa: BLE001 — программы может не быть: это тоже ответ
        return -1, str(exc)


def gpu(fresh: bool = False) -> dict:
    """Видеокарта NVIDIA по данным её драйвера: {"name", "driver", "total", "free"} (память в МБ) или {} — такой нет.

    Свободная память меняется, поэтому ответ живёт 20 секунд."""
    global _gpu, _gpu_at, _refreshing
    with _lock:
        if _gpu is not None and not fresh:
            if time.time() - _gpu_at >= 20 and not _refreshing:      # устарело: обновляем в стороне, окно программы не ждёт
                _refreshing = True
                threading.Thread(target=_refresh, daemon=True).start()
            return _gpu
    return _ask_driver()


def gpu_known() -> dict:
    """То же, что gpu(), но никогда не ждёт драйвер: для окна программы. Пока ответа нет — пусто, а спрос уходит в сторону."""
    global _refreshing
    with _lock:
        if _gpu is not None:
            known = _gpu
        else:
            known = None
        start = (_gpu is None or time.time() - _gpu_at >= 20) and not _refreshing
        if start:
            _refreshing = True
    if start:
        threading.Thread(target=_refresh, daemon=True).start()
    return known or {}


def _refresh() -> None:
    global _refreshing
    try:
        _ask_driver()
    finally:
        _refreshing = False


def _ask_driver() -> dict:
    global _gpu, _gpu_at
    code, out = _run(["nvidia-smi", "--query-gpu=name,driver_version,memory.total,memory.free", "--format=csv,noheader,nounits"], 6)
    info: dict = {}
    if code == 0 and out.strip():
        best = None
        for line in out.strip().splitlines():                # несколько карт — берём ту, где больше памяти
            parts = [p.strip() for p in line.split(",")]
            if len(parts) >= 4:
                try:
                    card = {"name": parts[0], "driver": parts[1], "total": int(float(parts[2])), "free": int(float(parts[3]))}
                except ValueError:
                    continue
                if best is None or card["total"] > best["total"]:
                    best = card
        info = best or {}
    with _lock:
        _gpu, _gpu_at = info, time.time()
    return info


# ---------- все видеокарты по данным Windows (не только NVIDIA) ----------
_VIRTUAL = ("parsec", "basic display", "basic render", "virtual", "remote", "citrix", "vmware", "hyper-v",
            "dameware", "spacedesk", "displaylink", "idd", "meta virtual", "oculus")
_adapters: list | None = None


def vendor_of(name: str) -> str:
    n = name.lower()
    if "nvidia" in n or "geforce" in n or "quadro" in n or "rtx" in n:
        return "nvidia"
    if "amd" in n or "radeon" in n or n.startswith("ati "):
        return "amd"
    if "intel" in n or "arc " in n or "iris" in n or "uhd graphics" in n:
        return "intel"
    return ""


def adapters() -> list[dict]:
    """Настоящие видеокарты компьютера: [{"name", "vendor"}]. Виртуальные экраны (Parsec и т. п.) отбрасываются.
    Ответ Windows запоминается на день — его ждать пару секунд."""
    global _adapters
    if _adapters is not None:
        return _adapters
    if sys.platform != "win32":
        _adapters = []
        return _adapters
    data = _load()
    cached = data.get("adapters")
    if cached and time.time() - data.get("adapters_at", 0) < 86400:
        _adapters = cached
        return _adapters
    code, out = _run(["powershell", "-NoProfile", "-Command",
                      "Get-CimInstance Win32_VideoController | ForEach-Object { $_.Name }"], 15)
    found = []
    if code == 0:
        for line in out.splitlines():
            name = line.strip()
            if name and not any(v in name.lower() for v in _VIRTUAL) and vendor_of(name):
                found.append({"name": name, "vendor": vendor_of(name)})
    _adapters = found
    with _lock:
        data = _load()
        data["adapters"], data["adapters_at"] = found, time.time()
        _save(data)
    return _adapters


def adapters_known() -> list[dict]:
    """То же, что adapters(), но не ждёт Windows: для окна программы (пока не узнали — пусто, узнаём в стороне)."""
    if _adapters is not None:
        return _adapters
    cached = _load().get("adapters")
    threading.Thread(target=adapters, daemon=True).start()
    return cached or []


# кодировщики видеокарт: у каждого производителя свой
HW_ENCODERS = {"nvidia": ("h264_nvenc", "hevc_nvenc"), "amd": ("h264_amf", "hevc_amf"), "intel": ("h264_qsv", "hevc_qsv")}
HW_SUFFIXES = ("_nvenc", "_amf", "_qsv")


def hw_encoder(ffmpeg: str | None, family: str) -> str | None:
    """Кодировщик видеокарты, который на этом компьютере правда работает (family: "h264" или "hevc").

    Пробуются только кодировщики тех производителей, чьи видеокарты стоят в компьютере: NVIDIA — если отвечает
    её драйвер, AMD и Intel — по списку видеокарт Windows. Каждый проверяется делом (один раз, результат запоминается).
    Нет FFmpeg — проверить нечем: None."""
    if not ffmpeg:
        return None
    index = 0 if family == "h264" else 1
    vendors = (["nvidia"] if gpu() else []) + [a["vendor"] for a in adapters() if a["vendor"] != "nvidia"]
    for vendor in dict.fromkeys(vendors):
        name = HW_ENCODERS[vendor][index]
        if encoder_works(ffmpeg, name):
            return name
    return None


def device_name(encoder: str = "") -> str:
    """Как назвать видеокарту в замерах: для NVIDIA — по её драйверу, для остальных — по списку Windows."""
    if encoder.endswith("_nvenc") or (not encoder and gpu()):
        return gpu().get("name", "видеокарта NVIDIA")
    vendor = {"_amf": "amd", "_qsv": "intel"}.get(next((x for x in HW_SUFFIXES if encoder.endswith(x)), ""), "")
    cards = [a for a in adapters() if a["vendor"] != "nvidia"]
    return next((a["name"] for a in cards if a["vendor"] == vendor or not vendor), "видеокарта")


def _load() -> dict:
    try:
        with open(STORE, encoding="utf-8") as f:
            data = json.load(f)
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def _save(data: dict) -> None:
    try:
        os.makedirs(os.path.dirname(STORE), exist_ok=True)
        tmp = STORE + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(data, f, ensure_ascii=False, indent=1)
        os.replace(tmp, STORE)
    except OSError:
        pass


def encoder_works(ffmpeg: str, encoder: str) -> bool:
    """Проверка делом: сжимается ли крошечное тестовое видео этим кодировщиком видеокарты.

    Наличие кодировщика в FFmpeg ещё не значит, что он заработает: нужна подходящая карта и свежий драйвер.
    Результат запоминается для этой карты и драйвера, чтобы не проверять при каждом запуске."""
    card = gpu() if encoder.endswith("_nvenc") else {"name": device_name(encoder)}
    tag = f"{encoder}|{card.get('name', 'нет NVIDIA')}|{card.get('driver', '')}|{os.path.getmtime(ffmpeg) if os.path.exists(ffmpeg) else 0:.0f}"
    with _lock:
        if tag in _probes:
            return _probes[tag]
        data = _load()
    known = data.get("encoders", {}).get(tag)
    if known is None or (known is False and time.time() - data.get("encoders_at", {}).get(tag, 0) > 86400):   # отказ перепроверяем раз в сутки
        code, out = _run([ffmpeg, "-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i", "color=c=black:s=320x240:r=30:d=0.3",
                          "-c:v", encoder, "-f", "null", "-"], 20)
        known = code == 0
        with _lock:
            data = _load()
            data.setdefault("encoders", {})[tag] = known
            data.setdefault("encoders_at", {})[tag] = time.time()
            data.setdefault("encoder_notes", {})[tag] = "" if known else out.strip()[-400:]
            _save(data)
    with _lock:
        _probes[tag] = bool(known)
    return bool(known)


# ---------- сколько кусков рендерить одновременно ----------
def tuning_key(use_gpu: bool, height: int, codec: str) -> str:
    device = device_name() if use_gpu else f"процессор, потоков {os.cpu_count() or 0}"
    size = 2160 if height > 1440 else 1440 if height > 1080 else 1080 if height > 720 else 720
    return f"{device} | {size}p | {codec}"


def limit(use_gpu: bool, width: int, height: int) -> int:
    """Верхняя граница: больше этого запускать нет смысла или опасно (не хватит памяти видеокарты или ядер)."""
    cores = os.cpu_count() or 2
    if not use_gpu:
        return max(1, min(4, cores // 3))
    free = gpu().get("free")
    if free is None:
        return 2
    per = 300 + 900 * (width * height) / (3840 * 2160)       # примерно столько МБ памяти видеокарты берёт один кусок
    return max(1, min(4, int((free - 800) / per), max(1, cores // 2)))


def pick(key: str, cap: int, default: int) -> int:
    """Сколько кусков запускать сейчас. Сначала набирает замеры для стартового значения, потом пробует соседние,
    потом держится того, при котором скорость выше."""
    with _lock:
        stats = _load().get("tuning", {}).get(key, {})
    levels = {int(n): v for n, v in stats.items() if int(n) <= cap}
    start = max(1, min(default, cap))
    if not levels:
        return start
    unsure = [n for n, (_fps, count) in levels.items() if count < NEED]
    if unsure:
        return min(unsure)
    best = max(levels, key=lambda n: levels[n][0])
    for near in (best + 1, best - 1):                         # соседей пробуем один раз
        if 1 <= near <= cap and near not in levels:
            return near
    return best


def report(key: str, workers: int, frames: int, seconds: float) -> None:
    """Замер: кусок из frames кадров отрендерился за seconds секунд, когда одновременно шло workers кусков."""
    if seconds <= 0.05 or frames <= 0 or workers < 1:
        return
    speed = workers * frames / seconds                        # общая скорость при такой загрузке, кадров в секунду
    with _lock:
        data = _load()
        level = data.setdefault("tuning", {}).setdefault(key, {}).setdefault(str(workers), [0.0, 0])
        count = min(int(level[1]), 11)                        # скользящее среднее: железо и ролики меняются
        level[0] = round((level[0] * count + speed) / (count + 1), 1)
        level[1] = count + 1
        _save(data)


# ---------- скорость нейросети умной заливки на каждом устройстве ----------
# Замер — секунды на одну картинку 512×512. По ним программа сама решает, где считать: на видеокарте,
# на процессоре или на обоих сразу (когда одно устройство занято, а другое не намного медленнее).
_smart: dict | None = None
_smart_dirty = 0
_smart_seen: dict[str, int] = {}


def _smart_stats() -> dict:
    global _smart
    if _smart is None:
        with _lock:
            _smart = dict(_load().get("smart_speed", {}))
    return _smart


def smart_speed(device: str) -> float | None:
    """Секунд на картинку на этом устройстве или None — замеров пока мало."""
    entry = _smart_stats().get(device)
    return float(entry[0]) if entry and entry[1] >= 2 else None


def note_smart(device: str, seconds_per_item: float) -> None:
    """Замер одного запуска нейросети. Первые два запуска в сеансе не считаем: там сеть только прогревается."""
    global _smart_dirty
    seen = _smart_seen.get(device, 0)
    _smart_seen[device] = seen + 1
    if seen < 2 or seconds_per_item <= 0:
        return
    stats = _smart_stats()
    old = stats.get(device)
    count = min(int(old[1]), 19) if old else 0
    value = seconds_per_item if not old else (old[0] * count + seconds_per_item) / (count + 1)
    stats[device] = [round(value, 4), count + 1]
    _smart_dirty += 1
    if _smart_dirty >= 10 or count < 3:
        flush_smart()


def flush_smart() -> None:
    global _smart_dirty
    if _smart is None or not _smart_dirty:
        return
    with _lock:
        data = _load()
        data["smart_speed"] = dict(_smart)
        _save(data)
        _smart_dirty = 0


def driver_major(wait: bool = False) -> int:
    """Старший номер версии драйвера NVIDIA (0 — неизвестно). wait=False — не ждать ответа драйвера (для окна)."""
    try:
        return int(str((gpu() if wait else gpu_known()).get("driver", "0")).split(".")[0])
    except ValueError:
        return 0


# ---------- каким способом рендерить ----------
MODE_NAMES = {"A": "всё на видеокарте", "B": "видеокарта + процессор", "C": "процессор"}


MODES_VERSION = 2               # меняется, когда исправлен сам способ рендера: прежние отказы и замеры больше не в счёт


def mode_key(use_gpu: bool, height: int, codec: str, content: str) -> str:
    card = gpu()
    return (f"{tuning_key(use_gpu, height, codec)} | драйвер {card.get('driver', '—')} | {content or 'только видео'}"
            f" | v{MODES_VERSION}")


def order_modes(key: str, modes: list[str], explore: bool) -> list[str]:
    """В каком порядке пробовать способы рендера на этом компьютере для такого содержимого.

    Способ, который здесь дважды не запустился и ни разу не сработал, больше не пробуется (кроме процессора — он есть всегда).
    Измеренные способы идут от быстрого к медленному. Неизмеренный способ на видеокарте пробуется первым, чтобы узнать
    его скорость, — но только на коротких кусках (explore): целый ролик ради замера медленным способом не рендерим."""
    with _lock:
        data = _load()
    stats = data.get("modes", {}).get(key, {})
    failed_at = data.get("mode_failed_at", {})

    def dead(mode: str) -> bool:
        _fps, count, fails = stats.get(mode, [0, 0, 0])
        # не запустился дважды и ни разу не работал; через сутки даём ещё одну попытку — вдруг мешало что-то временное
        return fails >= 2 and count == 0 and time.time() - failed_at.get(f"{key} | {mode}", 0) < 86400
    alive = [m for m in modes if m == "C" or not dead(m)]
    measured = [m for m in alive if stats.get(m, [0, 0, 0])[1] >= NEED]
    fresh = [m for m in alive if m not in measured]
    ranked = sorted(measured, key=lambda m: -stats[m][0])
    if not ranked:
        return alive                                          # ничего не знаем — обычный порядок: от самого быстрого по замыслу
    first = [m for m in fresh if m != "C"] if explore else []
    rest = [m for m in fresh if m not in first]
    return first + ranked + rest


def note_mode(key: str, mode: str, fps: float, error: str = "") -> None:
    """Итог одной попытки: способ отработал с такой скоростью (кадров в секунду) или не запустился."""
    with _lock:
        data = _load()
        entry = data.setdefault("modes", {}).setdefault(key, {}).setdefault(mode, [0.0, 0, 0])
        if error:
            entry[2] = int(entry[2]) + 1
            data.setdefault("mode_errors", {})[f"{key} | {mode}"] = error[-300:]
            data.setdefault("mode_failed_at", {})[f"{key} | {mode}"] = time.time()
        else:
            count = min(int(entry[1]), 11)
            entry[0] = round((entry[0] * count + fps) / (count + 1), 1)
            entry[1] = count + 1
            entry[2] = 0
        _save(data)


def summary() -> str:
    """Для отчёта и журнала: что найдено и что намерено."""
    data = _load()
    card = gpu()
    lines = [f"Видеокарта NVIDIA: {card['name']}, драйвер {card['driver']}, память {card['total']} МБ, свободно {card['free']} МБ"
             if card else "Видеокарта NVIDIA: не найдена (nvidia-smi не ответил)"]
    others = [a["name"] for a in adapters_known() if a["vendor"] != "nvidia"]
    if others:
        lines.append("Другие видеокарты: " + ", ".join(others))
    for tag, ok in data.get("encoders", {}).items():
        note = data.get("encoder_notes", {}).get(tag, "")
        lines.append(f"Кодировщик {tag.split('|')[0]} на «{tag.split('|')[1]}»: {'работает' if ok else 'НЕ работает — ' + note}")
    for key, levels in data.get("tuning", {}).items():
        shown = ", ".join(f"{n} сразу — {fps:.0f} кадр/с ({count} зам.)" for n, (fps, count) in sorted(levels.items(), key=lambda kv: int(kv[0])))
        best = max(levels.items(), key=lambda kv: kv[1][0])[0] if levels else "?"
        lines.append(f"Сколько кусков сразу [{key}]: {shown} → выбрано {best}")
    for key, modes in data.get("modes", {}).items():
        parts = []
        for mode, (fps, count, fails) in sorted(modes.items()):
            if count:
                parts.append(f"{MODE_NAMES.get(mode, mode)} — {fps:.0f} кадр/с ({count} зам.)")
            else:
                parts.append(f"{MODE_NAMES.get(mode, mode)} — не запускается ({fails} поп.): {data.get('mode_errors', {}).get(f'{key} | {mode}', '')[:160]}")
        lines.append(f"Способ рендера [{key}]: " + "; ".join(parts))
    for device, (value, count) in sorted(data.get("smart_speed", {}).items()):
        lines.append(f"Умная заливка на «{device}»: {value:.2f} с на картинку ({count} зам.)")
    return "\n".join(lines)


def _esc(text: str) -> str:
    return str(text).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def summary_html() -> str:
    """То же, что summary(), но для окна: по разделам, человеческими словами, без сырых ошибок FFmpeg."""
    from . import gpu_runtime, torch_cuda
    data = _load()
    card = gpu()
    out = []

    def section(title: str, rows: list[str]) -> None:
        if rows:
            out.append(f"<h3 style='margin:14px 0 4px 0; color:#ffffff'>{_esc(title)}</h3>")
            out.append("<table cellspacing='0' cellpadding='3' width='100%'>" + "".join(rows) + "</table>")

    def row(name: str, value: str, note: str = "") -> str:
        extra = f"<br><span style='color:#8a8a97'>{note}</span>" if note else ""
        return (f"<tr><td style='color:#a3a3b0; padding-right:14px' valign='top' width='38%'>{name}</td>"
                f"<td style='color:#ececf1'>{value}{extra}</td></tr>")

    def ok(flag: bool, yes: str = "работает", no: str = "не работает") -> str:
        return f"<span style='color:#8fe0b0'>✓ {yes}</span>" if flag else f"<span style='color:#ff8b8f'>✗ {no}</span>"

    rows = []
    if card:
        rows.append(row("NVIDIA", _esc(card["name"]),
                        f"драйвер {_esc(card['driver'])} · память "
                        + f"{int(card['total']) / 1024:.1f} ГБ, свободно {int(card['free']) / 1024:.1f} ГБ".replace(".", ",")))
    for a in adapters_known():
        if a["vendor"] != "nvidia":
            rows.append(row("Ещё", _esc(a["name"])))
    if not rows:
        rows.append(row("Видеокарта", "не найдена — всё считает процессор"))
    section("Видеокарта", rows)

    rows = []
    for tag, works in data.get("encoders", {}).items():
        name, _sep, where = tag.partition("|")
        rows.append(row(_esc(name.strip()), ok(works), "" if works else "рендер идёт процессором"))
    section("Сжатие видео видеокартой", rows)

    rows = []
    chosen: dict[str, tuple] = {}
    for key, modes in data.get("modes", {}).items():
        parts = [p.strip() for p in key.split("|")]
        if len(parts) < 5:
            continue
        what = f"{parts[1]} · {parts[2].split(' (')[0]} · {parts[4]}"
        timed = [(fps, mode) for mode, (fps, count, _fails) in modes.items() if count]
        broken = [MODE_NAMES.get(mode, mode) for mode, (_fps, count, fails) in modes.items() if not count and fails]
        if not timed:
            continue
        fps, mode = max(timed)
        if what in chosen and chosen[what][0] >= fps:
            continue
        chosen[what] = (fps, mode, broken)
    for what, (fps, mode, broken) in sorted(chosen.items()):
        note = ("не запускается здесь: " + ", ".join(broken)) if broken else ""
        rows.append(row(_esc(what), f"{_esc(MODE_NAMES.get(mode, mode))} — <b>{fps:.0f} кадр/с</b>", note))
    for key, levels in data.get("tuning", {}).items():
        parts = [p.strip() for p in key.split("|")]
        if not levels or len(parts) < 3:
            continue
        best, (fps, _count) = max(levels.items(), key=lambda kv: kv[1][0])
        where = "видеокарта" if "процессор" not in parts[0] else "процессор"
        rows.append(row(f"Кусков сразу · {parts[1]}", f"{best} одновременно ({where}, {fps:.0f} кадр/с)"))
    section("Рендер — что выбрано по замерам", rows or [row("Замеров пока нет", "появятся сами после первых рендеров")])

    rows = []
    names = {"cpu": "процессор"}
    smart = data.get("smart_speed", {})
    if smart:
        best = min(smart.items(), key=lambda kv: kv[1][0])
        rows.append(row("Умная заливка", "; ".join(f"{_esc(names.get(d, d))} — {v:.2f} с на кадр".replace(".", ",")
                                                     for d, (v, _c) in sorted(smart.items())),
                        f"считает: {_esc(names.get(best[0], best[0]))}"))
    ocr_speed = data.get("ocr_speed", {})
    if ocr_speed:
        label = {"cpu": "процессор", "cuda": "видеокарта (CUDA)", "dml": "видеокарта (DirectML)"}
        rows.append(row("Поиск вшитых надписей", "; ".join(
            (f"{label.get(d, d)} — {v:.1f}× быстрее реального времени".replace(".", ",") if v > 0 else f"{label.get(d, d)} — не завелась")
            for d, (v, _c) in sorted(ocr_speed.items()))))
    if gpu_runtime.supported():
        rows.append(row("Дополнение CUDA", ok(gpu_runtime.cuda_ready(), "скачано", "не скачано")))
        rows.append(row("Дополнение DirectML", ok(gpu_runtime.dml_ready(), "скачано", "не скачано")))
        rows.append(row("Автосубтитры на видеокарте", ok(torch_cuda.ready(), "скачано", "не скачано")))
    section("Нейросети", rows)
    return ("<div style='font-size:10pt'><p style='color:#a3a3b0'>Программа сама определяет видеокарту, проверяет, что на ней "
            "работает, и по замерам выбирает самый быстрый способ.</p>" + "".join(out) + "</div>")
