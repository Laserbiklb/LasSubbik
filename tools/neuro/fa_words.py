# Полный образец времени слов: модель из transformers + уточнение qwen_fa_ultra. Сравнение с ответом программы.
# python fa_words.py <ответ spoken_tests --times>
import sys,types,importlib.util,torch,numpy as np; torch.set_grad_enabled(False)
B=__import__('os').environ.get('LASSUBBIK_NEURO','D:/ByLaserbik/klod_braucht/LasSubbik2-tools/neuro')+'/'; d=torch.load(B+'rech/fa_etalon.pt',weights_only=False)
sys.path.insert(0,B+'aligner'); sys.modules['qwen_fa_ultra']=types.ModuleType('qwen_fa_ultra'); sys.modules['qwen_fa_ultra'].__path__=[B+'aligner/qwen_fa_ultra']
def mod(n):
    s=importlib.util.spec_from_file_location('qwen_fa_ultra.'+n,B+'aligner/qwen_fa_ultra/'+n+'.py'); m=importlib.util.module_from_spec(s); sys.modules[s.name]=m; s.loader.exec_module(m); return m
f,h,_,r=[mod(n) for n in('features','head','hub','runtime')]
from transformers.models.qwen3_asr.processing_qwen3_asr import _fix_timestamps
head,norm,_=h.load_local_head(B+'aligner/local_head'); at=torch.nonzero(d['ids']==151705).flatten(); w=d['words']; x=d['x']
fixed=_fix_timestamps((d['c'][at]*80).float().numpy()); c,m,e=r._context_for_sample(d['h'],at,w,qwen_dim=1024)
s=h.decode_offsets(head(torch.from_numpy(f.extract_fixed_center_features(x,fixed,normalizer=norm)),c,m,e)['boundary_logits']).tolist(); I=[]
for i in range(len(w)):
    a,b=fixed[2*i]+s[2*i],fixed[2*i+1]+s[2*i+1]
    if b-a<10:
        q=(a+b)/2; a,b=(0.,10.) if q<5 else (q-5,q+5)
    elif a<0: a,b=0.,b-a
    I.append([a,b])
r._remove_neighbor_overlaps(I); r._bound_intervals_to_duration(I,len(x)/16)
if len(sys.argv)>1:
    got=[l.split() for l in open(sys.argv[1],encoding='utf8') if l[:1].isdigit() and len(l.split())==3]; assert len(got)==len(I),(len(got),len(I))
    df=[abs(float(g[k])-i[k]) for g,i in zip(got,I) for k in(0,1)]; print('слов',len(I),'наибольшая разница, мс',round(max(df),2),'средняя',round(sum(df)/len(df),3))
else: print([(a,round(b),round(c)) for a,(b,c) in zip(w,I)][:20])
if len(sys.argv)>1:
    for i,(g,q) in enumerate(zip(got,I)):
        if max(abs(float(g[k])-q[k]) for k in(0,1))>1: print(i,w[i],'программа',g[:2],'образец',[round(v,1) for v in q],'грубо',fixed[2*i:2*i+2])
