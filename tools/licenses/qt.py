"""Чужие части внутри Qt: имена, версии, лицензии и авторы — из описи, что лежит в самом Qt (sbom/*.spdx).
  python -I qt.py <папка Qt, например D:/Qt/6.12.1/msvc2022_64> <куда: res/licenses/Qt-parts.txt>
Новая версия Qt — запустить заново."""
import glob, os, re, sys

qt, to = sys.argv[1:3]
# В программу не входят: тесты, сборочные шаги, другие системы, базы данных
SKIP = re.compile(r'^(Bootstrap|TestInternals|Test_|Platform_|QSQLite|DBus|PostgreSQL|ODBC|Oracle|Interbase|Mimer|WrapAtomic)|xserverhelper|xsvg|opengl')
seen, extra, used = {}, {}, set()
for part in ('qtbase', 'qtsvg'):
    files = [f for f in glob.glob(f'{qt}/sbom/{part}-*.spdx') if not f.endswith('.source.spdx')]
    assert files, f'нет описи {part}'
    s = open(files[0], encoding='utf8').read()
    for i, text in re.findall(r'^LicenseID: (\S+)\nExtractedText: <text>(.*?)</text>', s, re.M | re.S): extra[i] = text.strip()
    for x in s.split('\nPackageName: ')[1:]:
        name = x.split('\n')[0]
        if not re.search('Bundled|Attribution', name) or SKIP.search(name): continue
        def field(k):
            m = re.search(rf'^{k}: (?:<text>(.*?)</text>|(.*))$', x, re.M | re.S if k == 'PackageCopyrightText' else re.M)
            return ((m[1] or m[2] or '').split('\nPackage')[0].strip()) if m else ''
        title = re.sub(r'^(\w+?_Attribution_|Bundled)', '', name).replace('_Attribution_', ', ')
        lic, version, who = field('PackageLicenseConcluded'), field('PackageVersion'), field('PackageCopyrightText')
        key = (title.split('-')[0].lower(), lic)
        if (title.lower(), lic) in seen: continue
        seen[title.lower(), lic] = (title, '' if version in ('unknown', 'NOASSERTION') else version, lic, who)
        used.update(re.findall(r'LicenseRef-[\w.-]+', lic))
out = ['Qt собран вместе с этими чужими частями. Опись взята из самого Qt (папка sbom).', 'Общие тексты MIT, BSD, zlib и Apache 2.0 — в файлах Common.txt и Apache-2.0.txt рядом.', '']
for t, v, l, w in sorted(seen.values(), key=lambda x: x[0].lower()): out += ['=' * 72, ' '.join(x for x in (t, v if len(v) < 30 else '') if x), 'Лицензия: ' + l, '', w, '']
for i in sorted(used):
    if i in extra: out += ['=' * 72, i, '', extra[i], '']
open(to, 'w', encoding='utf8', newline='\n').write('\n'.join(out))
print('частей', len(seen), 'своих текстов', len([i for i in used if i in extra]), 'байт', os.path.getsize(to))
