"""«Собрать проект»: проект вместе с видео, звуком, картинками, шрифтами и стилями — одним архивом.

В архиве лежит папка с названием проекта: файл проекта, в нём пути к файлам записаны относительно этой папки,
рядом папки media (исходники) и fonts (шрифты из папки программы, которые использует проект). Получатель
открывает архив через «Открыть проект» — программа сама распаковывает его и подключает шрифты и стили."""
from __future__ import annotations

import copy
import json
import os
import shutil
import zipfile

BLOCK = 4 * 2**20
PROJECT_EXT = ".lassubbik"


# ---------- что входит в проект ----------
def media_paths(data: dict) -> list[str]:
    """Все файлы, на которые ссылается проект: видео, звук, картинки, обложка. Без повторов, в порядке появления."""
    out: dict[str, None] = {}
    for track in data.get("tracks", []):
        for clip in track.get("clips", []):
            if clip.get("path"):
                out[clip["path"]] = None
    cover = data.get("cover") or {}
    if cover.get("on") and cover.get("path"):
        out[cover["path"]] = None
    return list(out)


def font_families(data: dict) -> set[str]:
    """Названия шрифтов, которыми написано что-либо в проекте (общий стиль, свои стили строк, водяной знак, ASS)."""
    import re
    out = {str((data.get("style") or {}).get("font", ""))}
    out.add(str(((data.get("watermark") or {}).get("style") or {}).get("font", "")))
    for track in data.get("tracks", []):
        for clip in track.get("clips", []):
            if clip.get("style"):
                out.add(str(clip["style"].get("font", "")))
            for name in re.findall(r"\\fn([^\\}]+)", str(clip.get("text", ""))):     # тег шрифта внутри строки ASS
                out.add(name.strip())
            for name in re.findall(r'face\s*=\s*"([^"]+)"', str(clip.get("text", ""))):    # свой шрифт выделенных слов
                out.add(name.strip())
    for line in (data.get("ass") or {}).get("styles", []):                          # «Style: Имя,Шрифт,…»
        parts = str(line).split(":", 1)[-1].split(",")
        if len(parts) > 1:
            out.add(parts[1].strip().lstrip("@"))
    return {name for name in out if name}


def used_presets(data: dict, presets: dict) -> dict:
    """Пресеты оформления, которыми оформлено что-то в проекте: совпадают с общим стилем или со стилем строки."""
    styles = [data.get("style") or {}] + [c["style"] for t in data.get("tracks", []) if t.get("kind") == "subs"
                                          for c in t.get("clips", []) if c.get("style")]
    out = {}
    for name, preset in presets.items():
        if any(all(style.get(k) == v for k, v in preset.items()) for style in styles):
            out[name] = preset
    return out


def _unique(name: str, taken: set[str]) -> str:
    base, ext = os.path.splitext(name)
    n, out = 1, name
    while out.lower() in taken:
        n += 1
        out = f"{base} ({n}){ext}"
    taken.add(out.lower())
    return out


# ---------- сборка ----------
def collect(report, data: dict, name: str, target: str, fonts: list[str], presets: dict) -> dict:
    """Фоновая задача: пишет архив target. Возвращает {"path", "size", "files", "missing": [имена ненайденных файлов]}."""
    data = copy.deepcopy(data)
    sources = media_paths(data)
    found = [p for p in sources if os.path.isfile(p)]
    missing = [os.path.basename(p) for p in sources if not os.path.isfile(p)]
    fonts = [p for p in fonts if os.path.isfile(p)]
    total = max(1, sum(os.path.getsize(p) for p in found + fonts))
    folder = os.path.dirname(os.path.abspath(target))
    os.makedirs(folder, exist_ok=True)
    free = shutil.disk_usage(folder).free
    if free < total + 16 * 2**20:
        raise RuntimeError(f"На диске не хватит места: нужно {total / 2**30:.1f} ГБ, свободно {free / 2**30:.1f} ГБ."
                           .replace(".", ","))
    taken: set[str] = set()
    inside = {path: "media/" + _unique(os.path.basename(path), taken) for path in found}
    for track in data.get("tracks", []):
        for clip in track.get("clips", []):
            if clip.get("path") in inside:
                clip["path"] = inside[clip["path"]]
    cover = data.get("cover") or {}
    if cover.get("path") in inside:
        cover["path"] = inside[cover["path"]]
    if presets:
        data["shared_presets"] = presets
    root = name.strip() or "проект"
    done = 0
    part = target + ".part"
    try:
        with zipfile.ZipFile(part, "w", zipfile.ZIP_STORED, allowZip64=True) as archive:    # видео не сжимается — кладём как есть
            archive.writestr(f"{root}/{root}{PROJECT_EXT}", json.dumps(data, ensure_ascii=False, indent=1))
            taken_fonts: set[str] = set()
            jobs = [(path, f"{root}/{arc}") for path, arc in inside.items()]
            jobs += [(path, f"{root}/fonts/" + _unique(os.path.basename(path), taken_fonts)) for path in fonts]
            for path, arc in jobs:
                info = zipfile.ZipInfo.from_file(path, arc)
                info.compress_type = zipfile.ZIP_STORED
                with open(path, "rb") as src, archive.open(info, "w", force_zip64=True) as dst:
                    while True:
                        block = src.read(BLOCK)
                        if not block:
                            break
                        dst.write(block)
                        done += len(block)
                        report(min(99, int(done * 100 / total)), f"{os.path.basename(path)} · {done / 2**20:.0f} из {total / 2**20:.0f} МБ")
        os.replace(part, target)
    finally:
        if os.path.exists(part):
            try:
                os.remove(part)
            except OSError:
                pass
    report(100, "Готово")
    return {"path": target, "size": os.path.getsize(target), "files": len(found), "fonts": len(fonts), "missing": missing}


# ---------- распаковка ----------
def is_bundle(path: str) -> bool:
    return path.lower().endswith(".zip")


def unpack(report, archive_path: str) -> str:
    """Фоновая задача: распаковывает архив проекта в папку рядом с ним. Возвращает путь к файлу проекта."""
    with zipfile.ZipFile(archive_path) as archive:
        items = [i for i in archive.infolist() if not i.is_dir()]
        names = [i.filename.replace("\\", "/") for i in items]
        if any(n.startswith("/") or ".." in n.split("/") or ":" in n for n in names):
            raise RuntimeError("В архиве недопустимые пути — это не архив проекта LasSubbik.")
        projects = [n for n in names if n.lower().endswith(PROJECT_EXT)]
        if not projects:
            raise RuntimeError("В архиве нет проекта LasSubbik.")
        roots = {n.split("/", 1)[0] for n in names if "/" in n}
        if len(roots) == 1 and all("/" in n for n in names):      # в архиве одна общая папка — второй такой же не делаем
            names = [n.split("/", 1)[1] for n in names]
            projects = [n.split("/", 1)[1] for n in projects]
        total = max(1, sum(i.file_size for i in items))
        base = os.path.splitext(os.path.abspath(archive_path))[0]
        folder, n = base, 1
        while os.path.exists(folder):                 # рядом уже есть такая папка — не трогаем её, берём соседнее имя
            n += 1
            folder = f"{base} ({n})"
        free = shutil.disk_usage(os.path.dirname(folder)).free
        if free < total + 16 * 2**20:
            raise RuntimeError(f"На диске не хватит места: нужно {total / 2**30:.1f} ГБ, свободно {free / 2**30:.1f} ГБ."
                               .replace(".", ","))
        done = 0
        try:
            for item, name in zip(items, names):
                out = os.path.join(folder, *name.split("/"))
                os.makedirs(os.path.dirname(out), exist_ok=True)
                with archive.open(item) as src, open(out, "wb") as dst:
                    while True:
                        block = src.read(BLOCK)
                        if not block:
                            break
                        dst.write(block)
                        done += len(block)
                        report(min(99, int(done * 100 / total)), f"{os.path.basename(name)} · {done / 2**20:.0f} из {total / 2**20:.0f} МБ")
        except BaseException:
            shutil.rmtree(folder, ignore_errors=True)   # отменили или не хватило места — недораспакованное убираем
            raise
    report(100, "Готово")
    return os.path.join(folder, *projects[0].split("/"))


# ---------- при открытии ----------
def absolute_paths(data: dict, folder: str) -> None:
    """Пути, записанные относительно папки проекта (так лежит собранный проект), превращает в полные."""
    def fix(path: str) -> str:
        if path and not os.path.isabs(path) and not (len(path) > 1 and path[1] == ":"):
            return os.path.normpath(os.path.join(folder, *path.replace("\\", "/").split("/")))
        return path
    for track in data.get("tracks", []):
        for clip in track.get("clips", []):
            if clip.get("path"):
                clip["path"] = fix(clip["path"])
    cover = data.get("cover") or {}
    if cover.get("path"):
        cover["path"] = fix(cover["path"])


def install_fonts(project_path: str, fonts_dir: str) -> int:
    """Шрифты из папки fonts рядом с проектом кладёт в папку шрифтов программы. Возвращает, сколько добавлено."""
    source = os.path.join(os.path.dirname(os.path.abspath(project_path)), "fonts")
    if not os.path.isdir(source) or os.path.normcase(os.path.abspath(source)) == os.path.normcase(os.path.abspath(fonts_dir)):
        return 0
    added = 0
    for name in sorted(os.listdir(source)):
        if name.lower().endswith((".ttf", ".otf")) and not os.path.exists(os.path.join(fonts_dir, name)):
            os.makedirs(fonts_dir, exist_ok=True)
            shutil.copy2(os.path.join(source, name), os.path.join(fonts_dir, name))
            added += 1
    return added


def merge_presets(shared: dict, presets: dict) -> list[str]:
    """Пресеты из проекта добавляет в список пресетов программы. Свои пресеты не затирает: при одинаковом имени
    и разном содержимом пришедший получает приписку «(из проекта)». Возвращает имена добавленных."""
    added = []
    for name, style in (shared or {}).items():
        if not isinstance(style, dict):
            continue
        if any(all(mine.get(k) == v for k, v in style.items()) for mine in presets.values()):
            continue                                  # такой стиль уже есть (под этим или другим именем)
        fresh = name if name not in presets else f"{name} (из проекта)"
        n = 1
        while fresh in presets:
            n += 1
            fresh = f"{name} (из проекта {n})"
        presets[fresh] = dict(style)
        added.append(fresh)
    return added
