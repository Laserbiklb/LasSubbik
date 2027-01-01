# Прогоняет тесты в облаке: независимые — одновременно, окна — по одному масштабу.
# Непройденное видно прямо на странице сборки.
#   testy.py папка_сборки общие | всё | окна  [папка_снимков]      всё — кроме окон
#   всё-1 … всё-3 — треть от «всё», окна-1.25 — окна одного размера: каждая часть на своей машине, вместе — то же самое
#   testy.py - части — сверить, что в частях есть всё и ничего дважды
import os, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

build, what = os.path.abspath(sys.argv[1]), sys.argv[2]
whole, _, part = what.partition('-')
shots = os.path.abspath(sys.argv[3]) if len(sys.argv) > 3 and sys.argv[3] != '--spisok' else None
win = os.name == 'nt'
sys.stdout.reconfigure(encoding='utf8')
if what == 'части':
    def spisok(w): return subprocess.run([sys.executable, __file__, '-', w, '--spisok'], capture_output=True, check=True).stdout.decode('utf8').split('\n')[:-1]
    all_ = [x.strip() for x in spisok('всё')]
    parts = [x.strip() for k in '123' for x in spisok('всё-' + k)]
    print(f'Работ {len(all_)}, в частях {len(parts)}')
    sys.exit(0 if sorted(all_) == sorted(parts) and len(set(all_)) == len(all_) else 1)
bad = []


def note(kind, text):
    print(f'::{kind}::' + text.replace('%', '%25').replace('\r', '').replace('\n', '%0A'), flush=True)


def run(name, line, env=None, limit=300):
    t = time.time()
    try:
        p = subprocess.run(line, env={**os.environ, **(env or {})}, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=limit)
        code, out = p.returncode, p.stdout.decode('utf8', 'replace')
    except subprocess.TimeoutExpired as e:
        code, out = 'завис', (e.stdout or b'').decode('utf8', 'replace')
    except OSError as e:
        code, out = 'не запустился', str(e)
    return name, code, out, time.time() - t


def show(r):
    name, code, out, sec = r
    print(f'::group::{name}: код {code}, {sec:.0f} с\n{out}\n::endgroup::', flush=True)
    lines = [x for x in out.splitlines() if x.strip()]
    if code != 0:
        wrong = [x for x in lines if '[НЕТ]' in x] or lines[-15:]
        # Где упало — первым: это важнее всего, что посыпалось до падения
        fall = next((i for i, x in enumerate(lines) if '[НЕТ] падение' in x), None)
        if fall is not None:
            wrong = lines[fall:fall + 1] + [x for x in lines[fall + 1:fall + 26] if x.startswith('   ')][:12] + [x for x in wrong if x != lines[fall]]
        wrong = wrong[:30] + [x for x in lines if ' мс' in x and x not in wrong]   # замеры — рядом с ошибкой
        note('error', f'{name}: код {code}, {sec:.0f} с\n' + '\n'.join(x[-300:] for x in wrong[:40]))
        bad.append(name)
    return f'{name} — {sec:.0f} с: ' + ('; '.join(x for x in lines if 'не прошло' in x)[:900] or f'код {code}')


# Библиотеки Qt рядом с тестами не лежат
if os.environ.get('LASSUBBIK_QT') and win:
    os.environ['PATH'] = os.environ['LASSUBBIK_QT'] + '\\bin;' + os.environ['PATH']
exe = lambda n: [os.path.join(build, n + '_tests' + ('.exe' if win else ''))]
names = ['core', 'project', 'home', 'speed', 'level', 'effect', 'edit', 'duck', 'voice', 'tracks', 'arrange', 'montage', 'tools', 'files', 'grip', 'soundpick', 'cuefile', 'person', 'cuestyle', 'sheet', 'cueanim', 'text', 'placing', 'keyrules', 'drawing', 'decor', 'render', 'cutout', 'spell', 'fontshelf', 'fontlater', 'compound', 'psd', 'bank', 'report', 'storage', 'update', 'setup',
         'autosubs', 'frametext', 'burned', 'erasing', 'painting', 'refining', 'splitting', 'paintgroups', 'voices', 'translate', 'hear', 'voicegroup', 'voicesplit', 'cleanvoice', 'services', 'follow', 'surface', 'mask', 'lead'] + (['unzip', 'fonts', 'frames', 'media', 'light', 'sound', 'fx', 'bake', 'separate', 'place', 'better', 'strips', 'compose', 'caption', 'picture', 'ink', 'app', 'guard',
         'veil', 'spoken', 'dictation', 'online', 'tongue', 'eyes', 'burnedfind', 'who', 'follower', 'holder'] if whole == 'всё' else [])
THIRDS = 3
# Сколько секунд идут самые долгие: по ним работа делится поровну. Устареет — части станут неровными, но ничего не пропадёт
LONG = {'app': 60, 'player 7': 117, 'player 4': 112, 'vst': 100, 'light': 97, 'transport 1': 82, 'strips': 72, 'caption': 61, 'player 14': 54, 'player 0': 52, 'player 19': 49, 'record': 46, 'paints': 43, 'mask': 42,
        'compose': 39, 'veil': 36, 'media': 34, 'fx': 31, 'рендер кадров': 28, 'engine': 27, 'project': 25, 'place': 25, 'better': 23, 'player 3': 22, 'fills': 21, 'transport 0': 20, 'рендер целиком': 17}


def mine(all_, k):                          # работы части k: самые долгие раздаются первыми — той части, где пока меньше
    load, to = [0.] * THIRDS, {}
    for n, w in sorted(((n, w) for n, _, w in all_), key=lambda x: (-x[1], x[0])):
        to[n] = min(range(THIRDS), key=lambda q: load[q])
        load[to[n]] += w
    return [x for x in all_ if to[x[0]] == k]


together = [(n, exe(n), LONG.get(n, 4) / 4) for n in names] if whole != 'окна' else []       # идут по четыре сразу
alone = []
if whole == 'всё':
    # С папкой снимков app проверяет ещё и панели, списки и окна: без неё они молча пропускались
    together = [(n, line + [os.path.join(shots or 'snimki', 'paneli')] if n == 'app' else line, w) for n, line, w in together]
    together.append(('посредник', ['node', 'tools/posrednik/test.mjs'], 1))
    # Движок проверяет время кадров, а media и compose без видеокарты занимают весь процессор: он — отдельно.
    # mix, record и vst считают звук вовремя, paints, neuro и fills меряют ответ из фона: рядом с другими не успевают
    alone = [(n, exe(n)) for n in ('engine', 'speech', 'mix', 'record', 'vst', 'paints', 'neuro', 'fills')]
    # Воспроизведение и просмотр — по частям: у каждой свой предел времени
    alone += [(f'transport {k}', exe('transport') + ['--part', str(k)]) for k in range(3)]
    alone += [(f'player {k}', exe('player') + ['--part', str(k)]) for k in range(26)]
    alone += [('рендер кадров', exe('film')), ('звук рендера', exe('soundtrack')), ('рендер целиком', exe('take'))]
    alone = [(n, line, LONG.get(n, 8)) for n, line in alone]
if part and whole == 'всё':
    if part not in [str(k + 1) for k in range(THIRDS)]:
        sys.exit(f'Нет такой части: {what}')
    ours = {x[0] for x in mine(together + alone, int(part) - 1)}
    together, alone = [x for x in together if x[0] in ours], [x for x in alone if x[0] in ours]
if len(sys.argv) > 3 and sys.argv[3] == '--spisok':
    print('\n'.join(x[0] for x in together + alone))
    sys.exit(0)
with ThreadPoolExecutor(4) as pool:
    done = [show(r) for r in pool.map(lambda j: run(*j[:2]), together)]
for n, line, _ in alone:
    done.append(show(run(n, line)))
SCALES = ('1', '1.25', '1.5', '2')
if whole == 'окна' and part and part not in SCALES:
    sys.exit(f'Нет такого размера: {what}')
if whole == 'окна' and part in ('', SCALES[0]):
    # Имя папки — латиницей: в облаке русские буквы в параметрах программы пропадают
    done.append(show(run('панель реплики', exe('app') + [os.path.join(shots or 'snimki', 'replika'), '--cue'])))
    done.append(show(run('окно «Шрифты»', exe('app') + [os.path.join(shots or 'snimki', 'shrifty'), '--fonts'])))
if whole == 'окна':
    for scale in [part] if part else SCALES:
        line = exe('window') + ([os.path.join(shots, scale)] if shots else [])
        done.append(show(run(f'окна, масштаб {scale}', line, {'QT_SCALE_FACTOR': scale}, 480)))         # облачные машины бывают в полтора раза медленнее
if whole == 'окна' and part in ('', SCALES[0]) and shots:
    # Картинки гайда и окна целиком для страницы выпуска: вид поменялся — взять отсюда, в res/guide и для kartinki.py
    gid = os.path.join(shots, 'guide')
    os.makedirs(gid, exist_ok=True)
    done.append(show(run('картинки гайда', exe('window') + ['--guide', os.path.join(shots, 'guide-okno')],
                         {'QT_SCALE_FACTOR': '1.375', 'LAS_GUIDE': gid, 'LAS_PAGE': os.path.join(shots, 'guide-okna')})))
note('notice', '\n'.join(done))
sys.exit(1 if bad else 0)
