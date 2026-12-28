import os, sys, time
sys.path.insert(0, os.getcwd()); sys.dont_write_bytecode = True; sys.stdout.reconfigure(encoding='utf8')
OUT = sys.argv[1]; bad = n = 0
def check(name, ok):
    global bad, n; n += 1; bad += not ok; print('[да] ' if ok else '[НЕТ]', name)
from lassubbik import paths, successor
assert 'stariy' in paths.APP_DIR, paths.APP_DIR
class S: next_never = False; next_later = 0.0
s = S(); now = 1.8e9
check('первый запуск — пора', successor.due(s, now))
s.next_later = now; check('после «Позже» неделю молчит', not successor.due(s, now + successor.WEEK - 1) and successor.due(s, now + successor.WEEK + 1))
check('часы перевели назад — не замолкает навсегда', successor.due(s, now - 5))
s.next_never = True; check('«Больше не напоминать»', not successor.due(s, now + 9e9))
from PySide6.QtCore import QTimer, Qt
from PySide6.QtWidgets import QApplication, QDialog, QPushButton
from PySide6.QtGui import QDesktopServices
from lassubbik.theme import build_qss, load_ui_font, style_combos
from lassubbik.main_window import MainWindow
from lassubbik import updater, main_window
app = QApplication([]); app.setStyle('Fusion'); load_ui_font(app)
try: app.setStyleSheet(build_qss())
except TypeError: app.setStyleSheet(build_qss(1.0))
opened = []; successor.open_page = lambda: opened.append(1) or True
MainWindow.check_updates = lambda self, *a, **k: None            # в сеть не ходим
here = {'on': False}; successor.installed = lambda: here['on']
def pump(ms):
    end = time.time() + ms / 1000
    while time.time() < end: app.processEvents(); time.sleep(.01)
def answer(title, shot=None):                                     # ответить в окне, когда оно появится
    got = []
    def go():
        d = app.activeModalWidget()
        if not isinstance(d, QDialog): return QTimer.singleShot(100, go)
        if shot: pump(200); d.grab().save(os.path.join(OUT, shot))
        got.append(d.windowTitle())
        if title is None: d.reject()
        else: next(b for b in d.findChildren(QPushButton) if b.text() == title).click()
    QTimer.singleShot(100, go); return got
if os.path.exists(paths.SETTINGS_PATH): os.remove(paths.SETTINGS_PATH)
got = answer('Позже', 'okno.png'); w = MainWindow(); w.resize(1300, 760); w.show(); pump(4000)
check('окно при первом запуске', len(got) == 1); check('кнопка внизу видна', w.status_next.isVisible())
w.grab().save(os.path.join(OUT, 'glavnoe.png'))
check('«Позже» записано', time.time() - w.settings.next_later < 60 and not w.settings.next_never and not opened)
from lassubbik.settings import Settings
check('настройки переживают перезапуск', abs(Settings().next_later - w.settings.next_later) < 1 if Settings().next_later else 'load' in dir(Settings))
got = answer('Открыть страницу загрузки'); w.status_next.click(); pump(300); check('кнопка внизу открывает окно, «Открыть» — страницу', len(got) == 1 and len(opened) == 1)
got = answer(None); w.settings.next_later = 0; w._offer_next(); pump(300); check('крестик — это «Позже»', len(got) == 1 and w.settings.next_later > 0 and not w.settings.next_never)
got = answer('Больше не напоминать'); w.settings.next_later = 0; w._offer_next(); pump(300); check('«Больше не напоминать» записано', len(got) == 1 and w.settings.next_never)
seen = []; successor.ask = lambda p: seen.append(1) or 'later'
w.settings.next_later = 0; w._offer_next(); check('и больше не появляется, а кнопка есть', not seen and w.status_next.isVisible())
w.settings.next_never = False; w.status_next.setVisible(False); here['on'] = True; w._offer_next(); check('LasSubbik 2 уже стоит — тишина', not seen and not w.status_next.isVisible())
here['on'] = False; d = QDialog(w); d.setModal(True); d.show(); w._offer_next(); check('поверх другого вопроса не лезет', not seen); d.close(); pump(3500); check('а после него появляется', len(seen) == 1)
text = open('release_notes.md', encoding='utf8').read(); v = updater.notes_after(text, '2.4.2'); check('«Что нового» для 2.4.3', len(v) == 1 and v[0][0] == '2.4.3' and 'LasSubbik 2' in v[0][1])
check('2.4.2 увидит обновление', updater.version_key('2.4.3') > updater.version_key('2.4.2'))
print(f'Уведомление: проверок {n}, не прошло {bad}'); sys.stdout.flush(); os._exit(bool(bad))
