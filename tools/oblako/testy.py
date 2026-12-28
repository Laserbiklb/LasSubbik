# Прогоняет тесты в облаке: независимые — одновременно, окна — по одному масштабу.
# Непройденное видно прямо на странице сборки.
#   testy.py папка_сборки общие | всё | окна  [папка_снимков]      всё — кроме окон: вместе с ними не укладывается в час
import os, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

build, what = os.path.abspath(sys.argv[1]), sys.argv[2]
shots = os.path.abspath(sys.argv[3]) if len(sys.argv) > 3 else None
win = os.name == 'nt'
sys.stdout.reconfigure(encoding='utf8')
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
names = ['core', 'project', 'speed', 'level', 'effect', 'edit', 'duck', 'voice', 'tracks', 'arrange', 'montage', 'tools', 'files', 'grip', 'soundpick', 'cuefile', 'person', 'cuestyle', 'sheet', 'cueanim', 'text', 'placing', 'keyrules', 'drawing', 'decor', 'render', 'cutout', 'spell', 'fontshelf', 'fontlater', 'compound', 'psd', 'bank', 'report', 'storage', 'update', 'setup',
         'autosubs', 'frametext', 'burned', 'erasing', 'painting', 'refining', 'splitting', 'paintgroups', 'voices', 'translate', 'hear', 'voicegroup', 'voicesplit', 'cleanvoice', 'services', 'follow', 'surface', 'mask', 'lead'] + (['unzip', 'fonts', 'frames', 'media', 'light', 'sound', 'fx', 'bake', 'separate', 'place', 'better', 'strips', 'compose', 'caption', 'picture', 'ink', 'app', 'guard',
         'veil', 'fills', 'paints', 'neuro', 'spoken', 'dictation', 'online', 'tongue', 'eyes', 'burnedfind', 'who', 'follower', 'holder'] if what == 'всё' else [])
jobs = [(n, exe(n)) for n in names] if what != 'окна' else []
if what == 'всё':
    jobs.append(('посредник', ['node', 'tools/posrednik/test.mjs']))
with ThreadPoolExecutor(4) as pool:
    raw = list(pool.map(lambda j: run(*j), jobs))
    done = [show(r) for r in raw]
if what == 'всё':
    # Движок проверяет время кадров, а media и compose без видеокарты занимают весь процессор: он — отдельно
    done.append(show(run('engine', exe('engine'))))
    done.append(show(run('speech', exe('speech'))))
    done.append(show(run('mix', exe('mix'))))       # считает звук вовремя: рядом с другими не успевает
    done.append(show(run('record', exe('record'))))
    done.append(show(run('vst', exe('vst'))))       # и здесь меряется время ответа плагинов
    # Воспроизведение и просмотр — по частям: у каждой свой предел времени
    for part in range(3):
        done.append(show(run(f'transport {part}', exe('transport') + ['--part', str(part)])))
    for part in range(26):
        done.append(show(run(f'player {part}', exe('player') + ['--part', str(part)])))
    done.append(show(run('рендер кадров', exe('film'))))
    done.append(show(run('звук рендера', exe('soundtrack'))))
    done.append(show(run('рендер целиком', exe('take'))))
if what == 'окна':
    # Имя папки — латиницей: в облаке русские буквы в параметрах программы пропадают
    done.append(show(run('панель реплики', exe('app') + [os.path.join(shots or 'snimki', 'replika'), '--cue'])))
    done.append(show(run('окно «Шрифты»', exe('app') + [os.path.join(shots or 'snimki', 'shrifty'), '--fonts'])))
    for scale in ('1', '1.25', '1.5', '2'):
        line = exe('window') + ([os.path.join(shots, scale)] if shots else [])
        done.append(show(run(f'окна, масштаб {scale}', line, {'QT_SCALE_FACTOR': scale}, 480)))         # облачные машины бывают в полтора раза медленнее
note('notice', '\n'.join(done))
sys.exit(1 if bad else 0)
