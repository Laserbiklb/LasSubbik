# DirectML не считает Reshape с пометкой allowzero (её ставит PyTorch). Пустых сторон у нас там нет — пометка снимается.
import sys,onnx
for f in sys.argv[1:]:
    m=onnx.load(f,load_external_data=False); n=0
    for x in m.graph.node:
        for a in [a for a in x.attribute if x.op_type=='Reshape' and a.name=='allowzero']: x.attribute.remove(a); n+=1
    onnx.save(m,f); print(f.split('/')[-1],'снято',n)
