# Сверка пересказа с моделью из transformers на настоящей речи
import sys; sys.path.insert(0,__import__('os').path.dirname(__file__))
import torch,numpy as np,wave,json,time,gc,fa
from tokenizers import Tokenizer
from transformers import AutoConfig
from transformers.models.qwen3_asr.feature_extraction_qwen3_asr import Qwen3ASRFeatureExtractor
from transformers.models.qwen3_asr.modeling_qwen3_asr import Qwen3ASREncoder
from transformers.models.qwen3_asr.configuration_qwen3_asr import Qwen3ASREncoderConfig
from transformers import Qwen3Config,Qwen3Model
torch.set_grad_enabled(False); B=fa.B; sec=float(sys.argv[1]) if len(sys.argv)>1 else 28.3
w=wave.open(B+'rech/rech.wav'); x=np.frombuffer(w.readframes(w.getnframes()),np.int16).astype(np.float32)/32768; x=x[:int(sec*16000)]
f=Qwen3ASRFeatureExtractor(); mel=torch.from_numpy(f._torch_extract_fbank_features(x)); n=mel.shape[1]; print('кадров',n)
words=open(B+'rech/tekst.txt',encoding='utf8').read().split()[:int(sec*2.95)]
words=[''.join(c for c in i if c.isalnum() or c=="'") for i in words]
def after(n): 
    r=n%100; q=lambda v:(v-1)//2+1 if v>0 else 0
    return n//100*13+q(q(q(r)))
T=after(n); tok=Tokenizer.from_file(B+'aligner/tokenizer.json')
s='<|audio_start|>'+'<|audio_pad|>'*T+'<|audio_end|>'+''.join(i+'<timestamp><timestamp>' for i in words)
ids=torch.tensor(tok.encode(s,add_special_tokens=False).ids); assert (ids==151705).sum()==2*len(words)
a,t,emb=fa.load()
nw=-(-n//800); m=torch.zeros(128,nw*800); m[:,:n]=mel; valid=torch.zeros(nw*104); valid[:T]=1
z=time.time(); A=a(m.view(128,nw*8,100).permute(1,0,2)[:,None],valid.view(nw,104))[:T]; print('звук',round(time.time()-z,1),flush=True)
e=emb[ids]; e[ids==151676]=A; e=e[None]; lim=torch.tensor([int(len(x)/16//80)+1])
def run(step):
    past=[torch.zeros(1,8,0,128)]*56; c=[];h=[]
    for i in range(0,len(ids),step):
        k=e[:,i:i+step]; r=t(k,torch.arange(i,i+k.shape[1])[None],lim,past); past=r[2]; c.append(r[0]);h.append(r[1])
    return torch.cat(c,1)[0],torch.cat(h,1)[0]
z=time.time(); c,h=run(256); print('текст',len(ids),round(time.time()-z,1),flush=True); c2,h2=run(4096); print('кусками и целиком: разница',float((h-h2).abs().max()),bool((c==c2).all()))
sd=dict(a.state_dict()); 
ec=Qwen3ASREncoderConfig(num_mel_bins=128,d_model=1024,encoder_layers=24,encoder_attention_heads=16,encoder_ffn_dim=4096,output_dim=1024,downsample_hidden_size=480,n_window=50,n_window_infer=800,scale_embedding=False)
E=Qwen3ASREncoder(ec).eval(); print(E.load_state_dict({k:v for k,v in sd.items() if 'proj1' not in k and 'proj2' not in k and k!='pos'},strict=False)); pad=-(-n//100)*100; q=torch.zeros(1,128,pad); q[0,:,:n]=mel; mk=torch.zeros(1,pad,dtype=torch.long); mk[0,:n]=1
r=E(q,mk).last_hidden_state; r=a.proj2(torch.nn.functional.gelu(a.proj1(r))); print('звук: разница',float((r-A).abs().max()),'из',float(r.abs().max()))
del E,a; gc.collect()
L=Qwen3Model(Qwen3Config(hidden_size=1024,intermediate_size=3072,num_hidden_layers=28,num_attention_heads=16,num_key_value_heads=8,head_dim=128,vocab_size=8,rope_theta=1000000,rms_norm_eps=1e-6)).eval()
print(L.load_state_dict({k:v for k,v in t.state_dict().items() if 'lm_head' not in k},strict=False)); H=L(inputs_embeds=e).last_hidden_state[0]
print('текст: разница',float((H-h).abs().max()),'из',float(H.abs().max())); C=t.lm_head(H).argmax(-1); at=ids==151705; print('отметки совпали',int((C[at]==c[at]).sum()),'из',int(at.sum()))
ms=(c[at]*80).tolist(); print([(w,ms[2*i],ms[2*i+1]) for i,w in enumerate(words)][:25]); print(words[-3:],ms[-6:])
torch.save({'mel':m,'valid':valid,'e':e,'lim':lim,'c':c,'h':h,'A':A,'ids':ids,'words':words,'x':x},B+'rech/fa_etalon.pt')
