"""«Убрать голос»: делит звук клипа на голос (речь) и фон (музыка и звуки) — чтобы поставить свою озвучку.

Считает нейросеть BandIt v2 (Netflix и Georgia Tech, обучена на звуке фильмов на 30+ языках; лицензия CC BY-SA 4.0)
в отдельном процессе voice_worker.py: на видеокарте, если для неё скачано дополнение, иначе на процессоре.
"""
from __future__ import annotations

import json
import os
import subprocess
import sys

from .paths import APP_DIR


def output_paths(path: str, src_in: int, duration: int, src_duration: int) -> tuple[str, str]:
    """Куда сохранить голос и фон: рядом с видео; если туда писать нельзя — в папку программы."""
    stem = os.path.splitext(os.path.basename(path))[0]
    if src_in > 0 or duration < src_duration - 50:          # не весь файл — в имени отрезок исходника
        a, b = src_in // 1000, (src_in + duration) // 1000
        stem += f" {a // 60:02d}-{a % 60:02d}_{b // 60:02d}-{b % 60:02d}"
    folders = [os.path.dirname(os.path.abspath(path)), os.path.join(APP_DIR, "separated")]
    for folder in folders:
        try:
            os.makedirs(folder, exist_ok=True)
            probe = os.path.join(folder, ".lassubbik-write-test")
            with open(probe, "w", encoding="utf-8"):
                pass
            os.remove(probe)
        except OSError:
            continue
        voice, bg = (os.path.join(folder, f"{stem}_{tail}.flac") for tail in ("голос", "фон"))
        n = 2
        while os.path.exists(voice) or os.path.exists(bg):  # прошлое разделение не затираем
            voice, bg = (os.path.join(folder, f"{stem}_{tail} {n}.flac") for tail in ("голос", "фон"))
            n += 1
        return voice, bg
    raise RuntimeError("Не нашлось папки, куда можно сохранить голос и фон.")


def _kinds() -> list[str]:
    """Чем считать, по порядку: видеокарта (если скачано дополнение), потом процессор."""
    from . import gpu_runtime
    kinds = []
    if gpu_runtime.cuda_ready():
        kinds.append("cuda")
    if gpu_runtime.dml_ready():
        kinds.append("dml")
    return kinds + ["cpu"]


def _run(report, job: dict, kind: str) -> dict:
    from . import gpu_runtime
    from .tasks import Cancelled
    env = dict(os.environ)
    extra = {"dml": gpu_runtime.DML_DIR, "cuda": gpu_runtime.CUDA_DIR}.get(kind)
    env["PYTHONPATH"] = os.pathsep.join(p for p in (extra, APP_DIR, env.get("PYTHONPATH", "")) if p)
    env["PYTHONIOENCODING"] = "utf-8"
    where = {"cuda": "видеокарта", "dml": "видеокарта"}.get(kind, "процессор")
    with open(gpu_runtime.LOG, "ab") as log:
        proc = subprocess.Popen([sys.executable, "-m", "lassubbik.voice_worker"], stdin=subprocess.PIPE,
                                stdout=subprocess.PIPE, stderr=log, env=env, cwd=APP_DIR,
                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        try:
            proc.stdin.write(json.dumps({**job, "kind": kind}).encode("utf-8"))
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
                    report(int(parts[1]), (parts[2] if len(parts) > 2 else "") + f" · {where}")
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


def separate(report, job: dict) -> dict:
    """Фоновая задача. job: model, pcm, start, count (в отсчётах 44,1 кГц), voice_out, bg_out.
    Возвращает job с полями provider, seconds и note (почему не видеокарта, если она не завелась)."""
    from . import gpu_runtime
    from .tasks import Cancelled
    note = ""
    for kind in _kinds():
        try:
            result = _run(report, job, kind)
            return {**job, **result, "note": note}
        except Cancelled:
            for p in (job["voice_out"], job["bg_out"]):
                for tail in ("", ".part.flac"):
                    try:
                        os.remove(p + tail)
                    except OSError:
                        pass
            raise
        except Exception as exc:  # noqa: BLE001 — видеокарта не справилась: пробуем следующим способом
            if kind == "cpu":
                raise
            note = str(exc)
            try:
                import time
                with open(gpu_runtime.LOG, "a", encoding="utf-8") as log:
                    log.write(f"{time.strftime('%Y-%m-%d %H:%M:%S')} voice separation on {kind} failed, "
                              f"next way used: {note}\n")
            except OSError:
                pass
            report(0, "Видеокарта не справилась — считаю процессором")
    raise RuntimeError("Не удалось отделить голос.")
