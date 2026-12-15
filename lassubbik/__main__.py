"""Запуск: python -m lassubbik [файл.lassubbik или видео]"""
from __future__ import annotations

import os
import sys
import traceback
from datetime import datetime

from PySide6.QtGui import QIcon
from PySide6.QtWidgets import QApplication, QMessageBox

from . import APP_NAME, __version__
from .main_window import MainWindow
from .audio import is_audio
from .media import is_video
from .project import is_image
from .paths import LOG_PATH
from .theme import build_qss, load_ui_font, style_combos
from .winshell import close_splash, set_app_id, set_relaunch



def _excepthook(exc_type, exc, tb) -> None:
    """Любая непойманная ошибка пишется в файл, который можно переслать, и показывается в окне."""
    text = "".join(traceback.format_exception(exc_type, exc, tb))
    if sys.stderr is not None:
        sys.stderr.write(text)
    try:
        with open(LOG_PATH, "a", encoding="utf-8") as f:
            f.write(f"\n=== {datetime.now():%Y-%m-%d %H:%M:%S} · {APP_NAME} {__version__} ===\n{text}")
    except OSError:
        pass
    if QApplication.instance():
        try:
            from .humane import message_box
            message_box(None, APP_NAME, "В программе произошла ошибка. Работа не потеряна — можно продолжать.", text)
        except Exception:  # noqa: BLE001 — само окно с ошибкой не должно ронять программу
            QMessageBox.critical(None, APP_NAME, f"Произошла ошибка:\n{exc}\n\nПодробности записаны в файл:\n{LOG_PATH}")


def main() -> int:
    sys.excepthook = _excepthook
    try:                                         # жёсткое падение (не обычная ошибка Python) тоже оставит след в журнале
        import faulthandler
        crash = open(LOG_PATH, "a", encoding="utf-8")
        crash.write(f"\n=== {datetime.now():%Y-%m-%d %H:%M:%S} · {APP_NAME} {__version__} · запуск ===\n")
        crash.flush()
        faulthandler.enable(crash, all_threads=True)
        main._crash_log = crash                  # файл должен жить, пока работает программа
    except Exception:  # noqa: BLE001
        pass
    # фоновые потоки (фоновый рендер, размытие при проигрывании, проверка орфографии) считают на Python; окну,
    # чтобы перерисоваться, тоже нужен Python — и оно ждало своей очереди до 5 мс на каждый шаг перерисовки.
    # Очередь чаще — окно отвечает быстрее, фон почти не замедляется
    sys.setswitchinterval(0.002)
    app = QApplication(sys.argv)
    app.setApplicationName(APP_NAME)
    set_app_id()                             # своя иконка на панели задач вместо значка Python
    app.setWindowIcon(QIcon(os.path.join(os.path.dirname(os.path.abspath(__file__)), "icon.png")))
    app.setStyle("Fusion")
    load_ui_font(app)                            # Inter из папки программы
    app.setStyleSheet(build_qss())
    style_combos(app)                            # раскрытые списки — карточкой с галочкой у выбранного
    window = MainWindow()
    window.restore_layout()                      # размер окна и панелей — как в прошлый раз
    if window.settings.window.get("max"):
        window.showMaximized()
    else:
        window.show()
    set_relaunch(int(window.winId()))            # закрепление на панели задач — через LasSubbik.exe
    app.processEvents()
    close_splash()                               # окно на экране: заставка запускалки больше не нужна
    args = [a for a in sys.argv[1:] if os.path.exists(a)]
    projects = [a for a in args if a.lower().endswith(".lassubbik")]
    if projects:
        window.open_project(projects[0])
    elif args:
        window.import_files([a for a in args if is_video(a) or is_audio(a) or is_image(a)])
    else:
        from PySide6.QtCore import QTimer
        QTimer.singleShot(400, window.offer_recovery)     # не закрылась ли программа в прошлый раз аварийно
    code = app.exec()
    return _finish(window, code)


def _finish(window, code: int) -> int:
    """Окно закрыто, проект и настройки уже записаны. Процесс завершается сразу и целиком.

    Раньше после закрытия окна Python ещё ждал фоновые потоки (догружающийся файл, кусок фонового рендера,
    нейросеть) — программа могла висеть в диспетчере задач без окна, а при уходе сквозь них даже падать.
    Помощники-нейросети (умная заливка, контуры) сами завершаются, как только программа закрылась."""
    try:
        window.saver.flush(30)                   # на всякий случай: всё, что ещё пишется на диск, дописываем
    except Exception:  # noqa: BLE001
        pass
    crash = getattr(main, "_crash_log", None)
    try:
        import faulthandler
        faulthandler.disable()
        if crash is not None:
            crash.close()
    except Exception:  # noqa: BLE001
        pass
    try:
        sys.stdout and sys.stdout.flush()
        sys.stderr and sys.stderr.flush()
    except Exception:  # noqa: BLE001
        pass
    os._exit(code)


if __name__ == "__main__":
    sys.exit(main())
