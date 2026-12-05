"""Обновления через GitHub.

Новая версия — это метка (тег) vНОМЕР в открытом репозитории: программа раз в несколько часов спрашивает GitHub
о метках и, если есть номер новее своего, предлагает обновиться. Скачивается архив кода на этой метке
(в нём папка lassubbik, pyproject.toml и запускалка), а что нового — из файла release_notes.md на той же метке. Обновление заменяет только файлы программы: настройки, модели,
кэш, дополнения для видеокарты и проекты остаются как были. Новые библиотеки (если они понадобились)
программа докачает сама при следующем запуске.
"""
from __future__ import annotations

import json
import os
import shutil
import sys
import time
import urllib.error
import urllib.request
import zipfile

from . import __version__
from .paths import APP_DIR

REPO = "Laserbiklb/LasSubbik"
TAGS = f"https://api.github.com/repos/{REPO}/tags?per_page=100"
NOTES = "https://raw.githubusercontent.com/" + REPO + "/{tag}/release_notes.md"
ARCHIVE = "https://codeload.github.com/" + REPO + "/zip/refs/tags/{tag}"
UPDATE_DIR = os.path.join(APP_DIR, "cache", "update")
CHECK_EVERY = 6 * 3600                    # спрашиваем GitHub не чаще раза в 6 часов
KEEP = {"__pycache__", "host"}            # эти папки внутри lassubbik обновление не трогает


def version_key(v: str) -> tuple:
    out = []
    for part in v.strip().lstrip("vV").replace("-", ".").split("."):
        out.append(int(part) if part.isdigit() else 0)
    return tuple(out)


def _get(url: str, accept: str = "application/vnd.github+json") -> bytes:
    req = urllib.request.Request(url, headers={"Accept": accept, "User-Agent": "LasSubbik"})
    with urllib.request.urlopen(req, timeout=15) as resp:
        return resp.read()


def latest(force: bool = False, last_check: float = 0.0) -> dict | None:
    """Новая версия на GitHub: {"version", "notes", "url", "size", "page"} или None (новее нет / не время / нет сети)."""
    if not force and time.time() - last_check < CHECK_EVERY:
        return None
    try:
        tags = json.loads(_get(TAGS))
    except urllib.error.HTTPError as exc:
        if exc.code == 404:
            return None
        raise
    names = [t.get("name", "") for t in tags if str(t.get("name", "")).lower().startswith("v")]
    names = [n for n in names if version_key(n) > version_key(__version__)]
    if not names:
        return None
    tag = max(names, key=version_key)
    try:
        notes = _get(NOTES.format(tag=tag), "text/plain").decode("utf-8", "replace")
    except Exception:  # noqa: BLE001 — файла «что нового» может не быть
        notes = ""
    return {"version": tag.lstrip("vV"), "notes": notes.strip(), "url": ARCHIVE.format(tag=tag),
            "size": 1_500_000, "page": f"https://github.com/{REPO}/tree/{tag}"}


def install(report, release: dict) -> str:
    """Фоновая задача: скачивает выпуск и ставит его поверх. Возвращает номер установленной версии.

    Порядок безопасный: сначала архив целиком скачивается и проверяется, потом старые файлы откладываются
    в резервную копию, и только потом кладутся новые. Если что-то пошло не так — старые файлы возвращаются."""
    from .models import _fetch_single
    os.makedirs(UPDATE_DIR, exist_ok=True)
    archive = os.path.join(UPDATE_DIR, f"update-{release['version']}.zip")
    total = max(1, release.get("size", 0))
    got = [0]

    def progress(n: int, resumed: bool = False) -> None:
        got[0] += n
        report(min(80, got[0] * 80 // total), f"Скачиваю версию {release['version']} · {got[0] // 1024} КБ")

    for leftover in (archive, archive + ".part"):     # прошлая недокачанная попытка — начинаем заново
        _remove(leftover)
    _fetch_single([release["url"]], archive, progress, report.check)
    report(82, "Проверяю архив…")
    with zipfile.ZipFile(archive) as z:
        if z.testzip() is not None:
            raise RuntimeError("архив обновления повреждён — попробуйте ещё раз")
        names = z.namelist()
        # у архива GitHub всё лежит в одной папке вида «LasSubbik-1.0.1/»
        main = next((n for n in names if n.endswith("lassubbik/__main__.py") and n.count("/") <= 2), None)
        if main is None:
            raise RuntimeError("в архиве обновления нет программы")
        prefix = main[: -len("lassubbik/__main__.py")]
        fresh = os.path.join(UPDATE_DIR, "fresh")
        shutil.rmtree(fresh, ignore_errors=True)
        z.extractall(fresh)
    src = os.path.join(fresh, prefix.rstrip("/")) if prefix else fresh
    report(88, "Ставлю новую версию…")
    backup = os.path.join(UPDATE_DIR, "backup")
    shutil.rmtree(backup, ignore_errors=True)
    os.makedirs(backup)
    app_pkg = os.path.join(APP_DIR, "lassubbik")
    moved: list[tuple[str, str]] = []
    try:
        # 1) старые файлы программы — в резервную копию
        for name in os.listdir(app_pkg):
            if name in KEEP:
                continue
            os.replace(os.path.join(app_pkg, name), os.path.join(backup, name))
            moved.append((os.path.join(backup, name), os.path.join(app_pkg, name)))
        # 2) новые — на их место
        for name in os.listdir(os.path.join(src, "lassubbik")):
            if name in KEEP:
                continue
            target = os.path.join(app_pkg, name)
            source = os.path.join(src, "lassubbik", name)
            if os.path.isdir(source):
                shutil.copytree(source, target)
            else:
                shutil.copy2(source, target)
        host = os.path.join(src, "lassubbik", "host")
        if os.path.isdir(host):                    # python.exe со значком программы — обновляем, если он поменялся
            os.makedirs(os.path.join(app_pkg, "host"), exist_ok=True)
            for name in os.listdir(host):
                _replace_file(os.path.join(host, name), os.path.join(app_pkg, "host", name))
        for name in ("pyproject.toml", "LasSubbik.bat", "LasSubbik.exe"):
            if os.path.exists(os.path.join(src, name)):
                _replace_file(os.path.join(src, name), os.path.join(APP_DIR, name))
    except Exception:
        # что-то не получилось — возвращаем старую версию целиком
        for name in os.listdir(app_pkg):
            if name not in KEEP:
                path = os.path.join(app_pkg, name)
                shutil.rmtree(path, ignore_errors=True) if os.path.isdir(path) else _remove(path)
        for saved, original in moved:
            os.replace(saved, original)
        raise
    shutil.rmtree(fresh, ignore_errors=True)
    _remove(archive)
    report(100, "Готово")
    return release["version"]


def _remove(path: str) -> None:
    try:
        os.remove(path)
    except OSError:
        pass


def _replace_file(source: str, target: str) -> None:
    """Заменяет файл. Запущенный .exe Windows заменить не даёт, но переименовать даёт — старый уходит в .old."""
    if os.path.exists(target):
        try:
            with open(source, "rb") as a, open(target, "rb") as b:
                if a.read() == b.read():
                    return
        except OSError:
            pass
        old = target + ".old"
        _remove(old)
        try:
            os.replace(target, old)
        except OSError:
            pass
    shutil.copy2(source, target)


def cleanup() -> None:
    """После удачного запуска новой версии: убрать резервную копию и старые .exe."""
    shutil.rmtree(os.path.join(UPDATE_DIR, "backup"), ignore_errors=True)
    for path in (os.path.join(APP_DIR, "LasSubbik.exe.old"), os.path.join(APP_DIR, "lassubbik", "host", "python.exe.old")):
        _remove(path)


def restart() -> None:
    """Запускает программу заново (через LasSubbik.exe, если программа запущена им, иначе через батник)."""
    import subprocess
    exe = os.environ.get("LASSUBBIK_EXE")
    flags = getattr(subprocess, "DETACHED_PROCESS", 0) | getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0)
    if exe and os.path.exists(exe):
        subprocess.Popen([exe], cwd=APP_DIR, creationflags=flags, close_fds=True)
    elif sys.platform == "win32" and os.path.exists(os.path.join(APP_DIR, "LasSubbik.bat")):
        subprocess.Popen(["cmd.exe", "/c", "start", "", os.path.join(APP_DIR, "LasSubbik.bat")], cwd=APP_DIR,
                         creationflags=flags, close_fds=True)
    else:
        subprocess.Popen([sys.executable, "-m", "lassubbik"], cwd=APP_DIR, close_fds=True)
