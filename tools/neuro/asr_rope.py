# В готовой сборке Qwen3-ASR место слова считается с половинной точностью: после 2048-й метки соседние места сливаются.
# Считаем его с обычной точностью; веса не меняются, правится только маленький файл .onnx.
import sys,onnx,numpy as np
from onnx import helper as h,numpy_helper as nh,TensorProto as T
src,dst=sys.argv[1:]; m=onnx.load(src,load_external_data=False); g=m.graph; by={o:x for x in g.node for o in x.output}
exact=(1/1000000**(np.arange(0,128,2,dtype=np.float64)/128)).astype(np.float32); done=0
cos,sin=[next(x for x in g.node if x.op_type==k) for k in('Cos','Sin')]; assert cos.input[0]==sin.input[0]
for mul in {id(by[i]):by[i] for i in by[cos.input[0]].input}.values():
    assert mul.op_type=='Mul'
    for i in mul.input:
        x=by[i]; a=x.attribute[0]
        if x.op_type=='Cast': a.i=T.FLOAT
        else:
            old=nh.to_array(a.t).astype(np.float32); assert old.shape==(64,) and np.allclose(old,exact,rtol=2e-2,atol=1e-6),abs(old/exact-1).max(); a.t.CopyFrom(nh.from_array(exact,a.t.name)); done+=1
new=[]
for x in g.node:
    new.append(x)
    if x is cos or x is sin or x.op_type in('Cos','Sin'):
        o=x.output[0]; x.output[0]=o+'_exact'; new.append(h.make_node('Cast',[o+'_exact'],[o],to=T.FLOAT16))
del g.node[:]; g.node.extend(new)
for v in [v for v in g.value_info if v.name in(cos.input[0],*by[cos.input[0]].input)]: g.value_info.remove(v)
onnx.save(m,dst); print('исправлено частот',done)
