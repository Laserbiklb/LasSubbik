"""Ускорение умной заливки на видеокарте (Windows).

Два дополнения, оба скачиваются один раз и используются только отдельным процессом lama_worker.py:
  • DirectML (.runtime/tools/ort_dml, ~25 МБ) — любая видеокарта, но на NVIDIA не всегда быстрее процессора;
  • CUDA (.runtime/tools/ort_cuda, ~1,3 ГБ) — только NVIDIA со свежим драйвером, обычно в разы быстрее.
Если есть CUDA, берётся она; не завелась — DirectML; не завёлся и он — программа молча считает на процессоре.
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import threading
import time
import urllib.request
import zipfile

import numpy as np

from .models import LAMA, _fetch_single
from .paths import APP_DIR, TOOLS_DIR

DML_DIR = os.path.join(TOOLS_DIR, "ort_dml")
MARK = os.path.join(DML_DIR, "installed.txt")
SIZE = 25_000_000
LOG = os.path.join(APP_DIR, "lassubbik-gpu.log")
NET = 512
CUDA_DIR = os.path.join(TOOLS_DIR, "ort_cuda")
CUDA_MARK = os.path.join(CUDA_DIR, "installed.txt")
CUDA_SIZE = 1_350_000_000
CUDA_DRIVER = 580              # CUDA 13 работает с драйвером NVIDIA не старше этого
# библиотеки NVIDIA, которые нужны onnxruntime-gpu для CUDA 13: пакет → старшая версия
CUDA_PARTS = {"nvidia-cuda-runtime": 13, "nvidia-cuda-nvrtc": 13, "nvidia-nvjitlink": 13, "nvidia-cublas": 13,
              "nvidia-cufft": 12, "nvidia-curand": 10, "nvidia-cudnn-cu13": 9}
last_note = ""                 # почему видеокарта не использовалась (для сообщения после рендера)


def supported() -> bool:
    return sys.platform == "win32"


def ready() -> bool:
    """Есть хоть какое-то дополнение для видеокарты."""
    return dml_ready() or cuda_ready()


_FOUND: set[str] = set()         # отметки об установке, которые уже нашлись: диск больше не спрашиваем


def _marked(path: str) -> bool:
    """Есть ли отметка об установленном дополнении. Её спрашивают при каждом обновлении окна и запуске фонового
    рендера, а установленное никуда не девается (кроме remove_cuda — там отметка забывается)."""
    if path in _FOUND:
        return True
    if os.path.exists(path):
        _FOUND.add(path)
        return True
    return False


def dml_ready() -> bool:
    return _marked(MARK)


def cuda_ready() -> bool:
    return _marked(CUDA_MARK)


def cuda_possible(wait: bool = False) -> bool:
    """Видеокарта NVIDIA с драйвером, который тянет CUDA 13."""
    from . import hardware
    return supported() and hardware.driver_major(wait) >= CUDA_DRIVER


def offer() -> str:
    """Что предложить кнопкой «Ускорить видеокартой»: "cuda", "dml" или "" — нечего."""
    from . import hardware
    if not supported():
        return ""
    if hardware.gpu_known() and not _cuda_failed and cuda_possible() and not cuda_ready():
        return "cuda"
    # DirectML работает на любой видеокарте — NVIDIA, AMD (в том числе встроенной Radeon), Intel.
    # Быстрее ли она процессора, программа потом сама замерит и будет считать там, где быстрее.
    has_card = bool(hardware.gpu_known()) or bool(hardware.adapters_known())
    return "" if ready() or not has_card else "dml"


def install(report) -> bool:
    """Фоновая задача: скачивает и распаковывает onnxruntime-directml под текущую версию Python."""
    report(0, "Ищу дополнение для видеокарты…")
    tag = f"cp{sys.version_info.major}{sys.version_info.minor}-cp{sys.version_info.major}{sys.version_info.minor}-win_amd64.whl"
    with urllib.request.urlopen("https://pypi.org/pypi/onnxruntime-directml/json", timeout=40) as resp:
        files = json.load(resp)["urls"]
    wheel = next((f for f in files if f["filename"].endswith(tag)), None)
    if wheel is None:
        raise RuntimeError("Для этой версии Python нет дополнения для видеокарты.")
    os.makedirs(TOOLS_DIR, exist_ok=True)
    archive = os.path.join(TOOLS_DIR, "ort_dml.whl")
    done = 0

    def progress(n: int, resumed: bool = False) -> None:
        nonlocal done
        done += n
        report(min(95, done * 95 // max(1, wheel["size"])), f"Дополнение для видеокарты · {done // 2**20} из {wheel['size'] // 2**20} МБ")

    _fetch_single([wheel["url"]], archive, progress, report.check)
    report(96, "Распаковка…")
    _FOUND.discard(MARK)
    shutil.rmtree(DML_DIR, ignore_errors=True)
    with zipfile.ZipFile(archive) as z:
        z.extractall(DML_DIR)
    os.remove(archive)
    with open(MARK, "w", encoding="utf-8") as f:
        f.write(wheel["filename"])
    report(100, "Готово")
    return True


def _pypi(name: str, version: str = "") -> dict:
    url = f"https://pypi.org/pypi/{name}/{version + '/' if version else ''}json"
    with urllib.request.urlopen(url, timeout=40) as resp:
        return json.load(resp)


def _version_key(v: str) -> list:
    return [int(x) if x.isdigit() else -1 for x in v.replace("rc", ".-1.").split(".")]


def _cuda_wheels() -> list[dict]:
    """Какие файлы скачать: onnxruntime-gpu под эту версию Python и CUDA 13, плюс библиотеки NVIDIA под Windows."""
    py = f"cp{sys.version_info.major}{sys.version_info.minor}"
    info = _pypi("onnxruntime-gpu")
    wheels = []
    for version in sorted(info["releases"], key=_version_key, reverse=True)[:8]:
        files = [f for f in info["releases"][version] if f["filename"].endswith(f"{py}-{py}-win_amd64.whl")]
        if not files:
            continue
        needs = " ".join(_pypi("onnxruntime-gpu", version)["info"].get("requires_dist") or [])
        if "nvidia-cuda-runtime~=13" in needs:
            wheels.append(files[0])
            break
    if not wheels:
        raise RuntimeError("Не нашлось onnxruntime-gpu с CUDA 13 для этой версии Python.")
    for name, major in CUDA_PARTS.items():
        releases = _pypi(name)["releases"]
        found = None
        for version in sorted(releases, key=_version_key, reverse=True):
            if "rc" in version or not version.startswith(f"{major}."):
                continue
            found = next((f for f in releases[version] if f["filename"].endswith("win_amd64.whl")), None)
            if found:
                break
        if found is None:
            raise RuntimeError(f"Не нашлось {name} {major}.x для Windows.")
        wheels.append(found)
    return wheels


def install_cuda(report) -> bool:
    """Фоновая задача: скачивает onnxruntime-gpu и библиотеки CUDA (около 1,3 ГБ) и распаковывает в ort_cuda."""
    from .models import _fetch
    report(0, "Ищу дополнение CUDA…")
    wheels = _cuda_wheels()
    total = sum(w["size"] for w in wheels)
    done = 0
    os.makedirs(TOOLS_DIR, exist_ok=True)
    fresh = CUDA_DIR + ".new"
    shutil.rmtree(fresh, ignore_errors=True)
    for wheel in wheels:
        archive = os.path.join(TOOLS_DIR, wheel["filename"])

        def progress(n: int, resumed: bool = False) -> None:
            nonlocal done
            done += n
            report(min(92, done * 92 // max(1, total)), f"Дополнение CUDA · {done // 2**20} из {total // 2**20} МБ")

        if not os.path.exists(archive):
            _fetch([wheel["url"]], archive, progress, report.check)
        else:
            progress(wheel["size"])
    report(93, "Распаковка…")
    for wheel in wheels:
        report.check()
        archive = os.path.join(TOOLS_DIR, wheel["filename"])
        with zipfile.ZipFile(archive) as z:
            z.extractall(fresh)
    shutil.rmtree(CUDA_DIR, ignore_errors=True)
    os.replace(fresh, CUDA_DIR)
    for wheel in wheels:
        try:
            os.remove(os.path.join(TOOLS_DIR, wheel["filename"]))
        except OSError:
            pass
    with open(CUDA_MARK, "w", encoding="utf-8") as f:
        f.write("\n".join(w["filename"] for w in wheels))
    report(100, "Готово")
    return True


def remove_cuda(reason: str) -> None:
    """CUDA не завелась: убираем 1,3 ГБ с диска, чтобы не лежали зря, и больше не предлагаем в этом сеансе."""
    global _cuda_failed
    _cuda_failed = True
    _FOUND.discard(CUDA_MARK)
    shutil.rmtree(CUDA_DIR, ignore_errors=True)
    try:
        with open(LOG, "a", encoding="utf-8") as f:
            f.write(f"CUDA removed: {reason}\n")
    except OSError:
        pass


# ---------- один помощник на всю программу ----------
# Запуск помощника — это загрузка нейросети в видеокарту, несколько секунд. Раньше каждый кусок рендера запускал
# своего, и короткий кусок с заливкой тратил на это больше времени, чем на саму заливку. Теперь помощник один
# и живёт, пока открыта программа; рендер, фоновый рендер и предпросмотр по очереди пользуются им.
_shared: "GpuLama | None" = None
_shared_failed = False
_cuda_failed = False
_shared_lock = threading.RLock()     # очередь к помощнику: запросы идут строго по одному
_make_lock = threading.RLock()       # запуск и остановка помощника — отдельно, чтобы не ждать чужую заливку


class _Shared:
    """Обёртка над общим помощником: запросы от разных частей программы идут к нему строго по одному."""

    def __init__(self, helper: "GpuLama") -> None:
        self.helper = helper
        self.provider = helper.provider
        self.kind = helper.kind
        self.last_seconds: float | None = None

    def run_batch(self, items: list) -> list[np.ndarray]:
        with _shared_lock:
            return self._run(items)

    def try_run_batch(self, items: list) -> list[np.ndarray] | None:
        """Как run_batch, но если видеокарта сейчас занята другим — сразу None (можно посчитать процессором)."""
        if not _shared_lock.acquire(blocking=False):
            return None
        try:
            return self._run(items)
        finally:
            _shared_lock.release()

    def _run(self, items: list) -> list[np.ndarray]:
        started = time.perf_counter()
        result = self.helper.run_batch(items)
        self.last_seconds = time.perf_counter() - started
        return result

    def run(self, rgb: np.ndarray, hole: np.ndarray) -> np.ndarray:
        return self.run_batch([(rgb, hole)])[0]

    def close(self) -> None:                      # общий помощник по просьбе одного пользователя не закрывается
        pass


def shared() -> "_Shared | None":
    """Общий помощник на видеокарте. None — видеокарта для заливки недоступна (тогда считает процессор)."""
    global _shared, _shared_failed, last_note
    helper = _shared
    if helper is not None and helper.proc.poll() is None:
        return _Shared(helper)
    with _make_lock:
        if _shared is not None and _shared.proc.poll() is None:
            return _Shared(_shared)
        if _shared_failed or not ready():
            return None
        global _cuda_failed
        if cuda_ready() and not _cuda_failed:
            try:
                _shared = GpuLama("cuda")
                last_note = ""
                return _Shared(_shared)
            except Exception as exc:  # noqa: BLE001 — CUDA не завелась: пробуем DirectML
                _cuda_failed, last_note = True, f"CUDA: {exc}"
        if not dml_ready():
            _shared, _shared_failed = None, True
            return None
        try:
            _shared = GpuLama("dml")
            last_note = ""
            return _Shared(_shared)
        except Exception as exc:  # noqa: BLE001 — нет видеокарты или драйвер не справился
            _shared, _shared_failed, last_note = None, True, str(exc)
            return None


def drop_shared(reason: str = "") -> None:
    """Помощник сломался или его надо перезапустить (например, только что поставили дополнение)."""
    global _shared, _shared_failed, last_note
    with _make_lock, _shared_lock:
        if _shared is not None:
            _shared.close()
        _shared = None
        _shared_failed = bool(reason)
        if reason:
            last_note = reason


NO_MODEL = "no-model"          # дополнение стоит, а проверить его нечем — проверка пройдёт при первой умной заливке


def install_and_check(report) -> str:
    """Фоновая задача кнопки «Ускорить видеокартой»: скачивает дополнение и сразу проверяет его делом.

    На NVIDIA со свежим драйвером ставится CUDA (в разы быстрее), иначе DirectML.
    Возвращает "" — видеокарта считает умную заливку, иначе текст причины, почему не вышло."""
    global _cuda_failed
    want_cuda = cuda_possible(wait=True) and not cuda_ready()
    if want_cuda or not ready():
        def part(p: int, text: str = "") -> None:
            report(p * 85 // 100, text)
        part.check = report.check                  # загрузка проверяет, не нажали ли «Отмена»
        if want_cuda:
            install_cuda(part)
            _cuda_failed = False
        else:
            install(part)
    if not LAMA.ready:                             # проверять нечем: нейросеть умной заливки ещё не скачана
        report(100, "Готово")
        return NO_MODEL
    report(88, "Проверяю видеокарту: первый запуск готовит нейросеть, это до минуты…")
    drop_shared()                                  # прежний отказ (до установки дополнения) больше не в счёт
    helper = shared()
    if cuda_ready() and (helper is None or helper.kind != "cuda"):
        reason = last_note or "CUDA не запустилась"
        remove_cuda(reason)
        if helper is None and not dml_ready():
            return reason
        if helper is not None:
            report(100, "Готово")
            return f"CUDA не завелась, считает DirectML ({reason[:200]})"
    if helper is None:
        return last_note or "видеокарта не запустилась"
    report(100, "Готово")
    if "Dml" not in helper.provider and "CUDA" not in helper.provider:
        drop_shared(f"дополнение запустилось, но считает не видеокарта ({helper.provider})")
        return last_note
    return ""


class GpuLama:
    """Запущенный процесс-помощник. Создание бросает исключение, если видеокарта не завелась."""

    def __init__(self, kind: str = "dml", extra_args: tuple = ()) -> None:
        self.kind = kind
        env = dict(os.environ)
        python_path = {"dml": DML_DIR, "cuda": CUDA_DIR}.get(kind)          # "none" — обычный onnxruntime (для проверок)
        if kind == "cuda":
            extra_args = ("--cuda", *extra_args)
        if python_path:
            env["PYTHONPATH"] = python_path + os.pathsep + env.get("PYTHONPATH", "")
        worker = os.path.join(os.path.dirname(os.path.abspath(__file__)), "lama_worker.py")
        self.log = open(LOG, "ab")
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        self.proc = subprocess.Popen([sys.executable, worker, LAMA.path(), *extra_args], stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=self.log, env=env, creationflags=flags)
        line = self.proc.stdout.readline().decode("utf-8", "replace").strip()
        if not line.startswith("READY"):
            self.close()
            raise RuntimeError(line or "процесс не запустился")
        self.provider = line.split(" ", 1)[1] if " " in line else ""

    def run(self, rgb: np.ndarray, hole: np.ndarray) -> np.ndarray:
        return self.run_batch([(rgb, hole)])[0]

    def try_run_batch(self, items: list) -> list[np.ndarray]:
        return self.run_batch(items)

    def run_batch(self, items: list) -> list[np.ndarray]:
        """Несколько картинок одним запуском сети. Запрос: байт с числом картинок, затем картинки и маски."""
        body = b"".join(np.ascontiguousarray(rgb, dtype=np.uint8).tobytes() + np.ascontiguousarray(hole, dtype=np.uint8).tobytes()
                        for rgb, hole in items)
        self.proc.stdin.write(bytes([len(items)]) + body)
        self.proc.stdin.flush()
        one = NET * NET * 3
        need = 1 + one * len(items)
        data = self.proc.stdout.read(need)
        if len(data) < need or data[0] != 1:
            raise RuntimeError("видеокарта не вернула результат")
        return [np.frombuffer(data, dtype=np.uint8, count=one, offset=1 + one * i).reshape(NET, NET, 3).copy() for i in range(len(items))]

    def __del__(self) -> None:
        self.close()

    def close(self) -> None:
        try:
            if self.proc.stdin:
                self.proc.stdin.close()
            self.proc.wait(timeout=5)
        except Exception:  # noqa: BLE001
            self.proc.kill()
        try:
            self.log.close()
        except Exception:  # noqa: BLE001
            pass
