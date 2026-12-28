# SAM 3: кодировщику на видеокарте с 4 ГБ тесно. В четырёх слоях каждый участок кадра сравнивается с каждым:
# две таблицы по 0,9 ГБ. Здесь эти слои считаются частями — ответ тот же, веса не меняются и остаются в своём файле.
#   python sam3.py <vision_encoder_fp16.onnx> <куда> [частей]
import sys
import onnx
from onnx import helper, numpy_helper
import numpy as np

src, out, parts = sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 8
m = onnx.load(src, load_external_data=False)
g = m.graph
shape = {v.name: [d.dim_value for d in v.type.tensor_type.shape.dim] for v in g.value_info}
maker = {o: n for n in g.node for o in n.output}
users = {}
for n in g.node:
    for i in n.input:
        users.setdefault(i, []).append(n)
new, gone, count = {}, set(), 0
for s in [n for n in g.node if n.op_type == 'Softmax']:
    size = shape[s.input[0]][-1]
    if size < 5000:
        continue
    first, last = maker[s.input[0]], users[s.output[0]]
    assert first.op_type == 'MatMul' and len(users[first.output[0]]) == 1 and len(last) == 1 and last[0].op_type == 'MatMul' and size % parts == 0
    last = last[0]
    q, k, v, p = first.input[0], first.input[1], last.input[1], s.name + '/part'
    g.initializer.append(numpy_helper.from_array(np.full(parts, size // parts, 'int64'), p + '/sizes'))
    made = [helper.make_node('Split', [q, p + '/sizes'], [f'{p}{i}/q' for i in range(parts)], p + '/split', axis=2)]
    for i in range(parts):
        made += [helper.make_node('MatMul', [f'{p}{i}/q', k], [f'{p}{i}/a'], f'{p}{i}/a'), helper.make_node('Softmax', [f'{p}{i}/a'], [f'{p}{i}/s'], f'{p}{i}/s', axis=-1),
                 helper.make_node('MatMul', [f'{p}{i}/s', v], [f'{p}{i}/y'], f'{p}{i}/y')]
    made.append(helper.make_node('Concat', [f'{p}{i}/y' for i in range(parts)], [last.output[0]], p + '/join', axis=2))
    new[last.name] = made
    gone |= {first.name, s.name}
    count += 1
nodes = []
for n in g.node:
    if n.name not in gone:
        nodes += new.get(n.name, [n])
del g.node[:]
g.node.extend(nodes)
onnx.save(m, out)
print('слоёв по частям:', count)
