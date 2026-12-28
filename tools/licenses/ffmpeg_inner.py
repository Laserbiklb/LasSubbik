"""То, что вошло в FFmpeg вместе с его библиотеками: вложенные библиотеки и части на Rust.
  python -I ffmpeg_inner.py библиотеки <папка>
  python -I ffmpeg_inner.py rust <папка> <папка bin с avcodec-*.dll>
  python -I ffmpeg_inner.py собрать <папка> <res/licenses/FFmpeg-inner.txt> <res/licenses/FFmpeg-rust.txt>
Адреса и версии — из рецептов самой сборки (FFmpeg-Builds, scripts.d той же метки). Архивы crates.io читаются
в памяти, на диск ложатся только тексты лицензий. Новая сборка FFmpeg — обновить метки и сверить состав."""
import glob, io, json, os, re, sys, tarfile, tomllib, urllib.request
from concurrent.futures import ThreadPoolExecutor

G = 'https://raw.githubusercontent.com/'
FD = 'https://gitlab.freedesktop.org/'
RSVG, RAV1E = 'GNOME/librsvg/a6ab2529560de5e17551a9ca3ed9e8a9b9bc9a2e', 'xiph/rav1e/31435de9d76fddd38f6dcc31d4014574cebb2092'
# имя, лицензия, где живёт, тексты
LIBS = [
    ('OpenSSL 3.6.5', 'Apache-2.0', 'openssl.org', [G + 'openssl/openssl/openssl-3.6.5/LICENSE.txt']),
    ('Mbed TLS 4.3.0', 'Apache-2.0', 'github.com/Mbed-TLS/mbedtls', [G + 'Mbed-TLS/mbedtls/v4.3.0/LICENSE']),
    ('nghttp2', 'MIT', 'nghttp2.org', [G + 'nghttp2/nghttp2/c785bf23f9d77966085ae1b32717f3e8c8d12090/COPYING']),
    ('nghttp3', 'MIT', 'github.com/ngtcp2/nghttp3', [G + 'ngtcp2/nghttp3/e06a63ac6a0267149b480cd7fe04c8ea9a366d9e/COPYING']),
    ('ngtcp2', 'MIT', 'github.com/ngtcp2/ngtcp2', [G + 'ngtcp2/ngtcp2/9595a0dda7990b95cc2ff728d2524d7db0a8b7f3/COPYING']),
    ('libpsl', 'MIT', 'github.com/rockdaboot/libpsl', [G + 'rockdaboot/libpsl/88331dae18f1824ab033f7e77880cf65814fc21a/LICENSE']),
    ('Public Suffix List', 'MPL-2.0', 'publicsuffix.org', [G + 'publicsuffix/list/ee4f2faaca9387a7cf3d433e68484b82c9542543/LICENSE']),
    ('Brotli', 'MIT', 'github.com/google/brotli', [G + 'google/brotli/3dce8720b74194027c7b4cf42dee5bd159786df5/LICENSE']),
    ('Zstandard', 'BSD-3-Clause', 'github.com/facebook/zstd', [G + 'facebook/zstd/de6359d7ea2949afa1407ed2fc2423777ebf1e23/LICENSE']),
    ('XZ Utils (liblzma)', '0BSD', 'tukaani.org/xz', [G + 'tukaani-project/xz/f54febc540607b3bdee0a0e6793355df2a7e9f61/COPYING', G + 'tukaani-project/xz/f54febc540607b3bdee0a0e6793355df2a7e9f61/COPYING.0BSD']),
    ('GMP', 'LGPL-3.0 или GPL-2.0', 'gmplib.org', [G + 'BtbN/gmplib/f9095918ead819c0a2340232891b5acac24b8085/COPYING.LESSERv3']),
    ('libiconv', 'LGPL-2.1', 'gnu.org/software/libiconv', [G + 'coreutils/gnulib/f9e4c24e9bf3f878a11505a8d06bec965f0fca02/doc/COPYING.LESSERv2']),
    ('libudfread', 'LGPL-2.1', 'code.videolan.org/videolan/libudfread', ['https://code.videolan.org/videolan/libudfread/-/raw/b0bc6957e7e07d5f35391f210596d9eb71cffdd9/COPYING']),
    ('Chromaprint', 'MIT, часть кода — LGPL-2.1', 'github.com/acoustid/chromaprint', [G + 'acoustid/chromaprint/3b38c100022bdfb49be7797c4828a476f1621d55/LICENSE.md']),
    ('KissFFT', 'BSD-3-Clause', 'github.com/mborgerding/kissfft', [G + 'mborgerding/kissfft/master/COPYING', G + 'mborgerding/kissfft/master/LICENSES/BSD-3-Clause']),
    ('Little CMS', 'MIT', 'littlecms.com', [G + 'mm2/Little-CMS/ed288c301bd85eaabcb9e1ae0f73540c5f129e1e/LICENSE']),
    ('libpng', 'libpng-2.0', 'libpng.org', [G + 'glennrp/libpng/5408ee7a2e56555cc4b0acc4051ae241fee38cf3/LICENSE.md']),
    ('GLib', 'LGPL-2.1', 'gitlab.gnome.org/GNOME/glib', [G + 'GNOME/glib/5cf924587ed152260d85c6ca8733546bcad5ee42/LICENSES/LGPL-2.1-or-later.txt']),
    ('cairo', 'LGPL-2.1 или MPL-1.1', 'cairographics.org', [FD + 'cairo/cairo/-/raw/07adef44b00a9765e9bdb92c4e6f3772debc83c2/COPYING', FD + 'cairo/cairo/-/raw/07adef44b00a9765e9bdb92c4e6f3772debc83c2/COPYING-LGPL-2.1']),
    ('Pango', 'LGPL-2.0', 'pango.org', [G + 'GNOME/pango/6bd640fdbdfe4d751cc17e0fff25caa6a372d303/COPYING']),
    ('pixman', 'MIT', 'pixman.org', [FD + 'pixman/pixman/-/raw/b88b92e512a33a222e08352e87ff90a57d33c7b5/COPYING']),
    ('fontconfig', 'MIT', 'fontconfig.org', [FD + 'fontconfig/fontconfig/-/raw/bb21be622280981392c0335fc22202fbba46d247/COPYING']),
    ('GNU FriBidi', 'LGPL-2.1', 'github.com/fribidi/fribidi', [G + 'fribidi/fribidi/15393e4937aa95bcf865d92143735746aeb654fa/COPYING']),
    ('libffi', 'MIT', 'github.com/libffi/libffi', [G + 'libffi/libffi/de7afe7aa9e8ab7ac36429428a7222caae1e7988/LICENSE']),
    ('PCRE2', 'BSD-3-Clause', 'pcre.org', [G + 'PCRE2Project/pcre2/49d26bca00694ae940adde6d8bd056d8bfc168fa/LICENCE.md']),
    ('Highway', 'Apache-2.0 или BSD-3-Clause', 'github.com/google/highway', [G + 'google/highway/master/LICENSE']),
    ('JSON for Modern C++', 'MIT', 'github.com/nlohmann/json', [G + 'nlohmann/json/v3.11.3/LICENSE.MIT']),
    ('xxHash', 'BSD-2-Clause', 'github.com/Cyan4973/xxHash', [G + 'Cyan4973/xxHash/2ec67caeb18ec15ae60c0853174331089acddfc0/LICENSE']),
    ('OpenCL ICD Loader и заголовки', 'Apache-2.0', 'github.com/KhronosGroup/OpenCL-ICD-Loader', [G + 'KhronosGroup/OpenCL-ICD-Loader/d0be526adb156de7f701024acc811182c984d4c5/LICENSE']),
    ('Заголовки Vulkan', 'Apache-2.0 или MIT', 'github.com/KhronosGroup/Vulkan-Headers', [G + 'KhronosGroup/Vulkan-Headers/v1.4.368/LICENSE.md', G + 'KhronosGroup/Vulkan-Headers/v1.4.368/LICENSES/MIT.txt']),
    ('libva', 'MIT', 'github.com/intel/libva', [G + 'intel/libva/f052e984e0c8bf10784198cc311b23c567b1367f/COPYING']),
    ('Заголовки AMD AMF', 'MIT', 'github.com/GPUOpen-LibrariesAndSDKs/AMF', [G + 'GPUOpen-LibrariesAndSDKs/AMF/57ee0cfb0e1a08d9041f77435653794c1b012be0/LICENSE.txt']),
    ('Заголовки NVIDIA (nv-codec-headers)', 'MIT', 'github.com/FFmpeg/nv-codec-headers', [G + 'FFmpeg/nv-codec-headers/833faee5f7b8d3f56444347c587f4aed11ee213f/include/ffnvcodec/nvEncodeAPI.h']),
    ('Среда MinGW-w64', 'ZPL-2.1 и другие', 'mingw-w64.org', [G + 'mingw-w64/mingw-w64/41eb042358a52011b35350392130dcdc94a8ead8/COPYING', G + 'mingw-w64/mingw-w64/41eb042358a52011b35350392130dcdc94a8ead8/COPYING.MinGW-w64-runtime/COPYING.MinGW-w64-runtime.txt']),
    ('mingw-std-threads', 'BSD-2-Clause', 'github.com/meganz/mingw-std-threads', [G + 'meganz/mingw-std-threads/c931bac289dd431f1dd30fc4a5d1a7be36668073/LICENSE']),
    ('Стандартная библиотека Rust', 'MIT или Apache-2.0', 'rust-lang.org', [G + 'rust-lang/rust/0ef1bc386059596dada8fb65b50425aab2ea637a/LICENSE-MIT']),
    ('Среда GCC (libgcc, libstdc++)', 'GPL-3.0 с исключением для готовых программ', 'gcc.gnu.org', [G + 'gcc-mirror/gcc/releases/gcc-16/COPYING.RUNTIME']),
]
WHO = {
    'OpenSSL 3.6.5': 'Copyright 1995-2026 The OpenSSL Project Authors',
    'Mbed TLS 4.3.0': 'Copyright The Mbed TLS Contributors',
    'Highway': 'Copyright 2019 Google LLC; 2025 Arm Limited and/or its affiliates',
    'GMP': 'Copyright 1991, 1993-1997, 1999-2016, 2020, 2021 Free Software Foundation, Inc.',
    'libiconv': 'Copyright (C) 1999-2024 Free Software Foundation, Inc.',
    'libudfread': 'Copyright (C) 2014-2026 VLC authors and VideoLAN',
    'GLib': 'Copyright (C) 1995-1997 Peter Mattis, Spencer Kimball and Josh MacDonald, авторы GLib',
    'cairo': 'Copyright © 2002 University of Southern California; 2005 Red Hat, Inc.; 2011 Intel Corporation',
    'Pango': 'Copyright (C) 2000, 2006 Red Hat Software',
    'GNU FriBidi': "Copyright (C) 2004 Sharif FarsiWeb, Inc.; 2001, 2002, 2004, 2005 Behdad Esfahbod; 1999, 2000 Dov Grobgeld",
    'libva': 'Copyright (c) 2007 Intel Corporation',
    'OpenCL ICD Loader и заголовки': 'Copyright (c) 2016-2026 The Khronos Group Inc.',
    'Public Suffix List': 'Copyright: Mozilla Foundation и участники Public Suffix List',
    'Среда GCC (libgcc, libstdc++)': 'Copyright (C) 1997-2026 Free Software Foundation, Inc. Текст GPL 3 — в файле Qt-LGPL-3.0.txt рядом.',
}


def get(u): return urllib.request.urlopen(urllib.request.Request(u, headers={'User-Agent': 'license-collector'}), timeout=60).read()


def clean(r):
    try: s = r.decode('utf8')
    except UnicodeDecodeError: s = r.decode('cp1252', 'replace')
    return s.lstrip('\ufeff').replace('\r\n', '\n').replace('\r', '\n').strip('\n')


def name(n): return re.sub(r'[^\w.+-]+', '-', n) + '.txt'


def libs(folder):
    os.makedirs(folder, exist_ok=True)
    def one(x):
        try:
            t = []
            for u in x[3]:
                s = clean(get(u))
                if u.endswith('.h'): s = s[:s.index('*/') + 2]
                if '<html' in s[:600].lower() or len(s) < 200: raise ValueError('не текст: ' + u)
                t.append(s)
        except Exception as e: return x[0], f'НЕТ {e}'
        open(os.path.join(folder, name(x[0])), 'w', encoding='utf8', newline='\n').write('\n\n'.join(t) + '\n')
        return x[0], sum(map(len, t))
    with ThreadPoolExecutor(6) as p:
        for n, r in p.map(one, LIBS): print(n, r)


# ---------- Rust
def other(target):                                             # зависимость не для Windows на обычном процессоре
    t = target or ''
    return bool(t) and 'windows' not in t and 'not(' not in t and bool(re.search('unix|linux|mac|apple|wasm|wasi|android|redox|hermit|miri|aarch64|loom|solaris|bsd|haiku', t))


def closure(repo, manifests):
    lock = tomllib.loads(get(G + repo + '/Cargo.lock').decode())['package']
    by = {}
    for p in lock: by.setdefault(p['name'], []).append(p)
    todo = set()
    for m in manifests:
        t = tomllib.loads(get(f'{G}{repo}/{m}').decode())
        for k, v in [(None, t)] + list(t.get('target', {}).items()):
            if not other(k): todo |= {(d.get('package', n) if isinstance(d, dict) else n) for n, d in v.get('dependencies', {}).items()}
    index, seen = {}, set()
    def row(p):
        n = p['name'].lower()
        d = {1: '1', 2: '2', 3: '3/' + n[0]}.get(len(n), n[:2] + '/' + n[2:4])
        for l in get(f'https://index.crates.io/{d}/{n}').decode().split('\n'):
            if l and json.loads(l)['vers'].split('+')[0] == p['version'].split('+')[0]: return p, json.loads(l)
        return p, None
    with ThreadPoolExecutor(8) as ex:
        for p, r in ex.map(row, [p for p in lock if 'source' in p]): index[p['name'], p['version']] = r
    stack = [p for n in todo for p in by.get(n, [])]
    while stack:
        p = stack.pop()
        k = p['name'], p['version']
        if k in seen or 'source' not in p: continue
        seen.add(k)
        want = {d.get('package') or d['name'] for d in (index[k] or {'deps': []})['deps'] if d['kind'] == 'normal' and not other(d['target'])}
        for d in p.get('dependencies', []):
            n, *v = d.split(' ')
            if n in want: stack += [q for q in by[n] if not v or q['version'] == v[0]]
    return seen


def crates(folder, dlls):
    os.makedirs(folder, exist_ok=True)
    b = b''.join(open(f, 'rb').read() for f in glob.glob(dlls + '/av*-*.dll'))
    shown = {(n.decode(), v.decode()) for n, v in re.findall(rb'(?:vendor|registry[/\\][^/\\\0]{1,60}(?:[/\\][^/\\\0]{1,60})?)[/\\]([A-Za-z][A-Za-z0-9_-]*?)-(\d+\.\d+\.\d+)', b)}
    want = closure(RSVG, ['rsvg/Cargo.toml', 'librsvg-c/Cargo.toml']) | closure(RAV1E, ['Cargo.toml'])
    print('по спискам', len(want), 'видно в файлах', len(shown), 'из них нет в списках', sorted(shown - want))
    def one(k):
        n, v = k
        try:
            r = get(f'https://static.crates.io/crates/{n}/{n}-{v}.crate')
            t = tarfile.open(fileobj=io.BytesIO(r))
            files = {}
            for m in t.getmembers():
                p = m.name.split('/', 1)[-1]
                if m.isfile() and m.size < 200000 and (p == 'Cargo.toml' or re.match(r'(?i)^(licen[sc]es?/)?[^/]*(licen[sc]e|copying|copyright|notice)[^/]*$', p)) and not p.endswith('.rs'): files[p] = clean(t.extractfile(m).read())
            c = tomllib.loads(files.pop('Cargo.toml', ''))['package']
            return k, {'license': c.get('license') or c.get('license-file', '?'), 'authors': c.get('authors', []), 'page': c.get('repository') or c.get('homepage') or '', 'files': files}, len(r)
        except Exception as e: return k, str(e), 0
    out, size = {}, 0
    with ThreadPoolExecutor(8) as ex:
        for k, r, s in ex.map(one, sorted(want | shown)):
            size += s
            if isinstance(r, str): print('НЕТ', k, r)
            else: out['%s %s' % k] = r
    json.dump(out, open(os.path.join(folder, 'crates.json'), 'w', encoding='utf8'), ensure_ascii=False, indent=1)
    print('частей', len(out), 'прочитано МБ', size // 10**6, 'без файла лицензии', [k for k, r in out.items() if not r['files']])



LINE = '=' * 72


def build(folder, inner, rust):
    out, same = ['Эти библиотеки вошли в FFmpeg вместе с теми, что названы в FFmpeg-parts.txt. Состав — из рецептов самой сборки FFmpeg.', 'LGPL 3 дополняет GPL 3, её текст — в файле Qt-LGPL-3.0.txt рядом.\n'], {}
    out += [f'{n} — {l} — https://{u}' for n, l, u, _ in LIBS]
    def put(head, who, s):
        out.append(f'\n{LINE}\n{head}\n')
        if who: out.append(who + '\n')
        key = ' '.join(s.split())
        out.append(f'Текст тот же, что у {same[key]}, см. выше.' if key in same else s)
        same.setdefault(key, head.split(' — ')[0])
    for n, l, u, _ in LIBS: put(f'{n} — {l}', WHO.get(n), open(os.path.join(folder, name(n)), encoding='utf8').read().strip('\n'))
    open(inner, 'w', encoding='utf8', newline='\n').write('\n'.join(out) + '\n')
    c = json.load(open(os.path.join(folder, 'crates.json'), encoding='utf8'))
    groups, bare = {}, []
    for k, r in sorted(c.items()):
        f = r['files']
        # Лицензия на выбор: берём MIT, полный текст Apache 2.0 — один на всех, в Apache-2.0.txt
        apache = lambda n, t: 'Apache License' in t[:400] and len(t) > 8000
        rest = {n: t for n, t in f.items() if not apache(n, t) and 'readme' not in n.lower()}
        if not rest: bare.append((k, r))
        for t in dict.fromkeys(rest.values()): groups.setdefault(' '.join(t.split()), [t, []])[1].append(k)
    o = ['Части на языке Rust внутри FFmpeg: их принесли librsvg (картинки SVG) и rav1e (кодировщик AV1), а также стандартная библиотека Rust.', 'Состав — из списков Cargo.lock этих библиотек и из самих файлов; некоторые части нужны только при сборке. Тексты — из каталога crates.io.', 'Где лицензия на выбор, взята MIT, BSD или zlib. Полный текст Apache 2.0 — в Apache-2.0.txt, общие тексты — в Common.txt, MPL 2.0 — в FFmpeg-inner.txt рядом.\n']
    o += [f"{k} — {r['license']}" + (f" — {r['page']}" if r['page'] else '') for k, r in sorted(c.items())]
    o.append(f'\n{LINE}\nСвоего текста, кроме общего, у этих частей нет\n')
    o += [f"{k} — {r['license']}" + (' — авторы: ' + ', '.join(re.sub(r' *<[^>]*>', '', a) for a in r['authors']) if r['authors'] else f" — авторы: участники {k.split(' ')[0]}") for k, r in bare]
    for t, ks in sorted(groups.values(), key=lambda g: g[1][0].lower()): o += [f'\n{LINE}\n' + ', '.join(ks) + '\n', t]
    open(rust, 'w', encoding='utf8', newline='\n').write('\n'.join(o) + '\n')
    print('библиотек', len(LIBS), os.path.getsize(inner), '| частей', len(c), 'текстов', len(groups), 'без своего', len(bare), os.path.getsize(rust))


if sys.argv[1] == 'библиотеки': libs(sys.argv[2])
elif sys.argv[1] == 'rust': crates(sys.argv[2], sys.argv[3])
else: build(*sys.argv[2:5])
