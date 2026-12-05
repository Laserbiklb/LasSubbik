"""Папки программы. Всё хранится рядом с ней, чтобы папку можно было переносить целиком."""
import os

APP_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MODELS_DIR = os.path.join(APP_DIR, "models")
TOOLS_DIR = os.path.join(APP_DIR, ".runtime", "tools")
SETTINGS_PATH = os.path.join(APP_DIR, "settings.json")
AUTOSAVE_PATH = os.path.join(APP_DIR, "cache", "autosave.json")
LOG_PATH = os.path.join(APP_DIR, "lassubbik-errors.log")
