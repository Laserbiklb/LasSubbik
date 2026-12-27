"""«Улучшить голос»: сравнение нейросетей чистки. Веса и код авторов — в папке chistka, записи людей в репозиторий не кладутся.
  chistka.py проба <голос.wav> <папка>                 — испортить чистый голос: шум, гул, эхо; рядом чистый и «только эхо»
  chistka.py inworld|mossformer|dpdfnet <папка chistka> <откуда> <куда> [часть имени]   — обработать все записи папки
  chistka.py счёт <папка пробы> <папка ответов>        — сколько лишнего осталось, дБ
"""
import os, sys, time
import numpy as np
import soundfile as sf
from scipy import signal

R = 48000


def load(p):
    x, r = sf.read(p, dtype='float32', always_2d=True)
    x = x.mean(1)
    return x if r == R else signal.resample_poly(x, R, r).astype('float32')


def sisdr(ref, x):
    n = min(len(ref), len(x)); ref, x = ref[:n].astype(float), x[:n].astype(float)
    a = (ref * x).sum() / (ref ** 2).sum()
    return 10 * np.log10(((a * ref) ** 2).sum() / max(1e-20, ((a * ref - x) ** 2).sum()))


what = sys.argv[1]
if what == 'проба':
    v = load(sys.argv[2])[:R * 12]; to = sys.argv[3]; os.makedirs(to, exist_ok=True)
    v *= .08 / np.sqrt((v[np.abs(v) > .01] ** 2).mean())
    g, t = np.random.default_rng(7), np.arange(len(v)) / R
    air = signal.lfilter([1], [1, -.97], g.standard_normal(len(v)))                      # вентилятор
    air = air / air.std() * .02
    hum = sum(np.sin(2 * np.pi * 50 * k * t) / k for k in range(1, 9)) * .012            # гул сети
    n = int(.7 * R); room = g.standard_normal(n) * 10 ** (-3 * np.arange(n) / (.6 * R)); room[:int(.004 * R)] = 0   # эхо 0,6 с
    echo = v + signal.fftconvolve(v, room / np.sqrt((room ** 2).sum()) * .7)[:len(v)]
    for name, x in dict(чистый=v, шум=v + air, гул=v + hum, эхо=echo, всё=echo + air + hum).items():
        sf.write(f'{to}/{name}.wav', x.astype('float32'), R, subtype='FLOAT')
elif what == 'счёт':
    a, b = sys.argv[2:4]; v, echo = load(a + '/чистый.wav'), load(a + '/эхо.wav')
    for n in ('чистый', 'шум', 'гул', 'эхо', 'всё'):
        x, y = load(f'{a}/{n}.wav'), load(f'{b}/{n}.wav')
        s = f'{n:7} до {sisdr(v, x):5.1f}, после {sisdr(v, y):5.1f} дБ'
        if n in ('эхо', 'всё'): s += f'; если эхо считать своим: до {sisdr(echo, x):5.1f}, после {sisdr(echo, y):5.1f}'
        print(s)
else:
    base, src, dst = sys.argv[2:5]; os.makedirs(dst, exist_ok=True)
    import torch
    torch.set_num_threads(int(os.environ.get('LAS_THREADS', 3))); torch.manual_seed(1)
    if what == 'inworld':
        sys.path.insert(0, base + '/src-inworld/src')
        from inworld import voice_isolation as vi
        m = vi.VoiceIsolator(base + '/inworld/denoiser.safetensors', device='cpu', fast_scan=False)
        def run(x): return np.asarray(m.isolate(torch.from_numpy(x), R)).reshape(-1)
    elif what == 'mossformer':
        import torchaudio, types
        sys.path.insert(0, base + '/src-moss/clearvoice/clearvoice/models')
        from mossformer2_se.mossformer2_se_wrapper import MossFormer2_SE_48K
        m = MossFormer2_SE_48K(None).eval()
        c = torch.load(base + '/mossformer/last_best_checkpoint.pt', map_location='cpu', weights_only=True)
        c = c.get('model', c); own = m.state_dict()
        c = {next((k for k in (n, n.replace('module.', ''), 'module.' + n, 'model.' + n) if k in own), n): w for n, w in c.items()}
        miss = m.load_state_dict(c, strict=False); assert not miss.missing_keys and not miss.unexpected_keys, miss
        w = torch.hamming_window(1920, periodic=False)
        def part(a):
            f = torchaudio.compliance.kaldi.fbank(a[None], dither=1., frame_length=40., frame_shift=8., num_mel_bins=60, sample_frequency=R, window_type='hamming')
            d = torchaudio.functional.compute_deltas(f.T); dd = torchaudio.functional.compute_deltas(d)
            mask = m.model(torch.cat([f, d.T, dd.T], 1)[None])[-1]
            s = torch.stft(a, 1920, 384, 1920, center=False, window=w, return_complex=True)
            return torch.istft(s * mask[0].T, 1920, 384, 1920, window=w, center=False, length=len(a))
        def run(x):                                           # как у авторов: до 20 с целиком, дальше окна по 4 с с шагом 3 с
            a = torch.from_numpy(x) * 32768
            if len(a) <= 20 * R: return part(a).numpy() / 32768
            win, step, cut = 4 * R, 3 * R, R // 2
            k = max(0, -(-(len(a) - win) // step)); a = torch.cat([a, torch.zeros(win + k * step - len(a))]); out = torch.zeros(len(a))
            for i in range(k + 1):
                y = part(a[i * step:i * step + win]); b = cut if i else 0
                out[i * step + b:i * step + win] = y[b:]
            return out[:len(x)].numpy() / 32768
    else:
        import onnxruntime as ort
        o = ort.SessionOptions(); o.intra_op_num_threads = 1
        s = ort.InferenceSession(base + '/dpdfnet/dpdfnet8_48khz_hr.onnx', o, providers=['CPUExecutionProvider'])
        meta = s.get_modelmeta().custom_metadata_map; W = (s.get_inputs()[0].shape[-2] - 1) * 2; H = W // 2
        e, p = [np.array(meta[k].split(','), 'float32') for k in ('erb_norm_init', 'spec_norm_init')]
        zero = np.zeros(int(meta['state_size']), 'float32'); zero[:len(e)] = e; zero[len(e):len(e) + len(p)] = p
        q = np.sin(.5 * np.pi * np.sin(np.pi * (np.arange(W) + .5) / W) ** 2); wt = torch.from_numpy(q.astype('float32'))
        ins, outs = [i.name for i in s.get_inputs()], [i.name for i in s.get_outputs()]
        def run(x):
            a = torch.from_numpy(np.pad(x, (0, W)))
            f = torch.view_as_real(torch.stft(a, W, H, W, window=wt, center=True, pad_mode='reflect', return_complex=True).T.contiguous()).numpy()
            st, r = zero.copy(), []
            for t in range(len(f)):
                y, st = s.run(outs, {ins[0]: f[None, t:t + 1], ins[1]: st}); r.append(y[0])
            z = torch.view_as_complex(torch.from_numpy(np.concatenate(r)).contiguous()).T
            y = torch.istft(z, W, H, W, window=wt, center=True).numpy()[2 * W:]
            return np.pad(y, (0, max(0, len(x) - len(y))))[:len(x)]
    with torch.inference_mode():
        for n in sorted(os.listdir(src)):
            if not n.lower().endswith(('.wav', '.flac', '.mp3', '.ogg')) or (len(sys.argv) > 5 and sys.argv[5] not in n): continue
            x = load(f'{src}/{n}'); t = time.time(); y = run(x)
            sf.write(f'{dst}/{os.path.splitext(n)[0]}.wav', y, R, subtype='FLOAT')
            print(f'{what} {n}: {len(x) / R:.1f} с за {time.time() - t:.1f} с', flush=True)
