"""TAPNext++ (Google, Apache 2.0) в ONNX: один кадр за вызов, память — одной таблицей.

  tapnext.py export веса.pt куда        — tapnext.onnx (половинная точность) и полная tapnext_full.onnx
  tapnext.py check  веса.pt куда папка  — сверка с оригиналом; папка — где лежит пакет tapnet

Входы: frame [1,3,256,256] (−1…1), points [Q,2] — x и y в точках картинки 256×256, first — 1 на первом кадре,
state [12, 1024+Q, 4, 768] — на первом кадре нули; у tapnext.onnx она половинной точности, остальное везде float32. Выходы: spot [Q,2], seen [Q] (больше 0 — видна), sure [Q] (0…1), next — новая память.
"""
import sys, math, os
import numpy as np
import torch
from torch import nn
from torch.nn import functional as F

W, HEADS, DEPTH, SIDE, GRID = 768, 12, 12, 256, 32


def weights(path):
    c = torch.load(path, map_location='cpu', weights_only=True)
    c = c.get('state_dict', c)
    return {k.removeprefix('tapnext.'): v.float() for k, v in c.items()}


class Rms(nn.Module):
    def __init__(self, scale): super().__init__(); self.k = nn.Parameter(scale + 1)

    # Сумма квадратов в половинной точности переполняется: сперва делим на наибольшее
    def forward(self, x):
        m = x.abs().amax(-1, keepdim=True).clamp(min=1e-3)
        y = x / m
        return y / torch.sqrt((y * y).mean(-1, keepdim=True) + 1e-6) * self.k


class Norm(nn.Module):
    def __init__(self, w, b, eps): super().__init__(); self.w, self.b, self.eps, self.n = nn.Parameter(w), nn.Parameter(b), eps, int(w.numel())
    def forward(self, x): return F.layer_norm(x, (self.n,), self.w, self.b, self.eps)


class Lin(nn.Module):
    def __init__(self, w, b): super().__init__(); self.w, self.b = nn.Parameter(w.t().contiguous()), nn.Parameter(b)
    def forward(self, x): return torch.matmul(x, self.w) + self.b


class Blocks(nn.Module):
    """Двенадцать отдельных клеток вместо одной большой таблицы"""
    def __init__(self, w, b): super().__init__(); self.w, self.b = nn.Parameter(w), nn.Parameter(b)
    def forward(self, x):                                   # [n, 768]
        y = x.reshape(-1, HEADS, W // HEADS).transpose(0, 1)
        y = torch.matmul(y, self.w).transpose(0, 1) + self.b
        return y.reshape(-1, W)


def gelu(x): return F.gelu(x, approximate='tanh')


class Layer(nn.Module):
    def __init__(self, c, p):
        super().__init__()
        g = lambda n: c[p + n]
        lin = lambda n: Lin(g(n + '.weight'), g(n + '.bias'))
        r = 'ssm_block.recurrent_block.'
        self.n1, self.n2 = Rms(g('ssm_block.temporal_pre_norm.scale')), Rms(g('ssm_block.channel_pre_norm.scale'))
        self.ly, self.lx, self.lo = lin(r + 'linear_y'), lin(r + 'linear_x'), lin(r + 'linear_out')
        self.cw, self.cb = nn.Parameter(g(r + 'conv_1d.w')), nn.Parameter(g(r + 'conv_1d.b'))
        self.gi, self.ga = Blocks(g(r + 'rg_lru.input_gate.w'), g(r + 'rg_lru.input_gate.b')), Blocks(g(r + 'rg_lru.a_gate.w'), g(r + 'rg_lru.a_gate.b'))
        self.fade = nn.Parameter(-8. * F.softplus(g(r + 'rg_lru.a_param')))
        up, upb = g('ssm_block.mlp_block.ffw_up.w'), g('ssm_block.mlp_block.ffw_up.b')
        self.u0, self.u1 = Lin(up[0].t(), upb[0].reshape(-1)), Lin(up[1].t(), upb[1].reshape(-1))
        self.dn = lin('ssm_block.mlp_block.ffw_down')
        v = 'vit_block.'
        self.v1, self.v2 = Norm(g(v + 'ln_1.weight'), g(v + 'ln_1.bias'), 1e-6), Norm(g(v + 'ln_2.weight'), g(v + 'ln_2.bias'), 1e-6)
        a = v + 'self_attention.'
        self.qkv = Lin(g(a + 'in_proj_weight'), g(a + 'in_proj_bias'))
        self.out = lin(a + 'out_proj')
        self.m0, self.m1 = lin(v + 'mlp.0'), lin(v + 'mlp.3')

    def forward(self, x, state, first):                     # x [n,768], state [n,4,768]: память и три прошлых входа
        z = self.n1(x)
        y = gelu(self.ly(z))
        u = self.lx(z)
        line = torch.cat([state[:, 1:], u[:, None]], 1)
        u = (line * self.cw).sum(1) + self.cb
        fade = self.ga(u).sigmoid() * self.fade
        a = torch.exp(fade)
        # 1 − a² при слабом затухании в половинной точности теряет знаки: считаем через (1 − a)(1 + a)
        gain = first + (1 - first) * torch.sqrt(((1 - a) * (1 + a)).clamp(min=0))
        h = a * state[:, 0] + u * self.gi(u).sigmoid() * gain
        x = self.lo(h * y) + x
        z = self.n2(x)
        x = self.dn(gelu(self.u0(z)) * self.u1(z)) + x
        z = self.v1(x)
        q, k, v = [t.reshape(-1, HEADS, W // HEADS).transpose(0, 1)[None] for t in self.qkv(z).split(W, -1)]
        s = torch.softmax(torch.matmul(q / 8., k.transpose(-1, -2)), -1)
        x = self.out(torch.matmul(s, v)[0].transpose(0, 1).reshape(-1, W)) + x
        z = self.v2(x)
        return self.m1(F.gelu(self.m0(z))) + x, torch.cat([h[:, None], line[:, 1:]], 1)


class Head(nn.Module):
    def __init__(self, c, p):
        super().__init__()
        self.l = nn.ModuleList([Lin(c[f'{p}.{i}.weight'], c[f'{p}.{i}.bias']) for i in (0, 3, 6)])
        self.n = nn.ModuleList([Norm(c[f'{p}.{i}.weight'], c[f'{p}.{i}.bias'], 1e-5) for i in (1, 4)])
    def forward(self, x):
        for i in (0, 1): x = F.gelu(self.n[i](self.l[i](x)))
        return self.l[2](x)


class Tap(nn.Module):
    def __init__(self, c):
        super().__init__()
        self.mark = False
        self.pw, self.pb = nn.Parameter(c['lin_proj.weight']), nn.Parameter(c['lin_proj.bias'])
        self.place = nn.Parameter(c['image_pos_emb'].reshape(-1, W))
        self.ask, self.none = nn.Parameter(c['point_query_token'].reshape(1, W)), nn.Parameter(c['mask_token'].reshape(1, W))
        self.layers = nn.ModuleList([Layer(c, f'blocks.{i}.') for i in range(DEPTH)])
        self.norm = Norm(c['encoder_norm.weight'], c['encoder_norm.bias'], 1e-5)
        self.look, self.where = Head(c, 'visible_head'), Head(c, 'coordinate_head')
        w = 1. / (10000. ** (np.arange(W // 4) / (W // 4 - 1)))
        t = np.outer(np.arange(SIDE), w)
        # Место точки: таблица на каждую сторону; крайние строки — нули, как у grid_sample за краем
        t = np.concatenate([np.sin(t), np.cos(t)], 1).astype(np.float32)
        self.register_buffer('waves', torch.tensor(np.concatenate([np.zeros((1, W // 2), np.float32), t, np.zeros((1, W // 2), np.float32)])))
        self.register_buffer('ones', torch.tensor(np.concatenate([[0.], np.ones(SIDE), [0.]]).astype(np.float32)[:, None]))
        self.register_buffer('steps', torch.arange(SIDE).float())

    def side(self, v, small):                                      # v [Q]
        at = (v + .5).clamp(0, SIDE + .999)                 # место в таблице с нулевым краем
        i = at.floor().clamp(max=SIDE)
        k = small((at - i)[:, None])
        i = i.long()
        pick = lambda t: t[i] * (1 - k) + t[i + 1] * k
        return pick(self.waves), pick(self.ones)

    def axis(self, v):                                      # v [Q,256] → место и уверенность вокруг него
        top = v.argmax(-1, keepdim=True).float()
        p = torch.softmax(v * .5, -1) * ((self.steps - top).abs() <= 20).float()
        at = (p * self.steps).sum(-1, keepdim=True) / p.sum(-1, keepdim=True) + .5
        return at

    def forward(self, frame, points, first, state):
        small = (lambda t: Mark.apply(t, 10)) if self.mark else (lambda t: t)
        big = (lambda t: Mark.apply(t, 1)) if self.mark else (lambda t: t)
        frame, first = small(frame), small(first)
        v = F.conv2d(frame, self.pw, self.pb, stride=8).reshape(W, GRID * GRID).transpose(0, 1) + self.place
        (x, kx), (y, ky) = self.side(points[:, 0], small), self.side(points[:, 1], small)
        ask = self.ask + torch.cat([x * ky, y * kx], -1)
        x = torch.cat([v, ask * first + self.none * (1 - first)], 0)
        keep = []
        for l, s in zip(self.layers, state.unbind(0)):
            x, n = l(x, s, first)
            keep.append(n)
        x = self.norm(x)[GRID * GRID:]
        both = big(self.where(x))
        # Оригинал отвечает сначала y, потом x
        ly, lx = both[:, :SIDE], both[:, SIDE:]
        ay, ax = self.axis(ly), self.axis(lx)
        # Уверенность: сколько вероятности в круге радиуса 8 около ответа
        sy, sx = torch.softmax(ly, -1), torch.softmax(lx, -1)
        dy, dx = (self.steps + .5 - ay) ** 2, (self.steps + .5 - ax) ** 2
        inside = (dy[:, :, None] + dx[:, None, :] <= 64.0001).float()
        sure = torch.matmul(sy[:, None], torch.matmul(inside, sx[:, :, None]))[:, 0, 0]
        return torch.cat([ax, ay], -1), big(self.look(x))[:, 0], sure, torch.stack(keep)


def halved(src, to, small_in=('state',)):
    """Все таблицы — в половинную точность; места точек остаются в полной: до и после — Cast.
    Перевести сразу в половинной нельзя: процессор считает её в сотни раз медленнее"""
    import onnx
    from onnx import numpy_helper as nh, TensorProto as T
    m = onnx.load(src)
    g = m.graph
    made = {i.name: nh.to_array(i) for i in g.initializer}
    kind, const, nodes, extra = {i.name: i.type.tensor_type.elem_type for i in g.input}, {}, [], {}
    kind.update({k: T.FLOAT16 for k in small_in if k in kind})
    kind.update({k: nh.from_array(v[..., :0] if v.ndim else v).data_type for k, v in made.items()})
    for n in g.node:
        if n.op_type == 'Constant' and n.attribute[0].t.data_type == T.FLOAT: const[n.output[0]] = nh.to_array(n.attribute[0].t)
    stay = lambda x: x in made or x in const
    def small(x):
        v = made[x] if x in made else const[x]
        extra[x + '_h'] = np.clip(v, -65504, 65504).astype(np.float16)
        return x + '_h'
    inner = {'ConstantOfShape', 'Shape', 'ArgMax', 'Less', 'LessOrEqual', 'Greater', 'GreaterOrEqual', 'Equal', 'Not', 'And'}
    for n in g.node:
        if n.op_type == 'Mark': n.op_type, n.domain = 'Cast', ''
        elif n.op_type == 'Cast' and n.attribute[0].i == T.FLOAT and kind.get(n.input[0]) == T.FLOAT16: n.attribute[0].i = T.FLOAT16       # их расставляет сам перевод
        fl = [x for x in n.input if x and (x in const or kind.get(x) in (T.FLOAT, T.FLOAT16))]
        half = any(kind.get(x) == T.FLOAT16 for x in fl)
        # Своя таблица слоя без соседа в полной точности — тоже в половинную
        if not half and fl and all(x in made for x in fl) and n.op_type != 'Cast': half = 'steps' not in ' '.join(fl)
        if half and n.op_type != 'Cast':
            for i, x in enumerate(n.input):
                if x in fl and kind.get(x) != T.FLOAT16:
                    if not stay(x): raise SystemExit(f'{n.op_type} {n.name}: {x} в полной точности рядом с половинной')
                    n.input[i] = small(x)
        if n.op_type == 'Cast': out = n.attribute[0].i
        elif n.op_type == 'Constant': out = n.attribute[0].t.data_type
        elif n.op_type == 'Shape': out = T.INT64
        elif n.op_type == 'ArgMax': out = T.INT64
        elif n.op_type in inner: out = T.BOOL
        else: out = T.FLOAT16 if half else next((kind[x] for x in n.input if x in kind), T.FLOAT)
        for o in n.output: kind[o] = out
        nodes.append(n)
    used = {x for n in nodes for x in n.input}
    keep = [nh.from_array(v, k) for k, v in list(made.items()) + list(extra.items()) if k in used]
    del g.initializer[:]
    g.initializer.extend(keep)
    for v in list(g.input) + list(g.output): v.type.tensor_type.elem_type = kind[v.name]
    del g.value_info[:]
    keep = [o for o in m.opset_import if o.domain == '']
    del m.opset_import[:]
    m.opset_import.extend(keep)
    onnx.checker.check_model(m, full_check=True)
    onnx.save(m, to)


class Mark(torch.autograd.Function):
    """Здесь меняется точность: при счёте ничего не делает, в halved становится Cast"""
    @staticmethod
    def forward(ctx, x, to): return x.clone()
    @staticmethod
    def symbolic(g, x, to): return g.op('las::Mark', x, to_i=to).setType(x.type())


def export(src, to):
    import time
    began = time.time()
    m = Tap(weights(src)).eval().requires_grad_(False)
    os.makedirs(to, exist_ok=True)
    a = (torch.zeros(1, 3, SIDE, SIDE), torch.zeros(64, 2), torch.ones(1), torch.zeros(DEPTH, 1024 + 64, 4, W))
    full, half, raw = [os.path.join(to, x) for x in ('tapnext_full.onnx', 'tapnext.onnx', 'mark.onnx')]
    for f, mark in ((full, False), (raw, True)):
        m.mark = mark
        torch.onnx.export(m, a, f, input_names=['frame', 'points', 'first', 'state'], output_names=['spot', 'seen', 'sure', 'next'],
                          opset_version=17, dynamo=False, dynamic_axes={'points': {0: 'q'}, 'state': {1: 'n'}, 'spot': {0: 'q'}, 'seen': {0: 'q'}, 'sure': {0: 'q'}, 'next': {1: 'n'}})
    halved(raw, half)
    os.remove(raw)
    for f in (full, half): print(f, os.path.getsize(f))
    print('%.0f с' % (time.time() - began))


def clip(n, side=SIDE):
    """Пробный ролик: пёстрая картинка едет, крутится и растёт; где точка на самом деле — известно"""
    r = np.random.default_rng(5)
    big = sum(np.kron(r.random((48 // k, 48 // k, 3)), np.ones((k * 16, k * 16, 1))) / 3 for k in (1, 2, 4))
    yy, xx = np.mgrid[:side, :side] + .5
    out, ways = [], []
    for i in range(n):
        a, s, dx, dy = .012 * i, 1 + .006 * i, 1.4 * i, .7 * math.sin(i / 4) * 6
        c, d = math.cos(a) / s, math.sin(a) / s
        u, v = xx - 128 - dx, yy - 128 - dy
        px, py = c * u + d * v + 384, -d * u + c * v + 384
        out.append(big[np.clip(py, 0, 767).astype(int), np.clip(px, 0, 767).astype(int)].astype(np.float32) * 2 - 1)
        ways.append(lambda p, a=a, s=s, dx=dx, dy=dy: np.stack([s * (math.cos(a) * (p[:, 0] - 128) - math.sin(a) * (p[:, 1] - 128)) + 128 + dx, s * (math.sin(a) * (p[:, 0] - 128) + math.cos(a) * (p[:, 1] - 128)) + 128 + dy], 1))
    return out, ways


def check(src, to, orig):
    import onnxruntime as ort, time
    sys.path.insert(0, orig)
    from tapnet.tapnext import tapnext_torch
    from tapnet.tapnext.tapnext_torch_utils import tracker_certainty
    o = tapnext_torch.TAPNext(image_size=(SIDE, SIDE))
    o.load_state_dict(weights(src)); o.eval()
    n = int(sys.argv[5]) if len(sys.argv) > 5 else 10
    frames, ways = clip(n)
    g = np.linspace(70, 170, 8, dtype=np.float32)
    p = np.stack([np.tile(g, 8), np.repeat(g, 8)], 1)
    p[0] = [.2, 255.8]; p[1] = [300, 100]                   # у самого края и за ним
    query = torch.tensor(np.concatenate([np.zeros((64, 1), np.float32), p[:, ::-1]], 1)[None])
    ref, st = [], None
    with torch.no_grad():
        for f in frames:
            tr, lo, vi, st = o(torch.tensor(f)[None, None], query if st is None else None, st)
            ref.append((tr[0, 0].numpy()[:, ::-1], vi[0, 0, :, 0].numpy(), tracker_certainty(tr[0], lo[0])[0, :, 0].numpy()))
    for name in ('tapnext_full.onnx', 'tapnext.onnx'):
        if not os.path.exists(os.path.join(to, name)): continue
        s = ort.InferenceSession(os.path.join(to, name), providers=['CPUExecutionProvider'])
        t = np.float16 if 'full' not in name else np.float32
        state = np.zeros((DEPTH, 1088, 4, W), t)
        worst, right, began = [0, 0, 0], [], time.time()
        for i, f in enumerate(frames):
            a, b, c, state = s.run(None, {'frame': f.transpose(2, 0, 1)[None], 'points': p, 'first': np.array([i == 0], np.float32), 'state': state})
            # Точку на краю и за ним, и редкие ничьи между двумя вершинами не считаем
            worst = [max(w, float(np.sort(np.abs(x - y).reshape(64, -1).max(1)[2:])[-3])) for w, x, y in zip(worst, (a, b, c), ref[i])]
            right.append(float(np.linalg.norm(a[2:] - ways[i](p[2:]), axis=1).mean()))
        print(name, 'отличие: место %.4f, видна %.4f, уверенность %.4f' % tuple(worst), '| от правды: в среднем %.2f, последний %.2f точки' % (np.mean(right), right[-1]), '| %.0f мс на кадр' % ((time.time() - began) * 1000 / n))


if __name__ == '__main__':
    export(*sys.argv[2:4]) if sys.argv[1] == 'export' else check(*sys.argv[2:5])
