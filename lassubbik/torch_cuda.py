"""Автосубтитры на видеокарте NVIDIA: дополнение torch с CUDA (Windows).

Программа ставится с torch для процессора — он лёгкий и работает везде. Для NVIDIA с драйвером, который тянет CUDA 13,
можно один раз скачать torch с CUDA (около 2 ГБ) в .runtime/tools/torch_cuda. Им пользуется только отдельный процесс
asr_worker.py: в нём эта папка стоит первой в пути поиска, поэтому `import torch` берёт версию с CUDA.
Не завелось — автосубтитры, как раньше, считаются процессором.
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import zipfile

from .paths import APP_DIR, TOOLS_DIR

DIR = os.path.join(TOOLS_DIR, "torch_cuda")
MARK = os.path.join(DIR, "installed.txt")
SIZE = 2_150_000_000
LOG = os.path.join(APP_DIR, "lassubbik-gpu.log")
VARIANTS = ("cu132", "cu130")     # обе — CUDA 13, нужен драйвер NVIDIA 580 и новее
_failed = False                   # в этом сеансе уже не завелось — больше не пробуем


def ready() -> bool:
    return os.path.exists(MARK) and not _failed


def possible() -> bool:
    """Есть видеокарта NVIDIA со свежим драйвером (ответ драйвера не ждём — для окна программы)."""
    from . import gpu_runtime
    return gpu_runtime.cuda_possible() and not _failed


def _torch_version() -> str:
    from importlib.metadata import version
    return version("torch").split("+")[0]


def _urls() -> list[str]:
    v = _torch_version()
    return [f"https://download-r2.pytorch.org/whl/{cu}/torch-{v}%2B{cu}-cp312-cp312-win_amd64.whl" for cu in VARIANTS]


def _skip(name: str) -> bool:
    """Заголовки и .lib нужны только для сборки расширений — не распаковываем, это сотни мегабайт."""
    return name.startswith("torch/include/") or name.endswith(".lib")


def install(report) -> bool:
    """Фоновая задача: скачивает torch с CUDA и распаковывает в torch_cuda."""
    from .models import _fetch, _probe
    report(0, "Ищу torch с CUDA…")
    url, size = "", 0
    for candidate in _urls():
        hosts, size = _probe([candidate], report.check)
        if hosts:
            url = candidate
            break
    if not url:
        raise RuntimeError(f"Не нашёл torch {_torch_version()} с CUDA 13 для этой версии программы.")
    free = shutil.disk_usage(TOOLS_DIR if os.path.isdir(TOOLS_DIR) else APP_DIR).free
    if free < size * 3:
        raise RuntimeError(f"Мало места на диске: нужно около {size * 3 // 2**30} ГБ свободных.")
    os.makedirs(TOOLS_DIR, exist_ok=True)
    archive = os.path.join(TOOLS_DIR, url.rsplit("/", 1)[1].replace("%2B", "+"))
    done = 0

    def progress(n: int, resumed: bool = False) -> None:
        nonlocal done
        done += n
        report(min(90, done * 90 // max(1, size)), f"torch с CUDA · {done // 2**20} из {size // 2**20} МБ")

    if not os.path.exists(archive):
        _fetch([url], archive, progress, report.check)
    report(91, "Распаковка…")
    fresh = DIR + ".new"
    shutil.rmtree(fresh, ignore_errors=True)
    with zipfile.ZipFile(archive) as z:
        names = [n for n in z.namelist() if not _skip(n)]
        for i, name in enumerate(names):
            if i % 200 == 0:
                report.check()
                report(91 + i * 8 // max(1, len(names)), "Распаковка…")
            z.extract(name, fresh)
    shutil.rmtree(DIR, ignore_errors=True)
    os.replace(fresh, DIR)
    try:
        os.remove(archive)
    except OSError:
        pass
    with open(MARK, "w", encoding="utf-8") as f:
        f.write(os.path.basename(archive))
    report(100, "Готово")
    return True


def install_safe(report) -> str:
    """install(), но ошибка не прерывает автосубтитры: возвращает её текст ("" — всё хорошо)."""
    from .tasks import Cancelled
    try:
        install(report)
        return ""
    except Cancelled:
        raise
    except Exception as exc:  # noqa: BLE001
        _log(f"torch CUDA install failed: {exc}")
        return str(exc) or exc.__class__.__name__


def remove(reason: str) -> None:
    """Не завелось: убираем с диска, чтобы не лежало зря, и в этом сеансе больше не пробуем."""
    global _failed
    _failed = True
    shutil.rmtree(DIR, ignore_errors=True)
    _log(f"torch CUDA removed: {reason}")


def _log(text: str) -> None:
    try:
        with open(LOG, "a", encoding="utf-8") as f:
            f.write(text + "\n")
    except OSError:
        pass


def transcribe(report, clips) -> list[dict]:
    """Автосубтитры в отдельном процессе с torch для CUDA; его прогресс идёт в report."""
    return _run(report, ["-m", "lassubbik.asr_worker"], [list(c) for c in clips])


def run(report, module: str, func: str, args: list):
    """Любая задача на torch с CUDA в отдельном процессе (torch_worker.py)."""
    return _run(report, ["-m", "lassubbik.torch_worker", module, func], args)


def _run(report, argv: list, payload):
    from .tasks import Cancelled
    env = dict(os.environ)
    env["PYTHONPATH"] = os.pathsep.join([DIR, APP_DIR, env.get("PYTHONPATH", "")])
    env["PYTHONIOENCODING"] = "utf-8"
    with open(LOG, "ab") as log:
        proc = subprocess.Popen([sys.executable, *argv], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                stderr=log, env=env, cwd=APP_DIR, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        try:
            proc.stdin.write(json.dumps(payload).encode("utf-8"))
            proc.stdin.close()
            error = "помощник закрылся без ответа"
            for raw in proc.stdout:
                line = raw.decode("utf-8", "replace").rstrip("\r\n")
                try:
                    report.check()
                except Cancelled:
                    proc.kill()
                    raise
                if line.startswith("P "):
                    parts = line.split(" ", 2)
                    report(int(parts[1]), (parts[2] if len(parts) > 2 else "") + " · видеокарта")
                elif line.startswith("R "):
                    proc.wait(30)
                    return json.loads(line[2:])
                elif line.startswith("E "):
                    error = line[2:]
            proc.wait(30)
            raise RuntimeError(error)
        finally:
            if proc.poll() is None:
                proc.kill()
