# Проверяет установщик целиком: поставить 2.0.0, запустить, обновить до 2.0.1, удалить без следов.
#   ustanovka.py папка_выпусков папка_снимков      (установщик 2.0.0 — рядом: setup-2.0.0.exe)
import sys, os, json, shutil, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.stdout.reconfigure(encoding='utf8', line_buffering=True)
from stend import *

D, R = os.path.join(LA, 'LasSubbik 2 Proba Data'), os.path.join(RA, 'LasSubbik 2 Proba')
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
mains = lambda: [p for p in procs() if 'LasSubbik2.exe' in p]
journal = lambda: text('log\\' + time.strftime('%Y-%m-%d') + '.txt')

# Окно установки: места кнопок — в точках рисунка 500 × 372
box = lambda: next((x for x in windows() if x[1] == 'Установка LasSubbik 2'), None)
place = lambda: next((x.split(' = ')[1] for x in reg() if '[InstallLocation]' in x), '')
def tap(x, y):
    h = box()[0]; k = u.GetDpiForWindow(h) / 96; click(h, int(x * k), int(y * k)); time.sleep(.2)
SETUP = f'"{OUT}\\setup-2.0.0.exe"'

if place(): sys.exit(f'Пробная копия уже стоит: {place()}')
# Пробная копия забирает .lsub себе; у кого стоит настоящая программа — вернуть ей, чем бы проверка ни кончилась
import atexit, winreg
def lsub(v=None):
    try:
        with winreg.CreateKey(winreg.HKEY_CURRENT_USER, r'Software\Classes\.lsub') as h:
            if v is None: return winreg.QueryValue(h, None)
            winreg.SetValue(h, None, winreg.REG_SZ, v)
    except OSError: return ''
WAS = lsub()
if WAS and 'Proba' not in WAS: atexit.register(lambda: lsub(WAS))
serve()
t = time.time(); run(SETUP)
w = wait(box, 60)
check('окно установки открылось', bool(w), f'{time.time() - t:.1f} с')
if not w: sys.exit(1)
time.sleep(.5); shot(w[0], '0-kuda.png')
# Отмена: ничего не остаётся
tap(430, 331); shot(w[0], '0-hod.png'); tap(445, 331)
time.sleep(8); shot(w[0], '0-otmena.png')
ours = lambda: [x for x in reg() if 'Proba' in x]            # .lsub может быть и у настоящей программы
check('после отмены в реестре пусто', not ours(), str(ours()))
check('после отмены ярлыков нет', not links(), str(links()))
t = time.time(); tap(430, 331)
check('установка', bool(wait(lambda: place() and os.path.exists(place() + '\\current\\LasSubbik2.exe') and len(links()) == 2, 180)), f'{time.time() - t:.1f} с, {place()}')
time.sleep(4); shot(w[0], '0-gotovo.png')
ROOT = place().rstrip('\\'); START = f'"{ROOT}\\current\\LasSubbik2Start.exe"'
free = {d: shutil.disk_usage(d + ':\\').free for d in 'CDEFG' if os.path.exists(d + ':\\') and u and k.GetDriveTypeW(d + ':\\') == 3}
print('   место на дисках:', {d: f'{v >> 30} ГБ' for d, v in free.items()})
# На диск, куда обычному человеку нельзя, программа и не ставит: такие в счёт не идут
def can(d):
    p = d + ':\\proba-papka'; run(f'cmd /c mkdir "{p}"', 20); ok = os.path.isdir(p)
    if ok: os.rmdir(p)
    return ok
free = {d: v for d, v in free.items() if d == os.environ['SystemRoot'][0] or can(d)}
print('   можно ставить на:', list(free)); most = max(free, key=free.get)
if most != os.environ['SystemRoot'][0]: check('поставлено туда, где больше места', ROOT[0] == most and ROOT.endswith('LasSubbik 2 Proba'), ROOT)
else: check('поставлено в личную папку', ROOT.lower().startswith(LA.lower()), ROOT)
left = lambda: sum(os.path.getsize(os.path.join(a_, f)) for a_, _, fs in os.walk(ROOT) for f in fs)
print(f'   занято {left() >> 20} МБ')
tap(471, 27); time.sleep(1)
check('окно закрылось', not box(), str(windows()))
def procs():
    import subprocess
    o = subprocess.run(['powershell', '-NoProfile', '-Command', "Get-CimInstance Win32_Process | ? { $_.ExecutablePath -like '" + ROOT + "\\*' } | % { \"$($_.ProcessId) $($_.Name)\" }"], capture_output=True)
    return [l for l in o.stdout.decode('cp866', 'replace').splitlines() if l]
check('версия в «Приложениях» 2.0.0', version() == '2.0.0', version())
check('ярлыки на рабочем столе и в «Пуске»', len(links()) == 2 and all('LasSubbik2Start.exe' in x for x in links()), str(links()))
check('.lsub открывается программой', any('.lsub' in x for x in reg()), '')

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
# Установщик старее того, что стоит: ставить не предлагает
run(SETUP); s = wait(box, 60); time.sleep(.5)
if s: shot(s[0], '4-novee.png'); tap(471, 27); time.sleep(.5)
check('старый установщик поверх новой версии не ставит', bool(s) and not box() and version() == '2.0.1', version())
run(START); time.sleep(3)
check('второй запуск не открывает вторую программу', len(mains()) == 1, str(mains()))
w = big()
if w: close(w[0])
check('программа закрылась вместе со сторожем', bool(wait(lambda: not procs(), 20)), str(procs()))

code = run(f'"{ROOT}\\Update.exe" --uninstall --silent', 120)
check('удаление', code == 0, f'код {code}')
check('папка исчезла', bool(wait(lambda: not os.path.exists(ROOT), 30)), str(tree(ROOT, 1))[:500])
check('в реестре пусто', not ours(), str(ours()))
check('ярлыков нет', not links(), str(links()))
check('настройки остались', os.path.exists(R + '\\settings.json'))
# Чужая папка — отказ, без ярлыка на рабочем столе, поверх стоящей
alien, own = os.path.join(HERE, 'чужая папка'), os.path.join(HERE, 'своя папка', 'LasSubbik 2')
os.makedirs(alien, exist_ok=True); open(os.path.join(alien, 'foto.jpg'), 'w').close()
run(f'{SETUP} --installto "{alien}"'); s = wait(box, 60); time.sleep(.5)
if s: shot(s[0], '5-chuzhaya.png'); tap(430, 331); time.sleep(1.5)
check('в чужую папку не ставит', bool(s) and not place() and os.listdir(alien) == ['foto.jpg'], str(os.listdir(alien)))
if s: tap(471, 27)
check('тихо в чужую папку — отказ', run(f'{SETUP} --silent --installto "{alien}"', 60) == 1 and os.listdir(alien) == ['foto.jpg'])
code = run(f'{SETUP} --silent --no-desktop --installto "{own}"', 180)
check('тихо, без ярлыка на рабочем столе, папка с русским именем', code == 0 and place().rstrip('\\') == own and len(links()) == 1, f'код {code}, {place()}, {links()}')
run(SETUP); s = wait(box, 60); time.sleep(.5)
if s: shot(s[0], '6-uzhe.png'); tap(430, 331); time.sleep(.3); wait(lambda: False, 12); shot(s[0], '7-poverh.png'); tap(471, 27)
check('поверх стоящей: место прежнее, ярлык не навязан', place().rstrip('\\') == own and version() == '2.0.0' and len(links()) == 1, f'{place()} {version()} {links()}')
ROOT = own; START = f'"{ROOT}\\current\\LasSubbik2Start.exe"'
run(START); w = wait(big, 60); wait(lambda: state().get('ready') == '2.0.1', 60)
if w: close(w[0])
wait(lambda: not procs(), 20); run(START)
check('обновление убранный ярлык не возвращает', bool(wait(lambda: version() == '2.0.1', 40)) and len(links()) == 1, f'{version()} {links()}')
w = wait(big, 30); time.sleep(1)
if w: close(w[0])
wait(lambda: not procs(), 20)
code = run(f'"{own}\\Update.exe" --uninstall --silent', 120)
check('и удаляется', code == 0 and bool(wait(lambda: not os.path.exists(own) and not ours(), 30)) and os.path.exists(alien + '\\foto.jpg'), str(reg()))
print(journal())
for x in (D, R): shutil.rmtree(x, ignore_errors=True)
print(f'Установщик: не прошло {bad}')
sys.exit(1 if bad else 0)
