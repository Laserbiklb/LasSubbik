"""Папки программы. Всё хранится рядом с ней, чтобы папку можно было переносить целиком."""
import os

APP_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MODELS_DIR = os.path.join(APP_DIR, "models")
TOOLS_DIR = os.path.join(APP_DIR, ".runtime", "tools")
SETTINGS_PATH = os.path.join(APP_DIR, "settings.json")
AUTOSAVE_PATH = os.path.join(APP_DIR, "cache", "autosave.json")
LOG_PATH = os.path.join(APP_DIR, "lassubbik-errors.log")


def mark_used(path: str) -> None:
    """Отмечает служебный файл как «нужен сейчас» (время изменения — сегодня), не чаще раза в сутки.
    По этой отметке sweep_old() понимает, какие файлы давно не открывались."""
    import time
    try:
        if time.time() - os.path.getmtime(path) > 86400:
            os.utime(path, None)
    except OSError:
        pass


def sweep_old(folder: str, days: int = 30) -> int:
    """Удаляет из служебной папки файлы, которыми не пользовались days дней. Возвращает, сколько байт освободилось."""
    import time
    freed, limit = 0, time.time() - days * 86400
    try:
        entries = list(os.scandir(folder))
    except OSError:
        return 0
    for entry in entries:
        try:
            if entry.is_file() and entry.stat().st_mtime < limit:
                size = entry.stat().st_size
                os.remove(entry.path)
                freed += size
        except OSError:
            pass                              # файл занят — не трогаем
    return freed
