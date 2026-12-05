"""Собирает архив выпуска dist/LasSubbik-update.zip: то, что программа скачивает при обновлении."""
import os
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FILES = ["LasSubbik.exe", "LasSubbik.bat", "pyproject.toml"]


def main() -> str:
    out_dir = os.path.join(ROOT, "dist")
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, "LasSubbik-update.zip")
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name in FILES:
            z.write(os.path.join(ROOT, name), f"LasSubbik/{name}")
        pkg = os.path.join(ROOT, "lassubbik")
        for folder, dirs, files in os.walk(pkg):
            dirs[:] = sorted(d for d in dirs if d != "__pycache__")
            for name in sorted(files):
                if name.endswith((".pyc", ".old")):
                    continue
                path = os.path.join(folder, name)
                z.write(path, "LasSubbik/" + os.path.relpath(path, ROOT).replace(os.sep, "/"))
    return out


if __name__ == "__main__":
    print(main())
