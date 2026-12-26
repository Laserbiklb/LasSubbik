# Сборка с половинной точностью -> такая же с обычной: процессор считает её во много раз быстрее. Восьмибитные веса не меняются.
import sys,onnx,numpy as np
from onnx import TensorProto as T,numpy_helper as h
src,dst=sys.argv[1:]; m=onnx.load(src); n=0
def fix(t):
    global n
    if t.data_type==T.FLOAT16: t.CopyFrom(h.from_array(h.to_array(t).astype(np.float32),t.name)); n+=1
def graph(g):
    for t in g.initializer: fix(t)
    for v in list(g.input)+list(g.output)+list(g.value_info):
        if v.type.tensor_type.elem_type==T.FLOAT16: v.type.tensor_type.elem_type=T.FLOAT
    for x in g.node:
        for a in x.attribute:
            if a.type==onnx.AttributeProto.TENSOR: fix(a.t)
            if a.type==onnx.AttributeProto.GRAPH: graph(a.g)
            if x.op_type=='Cast' and a.name=='to' and a.i==T.FLOAT16: a.i=T.FLOAT
        if x.op_type=='MatMulNBits' and not any(a.name=='accuracy_level' and a.i for a in x.attribute):
            for a in [a for a in x.attribute if a.name=='accuracy_level']: x.attribute.remove(a)
            x.attribute.append(onnx.helper.make_attribute('accuracy_level',4))
graph(m.graph); print('переведено таблиц',n)
import os; d=os.path.basename(dst)+'_data'
if os.path.exists(dst+'_data'): os.remove(dst+'_data')
onnx.save(m,dst,save_as_external_data=True,all_tensors_to_one_file=True,location=d,size_threshold=1024)
