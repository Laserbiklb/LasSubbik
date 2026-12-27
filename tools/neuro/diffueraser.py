"""Сверка нашего «Максимума» со счётом авторов сборки (moonbox-dev/diffuEraser-ONNX, pipeline.py рядом с моделями).

  diffueraser.py вход <папка моделей> <вход.bin> <эталон.bin> <ролик с надписью> <чистый ролик> <ffmpeg> [кадров ширина высота x y]
      считает эталон процессором и пишет кадры, основу, дыры и весь шум по порядку — их читает refiner_tests --real
  diffueraser.py сверка <вход.bin> <эталон.bin> <наш выход.bin>
"""
import gc, importlib.util, struct, subprocess, sys, time
import numpy as np


def raw(ffmpeg, file, n, w, h, x, y, more=''):
    b = subprocess.run([ffmpeg, '-v', 'error', '-i', file, '-frames:v', str(n), '-vf', f'crop={w * 2}:{h * 2}:{x}:{y},scale={w}:{h}{more}', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], stdout=subprocess.PIPE, check=True).stdout
    return np.frombuffer(b, np.uint8).reshape(-1, h, w, 3)


def make(folder, to, ref, text, clean, ffmpeg, n=48, w=256, h=128, x=300, y=440):
    import onnxruntime as ort
    from scipy import ndimage
    spec = importlib.util.spec_from_file_location('pipeline', folder + '/pipeline.py')
    pl = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(pl)

    class Light(pl.DiffuEraser):                           # по одной нейросети в памяти
        def __init__(self):
            self.text = np.load(folder + '/text_embeds.npy').astype(np.float32)
            self.now, self.s = None, None
        def run(self, name, **feeds):
            if self.now != name:
                self.s = None
                gc.collect()
                o = ort.SessionOptions()
                o.log_severity_level, o.enable_mem_pattern, o.enable_cpu_mem_arena = 3, False, False
                o.graph_optimization_level = ort.GraphOptimizationLevel.ORT_DISABLE_ALL      # иначе половинные числа развернутся в полные и не влезут в 16 ГБ
                self.s, self.now = ort.InferenceSession(f'{folder}/{name}.onnx', o, providers=['CPUExecutionProvider']), name
            kind = {'tensor(float16)': np.float16, 'tensor(int64)': np.int64}
            t = {i.name: kind.get(i.type, np.float32) for i in self.s.get_inputs()}
            if name == 'brushnet': self.res = [o.name for o in self.s.get_outputs()]
            began = time.time()
            out = [o.astype(np.float32) for o in self.s.run(None, {k: np.ascontiguousarray(v, t[k]) for k, v in feeds.items()})]
            print(f'{name} {time.time() - began:.1f}', end='; ', flush=True)
            return out[0] if len(out) == 1 else out

    # Дыра у нас уже точная: авторы её сперва сужают, мы только расширяем
    def mask(m, size, dilate): return ndimage.binary_dilation(m[..., 0] > 0, np.ones((3, 3), bool), iterations=dilate).astype(np.uint8) * 255
    pl.process_mask = mask
    frames, prior = raw(ffmpeg, text, n, w, h, x, y), raw(ffmpeg, clean, n, w, h, x, y, ',gblur=sigma=2')
    holes = np.zeros((n, h, w), np.uint8)
    holes[:, h // 2 + 2:h - 16, 24:w - 24] = 1
    prior = np.where(holes[..., None] > 0, prior, frames)
    rng, drawn = np.random.default_rng(42), []
    def noise(shape):
        v = rng.standard_normal(shape).astype(np.float32)
        drawn.append(v)
        return v
    out = Light()(list(frames), list(np.repeat(holes[..., None] * 255, 3, 3)), list(prior), noise=noise)
    with open(to, 'wb') as f:
        f.write(struct.pack('<3i', n, w, h) + frames.tobytes() + prior.tobytes() + holes.tobytes())
        for v in drawn: f.write(v.tobytes())
    np.stack(out).tofile(ref)


def compare(src, ref, mine):
    with open(src, 'rb') as f:
        n, w, h = struct.unpack('<3i', f.read(12))
        frames = np.frombuffer(f.read(n * h * w * 3), np.uint8).reshape(n, h, w, 3)
        f.read(n * h * w * 3)
        holes = np.frombuffer(f.read(n * h * w), np.uint8).reshape(n, h, w) > 0
    a, b = (np.fromfile(x, np.uint8).reshape(n, h, w, 3).astype(float) for x in (ref, mine))
    psnr = [10 * np.log10(255 ** 2 / max(1e-9, ((a[i] - b[i])[holes[i]] ** 2).mean())) for i in range(n)]
    print(f'в дыре: PSNR в среднем {np.mean(psnr):.1f} дБ, худший кадр {min(psnr):.1f}; наибольшее отличие {np.abs(a - b)[holes].max():.0f}; вне дыры до {np.abs(a - b)[~holes].max():.0f}')
    print(f'сами кадры против эталона в дыре: {10 * np.log10(255 ** 2 / ((a - frames)[holes] ** 2).mean()):.1f} дБ')


if __name__ == '__main__':
    if sys.argv[1] == 'вход': make(*sys.argv[2:8], *map(int, sys.argv[8:]))
    else: compare(*sys.argv[2:5])
