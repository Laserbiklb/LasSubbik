"""Страница для прослушивания вслепую: vslepuyu.py <записи> <папка страницы> <ответы модели 1> <ответы модели 2> …
Имя модели — конец имени её папки после последнего «-». Порядок у каждой записи свой, громкость речи одинаковая."""
import html, json, os, random, sys
import numpy as np
import soundfile as sf
from scipy import signal

src, dst, models = sys.argv[1], sys.argv[2], sys.argv[3:]
os.makedirs(dst + '/zvuk', exist_ok=True)
rng, rows = random.Random(), []


def load(p):
    x, r = sf.read(p, dtype='float32', always_2d=True); x = x.mean(1)
    return x if r == 48000 else signal.resample_poly(x, 48000, r).astype('float32')


def loud(x):                                       # по громким местам: тишина между словами не считается
    e = np.sqrt(np.convolve(x.astype(float) ** 2, np.ones(4800) / 4800, 'same'))
    return np.sqrt((e[e >= np.quantile(e, .7)] ** 2).mean())


for i, n in enumerate(sorted(f for f in os.listdir(src) if f.lower().endswith(('.wav', '.flac', '.mp3', '.ogg')))):
    s = os.path.splitext(n)[0]; order = models[:]; rng.shuffle(order)
    all_ = [('Было', load(f'{src}/{n}'), '')] + [('АБВГД'[k], load(f'{m}/{s}.wav'), m.rstrip('/').rsplit('-', 1)[-1]) for k, m in enumerate(order)]
    gain = [.1 / max(1e-6, loud(x)) for _, x, _ in all_]
    k = min(1., .95 / max(np.abs(x).max() * g for (_, x, _), g in zip(all_, gain)))          # убавляем все сразу, иначе громкость разойдётся
    row = []
    for j, ((t, x, m), g) in enumerate(zip(all_, gain)):
        f = f'zvuk/{i}-{j}.wav'; sf.write(f'{dst}/{f}', x * g * k, 48000, subtype='PCM_24'); row.append([t, f, m])
    rows.append([s, row])
page = '''<!DOCTYPE html><html lang="ru"><meta charset="utf-8"><meta name="viewport" content="width=device-width"><title>Какой голос чище</title>
<style>body{background:#181818;color:#eee;font:16px/1.5 "Segoe UI",sans-serif;max-width:760px;margin:32px auto;padding:0 16px}h1{font-size:24px}h2{font-size:18px;margin:0 0 12px}
section{background:#262626;border-radius:10px;padding:18px;margin:16px 0}button{font:inherit;color:#eee;background:#3a3a3a;border:2px solid transparent;border-radius:8px;padding:9px 18px;margin:0 8px 8px 0;cursor:pointer}
button.on{background:#2a6fe8}button.best{border-color:#4ade80}p{color:#aaa;margin:6px 0 10px}pre{white-space:pre-wrap}input{width:100%;accent-color:#4d94ff}button:focus-visible{outline:2px solid #fff}</style>
<h1>Какой голос чище и живее?</h1><p>Включайте варианты на ходу: место в записи сохраняется. Лучше в наушниках. Под каждой записью отметьте лучший, в конце нажмите «Показать итог».</p><div id="all"></div>
<button id="end">Показать итог</button><pre id="out"></pre><script>
const D=__D__,all=document.getElementById('all'),best={};let now=null;
D.forEach(([name,row],i)=>{const s=document.createElement('section');const h=document.createElement('h2');h.textContent=name;s.append(h);
const A=row.map(r=>{const a=new Audio(r[1]);a.preload='auto';return a}),bar=document.createElement('input');bar.type='range';bar.min=0;bar.max=1000;bar.value=0;bar.setAttribute('aria-label','Место в записи');
let cur=0;const B=row.map((r,j)=>{const b=document.createElement('button');b.textContent=r[0];b.onclick=()=>{const t=A[cur].currentTime,same=cur===j&&!A[j].paused;D.forEach((_,k)=>all.children[k].stop());if(same)return;cur=j;A[j].currentTime=t>=(A[j].duration||1e9)-.05?0:t;A[j].play();b.classList.add('on')};s.append(b);return b});
s.stop=()=>{A.forEach(a=>a.pause());B.forEach(b=>b.classList.remove('on'))};A.forEach((a,j)=>{a.ontimeupdate=()=>{if(j===cur)bar.value=1000*a.currentTime/(a.duration||1)};a.onended=()=>B[j].classList.remove('on')});
bar.oninput=()=>{A[cur].currentTime=bar.value/1000*(A[cur].duration||0)};s.append(bar);const p=document.createElement('p');p.textContent='Лучше всех:';s.append(p);
const V=[...row.slice(1).map(r=>[r[0],r[2]]),['Без разницы','без разницы'],['Лучше как было','как было']].map(([t,m])=>{const b=document.createElement('button');b.textContent=t;b.onclick=()=>{V.forEach(x=>x.classList.remove('best'));b.classList.add('best');best[name]=m};s.append(b);return b});all.append(s)});
document.getElementById('end').onclick=()=>{const c={};Object.values(best).forEach(m=>c[m]=(c[m]||0)+1);document.getElementById('out').textContent=Object.entries(best).map(([n,m])=>n+': '+m).join('\\n')+'\\n\\nВсего: '+(Object.entries(c).sort((a,b)=>b[1]-a[1]).map(([m,k])=>m+' — '+k).join(', ')||'ничего не отмечено')};
</script></html>'''
open(dst + '/Послушать.html', 'w', encoding='utf8').write(page.replace('__D__', json.dumps(rows, ensure_ascii=False).replace('<', '\\u003c')))
print('записей', len(rows))
