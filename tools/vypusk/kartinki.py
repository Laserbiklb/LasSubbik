# Картинки для страницы на GitHub из снимков окна:
#   QT_SCALE_FACTOR=1.2 LAS_GUIDE=папка LAS_PAGE=снимки LAS_PART=--guide window_tests.exe   (на экране 125 % выходит 1920 точек)
#   python kartinki.py снимки ../../docs/stranica
import os
import sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont

src, out = sys.argv[1], sys.argv[2]
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
os.makedirs(out, exist_ok=True)
FONTS = {400: 'Regular', 500: 'Medium', 600: 'SemiBold', 700: 'Bold'}
BLUE, WHITE, GREY, DARK, CARD = (43, 111, 232), (245, 246, 248), (164, 169, 178), (20, 21, 25), (32, 33, 38)
S = 2                                                       # рисуется вдвое крупнее, потом уменьшается: края ровные


def font(size, weight=400):
    return ImageFont.truetype(os.path.join(root, 'res', 'fonts', f'Inter-{FONTS[weight]}.ttf'), size * S)


def canvas(w, h, color=DARK):
    return Image.new('RGB', (w * S, h * S), color)


def glow(im, x, y, r, color, power):
    m = Image.new('L', (im.width // 8, im.height // 8), 0)
    k = S / 8
    ImageDraw.Draw(m).ellipse(((x - r) * k, (y - r) * k, (x + r) * k, (y + r) * k), fill=power)
    im.paste(Image.new('RGB', im.size, color), mask=m.filter(ImageFilter.GaussianBlur(r * k / 2.2)).resize(im.size, Image.BICUBIC))


def round_mask(size, r):
    m = Image.new('L', size, 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, size[0] - 1, size[1] - 1), r * S, fill=255)
    return m


def put(im, pic, x, y, w, r=14, shadow=True):
    h = round(pic.height * w / pic.width)
    p = pic.convert('RGB').resize((w * S, h * S), Image.LANCZOS)
    m = round_mask(p.size, r)
    if shadow:
        s = Image.new('L', im.size, 0)
        s.paste(m.point(lambda v: v * 150 // 255), (x * S, (y + 14) * S))
        im.paste((0, 0, 0), mask=s.filter(ImageFilter.GaussianBlur(22 * S)))
    im.paste(p, (x * S, y * S), m)
    ImageDraw.Draw(im).rounded_rectangle((x * S, y * S, (x + w) * S - 1, (y + h) * S - 1), r * S, outline=(70, 74, 84), width=S)
    return h


def text(im, x, y, s, f, color=WHITE, anchor='la'):
    ImageDraw.Draw(im).text((x * S, y * S), s, font=f, fill=color, anchor=anchor)


def save(im, name, corner=22):
    im = im.resize((im.width // S, im.height // S), Image.LANCZOS)
    a = round_mask((im.width * S, im.height * S), corner).resize(im.size, Image.LANCZOS)      # углы прозрачные: годится и для светлой, и для тёмной темы
    im.putalpha(a)
    im.save(os.path.join(out, name), optimize=True)


def shot(n):
    return Image.open(os.path.join(src, f'{n:02d}.png')).convert('RGB')


# Шапка
im = canvas(1600, 900)
glow(im, 300, 40, 520, (33, 62, 130), 210)
glow(im, 1420, 560, 420, (120, 58, 40), 150)
icon = Image.open(os.path.join(root, 'res', 'lassubbik.ico'))
icon.size = max(icon.info['sizes'])
icon = icon.convert('RGBA').resize((104 * S, 104 * S), Image.LANCZOS)
im.paste(icon, (90 * S, 72 * S), icon)
text(im, 222, 66, 'LasSubbik 2', font(74, 700))
text(im, 226, 156, 'Субтитры, перевод и чистка видео', font(30), GREY)
x = 1510
for s in reversed(['Windows 10 и 11', 'Бесплатно', 'На русском']):
    f = font(22, 500)
    w = round(f.getlength(s) / S) + 44
    x -= w
    ImageDraw.Draw(im).rounded_rectangle((x * S, 102 * S, (x + w) * S, 150 * S), 24 * S, fill=(38, 42, 52), outline=(66, 72, 86), width=S)
    text(im, x + w / 2, 126, s, f, WHITE, 'mm')
    x -= 14
put(im, shot(2), 90, 236, 1420, 16)
save(im, 'shapka.png')

# Карточки: кусок окна, в котором видно главное. Место — в долях снимка
for name, n, box in [('subtitry', 6, (0, .063, .42, 1)), ('perevod', 5, (.257, .182, .743, 1)), ('chistka', 9, (0, .063, .42, 1)),
                     ('oformlenie', 11, (0, .063, .42, 1)), ('zvuk', 13, (.6, .063, 1, 1)), ('montazh', 3, (0, .463, .4, 1))]:
    p = shot(n)
    p = p.crop((round(box[0] * p.width), round(box[1] * p.height), round(box[2] * p.width), round(box[3] * p.height)))
    want = 800 / 520                                       # все карточки одного размера
    if p.width / p.height > want:
        w = round(p.height * want)
        p = p.crop((0, 0, w, p.height))
    else:
        p = p.crop((0, 0, p.width, round(p.width / want)))
    im = canvas(800, 520)
    im.paste(p.resize(im.size, Image.LANCZOS))
    save(im, f'{name}.png', 18)

# Кнопка
im = canvas(540, 120, BLUE)
d = ImageDraw.Draw(im)
cx, cy = 82, 58
d.line((cx * S, (cy - 24) * S, cx * S, (cy + 12) * S), fill=WHITE, width=6 * S)
d.line([((cx - 15) * S, (cy - 2) * S), (cx * S, (cy + 13) * S), ((cx + 15) * S, (cy - 2) * S)], fill=WHITE, width=6 * S, joint='curve')
d.line([((cx - 25) * S, (cy + 14) * S), ((cx - 25) * S, (cy + 26) * S), ((cx + 25) * S, (cy + 26) * S), ((cx + 25) * S, (cy + 14) * S)], fill=WHITE, width=6 * S, joint='curve')
text(im, 138, 44, 'Скачать LasSubbik 2', font(34, 600), WHITE, 'lm')
text(im, 139, 82, 'Windows 10 и 11 · 127 МБ', font(20, 400), (214, 226, 252), 'lm')
save(im, 'skachat.png', 26)

# Как установить: три шага. Окна Windows нарисованы схемой, а не сняты
im = canvas(1600, 560)
glow(im, 800, 0, 600, (30, 52, 104), 150)
steps = [('Скачайте и откройте', 'LasSubbik2-Setup.exe'), ('Windows спросит', '«Подробнее» → «Выполнить в любом случае»'), ('Нажмите «Установить»', 'Диск и папку можно выбрать')]
for i, (a, b) in enumerate(steps):
    x, w = 50 + i * 510, 480
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((x * S, 50 * S, (x + w) * S, 510 * S), 20 * S, fill=CARD, outline=(58, 62, 72), width=S)
    d.ellipse(((x + 32) * S, 378 * S, (x + 76) * S, 422 * S), fill=BLUE)
    text(im, x + 54, 400, str(i + 1), font(24, 700), WHITE, 'mm')
    text(im, x + 92, 400, a, font(27, 600), WHITE, 'lm')
    text(im, x + 32, 456, b, font(20 if len(b) < 34 else 18), GREY, 'lm')
    if i == 0:
        d.rounded_rectangle(((x + 70) * S, 160 * S, (x + w - 70) * S, 250 * S), 12 * S, fill=(46, 49, 57))
        t = icon.resize((52 * S, 52 * S), Image.LANCZOS)
        im.paste(t, ((x + 88) * S, 179 * S), t)
        text(im, x + 156, 193, 'LasSubbik2-Setup.exe', font(18, 600), WHITE, 'lm')
        text(im, x + 156, 221, '127 МБ', font(16), GREY, 'lm')
    if i == 1:
        d.rectangle(((x + 40) * S, 84 * S, (x + w - 40) * S, 340 * S), fill=(0, 90, 158))
        text(im, x + 64, 122, 'Windows защитила', font(23), WHITE, 'lm')
        text(im, x + 64, 154, 'ваш компьютер', font(23), WHITE, 'lm')
        text(im, x + 64, 204, 'Подробнее', font(18, 500), WHITE, 'lm')
        d.line(((x + 64) * S, 217 * S, (x + 64 + font(18, 500).getlength('Подробнее') / S) * S, 217 * S), fill=WHITE, width=S)
        d.rounded_rectangle(((x + 52) * S, 184 * S, (x + 182) * S, 228 * S), 10 * S, outline=(255, 205, 80), width=3 * S)
        d.rectangle(((x + 150) * S, 274 * S, (x + w - 64) * S, 314 * S), fill=(0, 74, 131), outline=WHITE, width=2 * S)
        text(im, x + 150 + (w - 214) / 2, 294, 'Выполнить в любом случае', font(17, 500), WHITE, 'mm')
        d.rounded_rectangle(((x + 140) * S, 264 * S, (x + w - 54) * S, 324 * S), 10 * S, outline=(255, 205, 80), width=3 * S)
    if i == 2:
        d.rounded_rectangle(((x + 40) * S, 84 * S, (x + w - 40) * S, 340 * S), 10 * S, fill=(35, 35, 35), outline=(82, 86, 96), width=S)
        t = icon.resize((44 * S, 44 * S), Image.LANCZOS)
        im.paste(t, ((x + 62) * S, 106 * S), t)
        text(im, x + 120, 128, 'LasSubbik 2', font(21, 700), WHITE, 'lm')
        text(im, x + 62, 178, 'Куда поставить', font(14, 600), WHITE, 'lm')
        d.rounded_rectangle(((x + 62) * S, 194 * S, (x + 292) * S, 230 * S), 7 * S, fill=(21, 21, 21))
        text(im, x + 76, 212, 'D:\\LasSubbik 2', font(14), WHITE, 'lm')
        d.rounded_rectangle(((x + 302) * S, 194 * S, (x + w - 62) * S, 230 * S), 7 * S, fill=(56, 56, 56))
        text(im, x + 302 + (w - 364) / 2, 212, 'Изменить…', font(14, 500), WHITE, 'mm')
        d.rounded_rectangle(((x + 268) * S, 278 * S, (x + w - 62) * S, 316 * S), 7 * S, fill=BLUE)
        text(im, x + 268 + (w - 330) / 2, 297, 'Установить', font(15, 600), WHITE, 'mm')
        d.rounded_rectangle(((x + 258) * S, 268 * S, (x + w - 52) * S, 326 * S), 10 * S, outline=(255, 205, 80), width=3 * S)
save(im, 'ustanovka.png')
for f in sorted(os.listdir(out)):
    if f.endswith('.png'):
        print(f, Image.open(os.path.join(out, f)).size, os.path.getsize(os.path.join(out, f)) // 1024, 'КБ')
