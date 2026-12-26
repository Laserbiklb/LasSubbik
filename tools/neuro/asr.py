# Распознавание сборкой ONNX на процессоре: эталон для программы
import sys,json,time,wave,re,numpy as np,onnxruntime as ort
from tokenizers import Tokenizer
from transformers.models.qwen3_asr.feature_extraction_qwen3_asr import Qwen3ASRFeatureExtractor
B=__import__('os').environ.get('LASSUBBIK_NEURO','D:/ByLaserbik/LasSubbik2-tools/neuro')+'/'
w=wave.open(B+'rech/rech.wav'); x=np.frombuffer(w.readframes(w.getnframes()),np.int16).astype(np.float32)/32768
part=float(sys.argv[1]) if len(sys.argv)>1 else 30
w2=wave.open(B+'rech/rech2.wav'); two=x if 'povtor' in sys.argv else np.frombuffer(w2.readframes(w2.getnframes()),np.int16).astype(np.float32)/32768; x=np.concatenate([x,two])[:int(part*16000)]
tok=Tokenizer.from_file(B+'asr/tokenizer.json')
fe=Qwen3ASRFeatureExtractor()
f=fe(x,sampling_rate=16000,padding='longest',truncation=False,return_tensors='np')
print({k:v.shape for k,v in f.items()}); mel=f['input_features'].astype(np.float32); mk=[k for k in f if 'mask' in k]; mask=(f[mk[0]] if mk else np.ones((1,mel.shape[2]))).astype(np.int64)
o=ort.SessionOptions(); o.intra_op_num_threads=6
t=time.time(); S=lambda n:ort.InferenceSession(B+'asr/onnx/'+n+'.onnx',o,providers=['CPUExecutionProvider'])
C=lambda n:ort.InferenceSession(B+'asr/cpu/'+n+'.onnx',o,providers=['CPUExecutionProvider'])
enc,emb,dec=C('audio_encoder'),S('embed_tokens_fp16'),C('decoder'); print('загрузка',round(time.time()-t,1))
t=time.time(); a=enc.run(None,{'input_features':mel,'input_features_mask':mask})[0]; print('звук',mel.shape,a.shape,round(time.time()-t,1),flush=True)
ids=tok.encode('<|im_start|>system\n<|im_end|>\n<|im_start|>user\n<|audio_start|>'+'<|audio_pad|>'*len(a)+'<|audio_end|><|im_end|>\n<|im_start|>assistant\nlanguage English<asr_text>',add_special_tokens=False).ids
E=lambda i:emb.run(None,{emb.get_inputs()[0].name:np.array([i],np.int64)})[0].astype(np.float32)
e=E(ids); at=np.array(ids)==151676; e[0,at]=a
past={i.name:np.zeros((1,8,0,128),np.float32) for i in dec.get_inputs() if i.name.startswith('past')}
n=0;out=[];t=time.time();step=256
def go(e):
    global past,n
    k=e.shape[1]; r=dec.run(None,{'inputs_embeds':e,'attention_mask':np.ones((1,n+k),np.int64),'position_ids':np.arange(n,n+k)[None],**past})
    n+=k; past={i:v for i,v in zip(past,r[1:])}; return int(r[0][0,-1].argmax())
for i in range(0,e.shape[1],step): c=go(e[:,i:i+step])
print('подготовка',len(ids),round(time.time()-t,1),flush=True); t=time.time()
while c not in (151645,151643) and len(out)<1024: out.append(c); c=go(E([c]))
text=tok.decode(out); print('слова',len(out),round(time.time()-t,1)); print(text)
norm=lambda s:re.sub(r"[^a-z0-9' ]",'',s.lower().replace('-',' ')).split()
ref=norm(open(B+'rech/tekst.txt',encoding='utf8').read()); ref=ref+norm(open(B+'rech/tekst2.txt',encoding='utf8').read()); h=norm(text)
# ошибка по словам до того места, где кончился звук
d=list(range(len(h)+1))
best=None
for i,r in enumerate(ref,1):
    p=d; d=[i]+[0]*len(h)
    for j,c in enumerate(h,1): d[j]=min(p[j]+1,d[j-1]+1,p[j-1]+(r!=c))
    if best is None or d[-1]<best[0]: best=(d[-1],i)
print('ошибок',best[0],'из',best[1],'слов')
json.dump({'text':text,'ids':out},open(B+f'rech/asr_{int(part)}.json','w'))
