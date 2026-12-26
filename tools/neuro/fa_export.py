# Модель времени слов -> ONNX с половинной точностью: звук, текст, уточнение, таблица слов
import sys; sys.path.insert(0,__import__('os').path.dirname(__file__))
import torch,fa,os,importlib.util,types,json,numpy as np,onnx
from torch.export import Dim
torch.set_grad_enabled(False); O=fa.B+'aligner/onnx/'; os.makedirs(O,exist_ok=True); H=torch.float16
what=sys.argv[1]
def save(m,args,name,ins,outs,dyn):
    p=torch.onnx.export(m,args,input_names=ins,output_names=outs,dynamic_shapes=dyn,opset_version=20,dynamo=True,optimize=True,verbose=False)
    for i in ('','_data'):
        if os.path.exists(O+name+'.onnx'+i): os.remove(O+name+'.onnx'+i)
    p.save(O+name+'.onnx.tmp',include_initializers=True,external_data=False) if name=='head' else p.save(O+name+'.onnx',external_data=True)
    if name=='head': os.replace(O+name+'.onnx.tmp',O+name+'.onnx')
if what in('audio','text'):
    a,t,e=fa.load(H)
if what=='audio':
    w=Dim('windows',min=1,max=60)
    class A(torch.nn.Module):
        def __init__(s): super().__init__(); s.a=a
        def forward(s,mel,valid): return s.a(mel.to(H),valid)
    save(A().eval(),(torch.zeros(16,1,128,100),torch.ones(2,104)),'audio',['mel','valid'],['audio_embeds'],{'mel':{0:Dim.DYNAMIC},'valid':{0:Dim.DYNAMIC}})
    onnx.save(onnx.helper.make_model(onnx.helper.make_graph([],'words',[],[],[onnx.numpy_helper.from_array(e.numpy(),'words')])),O+'words.onnx'); print(e.shape,e.dtype)
if what=='text':
    n=len(t.layers); names=[f'past_key_values.{i}.{k}' for i in range(n) for k in('key','value')]; outs=[x.replace('past_key_values','present') for x in names]
    class T(torch.nn.Module):
        def __init__(s): super().__init__(); s.t=t
        def forward(s,inputs_embeds,position_ids,limit,past):
            c,h,o=s.t(inputs_embeds.to(H),position_ids,limit,past); return (c,h.float(),*o)
    save(T().eval(),(torch.zeros(1,7,1024),torch.arange(5,12)[None],torch.tensor([300]),[torch.zeros(1,8,5,128,dtype=H) for _ in names]),'text',
        ['inputs_embeds','position_ids','limit',*names],['classes','hidden',*outs],{'inputs_embeds':{1:Dim.DYNAMIC},'position_ids':{1:Dim.DYNAMIC},'limit':None,'past':[{2:Dim.DYNAMIC} for _ in names]})
if what=='head':
    def mod(n):
        s=importlib.util.spec_from_file_location('faq.'+n,fa.B+'aligner/qwen_fa_ultra/'+n+'.py'); m=importlib.util.module_from_spec(s); sys.modules[s.name]=m; s.loader.exec_module(m); return m
    sys.modules['faq']=types.ModuleType('faq'); mod('features'); hd=mod('head'); h,norm,_=hd.load_local_head(fa.B+'aligner/local_head')
    # Те же действия без проверок; среднее и разброс — внутри
    class Hd(torch.nn.Module):
        def __init__(s):
            super().__init__(); s.h=h; s.register_buffer('mean',torch.from_numpy(norm.mean.copy())); s.register_buffer('std',torch.from_numpy(norm.std.copy()))
        def att(s,m,q,k,mask=None):
            d,n=m.embed_dim,m.num_heads; w=m.in_proj_weight.chunk(3); b=m.in_proj_bias.chunk(3); f=torch.nn.functional.linear
            Q,K,V=[f(x,w[i],b[i]).view(x.shape[0],-1,n,d//n).transpose(1,2) for i,x in enumerate((q,k,k))]
            a=Q@K.transpose(2,3)*(d//n)**-.5
            if mask is not None: a=a+(1-mask)[:,None,None,:]*-1e9
            return m.out_proj((a.softmax(-1)@V).transpose(1,2).reshape(q.shape[0],-1,d))
        def forward(s,features,context,context_mask,endpoint):
            h=s.h; x=(features-s.mean)/s.std; dim=h.config.model_dim
            tok=h.context_projection(context)+h.role_embedding.weight[None]; q0=tok[:,:1]+h.endpoint_embedding(endpoint)[:,None]
            q=h.query_norm(s.att(h.context_attention,q0,tok,context_mask)+q0); a=h.audio(x.transpose(1,2)).transpose(1,2)
            q=h.query_norm(q+s.att(h.audio_attention,q,a)); a=h.audio_norm(a)
            act=(a*q).sum(-1)/dim**.5+h.activity_bias(a)[...,0]; loc=a[:,14:27]; sc=(loc*q).sum(-1)/dim**.5+h.boundary_bias(loc)[...,0]
            d=act[:,14:27]-act[:,13:26]; return sc+h.derivative_scale*torch.where(endpoint[:,None]==0,d,-d)+h.qwen_prior[None]
    m=Hd().eval(); g=torch.Generator().manual_seed(1); n=6
    x=torch.randn(n,41,91,generator=g)*m.std+m.mean; c=torch.randn(n,4,1024,generator=g); k=torch.ones(n,4); k[0,2]=0; k[-1,3]=0; e=torch.arange(n)%2
    r=h((x-m.mean)/m.std,c,k,e)['boundary_logits']; print('уточнение: разница с образцом',float((m(x,c,k,e)-r).abs().max()))
    save(m,(x,c,k,e),'head',['features','context','context_mask','endpoint'],['scores'],{i:{0:Dim.DYNAMIC} for i in('features','context','context_mask','endpoint')})
    import onnxruntime as ort
    s=ort.InferenceSession(O+'head.onnx',providers=['CPUExecutionProvider']); y=s.run(None,{'features':x[:4].numpy(),'context':c[:4].numpy(),'context_mask':k[:4].numpy(),'endpoint':e[:4].numpy()})[0]; print('ONNX',abs(y-r[:4].numpy()).max())
import collections
if os.path.exists(O+what+'.onnx'):
    m=onnx.load(O+what+'.onnx',load_external_data=False); print(what,os.path.getsize(O+what+'.onnx'),dict(collections.Counter(x.op_type for x in m.graph.node)),[(i.version,i.domain) for i in m.opset_import])
