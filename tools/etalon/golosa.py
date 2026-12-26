# Образцы для «Кто говорит»: группировка — исходным кодом pyannote.audio 4.0.0 (utils/vbx.py) и scipy, полосы — kaldi-native-fbank.
#   golosa.py <vbx.py> <куда>                       — golosa.txt и две таблицы .npz с придуманными числами, для автотеста
#   golosa.py <vbx.py> <папка модели> <речь.wav>    — рядом с речью .etalon.txt: настоящая модель целиком
import sys, wave, math, numpy as np, kaldi_native_fbank as knf
from scipy.cluster.hierarchy import linkage, fcluster
from scipy.spatial.distance import cdist
from scipy.optimize import linear_sum_assignment

ns = {}
exec(open(sys.argv[1], encoding='utf-8').read(), ns)
W, S, F = 160000, 16000, 589

def fbank(a):
    o = knf.FbankOptions()
    o.frame_opts.dither = 0; o.frame_opts.window_type = 'hamming'; o.frame_opts.samp_freq = 16000
    o.mel_opts.num_bins = 80; o.use_energy = False
    f = knf.OnlineFbank(o)
    f.accept_waveform(16000, (a.astype(np.float64) * 32768).tolist()); f.input_finished()
    return np.stack([f.get_frame(i) for i in range(f.num_frames_ready)])

def group(B, E, xt, pt, psi, n):
    c, d = len(B), E.shape[2]
    single = B.sum(2, keepdims=True) == 1
    T = E[((B * single).sum(1) >= .2 * F) & ~np.isnan(E).any(2)]
    first = np.zeros(len(T), int); R = np.ones((len(T), 1))
    if len(T) < 2:
        hard = np.zeros((c, 3), int); cen = T.mean(0, keepdims=True)
    else:
        N = T / np.linalg.norm(T, axis=1, keepdims=True)
        first = fcluster(linkage(N, method='centroid', metric='euclidean'), .6, criterion='distance') - 1
        # Номера — по порядку появления, как в программе: когда двое говорят вровень, главный — с меньшим номером
        seen = {}; first = np.array([seen.setdefault(v, len(seen)) for v in first])
        q, sp = ns['cluster_vbx'](first, pt(xt(T)), psi, Fa=.07, Fb=.8, maxIters=20)
        R = q[:, sp > 1e-7]; cen = R.T @ T / R.sum(0, keepdims=True).T
        soft = 2 - cdist(np.nan_to_num(E.reshape(-1, d), nan=1.), cen, metric='cosine').reshape(c, 3, -1)
        soft[B.sum(1) == 0] = soft.min() - 1
        hard = -2 * np.ones((c, 3), int)
        for i, co in enumerate(soft):
            for s, k in zip(*linear_sum_assignment(co, maximize=True)): hard[i, s] = k
    hard[B.sum(1) == 0] = -2
    K = max(1, hard.max() + 1); step, dur = 270 / 16000, 991 / 16000
    G = int(np.rint((10 + (c - 1) * 1.0) / step)) + 1
    cnt = np.zeros(G); over = np.zeros(G); A = np.zeros((G, K))
    for i in range(c):
        s0 = int(np.rint(i / step)); sl = slice(s0, min(G, s0 + F)); m = sl.stop - s0
        cnt[sl] += B[i, :m].sum(1); over[sl] += 1
        for k in range(K):
            if (hard[i] == k).any(): A[sl, k] += B[i, :m][:, hard[i] == k].max(1)
    num = np.minimum(np.rint(cnt / np.maximum(over, 1e-12)), 1)
    who = np.where(num > 0, A.argmax(1), -1); mid = np.arange(G) * step + dur / 2
    parts, s = [], 0
    for g in range(1, G + 1):
        if g == G or who[g] != who[s]:
            a, b = min(n, round(mid[s] * 16000)), min(n, round(mid[min(g, G - 1)] * 16000))
            if who[s] >= 0 and b > a: parts.append((a, b, int(who[s])))
            s = g
    return first, R, cen, parts

def write(f, B, E, got, n):
    first, R, cen, parts = got
    print('case', n, len(B), E.shape[2], file=f)
    for i in range(len(B)):
        bits = B[i] @ np.array([1, 2, 4]); at = np.concatenate([[0], np.flatnonzero(np.diff(bits)) + 1])
        print('window', len(at), *[f'{a} {bits[a]}' for a in at], file=f)
        for s in range(3):
            print('print', *([] if np.isnan(E[i, s]).any() else ['%.9g' % v for v in E[i, s]]), file=f)
    print('first', *first, file=f)
    print('share', R.shape[1], *['%.6g' % v for v in R.ravel()], file=f)
    for v in cen: print('person', *['%.7g' % x for x in v], file=f)
    for p in parts: print('part', *p, file=f)
    print('end', file=f)

def made(rng, people, windows, sure, tr, psi):
    d = people.shape[1]; B = np.zeros((windows, F, 3), int); E = np.full((windows, 3, d), np.nan)
    G = int((10 + windows) * 16000 / 270) + 2; line = np.zeros((G, len(people)), int); t = 20
    while t < G:                                   # по очереди, иногда вместе
        k = rng.integers(len(people)); m = int(rng.integers(20, 260)); line[t:t + m, k] = 1; t += m + int(rng.integers(-25, 60))
    for i in range(windows):
        part = line[int(np.rint(i * S / 270)):][:F]; order = rng.permutation(np.flatnonzero(part.any(0)))[:3]
        for s, k in enumerate(order):
            B[i, :, s] = part[:, k]
            E[i, s] = people[k] + rng.normal(0, sure if B[i, :, s].sum() > 150 else sure * 3, d)
    return B, E

if len(sys.argv) == 3:
    out = sys.argv[2]; rng = np.random.default_rng(5); d, e = 24, 8
    np.savez(out + '/golosa_transform.npz', mean1=rng.normal(0, .02, d), mean2=rng.normal(0, .05, e).astype(np.float32), lda=np.linalg.qr(rng.normal(size=(d, e)))[0].astype(np.float32))
    np.savez(out + '/golosa_plda.npz', mu=rng.normal(0, .05, e), tr=np.linalg.qr(rng.normal(size=(e, e)))[0] * 1.7, psi=np.sort(rng.uniform(.5, 20, e))[::-1].copy())
    xt, pt, psi = ns['vbx_setup'](out + '/golosa_transform.npz', out + '/golosa_plda.npz')
    with open(out + '/golosa.txt', 'w', newline='\n') as f:
        x, v = [], 1
        for i in range(23456):
            v = (v * 1103515245 + 12345) % 2147483648
            x.append((i * 7 % 160 / 160 - .5) * .4 * (i // 3000 % 3) + (v / 2147483648 - .5) * .02)
        b = fbank(np.array(x, np.float32)); print('fbank', len(b), *['%.6g' % q for q in b[::9, ::7].ravel()], file=f)
        for people, windows, noise in ((1, 4, .1), (2, 25, .12), (5, 40, .16), (3, 1, .1), (4, 30, .3)):
            P = rng.normal(size=(people, d)); P /= np.linalg.norm(P, axis=1, keepdims=True)
            B, E = made(rng, P * 3, windows, noise, None, None); n = W + (windows - 1) * S - 5000
            got = group(B, E, xt, pt, psi, n); write(f, B, E, got, n)
            print(people, windows, 'групп', got[0].max() + 1, 'людей', len(got[2]), 'участков', len(got[3]))
    sys.exit()

import onnxruntime as ort
model, wav = sys.argv[2:4]
xt, pt, psi = ns['vbx_setup'](model + '/plda_xvec_transform.npz', model + '/plda_plda.npz')
w = wave.open(wav); x = np.frombuffer(w.readframes(w.getnframes()), np.int16).astype(np.float32) / 32768; n = len(x)
c = 1 if n <= W else math.ceil((n - W) / S) + 1
pad = np.concatenate([x, np.zeros(max(0, (c - 1) * S + W - n), np.float32)])
seg, emb = [ort.InferenceSession(f'{model}/{m}_model.onnx', providers=['CPUExecutionProvider']) for m in ('segmentation', 'embedding')]
P = np.array([[0, 0, 0], [1, 0, 0], [0, 1, 0], [0, 0, 1], [1, 1, 0], [1, 0, 1], [0, 1, 1]])
B = np.concatenate([P[seg.run(None, {'input_values': pad[i * S:i * S + W][None, None]})[0].argmax(-1)] for i in range(c)])
E = np.full((c, 3, 256), np.nan); clean = B * (B.sum(2, keepdims=True) < 2)
for i in range(c):
    b = fbank(pad[i * S:i * S + W]); b = (b - b.mean(0))[None].astype(np.float32)
    for s in range(3):
        if B[i, :, s].any():
            m = clean[i, :, s] if clean[i, :, s].sum() > math.ceil(F * 400 / W) else B[i, :, s]
            E[i, s] = emb.run(None, {'input_features': b, 'weights': m[None].astype(np.float32)})[0][0]
got = group(B, E, xt, pt, psi, n)
with open(wav[:-3] + 'etalon.txt', 'w', newline='\n') as f: write(f, B, E, got, n)
print(wav, 'людей', len(got[2]), 'участков', len(got[3]))
