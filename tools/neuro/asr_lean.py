# Память внимания дописывается на месте: DirectML иначе не умеет, зато ничего не копируется.
# Текстовая часть Qwen3-ASR компактной схемой: веса готовой сборки, внимание — одним действием, место слова — точное.
import sys,re,onnx,numpy as np
from onnx import helper as h,numpy_helper as nh,TensorProto as T
src,dst=sys.argv[1:]; m=onnx.load(src); g=m.graph; ini={t.name:t for t in g.initializer}; N=[]; keep={}; MS='com.microsoft'
find={}
for x in g.node:
    if x.op_type in('MatMul','MatMulNBits') and x.input[1] in ini:
        k=re.search(r'(q_proj|k_proj|v_proj|o_proj|gate_proj|up_proj|down_proj|head)(?:_(\d+))?/',x.name); assert k,x.name; find[k[1],int(k[2] or 0)]=x
assert len(find)==197,len(find)
def op(t,i,o,dom='',**a): N.append(h.make_node(t,i,o if isinstance(o,list) else [o],domain=dom,name=t+str(len(N)),**a)); return o if isinstance(o,str) else o[0]
def const(n,a): keep[n]=nh.from_array(a,n); return n
def use(n): keep[n]=ini[n]; return n
def lin(x,kind,l,o):
    s=find[kind,l]; w=[use(i) for i in s.input[1:]]
    if s.op_type=='MatMul': return op('MatMul',[x,*w],o)
    return op('MatMulNBits',[x,*w],o,MS,**{a.name:h.get_attribute_value(a) for a in s.attribute if a.name!='accuracy_level'})
def rms(x,w,o): return op('SimplifiedLayerNormalization',[x,use(w)],o,axis=-1,epsilon=1e-6,stash_type=1)
f=1/1000000**(np.arange(0,128,2)/128); a=np.arange(4096)[:,None]*f; const('cos',np.cos(a).astype(np.float16)); const('sin',np.sin(a).astype(np.float16))
i64=lambda n,*v: const(n,np.array(v,np.int64))
i64('heads',0,-1,16,128); i64('kheads',0,-1,8,128); i64('q3',0,-1,2048); i64('k3',0,-1,1024)
x='inputs_embeds'
for l in range(28):
    p=f'l{l}_'; W=f'lm.layers.{l}.'; y=rms(x,W+'input_layernorm.weight',p+'in')
    r=[]
    for k,sh,back,nh_ in(('q','heads','q3',16),('k','kheads','k3',8)):
        z=op('Reshape',[lin(y,k+'_proj',l,p+k),sh],p+k+'4'); z=op('Reshape',[rms(z,W+f'self_attn.{k}_norm.weight',p+k+'n'),back],p+k+'5')
        r.append(op('RotaryEmbedding',[z,'position_ids','cos','sin'],p+k+'r',MS,num_heads=nh_,rotary_embedding_dim=0))
    op('GroupQueryAttention',[*r,lin(y,'v_proj',l,p+'v'),f'past_key_values.{l}.key',f'past_key_values.{l}.value','seqlens_k','total_sequence_length'],[p+'att',f'present.{l}.key',f'present.{l}.value'],MS,num_heads=16,kv_num_heads=8,do_rotary=0)
    x=op('Add',[x,lin(p+'att','o_proj',l,p+'o')],p+'mid'); y=rms(x,W+'post_attention_layernorm.weight',p+'post')
    lin(y,'gate_proj',l,p+'g'); op('Sigmoid',[p+'g'],p+'s'); op('Mul',[p+'g',p+'s'],p+'silu'); op('Mul',[p+'silu',lin(y,'up_proj',l,p+'u')],p+'gu'); x=op('Add',[x,lin(p+'gu','down_proj',l,p+'d')],p+'out')
# Оценки слов — только после последней метки: по всему запросу это сотни мегабайт
x=op('Gather',[x,i64('end',-1)],'tail',axis=1)
lin(rms(x,'lm.norm.weight','fin'),'head',0,'logits')
V=h.make_tensor_value_info; H=T.FLOAT16
I=[V('inputs_embeds',H,[1,'n',2048]),V('seqlens_k',T.INT32,[1,1]),V('total_sequence_length',T.INT32,[1]),V('position_ids',T.INT64,[1,'n'])]+[V(f'past_key_values.{l}.{k}',H,[1,8,'room',128]) for l in range(28) for k in('key','value')]
O=[V('logits',H,[1,1,151936])]+[V(f'present.{l}.{k}',H,[1,8,'room',128]) for l in range(28) for k in('key','value')]
r=h.make_model(h.make_graph(N,'qwen3_asr_text',I,O,list(keep.values())),opset_imports=[h.make_opsetid('',17),h.make_opsetid(MS,1)],ir_version=9)
import os; d=os.path.basename(dst)+'_data'
if os.path.exists(dst+'_data'): os.remove(dst+'_data')
onnx.save(r,dst,save_as_external_data=True,all_tensors_to_one_file=True,location=d,size_threshold=1024); print('действий',len(N))
