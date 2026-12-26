# «Стереть», «Хорошо»: ProPainter (S-Lab License 1.0, только некоммерческое использование) — в ONNX, частями.
#   python -I propainter.py вывод <папка с .pth> <куда>          — перевод
#   python -I propainter.py сверка <папка с .pth> <папка ONNX> <папка исходного кода> [cpu|dml]
# Почему частями: цепочка по кадрам любой длины идёт шагами со стороны программы, а кадры, посчитанные раз, не считаются снова.
# Чего нет в DirectML: сдвиговая свёртка собрана из GridSample, Fold и Unfold — из свёрток, окна внимания — из готовых таблиц мест.
import os, pickle, re, sys, types, collections
import numpy as np, torch, torch.nn as nn, torch.nn.functional as F

PARTS = ['raft_look', 'raft_move', 'fill_look', 'fill_back', 'fill_fore', 'fill_show', 'paint_look', 'paint_back', 'paint_fore', 'paint_join', 'paint_take', 'paint_draw', 'paint_show']


def weights(path):
    """В старом формате PyTorch — только таблицы чисел: чужой код из файла не выполняется"""
    ok = {('collections', 'OrderedDict'): collections.OrderedDict, ('torch._utils', '_rebuild_tensor_v2'): torch._utils._rebuild_tensor_v2}
    class U(pickle.Unpickler):
        def find_class(self, m, n):
            if (m, n) in ok: return ok[m, n]
            if m == 'torch' and re.fullmatch(r'(Float|Long)Storage', n): return getattr(torch, n)
            raise pickle.UnpicklingError(f'нельзя: {m}.{n}')
    try: d = torch.load(path, map_location='cpu', weights_only=True)
    except pickle.UnpicklingError:
        p = types.ModuleType('p'); p.Unpickler = U; p.load = lambda f, **k: U(f, **k).load(); p.UnpicklingError = pickle.UnpicklingError
        d = torch.load(path, map_location='cpu', weights_only=False, pickle_module=p)
    return {k.removeprefix('module.'): v.float() if v.is_floating_point() else v for k, v in d.items()}


def grid(h, w): return torch.stack(torch.meshgrid(torch.arange(w), torch.arange(h), indexing='xy'), -1).float()

def sample(x, at, mode='bilinear'):
    """at — места в точках x: … × 2, сначала x"""
    size = torch.stack([torch.as_tensor(x.shape[3]), torch.as_tensor(x.shape[2])]).float() - 1
    return F.grid_sample(x, 2 * at / size - 1, mode=mode, padding_mode='zeros', align_corners=True)

def warp(x, flow): return sample(x, grid(x.shape[2], x.shape[3])[None] + flow.permute(0, 2, 3, 1))

lrelu = lambda x, a=.2: F.leaky_relu(x, a)
conv = lambda a, b, k=3, s=1, p=1, **o: nn.Conv2d(a, b, k, s, p, **o)
act = lambda a=.2: nn.LeakyReLU(a)


# ---------------------------------------------------------------- RAFT: куда уехала каждая точка
class Res(nn.Module):
    def __init__(self, a, b, norm, s):
        super().__init__()
        self.conv1, self.conv2, self.norm1, self.norm2 = conv(a, b, 3, s), conv(b, b), norm(b), norm(b)
        self.downsample = nn.Sequential(conv(a, b, 1, s, 0), norm(b)) if s > 1 else nn.Identity()
    def forward(self, x):
        y = F.relu(self.norm2(self.conv2(F.relu(self.norm1(self.conv1(x))))))
        return F.relu(self.downsample(x) + y)

class Eye(nn.Module):
    def __init__(self, norm):
        super().__init__()
        self.conv1, self.norm1 = conv(3, 64, 7, 2, 3), norm(64)
        self.layer1, self.layer2, self.layer3 = [nn.Sequential(Res(a, b, norm, s), Res(b, b, norm, 1)) for a, b, s in ((64, 64, 1), (64, 96, 2), (96, 128, 2))]
        self.conv2 = conv(128, 256, 1, 1, 0)
    def forward(self, x): return self.conv2(self.layer3(self.layer2(self.layer1(F.relu(self.norm1(self.conv1(x)))))))

class Bag(nn.Module):
    def __init__(self, **m):
        super().__init__()
        for k, v in m.items(): setattr(self, k, v)

class Raft(nn.Module):
    def __init__(self):
        super().__init__()
        self.fnet, self.cnet = Eye(nn.InstanceNorm2d), Eye(nn.BatchNorm2d)
        gru = {f'conv{n}{i}': conv(384, 128, k, 1, p) for i, k, p in ((1, (1, 5), (0, 2)), (2, (5, 1), (2, 0))) for n in 'zrq'}
        self.update_block = Bag(encoder=Bag(convc1=conv(324, 256, 1, 1, 0), convc2=conv(256, 192), convf1=conv(2, 128, 7, 1, 3), convf2=conv(128, 64), conv=conv(256, 126)),
                                gru=Bag(**gru), flow_head=Bag(conv1=conv(128, 256), conv2=conv(256, 2)), mask=nn.Sequential(conv(128, 256), nn.ReLU(), conv(256, 576, 1, 1, 0)))

class RaftLook(nn.Module):
    def __init__(self, r): super().__init__(); self.r = r
    def forward(self, frame):
        c = self.r.cnet(frame)
        return self.r.fnet(frame), torch.tanh(c[:, :128]), F.relu(c[:, 128:])

class RaftMove(nn.Module):
    steps = 20
    def __init__(self, r):
        super().__init__()
        self.r = r
        d = torch.linspace(-4, 4, 9)
        self.register_buffer('near', torch.stack(torch.meshgrid(d, d, indexing='ij'), -1)[None])
        self.register_buffer('nine', torch.eye(9).view(9, 1, 3, 3))
    def forward(self, here, there, net, ctx):
        b, e = self.r.update_block, self.r.update_block.encoder
        h, w = here.shape[2], here.shape[3]
        c = torch.matmul(here.flatten(2).transpose(1, 2), there.flatten(2)) / 16
        c = c.view(-1, 1, h, w)
        levels = [c]
        for _ in range(3): levels.append(F.avg_pool2d(levels[-1], 2, 2))
        home = grid(h, w)[None]
        at = home
        for _ in range(self.steps):
            look = [sample(v, at.reshape(-1, 1, 1, 2) / 2 ** i + self.near).view(1, h, w, 81) for i, v in enumerate(levels)]
            corr = torch.cat(look, -1).permute(0, 3, 1, 2)
            flow = (at - home).permute(0, 3, 1, 2)
            y = F.relu(e.convc2(F.relu(e.convc1(corr))))
            f = F.relu(e.convf2(F.relu(e.convf1(flow))))
            x = torch.cat([ctx, F.relu(e.conv(torch.cat([y, f], 1))), flow], 1)
            for i in '12':
                z, r, q = (getattr(b.gru, f'conv{k}{i}') for k in 'zrq')
                hx = torch.cat([net, x], 1)
                k = torch.sigmoid(z(hx))
                net = (1 - k) * net + k * torch.tanh(q(torch.cat([torch.sigmoid(r(hx)) * net, x], 1)))
            at = at + b.flow_head.conv2(F.relu(b.flow_head.conv1(net))).permute(0, 2, 3, 1)
        # Крупнее в восемь раз: каждая точка — смесь девяти соседей
        mask = torch.softmax((.25 * b.mask(net)).view(1, 9, 64, h * w), 1)
        flow = 8 * (at - home).permute(0, 3, 1, 2)
        around = F.conv2d(flow.transpose(0, 1), self.nine, padding=1).view(2, 9, 1, h * w)
        up = (mask * around).sum(1).view(1, 128, h, w)       # по осям: x, y; внутри — 8 × 8
        return F.pixel_shuffle(up, 8)


# ---------------------------------------------------------------- сдвиговая свёртка
class Bent(nn.Module):
    """Свёртка 3 × 3, у которой каждая из девяти точек смотрит со своим сдвигом и весом; своя девятка у каждой из 16 групп каналов"""
    def __init__(self, a, b, c, reach):
        super().__init__()
        self.reach, self.a, self.b = reach, a, b
        self.weight, self.bias = nn.Parameter(torch.zeros(b, a, 3, 3)), nn.Parameter(torch.zeros(b))
        self.conv_offset = nn.Sequential(conv(c, b), act(.1), conv(b, b), act(.1), conv(b, b), act(.1), conv(b, 27 * 16))
        y, x = torch.meshgrid(torch.arange(3) - 1, torch.arange(3) - 1, indexing='ij')
        self.register_buffer('own', torch.stack([x, y], -1).reshape(1, 9, 1, 1, 2).float())
    def forward(self, x, cond, flow=None):
        a, (h, w) = self.a, (x.shape[2], x.shape[3])
        out = self.conv_offset(cond)
        off = full(self.reach * torch.tanh(out[:, :288])).view(16, 9, 2, h, w)       # сначала y, потом x
        off = off.flip(2).permute(0, 1, 3, 4, 2)
        at = grid(h, w)[None, None] + self.own + off
        if flow is not None: at = at + flow.permute(0, 2, 3, 1)[:, None]
        g = a // 16
        s = half(sample(full(x).view(16, g, h, w), at.reshape(16, 9 * h, w, 2)))
        s = s * torch.sigmoid(out[:, 288:]).view(16, 1, 9 * h, w)
        s = s.view(1, a * 9, h, w)
        return F.conv2d(s, self.weight.reshape(self.b, a * 9, 1, 1), self.bias)


# ---------------------------------------------------------------- движение под маской
class P3D(nn.Module):
    def __init__(self, a, b, s):
        super().__init__()
        self.b = b
        self.conv1 = nn.Sequential(nn.Conv3d(a, b, (1, 3, 3), (1, s, s), (0, 1, 1)), act())
        self.conv2 = nn.Sequential(nn.Conv3d(b, b, (3, 1, 1), 1, (2, 0, 0), (2, 1, 1)))
    def forward(self, x):
        """x: кадры × каналы × h × w. Свёртка по времени смотрит на кадр, на второй до него и второй после"""
        c = self.conv1[0]
        x = lrelu(F.conv2d(x, c.weight[:, :, 0], c.bias, c.stride[1:], c.padding[1:]))
        c = self.conv2[0]
        # Время — по вертикали, все точки кадра — в ряд: одна свёртка вместо склейки трёх копий
        t, b, h, w = x.shape
        y = F.conv2d(x.flatten(2).permute(1, 0, 2)[None], c.weight[..., 0], c.bias, 1, (2, 0), (2, 1))
        return y[0].permute(1, 0, 2).reshape(t, self.b, h, w)

class Up(nn.Module):
    def __init__(self, a, b): super().__init__(); self.conv = conv(a, b)
    def forward(self, x):
        # Вдвое крупнее с совпадающими углами: места — в полной точности
        return self.conv(half(F.interpolate(full(x), scale_factor=2, mode='bilinear', align_corners=True)))

class Fill(nn.Module):
    def __init__(self):
        super().__init__()
        self.downsample = nn.Sequential(nn.Conv3d(3, 32, (1, 5, 5), (1, 2, 2)))
        self.encoder1 = nn.Sequential(P3D(32, 32, 1), act(), P3D(32, 64, 2), act())
        self.encoder2 = nn.Sequential(P3D(64, 64, 1), act(), P3D(64, 128, 2), act())
        self.mid_dilation = nn.Sequential(*[x for d in (3, 2, 1) for x in (nn.Conv3d(128, 128, (1, 3, 3), 1, (0, d, d), (1, d, d)), act())])
        self.feat_prop_module = Bag(deform_align=Bag(backward_=Bent(256, 128, 384, 5), forward_=Bent(256, 128, 384, 5)), fusion=conv(256, 128, 1, 1, 0),
                                    backbone=Bag(backward_=nn.Sequential(conv(256, 128), act(.1), conv(128, 128)), forward_=nn.Sequential(conv(384, 128), act(.1), conv(128, 128))))
        self.decoder2 = nn.Sequential(conv(128, 128), act(), Up(128, 64), act())
        self.decoder1 = nn.Sequential(conv(64, 64), act(), Up(64, 32), act())
        self.upsample = nn.Sequential(conv(32, 32), act(), Up(32, 2))

class FillLook(nn.Module):
    """flow — движение с нулями под маской, кадры × 2; mask — кадры × 1. Кадр зависит от восьми соседей с каждой стороны"""
    def __init__(self, f): super().__init__(); self.f = f
    def forward(self, flow, mask):
        f = self.f
        c = f.downsample[0]
        x = lrelu(F.conv2d(F.pad(torch.cat([half(flow), half(mask)], 1), (2, 2, 2, 2), mode='replicate'), c.weight[:, :, 0], c.bias, 2))
        fine = f.encoder1(x)
        y = f.encoder2(fine)
        for m in f.mid_dilation: y = F.conv2d(y, m.weight[:, :, 0], m.bias, 1, m.padding[1:], m.dilation[1:]) if hasattr(m, 'weight') else m(y)
        return fine, y

class FillStep(nn.Module):
    """on — 0 на первом кадре цепочки: раньше ничего не было"""
    def __init__(self, f, name): super().__init__(); self.a, self.b = getattr(f.feat_prop_module.deform_align, name), getattr(f.feat_prop_module.backbone, name)
    def forward(self, now, last, prev, on, back=None):
        y = half(on) * self.a(torch.cat([last, prev], 1), torch.cat([last, now, prev], 1))
        return y + self.b(torch.cat([now, y] if back is None else [now, back, y], 1))

class FillShow(nn.Module):
    def __init__(self, f): super().__init__(); self.f = f
    def forward(self, fine, now, back, fore):
        f = self.f
        x = f.feat_prop_module.fusion(torch.cat([back, fore], 1)) + now
        return full(f.upsample(f.decoder1(f.decoder2(x) + fine)))


# ---------------------------------------------------------------- сам рисовальщик
class Attention(nn.Module):
    def __init__(self):
        super().__init__()
        self.key, self.query, self.value, self.proj = (nn.Linear(512, 512) for _ in range(4))
        self.pool_layer = nn.Conv2d(512, 512, 4, 4, groups=512)

class Block(nn.Module):
    parts = 4                                              # окна по очереди: иначе на 4 ГБ не помещается
    def __init__(self):
        super().__init__()
        self.attention, self.norm1, self.norm2 = Attention(), nn.LayerNorm(512), nn.LayerNorm(512)
        self.mlp = Bag(fc1=nn.Sequential(nn.Linear(512, 1960)), fc2=nn.Sequential(nn.GELU(), nn.Linear(1960, 512)))
    def heads(self, x, n): return x.reshape(n, -1, 4, 128).transpose(1, 2)
    def forward(self, x, turn, places, near, rest, order, high, wide):
        """x: кадры × места × 512; places — места с добивкой до целых окон, лишние показывают на пустое место в конце"""
        a, t = self.attention, x.shape[0]
        z = self.norm1(x)
        z = torch.cat([z, z[:, :1] * 0], 1)
        q, k, v = a.query(z), a.key(z), a.value(z)
        whole = z[:, places.reshape(-1)].reshape(t, places.shape[0], places.shape[1], 512).permute(0, 3, 1, 2)
        pool = a.pool_layer(whole).flatten(2).transpose(1, 2)
        pk, pv = a.key(pool)[turn], a.value(pool)[turn]
        ks, vs = k[turn], v[turn]
        s = ks.shape[0]
        out = []
        for i in range(self.parts):                        # окна, где есть что рисовать: смотрят на кадры turn: чётные и нечётные слои — по очереди
            part = near[i]
            m = part.shape[0]
            pq = q[:, part[:, :45].reshape(-1)].reshape(t, m, 45, 512).transpose(0, 1)
            def see(all_, few):
                y = all_[:, part.reshape(-1)].reshape(s, m, 193, 512).transpose(0, 1).reshape(m, s * 193, 512)
                return torch.cat([y, few.reshape(1, -1, 512).expand(m, -1, 512)], 1)
            qq, kk, vv = self.heads(pq, m), self.heads(see(ks, pk), m), self.heads(see(vs, pv), m)
            y = torch.matmul(torch.softmax(torch.matmul(qq * (128 ** -.5), kk.transpose(2, 3)), -1), vv)
            out.append(y.transpose(1, 2).reshape(m, t, 45, 512).transpose(0, 1).reshape(t, m * 45, 512))
        u, side = rest.shape[0], []                        # остальные — только на себя
        for c in self.cuts(t):
            n = c.stop - c.start
            own = lambda y: self.heads(y[c][:, rest.reshape(-1)].reshape(n * u, 45, 512), n * u)
            y = torch.matmul(torch.softmax(torch.matmul(own(q) * (128 ** -.5), own(k).transpose(2, 3)), -1), own(v))
            side.append(y.transpose(1, 2).reshape(n, u * 45, 512))
        out.append(torch.cat(side))
        x = x + a.proj(torch.cat(out, 1)[:, order])
        return torch.cat([self.agree(x[c], high, wide) for c in self.cuts(t)])
    def cuts(self, t): return [slice(t * i // self.parts, t * (i + 1) // self.parts) for i in range(self.parts)]
    def agree(self, x, high, wide):
        """Соседние места договариваются через общую картинку: квадраты 7 × 7 складываются в неё со средним на стыках и вырезаются снова.
        По высоте и ширине это порознь, поэтому — умножение на таблицы cuts_of. Кадры друг от друга не зависят — по нескольку"""
        t, nh, nw = x.shape[0], high.shape[0] // 7, wide.shape[0] // 7
        y = self.mlp.fc1[0](self.norm2(x)).reshape(t, nh, nw, 40, 7, 7).permute(0, 3, 1, 4, 2, 5).reshape(t * 40, nh * 7, nw * 7)
        mean = lambda m: (m / m.sum(0, keepdim=True)).transpose(0, 1)
        y = torch.matmul(torch.matmul(mean(high), y), mean(wide).transpose(0, 1))
        y = torch.matmul(torch.matmul(high, y), wide.transpose(0, 1))
        return x + self.mlp.fc2(y.reshape(t, 40, nh, 7, nw, 7).permute(0, 2, 4, 1, 3, 5).reshape(t, nh * nw, 1960))

def cuts_of(n):
    """Какую точку стороны n видит каждая из семи точек каждого места: места через три, края — за картинкой"""
    m = np.zeros((((n - 1) // 3 + 1) * 7, n), np.float32)
    for i in range(len(m)):
        at = i // 7 * 3 + i % 7 - 3
        if 0 <= at < n: m[i, at] = 1
    return torch.from_numpy(m)

def size_of(h): return torch.div(h - 1, 3, rounding_mode='floor') + 1 if torch.is_tensor(h) else (h - 1) // 3 + 1

class Paint(nn.Module):
    def __init__(self):
        super().__init__()
        sizes = [(5, 64, 2, 1), (64, 64, 1, 1), (64, 128, 2, 1), (128, 256, 1, 1), (256, 384, 1, 1), (640, 512, 1, 2), (768, 384, 1, 4), (640, 256, 1, 8), (512, 128, 1, 1)]
        self.encoder = Bag(layers=nn.ModuleList([x for a, b, s, g in sizes for x in (conv(a, b, 3, s, groups=g), act())]))
        self.decoder = nn.Sequential(Up(128, 128), act(), conv(128, 64), act(), Up(64, 64), act(), conv(64, 3))
        self.ss, self.sc = Bag(embedding=nn.Linear(6272, 512)), Bag(embedding=nn.Linear(512, 6272), bias_conv=conv(128, 128))
        back = lambda: nn.Sequential(conv(258, 128), act(), conv(128, 128))
        self.feat_prop_module = Bag(deform_align=Bag(backward_1=Bent(128, 128, 261, 3), forward_1=Bent(128, 128, 261, 3)), backbone=Bag(backward_1=back(), forward_1=back()), fuse=back())
        self.transformers = Bag(transformer=nn.Sequential(*[Block() for _ in range(8)]))

class PaintLook(nn.Module):
    """frame −1…1, под маской — перенесённое; mask — что рисуем; left — куда не перенеслось ничего"""
    def __init__(self, p): super().__init__(); self.p = p
    def forward(self, frame, mask, left):
        out, first = half(torch.cat([frame, mask, left], 1)), None
        for i, m in enumerate(self.p.encoder.layers):
            if i == 8: first = out
            if i > 8 and i % 2 == 0:
                g, (h, w) = (1, 2, 4, 8, 1)[(i - 8) // 2], (first.shape[2], first.shape[3])
                out = torch.cat([first.view(1, g, 256 // g, h, w), out.view(1, g, out.shape[1] // g, h, w)], 2).view(1, 256 + out.shape[1], h, w)
            out = m(out)
        return out

class PaintStep(nn.Module):
    """flow — куда смотреть за прошлым шагом цепочки, check — встречное движение; оба в исходном размере. on — 0 на первом кадре"""
    def __init__(self, p, name): super().__init__(); self.a, self.b = getattr(p.feat_prop_module.deform_align, name), getattr(p.feat_prop_module.backbone, name)
    def forward(self, now, last, flow, check, masks, on):
        flow, check = (F.avg_pool2d(x[:, :, 1:-1, 1:-1], 2, 4) / 4 for x in (flow, check))      # в четыре раза мельче: середина каждого квадрата 4 × 4
        there = warp(check, flow)
        sq = lambda x: (x * x).sum(1, keepdim=True)
        fit = half((sq(flow + there) < .01 * (sq(flow) + sq(there)) + .5).float())
        moved = half(warp(full(last), flow))
        y = self.a(last, torch.cat([now, moved, half(flow), fit, masks], 1), flow)
        y = half(on) * y + half(1 - on) * now
        return y + self.b(torch.cat([now, y, masks], 1))

class PaintJoin(nn.Module):
    def __init__(self, p): super().__init__(); self.f = p.feat_prop_module.fuse
    def forward(self, now, back, fore, masks): return self.f(torch.cat([back, fore, masks], 1)) + now

class PaintTake(nn.Module):
    """Из признаков кадра — места: квадраты 7 × 7 через три точки"""
    def __init__(self, p):
        super().__init__()
        e = p.ss.embedding
        self.take, self.bias = nn.Parameter(e.weight.view(512, 128, 7, 7)), e.bias
    def forward(self, now): return F.conv2d(now, self.take, self.bias, 3, 3).flatten(2).transpose(1, 2)

class PaintDraw(nn.Module):
    """Один слой из восьми. seats — кадры × места × 512: сначала соседние, потом опорные. Таблицы считают places() и cuts_of().
    Числа слоя — тоже вход (paint_draw.bin, слой за слоем): видеокарта отдаёт память только после вызова, и восемь слоёв подряд на 4 ГБ не помещаются"""
    def __init__(self, p):
        super().__init__()
        self.all = p.transformers.transformer
        self.names = [k for k, _ in self.all[0].named_parameters()]
        self.__dict__['block'] = None
    def numbers(self, i): return [dict(self.all[i].named_parameters())[k].data for k in self.names]
    def forward(self, seats, turn, high, wide, places, near, rest, order, *w):
        import copy
        b = copy.deepcopy(self.all[0]) if self.block is None else self.block
        self.__dict__['block'] = b                          # мимо учёта PyTorch: таблицы здесь чужие
        for k, v in zip(self.names, w):
            *way, last = k.split('.')
            m = b
            for x in way: m = getattr(m, x)
            m._parameters.pop(last, None)
            object.__setattr__(m, last, v)
        return b.forward(seats, turn, places, near, rest, order, high, wide)

class PaintShow(nn.Module):
    """Из мест — обратно в признаки и в точки. По кадру: одиннадцать кадров разом занимают больше двух гигабайт"""
    def __init__(self, p):
        super().__init__()
        self.p = p
        e = p.sc.embedding
        self.give, self.bias = nn.Parameter(e.weight.t().reshape(512, 128, 7, 7)), nn.Parameter(e.bias.view(1, 128, 7, 7))
    def forward(self, now, seats):
        h, w = now.shape[2], now.shape[3]
        x = seats.transpose(1, 2).reshape(1, 512, size_of(h), size_of(w))
        y = F.conv_transpose2d(x, self.give, stride=3) + F.conv_transpose2d(x[:1, :1] * 0 + 1, self.bias, stride=3)
        return full(torch.tanh(self.p.decoder(now + self.p.sc.bias_conv(y[:, :, 3:3 + h, 3:3 + w]))))


def places(h, w, holes):
    """h, w — размер признаков (кадр / 4); holes — кадры × h × w, где рисуем. Окна 5 × 9, вокруг каждого — сдвинутые на (±3, ±5)"""
    nh, nw = (h - 1) // 3 + 1, (w - 1) // 3 + 1
    wh, ww = -(-nh // 5), -(-nw // 9)
    H, W = wh * 5, ww * 9
    at = np.full((H, W), nh * nw, np.int64)
    at[:nh, :nw] = np.arange(nh * nw).reshape(nh, nw)
    cut = lambda a: a.reshape(wh, 5, ww, 9).transpose(0, 2, 1, 3).reshape(wh * ww, 45)
    yy, xx = np.mgrid[:5, :9]
    keys = [cut(at)]
    for sy, sx in ((-3, -5), (-3, 5), (3, -5), (3, 5)):
        inside = ((yy < 2) if sy < 0 else (yy >= 3)) & ((xx < 4) if sx < 0 else (xx >= 5))       # эти места уже есть в самом окне
        keys.append(cut(np.roll(at, (sy, sx), (0, 1)))[:, ~inside.reshape(-1)])
    keys = np.concatenate(keys, 1)
    # Место занято, если под ним есть дыра: квадрат 7 × 7 вокруг каждой третьей точки
    pad = np.pad(holes.max(0), 3)
    busy = np.zeros((H, W), bool)
    for y in range(nh):
        for x in range(nw): busy[y, x] = pad[y * 3:y * 3 + 7, x * 3:x * 3 + 7].max() > 0
    busy = busy.reshape(wh, 5, ww, 9).any((1, 3)).reshape(-1)
    near, rest = np.nonzero(busy)[0], np.nonzero(~busy)[0]
    near = np.concatenate([near, np.repeat(near[-1:], -len(near) % 4)])      # поровну на четыре части
    if not len(rest): rest = near[:1]
    where = np.full(wh * ww, -1, np.int64)
    where[rest] = np.arange(len(rest)) + len(near)
    where[near] = np.arange(len(near))
    order = np.zeros(nh * nw, np.int64)
    for i in range(wh * ww):
        c = keys[i, :45]
        ok = c < nh * nw
        order[c[ok]] = where[i] * 45 + np.nonzero(ok)[0]
    return at, keys[near].reshape(4, -1, 193), keys[rest, :45], order


# ---------------------------------------------------------------- точность
class Mark(torch.autograd.Function):
    """Здесь меняется точность: при счёте ничего не делает, при переводе в половинную становится Cast"""
    @staticmethod
    def forward(ctx, x, to): return x.clone()
    @staticmethod
    def symbolic(g, x, to): return g.op('las::Mark', x, to_i=to).setType(x.type())
marking = [False]
half = lambda x: Mark.apply(x, 10) if marking[0] else x
full = lambda x: Mark.apply(x, 1) if marking[0] else x


def build(src):
    r, f, p = Raft(), Fill(), Paint()
    r.load_state_dict(weights(src + '/raft-things.pth'), strict=False)
    old = weights(src + '/raft-things.pth')
    miss = set(r.state_dict()) - set(old)
    assert not miss, miss
    for m, name in ((f, 'recurrent_flow_completion'), (p, 'ProPainter')):
        d = weights(f'{src}/{name}.pth')
        mine = {k for k in m.state_dict() if not k.endswith('.own')}
        assert not mine - set(d), (name, sorted(mine - set(d))[:5])
        lost = {k for k in d if k not in mine and not k.startswith('edgeDetector') and not k.endswith('valid_ind_rolled')}
        assert not lost, (name, sorted(lost)[:5])
        m.load_state_dict({k: v for k, v in d.items() if k in mine}, strict=False)
    all_ = {'raft_look': RaftLook(r), 'raft_move': RaftMove(r), 'fill_look': FillLook(f), 'fill_back': FillStep(f, 'backward_'), 'fill_fore': FillStep(f, 'forward_'), 'fill_show': FillShow(f),
            'paint_look': PaintLook(p), 'paint_back': PaintStep(p, 'backward_1'), 'paint_fore': PaintStep(p, 'forward_1'), 'paint_join': PaintJoin(p), 'paint_take': PaintTake(p), 'paint_draw': PaintDraw(p), 'paint_show': PaintShow(p)}
    return {k: v.eval().requires_grad_(False) for k, v in all_.items()}


# ---------------------------------------------------------------- порядок счёта — тот же, что в программе (src/neuro/painter)
def warp_np(x, flow, nearest=False): return sample(x, grid(x.shape[2], x.shape[3])[None] + flow.permute(0, 2, 3, 1), 'nearest' if nearest else 'bilinear')

def carry(frames, holes, fore, back):
    """Перенос фона по движению, ближайшая точка: сначала с конца к началу, потом с начала к концу"""
    n = len(frames)
    sq = lambda x: (x * x).sum(1, keepdim=True)
    on = lambda x: (x > .1).float()
    for order, move, check in ((range(n - 1, -1, -1), fore, back), (range(n), back, fore)):
        x, m, last, hole = list(frames), list(holes), None, None
        for i in order:
            if last is not None:
                k = i if move is fore else i - 1
                f, c = move[k:k + 1], check[k:k + 1]
                there = warp_np(c, f)
                fit = (sq(f + there) < .01 * (sq(f) + sq(there)) + .5).float()
                clean = 1 - on(warp_np(hole, f))
                take = on(m[i] * fit * clean)
                x[i] = take * warp_np(last, f, True) + (1 - take) * x[i]
                m[i] = on(m[i] * (1 - fit * clean))
            last, hole = x[i], m[i]
        frames, holes = x, m
    return torch.cat(frames), torch.cat(holes)

def far_of(own, n):
    """Опорные кадры — каждый десятый. Всего кадров чётно, если выходит: чётные и нечётные слои тогда одного размера. Лишний — между десятыми"""
    far = [i for i in range(0, n, 10) if i not in own]
    if (len(own) + len(far)) % 2:
        more = [i for i in range(5, n, 10) if i not in own]
        if more: far = sorted(far + more[:1])
        elif far: far.pop()
    return far

def paint(run, frames, holes, layers):
    """frames — n × 3 × H × W, −1…1; holes — n × 1 × H × W, 0 или 1, уже расширенные. run(часть, **таблицы)"""
    n, _, H, W = frames.shape
    seen = [run('raft_look', frame=x[None]) for x in frames]
    move = lambda a, b: run('raft_move', here=seen[a][0], there=seen[b][0], net=seen[a][1], ctx=seen[a][2])[0]
    flows = [torch.cat([move(i, i + 1) for i in range(n - 1)]), torch.cat([move(i + 1, i) for i in range(n - 1)])]
    del seen
    done = []
    for flow, hole, flip in ((flows[0], holes[:-1], False), (flows[1], holes[1:], True)):
        if flip: flow, hole = flow.flip(0), hole.flip(0)
        fine, now = run('fill_look', flow=flow * (1 - hole), mask=hole)
        none, ways = torch.zeros_like(now[:1]), {}
        for name, order in (('fill_back', range(n - 2, -1, -1)), ('fill_fore', range(n - 1))):
            out, last, prev = {}, none, none
            for k, i in enumerate(order):
                more = {} if name == 'fill_back' else {'back': ways['fill_back'][i]}
                out[i] = run(name, now=now[i:i + 1], last=last, prev=prev, on=torch.tensor([float(k > 0)]), **more)[0]
                last, prev = out[i], last if k else none
            ways[name] = out
        full_ = torch.cat([run('fill_show', fine=fine[i:i + 1], now=now[i:i + 1], back=ways['fill_back'][i], fore=ways['fill_fore'][i])[0] for i in range(n - 1)])
        full_ = full_ * hole + flow * (1 - hole)
        done.append(full_.flip(0) if flip else full_)
    fore, back = done
    moved, left = carry([x[None] for x in frames * (1 - holes)], [x[None] for x in holes], fore, back)
    moved = frames * (1 - holes) + moved * holes
    look = [run('paint_look', frame=moved[i:i + 1], mask=holes[i:i + 1], left=left[i:i + 1])[0] for i in range(n)]
    small = torch.cat([holes, left], 1)[:, :, ::4, ::4]
    out = [None] * n
    for f in range(0, n, 5):
        own = list(range(max(0, f - 5), min(n, f + 6)))
        refs = far_of(own, n)
        ways = {}
        for name, order, a, b, d in (('paint_back', own[::-1], fore, back, 0), ('paint_fore', own, back, fore, 1)):
            last = None
            for i in order:
                now = look[i] if name == 'paint_back' else ways['paint_back', i]
                k = min(max(i - d, 0), n - 2)
                last = run(name, now=now, last=now if last is None else last, flow=a[k:k + 1], check=b[k:k + 1], masks=small[i:i + 1], on=torch.tensor([float(last is not None)]))[0]
                ways[name, i] = last
        feats = [run('paint_join', now=look[i], back=ways['paint_back', i], fore=ways['paint_fore', i], masks=small[i:i + 1])[0] for i in own] + [look[i] for i in refs]
        at, near, rest, order = (torch.from_numpy(x) for x in places(H // 4, W // 4, small[own, 0].numpy()))
        got = torch.cat([run('paint_take', now=x)[0] for x in feats])
        for i in range(8): got = run('paint_draw', seats=got, turn=torch.arange(i % 2, len(feats), 2), high=cuts_of(H // 4), wide=cuts_of(W // 4), places=at, near=near, rest=rest, order=order, **{f'w{k}': v for k, v in enumerate(layers(i))})[0]
        for j, i in enumerate(own):
            y = run('paint_show', now=feats[j], seats=got[j:j + 1])[0][0].float()
            y = torch.floor((y + 1) / 2 * 255)
            y = y * holes[i] + torch.round((frames[i] + 1) / 2 * 255) * (1 - holes[i])
            out[i] = y if out[i] is None else torch.floor((out[i] + y) / 2)
    return torch.stack(out), dict(raft=flows, flows=done, moved=moved, left=left)


def scene(n, h, w):
    """Пробный ролик: пёстрый фон едет, на нём неподвижная плашка, которую надо стереть"""
    y, x = torch.meshgrid(torch.arange(h + 200.), torch.arange(w + 400.), indexing='ij')
    big = torch.stack([.5 * torch.sin(x / a + torch.sin(y / b)) + .4 * torch.sin(y / c + x / 50) for a, b, c in ((23, 17, 13), (31, 11, 19), (17, 29, 9))])
    clean = torch.stack([big[:, i // 2:i // 2 + h, 3 * i:3 * i + w] for i in range(n)])
    holes = torch.zeros(n, 1, h, w)
    holes[:, :, h // 2:h // 2 + h // 5, w // 4:w // 4 * 3] = 1
    clean = torch.round((clean + 1) * 127.5) / 127.5 - 1
    return clean, torch.where(holes > 0, torch.full_like(clean, .9), clean), holes

def original(code, src, frames, holes):
    """Те же шаги исходным кодом"""
    sys.path.insert(0, code)
    import contextlib, io
    from unittest.mock import MagicMock
    for x in ('cv2', 'scipy', 'scipy.ndimage', 'matplotlib', 'matplotlib.pyplot', 'imageio'):       # чтение файлов и рисунки: для счёта не нужны
        try: __import__(x)
        except ImportError: sys.modules[x] = MagicMock()
    with contextlib.redirect_stdout(io.StringIO()):
        from model.modules.flow_comp_raft import RAFT
        from model.recurrent_flow_completion import RecurrentFlowCompleteNet
        from model.propainter import InpaintGenerator
        import argparse
        a = argparse.Namespace(small=False, mixed_precision=False, alternate_corr=False)
        a._get_kwargs = lambda: [('alternate_corr', False)]
        r, f, p = RAFT(a), RecurrentFlowCompleteNet(), InpaintGenerator(init_weights=False)
        r.load_state_dict(weights(src + '/raft-things.pth')); f.load_state_dict(weights(src + '/recurrent_flow_completion.pth')); p.load_state_dict(weights(src + '/ProPainter.pth'))
    r.eval(); f.eval(); p.eval()
    n, _, H, W = frames.shape
    raft = [r(frames[:-1], frames[1:], iters=20)[1][None], r(frames[1:], frames[:-1], iters=20)[1][None]]
    x, m = frames[None], holes[None]
    got, _ = f.forward_bidirect_flow(raft, m)
    flows = f.combine_flow(raft, got, m)
    moved, left = p.img_propagation(x * (1 - m), flows, m, 'nearest')
    moved, left = x * (1 - m) + moved.view(1, n, 3, H, W) * m, left.view(1, n, 1, H, W)
    out = [None] * n
    for k in range(0, n, 5):
        own = list(range(max(0, k - 5), min(n, k + 6)))
        ids = own + far_of(own, n)
        y = p(moved[:, ids], (flows[0][:, own[:-1]], flows[1][:, own[:-1]]), m[:, ids], left[:, ids], len(own))[0]
        for i, v in zip(own, y):
            v = torch.floor((v + 1) / 2 * 255) * holes[i] + torch.round((frames[i] + 1) / 2 * 255) * (1 - holes[i])
            out[i] = v if out[i] is None else torch.floor((out[i] + v) / 2)
    return torch.stack(out), dict(raft=[x[0] for x in raft], flows=[x[0] for x in flows], moved=moved[0], left=left[0])

def compare(a, b, holes, clean):
    (x, s), (y, t) = a, b
    for k in ('raft', 'flows'):
        print(k, *('среднее %.5f худшее %.4f' % ((u - v).abs().mean(), (u - v).abs().max()) for u, v in zip(s[k], t[k])))
    print('перенос: другие точки %.5f %%, осталось %d и %d' % (100 * (s['moved'] - t['moved']).abs().amax(1).gt(.01).float().mean(), s['left'].sum(), t['left'].sum()))
    m = holes.expand_as(x) > 0
    d = (x - y)[m]
    psnr = lambda e: 10 * np.log10(255 ** 2 / max(float((e ** 2).mean()), 1e-9))
    print('под маской, уровней из 255: среднее %.3f худшее %d; %.1f дБ' % (d.abs().mean(), d.abs().max(), psnr(d)))
    c = torch.round((clean + 1) * 127.5)[m]
    print('с настоящим фоном: у нас %.2f дБ, у оригинала %.2f дБ' % (psnr(x[m] - c), psnr(y[m] - c)))

HALF = ('fine', 'now', 'back', 'fore', 'last', 'prev', 'masks', 'seats', 'high', 'wide')        # эти таблицы ходят между частями в половинной точности

def example(name, m=None):
    h, w = 160, 240
    z = lambda c, k=1, n=1: torch.zeros(n, c, h // k, w // k)
    if name == 'raft_look': return dict(frame=z(3)), ['here', 'net', 'ctx']
    if name == 'raft_move': return dict(here=z(256, 8), there=z(256, 8), net=z(128, 8), ctx=z(128, 8)), ['flow']
    if name == 'fill_look': return dict(flow=z(2, n=7), mask=z(1, n=7)), ['fine', 'now']
    if name in ('fill_back', 'fill_fore'): return dict(now=z(128, 8), last=z(128, 8), prev=z(128, 8), on=torch.ones(1), **({} if name == 'fill_back' else {'back': z(128, 8)})), ['out']
    if name == 'fill_show': return dict(fine=z(64, 4), now=z(128, 8), back=z(128, 8), fore=z(128, 8)), ['flow']
    if name == 'paint_look': return dict(frame=z(3), mask=z(1), left=z(1)), ['now']
    if name in ('paint_back', 'paint_fore'): return dict(now=z(128, 4), last=z(128, 4), flow=z(2), check=z(2), masks=z(2, 4), on=torch.ones(1)), ['out']
    if name == 'paint_join': return dict(now=z(128, 4), back=z(128, 4), fore=z(128, 4), masks=z(2, 4)), ['out']
    if name == 'paint_take': return dict(now=z(128, 4)), ['out']
    if name == 'paint_show': return dict(now=z(128, 4), seats=torch.zeros(1, 280, 512)), ['frame']
    hole = np.zeros((1, h // 4, w // 4)); hole[0, 12:20, 20:40] = 1
    at, near, rest, order = (torch.from_numpy(x) for x in places(h // 4, w // 4, hole))
    return dict(seats=torch.zeros(8, 280, 512), turn=torch.arange(0, 8, 2), high=cuts_of(h // 4), wide=cuts_of(w // 4), places=at, near=near, rest=rest, order=order, **{f'w{i}': v for i, v in enumerate(m.numbers(0))}), ['out']

def export(src, to, only=None):
    import importlib.util, time
    spec = importlib.util.spec_from_file_location('tapnext', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tapnext.py'))
    tap = importlib.util.module_from_spec(spec); spec.loader.exec_module(tap)
    os.makedirs(to, exist_ok=True)
    for name, m in build(src).items():
        if only and name not in only: continue
        began = time.time()
        ins, outs = example(name, m)
        small = not name.startswith('raft')
        marking[0] = small
        axes = {k: {i: f'{k}{i}' for i in range(v.ndim) if i > 1 or i == 0 and name in ('fill_look', 'paint_draw') or k == 'seats' and i == 1} for k, v in ins.items() if v.ndim > 1 and k not in ('high', 'wide', 'places', 'near', 'rest') and not k[1:].isdigit()}
        axes.update({k: {i: f'{k}{i}' for i in d} for k, d in (('high', (0, 1)), ('wide', (0, 1)), ('places', (0, 1)), ('near', (1,)), ('rest', (0,)), ('order', (0,)), ('turn', (0,))) if k in ins})
        axes.update({k: {i: f'{k}{i}_' for i in (0, 2, 3)} for k in outs})
        file, raw = os.path.join(to, name + '.onnx'), os.path.join(to, name + '.raw')
        torch.onnx.export(m, tuple(ins.values()) if name == 'paint_draw' else (ins,), raw, input_names=list(ins), output_names=outs, opset_version=17, dynamo=False, dynamic_axes=axes)
        marking[0] = False
        if small: tap.halved(raw, file, HALF + tuple(k for k in ins if k[1:].isdigit()))
        else: os.replace(raw, file)
        if os.path.exists(raw): os.remove(raw)
        if name == 'paint_draw':
            with open(os.path.join(to, 'paint_draw.bin'), 'wb') as b:
                for i in range(8):
                    for v in m.numbers(i): b.write(v.half().numpy().tobytes())
        print(name, os.path.getsize(file), '%.0f с' % (time.time() - began), flush=True)

if __name__ == '__main__' and sys.argv[1] == 'вывод':
    torch.set_grad_enabled(False)
    export(sys.argv[2], sys.argv[3], sys.argv[4:])

if __name__ == '__main__' and sys.argv[1] == 'сверка':
    # Файлы ONNX на процессоре против исходного кода
    import onnxruntime as ort, time
    torch.set_grad_enabled(False)
    nets, spent = {}, collections.Counter()
    def run(name, **t):
        if name not in nets: nets[name] = ort.InferenceSession(f'{sys.argv[3]}/{name}.onnx', providers=['CPUExecutionProvider'])
        began = time.time()
        kinds = {i.name: i.type for i in nets[name].get_inputs()}
        y = nets[name].run(None, {k: (v.half() if '16' in kinds[k] else v).numpy() for k, v in t.items()})
        spent[name] += time.time() - began
        return [torch.from_numpy(x).float() for x in y]
    clean, frames, holes = scene(int(sys.argv[5]), 160, 240)
    blob = np.fromfile(f'{sys.argv[3]}/paint_draw.bin', np.float16)
    s_ = ort.InferenceSession(f'{sys.argv[3]}/paint_draw.onnx', providers=['CPUExecutionProvider'])
    shapes = [i.shape for i in s_.get_inputs() if i.name[1:].isdigit()]
    size = len(blob) // 8
    def layers(i):
        out, at = [], i * size
        for d in shapes: k = int(np.prod(d)); out.append(torch.from_numpy(blob[at:at + k].reshape(d).copy())); at += k
        return out
    a = paint(run, frames, holes, layers)
    print(' '.join(f'{k} {v:.1f}' for k, v in spent.items()))
    compare(a, original(sys.argv[4], sys.argv[2], frames, holes), holes, clean)

def dilated(holes):
    k = torch.tensor([[0., 1, 0], [1, 1, 1], [0, 1, 0]])[None, None]
    for _ in range(4): holes = (F.conv2d(holes, k, padding=1) > 0).float()
    return holes

if __name__ == '__main__' and sys.argv[1] == 'вход':
    # вход <файл> <кадров> <высота> <ширина>: пробный ролик для painter_tests
    n, h, w = map(int, sys.argv[3:6])
    _, frames, holes = scene(n, h, w)
    with open(sys.argv[2], 'wb') as f:
        f.write(np.array([n, w, h], np.int32).tobytes())
        f.write(torch.round((frames + 1) * 127.5).byte().permute(0, 2, 3, 1).numpy().tobytes())
        f.write(holes.byte().numpy().tobytes())

if __name__ == '__main__' and sys.argv[1] == 'выход':
    # выход <файл> <кадров> <высота> <ширина> [<папка с .pth> <папка исходного кода>]: что насчитала программа
    torch.set_grad_enabled(False)
    n, h, w = map(int, sys.argv[3:6])
    clean, frames, holes = scene(n, h, w)
    ours = torch.from_numpy(np.fromfile(sys.argv[2], np.uint8).reshape(n, h, w, 3).copy()).permute(0, 3, 1, 2).float()
    m = holes.expand_as(ours) > 0
    db = lambda e: 10 * np.log10(255 ** 2 / max(float((e ** 2).mean()), 1e-9))
    c = torch.round((clean + 1) * 127.5)
    print('с настоящим фоном %.2f дБ' % db((ours - c)[m]))
    if len(sys.argv) > 6:
        theirs, _ = original(sys.argv[7], sys.argv[6], frames, dilated(holes))
        print('у оригинала %.2f дБ; между собой %.1f дБ, худшее %d' % (db((theirs - c)[m]), db((ours - theirs)[m]), (ours - theirs).abs().max()))

if __name__ == '__main__' and sys.argv[1] == 'разбор':
    import time
    torch.set_grad_enabled(False)
    parts = build(sys.argv[2])
    clean, frames, holes = scene(int(sys.argv[4]), 160, 240)
    def run(name, **t):
        y = parts[name](**t)
        return y if isinstance(y, tuple) else (y,)
    t = time.time(); a = paint(run, frames, holes, parts['paint_draw'].numbers); print('части %.0f с' % (time.time() - t))
    t = time.time(); b = original(sys.argv[3], sys.argv[2], frames, holes); print('оригинал %.0f с' % (time.time() - t))
    compare(a, b, holes, clean)
