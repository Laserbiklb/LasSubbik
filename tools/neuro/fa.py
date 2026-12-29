# Модель времени слов: свой точный пересказ сети, удобный для видеокарты.
# Звук считается окнами по 8 секунд, текст — кусками с памятью: память видеокарты не растёт с квадратом длины.
import math,torch,torch.nn as nn,torch.nn.functional as F
from safetensors.torch import load_file
B=__import__('os').environ.get('LASSUBBIK_NEURO','D:/ByLaserbik/klod_braucht/LasSubbik2-tools/neuro')+'/'
W=104  # меток звука в окне: 8 кусков по 13
class AudioLayer(nn.Module):
    def __init__(s,d,h,f):
        super().__init__(); s.h=h
        s.self_attn=nn.ModuleDict({k:nn.Linear(d,d) for k in('q_proj','k_proj','v_proj','out_proj')})
        s.self_attn_layer_norm=nn.LayerNorm(d); s.fc1=nn.Linear(d,f); s.fc2=nn.Linear(f,d); s.final_layer_norm=nn.LayerNorm(d)
    def forward(s,x,m):
        y=s.self_attn_layer_norm(x); a=s.self_attn; n,t,d=y.shape
        q,k,v=[a[i](y).view(-1,W,s.h,d//s.h).transpose(1,2) for i in('q_proj','k_proj','v_proj')]
        w=(q*(d//s.h)**-.25)@(k*(d//s.h)**-.25).transpose(2,3)+m
        y=(w.float().softmax(-1).to(v.dtype)@v).transpose(1,2).reshape(-1,W,d)
        x=x+a['out_proj'](y)
        return (x+s.fc2(F.gelu(s.fc1(s.final_layer_norm(x))))).clamp(-65000,65000)
class Audio(nn.Module):
    '''mel [окон*8,1,128,100], valid [окон,104] (1 — настоящая метка) -> audio_embeds [окон*104,1024]'''
    def __init__(s,d=1024,h=16,f=4096,n=24):
        super().__init__()
        s.conv2d1=nn.Conv2d(1,480,3,2,1); s.conv2d2=nn.Conv2d(480,480,3,2,1); s.conv2d3=nn.Conv2d(480,480,3,2,1)
        s.conv_out=nn.Linear(480*16,d,bias=False); s.layers=nn.ModuleList([AudioLayer(d,h,f) for _ in range(n)])
        s.ln_post=nn.LayerNorm(d); s.proj1=nn.Linear(d,d); s.proj2=nn.Linear(d,d)
        i=torch.exp(-math.log(10000)/(d//2-1)*torch.arange(d//2).float()); p=torch.arange(13)[:,None]*i
        s.register_buffer('pos',torch.cat([p.sin(),p.cos()],1),persistent=False)
    def forward(s,mel,valid):
        x=F.gelu(s.conv2d3(F.gelu(s.conv2d2(F.gelu(s.conv2d1(mel))))))
        x=s.conv_out(x.permute(0,3,1,2).reshape(-1,13,480*16))+s.pos
        x=x.reshape(-1,W,1024); m=((1-valid)*-60000.)[:,None,None,:].to(x.dtype)
        for l in s.layers: x=l(x,m)
        return s.proj2(F.gelu(s.proj1(s.ln_post(x)))).reshape(-1,1024)
class Rms(nn.Module):
    def __init__(s,d): super().__init__(); s.weight=nn.Parameter(torch.ones(d))
    def forward(s,x): y=x.float(); return (y*torch.rsqrt(y.pow(2).mean(-1,keepdim=True)+1e-6)).to(x.dtype)*s.weight
def turn(x,c,z): a,b=x.chunk(2,-1); return x*c+torch.cat([-b,a],-1)*z
class TextLayer(nn.Module):
    def __init__(s,d=1024,h=16,g=8,e=128,f=3072):
        super().__init__(); s.h,s.g,s.e=h,g,e; L=lambda a,b:nn.Linear(a,b,bias=False)
        s.self_attn=nn.ModuleDict(dict(q_proj=L(d,h*e),k_proj=L(d,g*e),v_proj=L(d,g*e),o_proj=L(h*e,d),q_norm=Rms(e),k_norm=Rms(e)))
        s.mlp=nn.ModuleDict(dict(gate_proj=L(d,f),up_proj=L(d,f),down_proj=L(f,d))); s.input_layernorm=Rms(d); s.post_attention_layernorm=Rms(d)
    def forward(s,x,c,z,m,pk,pv):
        a=s.self_attn; y=s.input_layernorm(x); t=x.shape[1]
        q=a['q_norm'](a['q_proj'](y).view(1,t,s.h,s.e)).transpose(1,2); k=a['k_norm'](a['k_proj'](y).view(1,t,s.g,s.e)).transpose(1,2); v=a['v_proj'](y).view(1,t,s.g,s.e).transpose(1,2)
        k=torch.cat([pk,turn(k,c,z)],2); v=torch.cat([pv,v],2); n=k.shape[2]
        K,V=[i[:,:,None].expand(1,s.g,2,n,s.e).reshape(1,s.h,n,s.e) for i in(k,v)]
        w=(turn(q,c,z)*s.e**-.25)@(K*s.e**-.25).transpose(2,3)+m
        x=x+a['o_proj']((w.float().softmax(-1).to(V.dtype)@V).transpose(1,2).reshape(1,t,s.h*s.e)); y=s.post_attention_layernorm(x); p=s.mlp
        return x+p['down_proj'](F.silu(p['gate_proj'](y))*p['up_proj'](y)),k,v
class Text(nn.Module):
    '''inputs_embeds [1,кусок,1024], position_ids [1,кусок], limit [1] (сколько отметок по 80 мс помещается в звук), память слоёв ->
       classes [1,кусок], hidden [1,кусок,1024], новая память'''
    def __init__(s,n=28):
        super().__init__(); s.layers=nn.ModuleList([TextLayer() for _ in range(n)]); s.norm=Rms(1024); s.lm_head=nn.Linear(1024,5000,bias=False)
        s.register_buffer('inv',1/1000000**(torch.arange(0,128,2).float()/128),persistent=False)
        s.register_buffer('steps',torch.arange(5000),persistent=False)
    def forward(s,inputs_embeds,position_ids,limit,past):
        x=inputs_embeds; r=position_ids.float()[...,None]*s.inv.float(); r=torch.cat([r,r],-1)[:,None]; c,z=r.cos().to(x.dtype),r.sin().to(x.dtype)
        # Кусок видит всё прошлое и себя до текущего места
        n=past[0].shape[2]+x.shape[1]; at=torch.arange(n,device=x.device)
        m=torch.where(at[None,None,None,:]>position_ids[:,None,:,None],-60000.,0.).to(x.dtype); out=[]
        for i,l in enumerate(s.layers): x,k,v=l(x,c,z,m,past[2*i],past[2*i+1]); out+=[k,v]
        x=s.norm(x); g=s.lm_head(x).float(); g=torch.where(s.steps>=limit,-1e9,g)
        return g.argmax(-1),x,out
def load(dtype=torch.float32):
    w={k[8:]:v.to(dtype) for k,v in load_file(B+'aligner/model.safetensors').items()}
    a,t=Audio(),Text()
    a.load_state_dict({k[12:]:v for k,v in w.items() if k.startswith('audio_tower.')}); 
    t.load_state_dict({k.replace('model.',''):v for k,v in w.items() if k.startswith(('model.','lm_head')) and 'embed_tokens' not in k})
    for m in(a,t): m.eval().to(dtype)
    t.inv=1/1000000**(torch.arange(0,128,2).float()/128)  # частоты места всегда точные: округлённые сбивают время слов к концу отрывка
    return a,t,w['model.embed_tokens.weight']
