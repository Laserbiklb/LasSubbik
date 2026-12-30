# Проверяет установщик целиком: поставить 2.0.0, запустить, обновить до 2.0.1, удалить без следов.
#   ustanovka.py папка_выпусков папка_снимков      (установщик 2.0.0 — рядом: setup-2.0.0.exe)
import sys, os, json, shutil, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.stdout.reconfigure(encoding='utf8', line_buffering=True)
from stend import *

OLD_D, OLD_R = os.path.join(LA, 'LasSubbik 2 Proba Data'), os.path.join(RA, 'LasSubbik 2 Proba')       # где всё лежало до 2.0.3
D = R = ''                                      # «Данные» внутри папки программы: ставятся вместе с ROOT
def home(root):
    global D, R
    R = os.path.join(root, 'Данные'); D = os.path.join(R, 'Data')
def noted(clear=False):
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, 'Software\\LasSubbik2Proba', 0, winreg.KEY_ALL_ACCESS) as h:
            if clear: winreg.DeleteValue(h, 'Files'); return ''
            return winreg.QueryValueEx(h, 'Files')[0]
    except OSError: return ''
def his(p, t='x'):                              # файл, созданный самим человеком, а не администратором
    s = os.path.join(os.environ['TEMP'], 'lassubbik-proba.txt'); open(s, 'w', encoding='utf8').write(t)
    run(f'cmd /c mkdir "{os.path.dirname(p)}" 2>nul & copy /y "{s}" "{p}" >nul', 20); os.remove(s)
def read(p):
    try: return open(p, encoding='utf8').read()
    except OSError: return ''
YDAY = time.strftime('%Y-%m-%d', time.localtime(time.time() - 86400))
LEFT = 'LasSubbik 2 Данные (программа удалена)'
def outside():                                  # что лежит в личных папках: программа ничего не должна там заводить
    r = set()
    for base in (LA, RA, os.environ['TEMP'], os.path.join(os.environ['USERPROFILE'], 'Documents'), os.environ['USERPROFILE'], os.environ.get('ProgramData', 'C:\\ProgramData')):
        try: r |= {os.path.join(base, n) for n in os.listdir(base)}
        except OSError: pass
    return r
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
ROOT = place().rstrip('\\'); home(ROOT); START = f'"{ROOT}\\current\\LasSubbik2Start.exe"'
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

# Человек уже работал в прежней версии: настройки и журнал в личных папках, модели и кэш в корне диска
his(OLD_R + '\\settings.json', json.dumps({'undoSteps': 77} | ({'modelsFolder': ROOT[:3] + 'LasSubbik 2 Модели', 'serviceFolder': ROOT[:3] + 'LasSubbik 2 Кэш'} if os.environ.get('GITHUB_ACTIONS') else {})))
his(OLD_D + '\\log\\' + YDAY + '.txt', 'давний журнал'); his(OLD_D + '\\0123\\audio\\voice.wav', 'голос')
if os.environ.get('GITHUB_ACTIONS'): his(ROOT[:3] + 'LasSubbik 2 Модели\\lama\\package.json', '{}')
before = outside()
t = time.time(); run(START)
w = wait(big, 60)
check('всё переехало в папку программы', bool(wait(lambda: '"undoSteps": 77' in read(R + '\\settings.json').replace('":77', '": 77') and read(D + '\\log\\' + YDAY + '.txt') == 'давний журнал' and read(D + '\\0123\\audio\\voice.wav') == 'голос', 20)), str(tree(R, 3))[:600])
check('на прежних местах ничего не осталось', not os.path.exists(OLD_R) and not os.path.exists(OLD_D), f'{os.path.exists(OLD_R)} {os.path.exists(OLD_D)}')
check('место записано', os.path.normcase(noted()) == os.path.normcase(R), noted())
if os.environ.get('GITHUB_ACTIONS'):
    check('модели переехали сами', bool(wait(lambda: os.path.exists(R + '\\Модели\\lama\\package.json') and not os.path.exists(ROOT[:3] + 'LasSubbik 2 Модели'), 30)), str(tree(R, 3))[:600])
    check('путь к моделям забыт', bool(wait(lambda: 'modelsFolder' not in read(R + '\\settings.json'), 10)), read(R + '\\settings.json')[:400])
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

extra = sorted(outside() - before)
print('   появилось в личных папках:', extra)
check('снаружи ничего своего', not [x for x in extra if 'lassubbik' in os.path.basename(x).lower()], str(extra))
# Перенос «Данных» в другое место и обратно
far = os.path.join(HERE, 'другое место', 'LasSubbik 2 Данные'); run(f'cmd /c mkdir "{os.path.dirname(far)}"', 20)
def carry(to):
    run(f'"{ROOT}\\current\\LasSubbik2.exe" --move "{to}" --wait 1')
    ok = wait(lambda: os.path.normcase(noted()) == os.path.normcase(to) and big(), 60); time.sleep(1.5)
    if big(): close(big()[0])
    wait(lambda: not procs(), 20); return bool(ok)
check('перенос в другое место', carry(far) and 'undoSteps' in read(far + '\\settings.json') and not os.path.exists(R), f'{noted()} {os.path.exists(R)}')
check('после переноса модели на месте', not os.environ.get('GITHUB_ACTIONS') or os.path.exists(far + '\\Модели\\lama\\package.json'))
check('перенос обратно', carry(R) and 'undoSteps' in read(R + '\\settings.json') and not os.path.exists(far), f'{noted()} {os.path.exists(far)}')
code = run(f'"{ROOT}\\Update.exe" --uninstall --silent', 120)
check('удаление', code == 0, f'код {code}')
check('папка исчезла', bool(wait(lambda: not os.path.exists(ROOT), 30)), str(tree(ROOT, 1))[:500])
check('в реестре пусто', not ours(), str(ours()))
check('ярлыков нет', not links(), str(links()))
time.sleep(6); aside = os.path.join(os.path.dirname(ROOT), LEFT)     # Velopack дочищает папку не сразу
check('тихое удаление «Данные» не стёрло', 'undoSteps' in read(aside + '\\settings.json') and os.path.normcase(noted()) == os.path.normcase(aside), f'{noted()} {str(tree(aside, 1))[:300]}')
check('модели тоже остались', not os.environ.get('GITHUB_ACTIONS') or os.path.exists(aside + '\\Модели\\lama\\package.json'))
shutil.rmtree(aside, ignore_errors=True); noted(True)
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
home(own); his(R + '\\settings.json', '{"undoSteps":55}'); his(R + '\\Модели\\lama\\package.json', '{}')
run(SETUP); s = wait(box, 60); time.sleep(.5)
if s: shot(s[0], '6-uzhe.png'); tap(430, 331); time.sleep(.3); wait(lambda: False, 12); shot(s[0], '7-poverh.png'); tap(471, 27)
check('поверх стоящей: место прежнее, ярлык не навязан', place().rstrip('\\') == own and version() == '2.0.0' and len(links()) == 1, f'{place()} {version()} {links()}')
check('установка поверх «Данные» не тронула', '55' in read(R + '\\settings.json') and os.path.exists(R + '\\Модели\\lama\\package.json') and [x for x in os.listdir(os.path.dirname(own))] == ['LasSubbik 2'], str(os.listdir(os.path.dirname(own))))
ROOT = own; START = f'"{ROOT}\\current\\LasSubbik2Start.exe"'
run(START); w = wait(big, 60); wait(lambda: state().get('ready') == '2.0.1', 60)
if w: close(w[0])
wait(lambda: not procs(), 20); run(START)
check('обновление убранный ярлык не возвращает', bool(wait(lambda: version() == '2.0.1', 40)) and len(links()) == 1, f'{version()} {links()}')
w = wait(big, 30); time.sleep(1)
if w: close(w[0])
wait(lambda: not procs(), 20)
print(journal())
# Окно удаления. Модели пробной копии — в своей папке: по умолчанию она смотрит туда же, куда настоящая программа, а их стирать нельзя
import json as J
# и во временной папке человека: на чужом диске у окна с обычными правами нет права стирать то, что создал администратор
shelf = os.path.join(os.environ['TEMP'], 'lassubbik-proba-modeli'); shutil.rmtree(shelf, ignore_errors=True)
mods, cache = os.path.join(shelf, 'LasSubbik 2 Модели'), os.path.join(shelf, 'LasSubbik 2 Кэш')
def put(p, t='x'): os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'w', encoding='utf8').write(t)
check('обновление «Данные» не тронуло', '55' in read(R + '\\settings.json') and os.path.exists(R + '\\Модели\\lama\\package.json'))
put(R + '\\settings.json', J.dumps({'modelsFolder': mods, 'serviceFolder': cache}))
put(mods + '\\lama\\package.json', '{}'); put(mods + '\\lama\\net.onnx', 'x' * 3000000); put(mods + '\\Fonts\\a.ttf'); put(mods + '\\фото\\1.jpg')
bye = lambda: next((x for x in windows() if x[1] == 'Удаление LasSubbik 2'), None)
line = next((x.split(' = ')[1] for x in reg() if '[UninstallString]' in x), '')
check('«Параметры» Windows откроют наше окно', 'LasSubbik2Uninstall.exe' in line and own in line, line)
def off(x, y):
    h = bye()[0]; k = u.GetDpiForWindow(h) / 96; click(h, int(x * k), int(y * k)); time.sleep(.3)
run(START); w = wait(big, 60); time.sleep(1)
run(line); s = wait(bye, 60); check('окно удаления открылось', bool(s)); time.sleep(1); shot(s[0], '8-udalit.png')
off(352, 331); time.sleep(.5); shot(s[0], '8-otkryt.png')
check('открытую программу не удаляет', os.path.exists(own + '\\current') and bool(bye()))
if w: close(w[0])
wait(lambda: not [p for p in procs() if 'Uninstall' not in p], 20)
off(430, 331); time.sleep(1)
check('«Отмена» ничего не трогает', not bye() and os.path.exists(own + '\\current') and os.path.exists(mods + '\\lama'))
mine = J.load(open(R + '\\settings.json', encoding='utf8')).get('modelsFolder', '')
if os.path.normcase(mine) != os.path.normcase(mods): sys.exit(f'Модели смотрят не туда, дальше нельзя: {mine}')
run(line); s = wait(bye, 60); time.sleep(1); off(37, 160); off(352, 331)
check('удаляется', bool(wait(lambda: not os.path.exists(own + '\\current') and not ours(), 60)), str(ours()))
time.sleep(2); shot(s[0], '9-udaleno.png'); off(430, 331); time.sleep(1)
check('модели стёрты, шрифты и чужое на месте', not os.path.exists(mods + '\\lama') and os.path.exists(mods + '\\Fonts\\a.ttf') and os.path.exists(mods + '\\фото\\1.jpg'))
wait(lambda: not os.path.exists(own), 30); time.sleep(6); left_ = os.path.join(os.path.dirname(own), LEFT)
check('после удаления остались только «Данные», рядом', os.listdir(os.path.dirname(own)) == [LEFT] and 'modelsFolder' in read(left_ + '\\settings.json') and os.path.normcase(noted()) == os.path.normcase(left_), f'{os.listdir(os.path.dirname(own))} {noted()}')
check('настройки остались, ярлыков нет, окно закрылось', not links() and not bye(), str(links()))
# И с настройками
code = run(f'{SETUP} --silent --installto "{own}"', 180)
line = next((x.split(' = ')[1] for x in reg() if '[UninstallString]' in x), '')
run(START); w = wait(big, 60); time.sleep(1)
if w: close(w[0])
wait(lambda: not procs(), 20)
check('поставили снова — «Данные» вернулись в папку программы', code == 0 and mods.replace('\\', '\\\\') in read(R + '\\settings.json') and not os.path.exists(left_) and os.path.normcase(noted()) == os.path.normcase(R), f'код {code}, {noted()}')
shutil.rmtree(R + '\\Модели', ignore_errors=True)       # осталась от прежних проверок: модели без галочки не стираются, и папка ждала бы вместе с ними
put(mods + '\\lama\\package.json', '{}')
run(line); s = wait(bye, 60); time.sleep(1); off(37, 211); shot(s[0], '9-nastroyki.png'); off(352, 331)
check('удаляется вместе с настройками', bool(wait(lambda: not os.path.exists(own) and not os.path.exists(left_) and not ours(), 60)), f'{os.path.exists(R)} {os.path.exists(D)} {str(tree(left_, 1))[:400] if os.path.exists(left_) else str(ours())}')
if os.path.exists(left_):                       # кто и почему держит папку
    import subprocess
    for d, ds, fs in os.walk(left_): print('осталось:', d, ds, fs)
    for x in (left_, os.path.dirname(left_)): print(subprocess.run(['icacls', x], capture_output=True, text=True, encoding='cp866', errors='replace').stdout)
    try: os.rmdir(left_); print('сейчас папка удалилась сама')
    except OSError as e: print('и сейчас не удаляется:', e)
time.sleep(1); check('модели без галочки остались, чужое на месте', os.path.exists(mods + '\\lama\\package.json') and os.path.exists(mods + '\\фото\\1.jpg') and os.path.exists(alien + '\\foto.jpg'))
if bye(): off(430, 331)
shutil.rmtree(shelf, ignore_errors=True)
check('место забыто', not noted(), noted())
noted(True)
for x in (OLD_D, OLD_R): shutil.rmtree(x, ignore_errors=True)
print(f'Установщик: не прошло {bad}')
sys.exit(1 if bad else 0)
