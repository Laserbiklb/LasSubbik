# Проверяет установщик целиком: поставить 2.0.0, запустить, обновить до 2.0.1, удалить без следов.
#   ustanovka.py папка_выпусков папка_снимков      (установщик 2.0.0 — рядом: setup-2.0.0.exe)
import sys, os, json, shutil, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.stdout.reconfigure(encoding='utf8', line_buffering=True)
from stend import *

D, R = os.path.join(LA, 'LasSubbik 2 Proba Data'), os.path.join(RA, 'LasSubbik 2 Proba')
START = f'"{ROOT}\\current\\LasSubbik2Start.exe"'
bad = 0


def check(name, ok, more=''):
    global bad
    print('[да] ' if ok else '[НЕТ]', name, more)
    if not ok:
        bad += 1
        print(f'::error::Установщик: {name} {more}'.replace('\n', '%0A'))


def wait(f, sec):
    end = time.time() + sec
    while time.time() < end:
        r = f()
        if r: return r
        time.sleep(.1)


def text(n):
    try: return open(os.path.join(D, n), encoding='utf8', errors='replace').read()
    except OSError: return ''


big = lambda: next((x for x in windows() if x[2][2] > 1000), None)
toast = lambda: next((x for x in windows() if 300 < x[2][2] < 700 and x[2][3] < 300), None)
state = lambda: json.loads(text('update.json') or '{}')
version = lambda: next((x.split(' = ')[1] for x in reg() if '[DisplayVersion]' in x), '')
mains = lambda: [p for p in procs() if 'LasSubbik2.exe' in p.split(' ')[1]]
journal = lambda: text('log\\' + time.strftime('%Y-%m-%d') + '.txt')

if os.path.exists(ROOT): sys.exit(f'Пробная копия уже стоит: {ROOT}')
serve()
t = time.time()
code = run(f'"{OUT}\\setup-2.0.0.exe" --silent --log "{HERE}\\setup.log"', 120)
check('установка', code == 0, f'код {code}, {time.time() - t:.1f} с')
check('версия в «Приложениях» 2.0.0', version() == '2.0.0', version())
check('ярлыки на рабочем столе и в «Пуске»', len(links()) == 2 and all('LasSubbik2Start.exe' in x for x in links()), str(links()))
check('.lsub открывается программой', any('.lsub' in x and 'LasSubbik2Proba' in x for x in reg()), '')

t = time.time(); run(START)
w = wait(big, 60)
check('окно открылось', bool(w), f'{time.time() - t:.1f} с')
check('обновление скачалось', bool(wait(lambda: state().get('ready') == '2.0.1', 60)), text('update.json'))
check('скачаны только отличия', any('delta' in x for x in H.log) and not any('-full.nupkg' in x for x in H.log), '; '.join(H.log))
p = wait(toast, 10)
check('плашка «Версия 2.0.1 готова»', bool(p), str(windows()))
if w: shot(w[0], '1-gotovo.png')
if p:
    shot(p[0], '2-plashka.png')
    old, t = mains(), time.time()
    k2 = u.GetDpiForWindow(p[0]) / 96
    click(p[0], int(225 * k2), int(77 * k2))       # «Перезапустить»
    check('«Перезапустить» ставит 2.0.1', bool(wait(lambda: 'start version=2.0.1' in journal(), 60)), f'{time.time() - t:.1f} с')
    w = wait(big, 30)
    check('окно новой версии', bool(w) and mains() != old, str(windows()))
    check('версия в «Приложениях» 2.0.1', bool(wait(lambda: version() == '2.0.1', 10)), version())
    time.sleep(2)
    if w: shot(w[0], '3-obnovleno.png')
run(START); time.sleep(3)
check('второй запуск не открывает вторую программу', len(mains()) == 1, str(mains()))
w = big()
if w: close(w[0])
check('программа закрылась вместе со сторожем', bool(wait(lambda: not procs(), 20)), str(procs()))

code = run(f'"{ROOT}\\Update.exe" --uninstall --silent', 120)
check('удаление', code == 0, f'код {code}')
check('папка исчезла', bool(wait(lambda: not os.path.exists(ROOT), 30)), str(tree(ROOT, 1))[:500])
check('в реестре пусто', not reg(), str(reg()))
check('ярлыков нет', not links(), str(links()))
check('настройки остались', os.path.exists(R + '\\settings.json'))
print(journal())
for x in (D, R): shutil.rmtree(x, ignore_errors=True)
print(f'Установщик: не прошло {bad}')
sys.exit(1 if bad else 0)
