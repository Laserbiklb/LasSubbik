"""«Бережная» чистка: MossFormer2 SE 48K целиком в ONNX — звук 4 с на входе, звук 4 с на выходе.
  moss.py <папка chistka> <куда.onnx>        — перевести
  moss.py <папка chistka> <куда.onnx> сверка <голос.wav>   — сравнить с кодом авторов
Спектры считаются свёртками: такие слои есть у любой видеокарты. Шум, который авторы подмешивают к входу, здесь всегда один и тот же.
"""
import os, sys, types
import numpy as np
import torch, torchaudio
import torch.nn as nn, torch.nn.functional as F

R, W, H, N = 48000, 1920, 384, 192000
base, to = sys.argv[1:3]
sys.path[:0] = [base + '/src-moss/clearvoice/clearvoice/models', os.path.dirname(os.path.abspath(__file__))]
from mossformer2_se.mossformer2_se_wrapper import MossFormer2_SE_48K


def net():
    m = MossFormer2_SE_48K(None).eval()
    c = torch.load(base + '/mossformer/last_best_checkpoint.pt', map_location='cpu', weights_only=True)
    c = c.get('model', c); own = m.state_dict()
    c = {next((k for k in (n, n.replace('module.', ''), 'module.' + n, 'model.' + n) if k in own), n): w for n, w in c.items()}
    miss = m.load_state_dict(c, strict=False); assert not miss.missing_keys and not miss.unexpected_keys, miss
    return m


def waves(size, bins, window=None):                       # косинусы и минус синусы: свёртка с ними — преобразование Фурье
    t = torch.arange(W, dtype=torch.float64); k = torch.arange(bins, dtype=torch.float64)[:, None]
    a = 2 * np.pi * k * t / size
    r = torch.cat([torch.cos(a), -torch.sin(a)])
    return (r * window if window is not None else r)


class Whole(nn.Module):
    def __init__(self, m):
        super().__init__(); self.m = m
        w = torch.hamming_window(W, periodic=False, dtype=torch.float64)
        # Как в kaldi: убрать постоянную составляющую кадра, предыскажение 0,97, окно, спектр 2048
        pre = torch.eye(W, dtype=torch.float64); pre[torch.arange(1, W), torch.arange(W - 1)] = -.97; pre[0, 0] = 1 - .97
        dc = torch.eye(W, dtype=torch.float64) - 1. / W
        self.register_buffer('look', ((waves(2048, 1024) * w) @ pre @ dc).float()[:, None])
        mel, _ = torchaudio.compliance.kaldi.get_mel_banks(60, 2048, R, 20., 0., 100., -500., 1.)
        self.register_buffer('mel', mel.float().T)                       # 1024 × 60
        self.register_buffer('there', waves(W, 961, w).float()[:, None])
        # Обратно: половинный спектр, края без пары
        k = torch.full((961, 1), 2., dtype=torch.float64); k[0] = k[-1] = 1
        back = torch.cat([waves(W, 961)[:961] * k, waves(W, 961)[961:] * k]) * w / W
        self.register_buffer('back', back.float()[:, None])
        env = torch.zeros(N, dtype=torch.float64)
        for i in range((N - W) // H + 1): env[i * H:i * H + W] += w ** 2
        self.register_buffer('env', (1 / env).float()[None, None])
        self.register_buffer('dust', torch.randn(1, 1, N, generator=torch.Generator().manual_seed(1)))
        self.register_buffer('slope', torch.tensor([-2., -1, 0, 1, 2])[None, None] / 10)

    def deltas(self, x):                                  # 1 × 60 × кадры
        return F.conv1d(F.pad(x, (2, 2), mode='replicate').transpose(0, 1), self.slope).transpose(0, 1)

    def forward(self, x):                                 # 1 × N
        x = x[:, None] * 32768
        p = F.conv1d(x + self.dust, self.look, stride=H) ** 2
        p = p[:, :1024] + p[:, 1024:]
        f = torch.log(torch.clamp(torch.matmul(p.transpose(1, 2), self.mel), min=1.1920928955078125e-07))
        d = self.deltas(f.transpose(1, 2)); dd = self.deltas(d)
        mask = self.m.model(torch.cat([f, d.transpose(1, 2), dd.transpose(1, 2)], 2))[-1].transpose(1, 2)
        s = F.conv1d(x, self.there, stride=H) * torch.cat([mask, mask], 1)
        return (F.conv_transpose1d(s, self.back, stride=H) * self.env)[:, 0] / 32768


if __name__ == '__main__':
    torch.manual_seed(1); torch.set_num_threads(6)
    m = net(); w = Whole(m).eval()
    if len(sys.argv) > 3:
        import soundfile as sf, onnxruntime as ort, time
        x, r = sf.read(sys.argv[4], dtype='float32', always_2d=True); x = np.resize(x.mean(1), N)
        a = torch.from_numpy(x) * 32768
        def part(a):
            f = torchaudio.compliance.kaldi.fbank(a[None], dither=1., frame_length=40., frame_shift=8., num_mel_bins=60, sample_frequency=R, window_type='hamming')
            d = torchaudio.functional.compute_deltas(f.T); dd = torchaudio.functional.compute_deltas(d)
            z = torch.hamming_window(W, periodic=False)
            s = torch.stft(a, W, H, W, center=False, window=z, return_complex=True)
            return torch.istft(s * m.model(torch.cat([f, d.T, dd.T], 1)[None])[-1][0].T, W, H, W, window=z, center=False, length=N).numpy() / 32768
        db = lambda a, b: 10 * np.log10((a ** 2).sum() / max(1e-20, ((a - b) ** 2).sum()))
        with torch.inference_mode():
            y1, y2, y3 = part(a), part(a), w(torch.from_numpy(x)[None])[0].numpy()
        o = ort.SessionOptions(); o.intra_op_num_threads = 6
        s = ort.InferenceSession(to, o, providers=['CPUExecutionProvider']); t = time.time()
        y4 = s.run(None, {s.get_inputs()[0].name: x[None]})[0][0]
        print(f'авторы с собой (свой шум каждый раз) {db(y1, y2):.1f} дБ; наш с авторами {db(y1, y3):.1f}; ONNX с нашим {db(y3, y4):.1f}; ONNX {time.time() - t:.1f} с на 4 с звука')
    else:
        with torch.inference_mode():
            torch.onnx.export(w, (torch.zeros(1, N),), to, opset_version=17, input_names=['sound'], output_names=['voice'], dynamo=False)
        from half import half
        half(to, True, ('look', 'there', 'back', 'mel'))
        print(os.path.getsize(to) / 1e6, 'МБ')
