"""«Сильная» чистка: Voice Isolator 1.5 целиком в ONNX — звук 8 с на входе, голос на выходе. Избирательный проход — свой слой (src/neuro/statescan).
  isolator.py <папка chistka> <куда.onnx> [16]     — перевести; 16 — веса половинной точности
  isolator.py <папка chistka> <голос.wav> <куда.f32> эталон   — первые 8 с кодом авторов
"""
import os, sys
import numpy as np
import torch, torch.nn as nn, torch.nn.functional as F

R, W, H, N = 48000, 2048, 480, 384000
base = sys.argv[1]
sys.path[:0] = [base + '/src-inworld/src', os.path.dirname(os.path.abspath(__file__))]
from inworld import voice_isolation as vi
from inworld.voice_isolation import model as M


class Scan(torch.autograd.Function):
    @staticmethod
    def forward(c, u, p, w, b, r, d, back): return torch.zeros_like(u)
    @staticmethod
    def symbolic(g, u, p, w, b, r, d, back):
        y = g.op('las::StateScan', u, p, w, b, r, d, backwards_i=int(back)); y.setType(u.type()); return y


def mamba(m, x, back):                                    # x — строки × кадры × ширина; back — с конца, без переворота
    u, z = m.in_proj(x).chunk(2, dim=-1)
    k = m.conv1d.kernel_size[0] - 1
    w = m.conv1d.weight.flip(-1) if back else m.conv1d.weight
    u = F.silu(F.conv1d(F.pad(u.transpose(1, 2), (0, k) if back else (k, 0)), w, m.conv1d.bias, groups=m.conv1d.groups)).transpose(1, 2)
    y = Scan.apply(u, m.x_proj(u), m.dt_proj.weight.T, m.dt_proj.bias, -torch.exp(m.A_log.float()) * 1.4426950408889634, m.D, back)
    return m.out_proj(y * F.silu(z))


def both(b, x): return b.norm(b.output_proj(torch.cat((mamba(b.forward_blocks, x, False) + x, mamba(b.backward_blocks, x, True) + x), -1)))


def attend(q, k, v, exclusive):
    a = torch.softmax(torch.matmul(q, k.transpose(-1, -2)) / q.shape[-1] ** .5, -1)
    o = torch.matmul(a, v)
    return M.exclusive(o, v) if exclusive else o


class Whole(nn.Module):
    def __init__(self, m):
        super().__init__(); self.m = m
        w = torch.hann_window(W, dtype=torch.float64); t = torch.arange(W, dtype=torch.float64); k = torch.arange(W // 2 + 1, dtype=torch.float64)[:, None]
        a = 2 * np.pi * k * t / W; f = torch.cat([torch.cos(a), -torch.sin(a)])
        two = torch.full((W // 2 + 1, 1), 2., dtype=torch.float64); two[0] = two[-1] = 1
        self.register_buffer('there', (f * w).float()[:, None]); self.register_buffer('back', (f * torch.cat([two, two]) * w / W).float()[:, None])
        frames = N // H + 1; env = torch.zeros((frames - 1) * H + W, dtype=torch.float64)
        for i in range(frames): env[i * H:i * H + W] += w ** 2
        self.register_buffer('env', (1 / env[W // 2:W // 2 + N]).float()[None, None])
        cos, sin = M.rope_tables(frames, m.config.width // m.config.num_heads, 'cpu', torch.float32)
        self.register_buffer('cos', cos); self.register_buffer('sin', sin); self.frames = frames

    def parts(self, f, x, groups):                        # строки друг от друга не зависят: по частям нужно меньше памяти. У прохода части равные: 46 = 2 × 23, 801 = 9 × 89
        n = int(x.shape[0]); step = -(-n // groups)
        return torch.cat([f(x[i:min(n, i + step)]) for i in range(0, n, step)], 0)

    def time(self, b, x):
        n, f, w = map(int, x.shape); h = b.attn.num_heads
        y = b.norm1(x); q, k, v = b.attn.qkv(y).view(n, f, 3, h, w // h).permute(2, 0, 3, 1, 4).unbind(0)
        o = attend(M.apply_rope(q, self.cos, self.sin), M.apply_rope(k, self.cos, self.sin), v, b.attn.exclusive)
        x = x + b.attn.proj(o.transpose(1, 2).reshape(n, f, w))
        return x + b.ffn(b.norm2(x))

    def band(self, b, x):
        n, f, w = map(int, x.shape); h = b.self_attn.num_heads
        q, k, v = F.linear(b.norm1(x), b.self_attn.in_proj_weight, b.self_attn.in_proj_bias).view(n, f, 3, h, w // h).permute(2, 0, 3, 1, 4).unbind(0)
        x = x + b.self_attn.out_proj(attend(q, k, v, b.exclusive).transpose(1, 2).reshape(n, f, w))
        return x + b.linear2(F.gelu(b.linear1(b.norm2(x))))

    def forward(self, x):                                 # 1 × N
        m = self.m; e = m.edges; nb, fr, wd = len(e), self.frames, m.config.width
        s = F.conv1d(F.pad(x[:, None], (W // 2, W // 2), mode='reflect'), self.there, stride=H)
        c = torch.stack([s[:, :W // 2 + 1], s[:, W // 2 + 1:]], -1).transpose(1, 2)       # 1 × кадры × частоты × 2
        z = torch.stack([enc(c[:, :, a:b].flatten(2)) for (a, b), enc in zip(e, m.encoders)], 1)
        z = (z + m.band_embedding[None, :, None] + m.policy_embedding.weight[0])[0]        # полосы × кадры × ширина
        for b in m.blocks:
            if isinstance(b, M.DualPathMamba):
                z = self.parts(lambda q: q + both(b.time_mamba, q), z, 2); z = self.parts(lambda q: q + both(b.freq_mamba, q), z.transpose(0, 1), 9).transpose(0, 1)
            else:
                z = self.parts(lambda q: self.time(b.time_transformer, q), z, 8); z = self.parts(lambda q: self.band(b.band_transformer, q), z.transpose(0, 1), 4).transpose(0, 1)
        d = m.denoise_decoder; k, a = d.condition(d.controls).chunk(2, -1); z = z * (1 + k) + a
        r = torch.cat([h(z[i]).view(fr, e[i][1] - e[i][0], 4) for i, h in enumerate(d.heads)], 1)          # кадры × частоты × 4
        c = c[0]; re, im = c[..., 0], c[..., 1]
        q = 2 * torch.tanh(r[..., :2]); t = torch.tanh(r[..., 2:])
        size = torch.clamp(torch.sqrt((t * t).sum(-1, keepdim=True)), min=1); mag = torch.sqrt(re * re + im * im)[..., None]
        t = t / size * (m.config.correction_bound * mag)
        o = torch.cat([re * q[..., 0] - im * q[..., 1] + t[..., 0], re * q[..., 1] + im * q[..., 0] + t[..., 1]], 1).T[None]
        y = F.conv_transpose1d(o, self.back, stride=H)[:, :, W // 2:W // 2 + N] * self.env
        return x + y[:, 0]


torch.set_num_threads(6)
v = vi.VoiceIsolator(base + '/inworld/denoiser.safetensors', device='cpu', fast_scan=False); m = v.model.eval().float()
if sys.argv[-1] == 'эталон':
    import soundfile as sf
    x, r = sf.read(sys.argv[2], dtype='float32', always_2d=True); x = np.resize(x.mean(1), N); np.stack([x, x], 1).tofile(sys.argv[3] + '.in')
    with torch.inference_mode(): y = m(torch.from_numpy(x)[None])[0].numpy()
    np.stack([y, y], 1).astype('float32').tofile(sys.argv[3])
else:
    to = sys.argv[2]
    with torch.inference_mode(False), torch.no_grad():
        torch.onnx.export(Whole(m).eval(), (torch.zeros(1, N),), to, opset_version=17, input_names=['sound'], output_names=['voice'], custom_opsets={'las': 1}, dynamo=False)
    from half import half
    half(to, sys.argv[-1] == '16', ('there', 'back'))
    print(os.path.getsize(to) / 1e6, 'МБ')
