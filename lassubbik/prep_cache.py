"""Подготовка к рендеру, посчитанная заранее.

Перед запуском FFmpeg рендер рисует картинки субтитров, «дырки» масок размытия, заплатку умной заливки и сводит
звук. На 4K это десятки секунд. Каждая часть зависит только от своих данных проекта, поэтому результат кладётся
в папку cache/prep/<часть>/<отпечаток> и берётся готовым, если эти данные не менялись. Фоновый рендер
готовит эти части заранее, пока вы работаете.
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import threading
import time

from .paths import APP_DIR

ROOT = os.path.join(APP_DIR, "cache", "prep")
KEEP = 4                       # столько последних вариантов каждой части храним
SUB_ONLY = ("style", "watermark", "subs_mode", "ass", "markers")    # поля проекта, которые касаются только надписей
_locks: dict[str, threading.Lock] = {}
_locks_guard = threading.Lock()


def _lock(name: str) -> threading.Lock:
    with _locks_guard:
        return _locks.setdefault(name, threading.Lock())


def fingerprint(obj) -> str:
    text = json.dumps(obj, sort_keys=True, ensure_ascii=False, default=str)
    return hashlib.sha1(text.encode("utf-8")).hexdigest()[:24]


def stamp(path: str) -> list:
    try:
        st = os.stat(path)
        return [path, st.st_size, int(st.st_mtime)]
    except OSError:
        return [path, 0, 0]


def part_of(data: dict, kinds: tuple[str, ...], with_files: bool = False) -> dict:
    """Только то в проекте, от чего зависит часть: дорожки нужных видов и общие поля, кроме чисто «надписных»."""
    out = {k: v for k, v in data.items() if k != "tracks" and k not in SUB_ONLY}
    # скрытые дорожки тоже: на них могут лежать трекеры, за которыми едут маски; высота и замок — только для таймлайна
    tracks = [{k: v for k, v in t.items() if k not in ("height", "locked", "name")}
              for t in data.get("tracks", []) if t.get("kind") in kinds]
    out["tracks"] = tracks
    if with_files:
        out["files"] = sorted({tuple(stamp(c["path"])) for t in tracks for c in t.get("clips", []) if c.get("path")})
    return out


VERSION = "2"                  # меняется, когда меняется формат подготовленных файлов: старое удаляется целиком
_checked = False


def check_version() -> None:
    """Подготовка прежних версий (несжатые PNG по 17 МБ) — удаляем один раз."""
    global _checked
    if _checked:
        return
    _checked = True
    mark = os.path.join(ROOT, "version.txt")
    try:
        with open(mark, encoding="utf-8") as f:
            if f.read().strip() == VERSION:
                return
    except OSError:
        pass
    shutil.rmtree(ROOT, ignore_errors=True)
    os.makedirs(ROOT, exist_ok=True)
    with open(mark, "w", encoding="utf-8") as f:
        f.write(VERSION)


def get_or_build(kind: str, key_obj, build):
    """build(папка) → результат (то, что умеет JSON). Возвращает (результат, взят ли готовым)."""
    check_version()
    name = fingerprint(key_obj)
    folder = os.path.join(ROOT, kind, name)
    done = os.path.join(folder, "done.json")
    with _lock(kind + name):
        try:
            with open(done, encoding="utf-8") as f:
                result = json.load(f)["result"]
            os.utime(done)
            return result, True
        except (OSError, ValueError, KeyError):
            pass
        shutil.rmtree(folder, ignore_errors=True)
        os.makedirs(folder, exist_ok=True)
        try:
            result = build(folder)
        except BaseException:
            shutil.rmtree(folder, ignore_errors=True)
            raise
        with open(done + ".tmp", "w", encoding="utf-8") as f:
            json.dump({"result": result, "made": time.time()}, f, ensure_ascii=False)
        os.replace(done + ".tmp", done)
    _trim(kind, keep=name)
    return json.loads(json.dumps(result)), False


def _trim(kind: str, keep: str) -> None:
    base = os.path.join(ROOT, kind)
    try:
        names = os.listdir(base)
    except OSError:
        return
    entries = []
    for name in names:
        done = os.path.join(base, name, "done.json")
        try:
            entries.append((os.path.getmtime(done), name))
        except OSError:
            # недоделанная папка: убираем, только если она старая (не та, что строится прямо сейчас)
            try:
                if time.time() - os.path.getmtime(os.path.join(base, name)) > 3600:
                    shutil.rmtree(os.path.join(base, name), ignore_errors=True)
            except OSError:
                pass
    for _t, name in sorted(entries, reverse=True)[KEEP:]:
        if name != keep and not _lock(kind + name).locked():
            shutil.rmtree(os.path.join(base, name), ignore_errors=True)
