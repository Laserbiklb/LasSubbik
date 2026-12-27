"""«Отделить голос от музыки»: проба и сверка BandIt v2.
  bandit.py вход <речь.f32> <смесь.f32> <голос.f32> [секунд]    — к речи добавить музыку (аккорды и удары), всё f32 стерео 48 кГц
  bandit.py эталон <модель.onnx> <смесь.f32> <ответ.f32>        — счёт через torch, как у авторов, с тем же шагом 4 с
  bandit.py сверка <голос.f32> <эталон.f32> <наш.f32> <смесь.f32>
"""
import sys
import numpy as np

rd = lambda p: np.fromfile(p, '<f4').reshape(-1, 2)
db = lambda a, b: 10 * np.log10((a.astype(float) ** 2).sum() / max(1e-20, ((a.astype(float) - b) ** 2).sum()))

if sys.argv[1] == 'вход':
    n = int(float(sys.argv[5]) * 48000) if len(sys.argv) > 5 else None
    v = rd(sys.argv[2])[:n].copy()
    v *= .25 / max(1e-9, np.abs(v).max())
    t = np.arange(len(v)) / 48000
    m = np.zeros((len(v), 2))
    for k, root in enumerate([110, 87.31, 130.81, 98]):    # смена аккорда каждые 2 с
        on = (t // 2 % 4) == k
        env = np.exp(-(t % 2) * 1.2)
        for j, r in enumerate([1, 1.26, 1.5, 2, 3, 4]):
            for h in range(1, 6):
                s = np.sin(2 * np.pi * root * r * h * t + j) * env / h * on
                m[:, 0] += s * (.6 + .4 * (j % 2)); m[:, 1] += s * (1 - .4 * (j % 2))
    beat = np.exp(-(t % .5) * 30) * np.sin(2 * np.pi * 55 * t) * 6 + np.random.default_rng(1).standard_normal(len(t)) * np.exp(-((t + .25) % .5) * 60) * 2
    m += beat[:, None]
    m *= .12 / np.sqrt((m ** 2).mean()) * np.sqrt((v ** 2).mean()) / .05
    (v + m).astype('<f4').tofile(sys.argv[3]); v.astype('<f4').tofile(sys.argv[4])
elif sys.argv[1] == 'эталон':
    import torch, onnxruntime as ort
    s = ort.InferenceSession(sys.argv[2], providers=['CPUExecutionProvider'])
    x = rd(sys.argv[3]).T
    C, P = 384000, 192000
    n = x.shape[1]
    k = -(-n // P) + 1
    idx = np.arange(-P, -P + (k - 1) * P + C) % (2 * n - 2)
    idx = np.where(idx < n, idx, 2 * n - 2 - idx)
    p, w, out = x[:, idx], np.hanning(C + 1)[:-1], np.zeros((2, len(idx)))
    win = torch.hann_window(2048, dtype=torch.float64)
    norm = float(win.pow(2).sum().sqrt())
    for i in range(k):
        c = torch.from_numpy(p[:, i * P:i * P + C].astype(np.float64))
        z = torch.stft(c, 2048, 512, window=win, center=True, pad_mode='reflect', return_complex=True) / norm      # каналы × частоты × кадры
        y = s.run(None, {'spec': torch.view_as_real(z.transpose(1, 2)).float().numpy()})[0]
        v = torch.istft(torch.view_as_complex(torch.from_numpy(y.astype(np.float64)).contiguous()) * norm, 2048, 512, window=win, center=True, length=C)
        out[:, i * P:i * P + C] += v.numpy() * w
    out[:, P:P + n].T.astype('<f4').tofile(sys.argv[4])
else:
    voice, ref, mine, mix = map(rd, sys.argv[2:6])
    print(f'против эталона: наибольшее отличие {np.abs(ref - mine).max():.2e}, {db(ref, mine):.1f} дБ; громкость эталона {np.abs(ref).max():.3f}')
    print(f'голос в смеси: {db(voice, mix):.1f} дБ, после отделения: {db(voice, mine):.1f} дБ')
