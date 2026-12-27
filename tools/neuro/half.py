"""Веса половинной точности в готовом ONNX: файл вдвое меньше, считает по-прежнему в полной."""
import numpy as np
import onnx
from onnx import numpy_helper as nh, helper as oh, TensorProto as T


def half(path, on, keep=()):                             # keep — таблицы, которым нужна полная точность
    g = onnx.load(path); new = []
    del g.graph.value_info[:]                             # переводчик пишет всем проходам одни и те же размеры
    for i in list(g.graph.initializer) if on else []:
        a = nh.to_array(i)
        if a.dtype != np.float32 or a.size < 4096 or np.abs(a).max() > 60000 or i.name.split('.')[-1] in keep: continue
        g.graph.initializer.remove(i); g.graph.initializer.append(nh.from_array(a.astype('float16'), i.name + '_16')); new.append(oh.make_node('Cast', [i.name + '_16'], [i.name], to=T.FLOAT))
    for n in reversed(new): g.graph.node.insert(0, n)
    onnx.save(g, path)
