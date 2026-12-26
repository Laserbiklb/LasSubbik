# Скачивает файлы одной ревизии и сверяет sha256 с описанием на Hugging Face
import json,urllib.request,sys,os,hashlib
repo,out,want=sys.argv[1],sys.argv[2],sys.argv[3:]
H={'User-Agent':'curl/8'}
def js(u): return json.load(urllib.request.urlopen(urllib.request.Request(u,headers=H),timeout=30))
rev=js(f'https://huggingface.co/api/models/{repo}')['sha']
tree={x['path']:x for x in js(f'https://huggingface.co/api/models/{repo}/tree/{rev}?recursive=true') if x['type']=='file'}
names=[n for n in tree if n in want or any(w.endswith('/') and n.startswith(w) for w in want)]
print(repo,rev,len(names),'файлов',sum(tree[n]['size'] for n in names)//10**6,'МБ',flush=True)
for w in want:
    if w not in tree and not w.endswith('/'): print('НЕТ',w)
info={}
for n in names:
    p=os.path.join(out,n); os.makedirs(os.path.dirname(p) or '.',exist_ok=True); size=tree[n]['size']
    for go in range(8):
        have=os.path.getsize(p) if os.path.exists(p) else 0
        if have>=size: break
        try:
            r=urllib.request.urlopen(urllib.request.Request(f'https://huggingface.co/{repo}/resolve/{rev}/{n}',headers={**H,'Range':f'bytes={have}-'}),timeout=60)
            with open(p,'ab' if r.status==206 else 'wb') as f:
                while b:=r.read(1<<20): f.write(b)
        except Exception as e: print('повтор',n,e,flush=True)
    h=hashlib.sha256()
    with open(p,'rb') as f:
        while b:=f.read(1<<22): h.update(b)
    lfs=tree[n].get('lfs'); ok=os.path.getsize(p)==size and (not lfs or lfs['oid']==h.hexdigest())
    info[n]={'size':size,'sha256':h.hexdigest()}; print('ГОТОВО' if ok else 'НЕ СОШЛОСЬ',n,size,h.hexdigest(),flush=True)
json.dump({'repo':repo,'rev':rev,'files':info},open(os.path.join(out,'otkuda.json'),'w'),indent=1)
