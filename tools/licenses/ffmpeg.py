"""Лицензии библиотек, собранных внутрь FFmpeg: полные тексты с официальных страниц — в один файл.
  python -I ffmpeg.py скачать <папка>                            — тексты в папку, по файлу на библиотеку
  python -I ffmpeg.py собрать <папка> <res/licenses/FFmpeg-parts.txt>
Состав — из ffmpeg -buildconf той сборки, что едет с программой. Новая сборка — сверить список."""
import base64, os, sys, urllib.request
from concurrent.futures import ThreadPoolExecutor

G = 'https://raw.githubusercontent.com/'
V = 'https://code.videolan.org/videolan/'
# имя, лицензия, страница, откуда текст (несколько — подряд)
LIBS = [
    ('dav1d', 'BSD-2-Clause', 'code.videolan.org/videolan/dav1d', [G + 'videolan/dav1d/master/COPYING']),
    ('libaom', 'BSD-2-Clause', 'aomedia.googlesource.com/aom', ['https://aomedia.googlesource.com/aom/+/refs/heads/main/LICENSE?format=TEXT', 'https://aomedia.googlesource.com/aom/+/refs/heads/main/PATENTS?format=TEXT']),
    ('rav1e', 'BSD-2-Clause', 'github.com/xiph/rav1e', [G + 'xiph/rav1e/master/LICENSE', G + 'xiph/rav1e/master/PATENTS']),
    ('SVT-AV1', 'BSD-3-Clause-Clear', 'gitlab.com/AOMediaCodec/SVT-AV1', ['https://gitlab.com/AOMediaCodec/SVT-AV1/-/raw/master/LICENSE.md', 'https://gitlab.com/AOMediaCodec/SVT-AV1/-/raw/master/PATENTS.md']),
    ('libvpx', 'BSD-3-Clause', 'chromium.googlesource.com/webm/libvpx', [G + 'webmproject/libvpx/main/LICENSE', G + 'webmproject/libvpx/main/PATENTS']),
    ('OpenH264', 'BSD-2-Clause', 'github.com/cisco/openh264', [G + 'cisco/openh264/master/LICENSE']),
    ('Kvazaar', 'BSD-3-Clause', 'github.com/ultravideo/kvazaar', [G + 'ultravideo/kvazaar/master/LICENSE']),
    ('VVenC', 'BSD-3-Clause-Clear', 'github.com/fraunhoferhhi/vvenc', [G + 'fraunhoferhhi/vvenc/master/LICENSE.txt']),
    ('uavs3d', 'BSD-3-Clause', 'github.com/uavs3/uavs3d', [G + 'uavs3/uavs3d/master/COPYING']),
    ('OpenAPV', 'BSD-3-Clause', 'github.com/AcademySoftwareFoundation/openapv', [G + 'AcademySoftwareFoundation/openapv/main/LICENSE']),
    ('LCEVCdec', 'BSD-3-Clause-Clear', 'github.com/v-novaltd/LCEVCdec', [G + 'v-novaltd/LCEVCdec/main/LICENSE.md']),
    ('libvpl', 'MIT', 'github.com/intel/libvpl', [G + 'intel/libvpl/main/LICENSE']),
    ('libjxl', 'BSD-3-Clause', 'github.com/libjxl/libjxl', [G + 'libjxl/libjxl/main/LICENSE', G + 'libjxl/libjxl/main/PATENTS']),
    ('libwebp', 'BSD-3-Clause', 'chromium.googlesource.com/webm/libwebp', [G + 'webmproject/libwebp/main/COPYING', G + 'webmproject/libwebp/main/PATENTS']),
    ('OpenJPEG', 'BSD-2-Clause', 'openjpeg.org', [G + 'uclouvain/openjpeg/master/LICENSE']),
    ('librsvg', 'LGPL-2.1', 'gitlab.gnome.org/GNOME/librsvg', ['https://gitlab.gnome.org/GNOME/librsvg/-/raw/main/COPYING.LIB']),
    ('Snappy', 'BSD-3-Clause', 'github.com/google/snappy', [G + 'google/snappy/main/COPYING']),
    ('Opus', 'BSD-3-Clause', 'opus-codec.org', [G + 'xiph/opus/main/COPYING']),
    ('Vorbis', 'BSD-3-Clause', 'xiph.org/vorbis', [G + 'xiph/vorbis/main/COPYING']),
    ('Ogg', 'BSD-3-Clause', 'xiph.org/ogg', [G + 'xiph/ogg/main/COPYING']),
    ('Theora', 'BSD-3-Clause', 'theora.org', [G + 'xiph/theora/main/COPYING']),
    ('LAME', 'LGPL-2.0', 'lame.sourceforge.io', ['https://sourceforge.net/p/lame/svn/HEAD/tree/trunk/lame/COPYING?format=raw']),
    ('TwoLAME', 'LGPL-2.1', 'twolame.org', [G + 'njh/twolame/main/COPYING']),
    ('OpenCORE AMR', 'Apache-2.0', 'sourceforge.net/projects/opencore-amr', [G + 'BelledonneCommunications/opencore-amr/master/LICENSE']),
    ('SoX Resampler', 'LGPL-2.1', 'sourceforge.net/projects/soxr', [G + 'chirlu/soxr/master/LICENCE', G + 'chirlu/soxr/master/src/pffft.c']),
    ('libopenmpt', 'BSD-3-Clause', 'lib.openmpt.org', [G + 'OpenMPT/openmpt/master/LICENSE']),
    ('Game Music Emu', 'LGPL-2.1', 'github.com/libgme/game-music-emu', [G + 'libgme/game-music-emu/master/license.txt']),
    ('libaribb24', 'LGPL-3.0', 'github.com/nkoriyama/aribb24', [G + 'nkoriyama/aribb24/master/COPYING']),
    ('libaribcaption', 'MIT', 'github.com/xqq/libaribcaption', [G + 'xqq/libaribcaption/master/LICENSE']),
    ('libbluray', 'LGPL-2.1', 'code.videolan.org/videolan/libbluray', [V + 'libbluray/-/raw/master/COPYING']),
    ('libxml2', 'MIT', 'gitlab.gnome.org/GNOME/libxml2', [G + 'GNOME/libxml2/master/Copyright']),
    ('libcurl', 'curl', 'curl.se', [G + 'curl/curl/master/COPYING']),
    ('librist', 'BSD-2-Clause', 'code.videolan.org/rist/librist', ['https://code.videolan.org/rist/librist/-/raw/master/COPYING']),
    ('libssh', 'LGPL-2.1', 'libssh.org', ['https://gitlab.com/libssh/libssh-mirror/-/raw/master/COPYING']),
    ('SRT', 'MPL-2.0', 'github.com/Haivision/srt', [G + 'Haivision/srt/master/LICENSE']),
    ('ZeroMQ', 'MPL-2.0', 'zeromq.org', [G + 'zeromq/libzmq/master/LICENSE']),
]

# В тексте LGPL, Apache и MPL авторов нет: они записаны в заголовках исходников, README и AUTHORS тех же библиотек
WHO = {
    'librsvg': 'Copyright (C) 2000 Eazel, Inc. и авторы librsvg',
    'LAME': 'Copyright (c) 1999-2011 The LAME Project; 1999, 2000, 2001 Mark Taylor; 1998 Michael Cheng; 1995, 1996, 1997 Michael Hipp',
    'TwoLAME': 'Copyright (C) 2001-2004 Michael Cheng; 2004-2018 The TwoLAME Project',
    'OpenCORE AMR': 'Copyright (C) 1998-2009 PacketVideo; (C) 2004, 3GPP Organizational Partners (ARIB, ATIS, CCSA, ETSI, TTA, TTC)',
    'Game Music Emu': 'Copyright (C) 2003-2006 Shay Green',
    'libaribb24': 'Copyright (C) 2014 François Cartegnie',
    'libbluray': 'Copyright (C) 2009-2010 Obliter0n; 2009-2010 John Stebbins; 2010-2017 Petri Hintukainen',
    'libssh': 'Copyright (c) 2003-2026 Aris Adamantiadis and the libssh team',
    'SRT': 'Copyright (c) 2018 Haivision Systems Inc.',
    'ZeroMQ': 'Copyright (c) 2007-2014 iMatix Corporation; 2009-2011 250bpm s.r.o.; 2010-2011 Miru Limited; 2011 VMware, Inc. и другие, полный список — https://github.com/zeromq/libzmq/blob/master/AUTHORS',
}


def text(url):
    r = urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'license-collector'}), timeout=40).read()
    if 'format=TEXT' in url: r = base64.b64decode(r)
    try: s = r.decode('utf8')
    except UnicodeDecodeError: s = r.decode('cp1252')           # PATENTS у rav1e
    if url.endswith('.c'):                                      # лицензия — в первых пояснениях исходника
        s = s[:s.index('#include')]
        s = s[:s.rindex('*/') + 2]
    s = s.lstrip('\ufeff').replace('\r\n', '\n').replace('\r', '\n').strip('\n')
    if '<html' in s[:600].lower() or len(s) < 200: raise ValueError('не текст лицензии')
    return s


def name(n): return n.replace(' ', '-') + '.txt'


def fetch(folder):
    os.makedirs(folder, exist_ok=True)
    def one(x):
        try: s = '\n\n'.join(text(u) for u in x[3])
        except Exception as e: return x[0], str(e)
        open(os.path.join(folder, name(x[0])), 'w', encoding='utf8', newline='\n').write(s + '\n')
        return x[0], len(s)
    with ThreadPoolExecutor(6) as p:
        for n, r in p.map(one, LIBS): print(n, r)


def build(folder, to):
    line, out, same = '=' * 72, [], {}
    out.append('FFmpeg собран вместе с этими чужими библиотеками. Состав — из самой сборки (ffmpeg -buildconf), тексты — с их официальных страниц.\nLGPL 3 дополняет GPL 3, её текст — в файле Qt-LGPL-3.0.txt рядом.\n')
    out += [f'{n} — {l} — https://{u}' for n, l, u, _ in LIBS]
    for n, l, u, _ in LIBS:
        s = open(os.path.join(folder, name(n)), encoding='utf8').read().strip('\n')
        key = ' '.join(s.split())
        out.append(f'\n{line}\n{n} — {l}\n')
        if n in WHO: out.append(WHO[n] + '\n')
        out.append(f'Текст тот же, что у {same[key]}, см. выше.' if key in same else s)
        same.setdefault(key, n)
    open(to, 'w', encoding='utf8', newline='\n').write('\n'.join(out) + '\n')
    print(len(LIBS), 'библиотек,', os.path.getsize(to), 'байт')


if sys.argv[1] == 'скачать': fetch(sys.argv[2])
else: build(sys.argv[2], sys.argv[3])
