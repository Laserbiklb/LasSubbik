"""Снимает эталонные надписи старым LasSubbik: с ними сверяется новый движок текста.

  python snyat.py <папка с пакетом lassubbik> <куда>

Запускается питоном старой программы (.runtime/venv). Окон не открывает, в папку старой программы ничего не пишет.
Каждая надпись — PNG с прозрачностью, обрезанный по краскам; место обрезки, строки и размеры — в etalon.json.
"""
import json
import os
import sys

sys.path.insert(0, sys.argv[1])
import numpy as np
import PySide6
from PySide6.QtCore import Qt, QtMsgType, qInstallMessageHandler
from PySide6.QtGui import QFont, QFontDatabase, QFontInfo, QFontMetricsF, QGuiApplication, QImage, QPainter, QRawFont

W, H = 1920, 1080
OUT = sys.argv[2]
os.makedirs(OUT, exist_ok=True)
app = QGuiApplication(sys.argv[:1])
from lassubbik import subtitles as S
from lassubbik import render as R
from lassubbik.project import ANIM_IN, ANIM_LOOP, ANIM_OUT, DEFAULT_STYLE

ONE, TWO = "Сначала проверим звук", "Сначала проверим звук,\nа потом запишем голос"
LONG = "Эта длинная реплика не помещается в одну строку и сама переносится на вторую, а может быть, и на третью"
PLAIN = {"outline_on": False, "shadow": False}
mesh = [0.0] * 32
for i, (dx, dy) in {0: (-40, 30), 3: (50, -20), 5: (10, -35), 10: (-15, 40), 12: (30, 10), 15: (-20, 25)}.items():
    mesh[i * 2], mesh[i * 2 + 1] = float(dx), float(dy)

# имя: (текст, отличия от обычного стиля)
CASES = {
    "obychny": (ONE, {}),
    "dve_stroki": (TWO, {}),
    "perenos": (LONG, {}),
    "golye_bukvy": (TWO, PLAIN),
    "ne_zhirny": (ONE, {"bold": False}),
    "kursiv": (ONE, {"italic": True}),
    "zhirny_kursiv": (ONE, {"bold": True, "italic": True}),
    "odno_nachertanie_zhirny": ("Impact жирный", {"font": "Impact"}),
    "odno_nachertanie_kursiv": ("Impact курсив", {"font": "Impact", "bold": False, "italic": True}),
    "komiks": (TWO, {"font": "Comic Sans MS"}),
    "georgia": (TWO, {"font": "Georgia"}),
    "times": (TWO, {"font": "Times New Roman", "bold": False}),
    "verdana": (TWO, {"font": "Verdana"}),
    "consolas": (TWO, {"font": "Consolas"}),
    "melkiy": (ONE, {"size": 20}),
    "krupny": ("Звук", {"size": 200}),
    "promezhutki_shire": (ONE, {"letter_spacing": 8}),
    "promezhutki_uzhe": (ONE, {"letter_spacing": -4}),
    "stroki_rezhe": (TWO, {"line_spacing": 150}),
    "stroki_plotnee": (TWO, {"line_spacing": 70}),
    "vyshe": (ONE, {"scale_y": 160}),
    "shire": (ONE, {"scale_x": 140}),
    "stolbik": ("Звук и\nголос", {"vertical": True}),
    "obvodka_tolstaya": (ONE, {"outline": 16}),
    "obvodka_tonkaya": (ONE, {"outline": 1}),
    "obvodka_ostrye_ugly": ("МАЛМ ЖК 4714", {"outline": 20, "font": "Impact"}),
    "ten_daleko": (ONE, {"shadow_offset": 14, "shadow_color": "#3050ff"}),
    "ten_myagkaya": (ONE, {"shadow_offset": 8, "shadow_blur": 12, "shadow_color": "#000000"}),
    "ten_povorot": (ONE, {"shadow_offset": 14, "rotation": 25}),
    "povorot": (TWO, {"rotation": -17}),
    "sdvig": (ONE, {"offset_x": -300, "margin": 500}),
    "ramka": (LONG, {"box_w": 700}),
    "ramka_nizkaya": (LONG, {"box_w": 700, "box_h": 90}),
    "fon": (TWO, {"box": True}),
    "fon_cvet": (ONE, {"box": True, "box_color": "#2b6fe8", "box_opacity": 100, "box_pad": 30, "box_radius": 24, **PLAIN}),
    "siyanie": (ONE, {"glow": True, "glow_color": "#21c8e6", "glow_strength": 100, "glow_size": 24, "color": "#9ff3ff", **PLAIN}),
    "siyanie_s_obvodkoy": (ONE, {"glow": True, "glow_color": "#ff4080"}),
    "fon_i_siyanie": (ONE, {"box": True, "glow": True, "glow_color": "#ffcc00"}),
    "gradient": (ONE, {"grad_on": True, "color": "#ff3b8a", "grad_color": "#ffd400", "grad_angle": 90}),
    "gradient_vbok": (TWO, {"grad_on": True, "color": "#ff3b8a", "grad_color": "#ffd400", "grad_angle": 0}),
    "gradient_obvodki": (ONE, {"outline": 12, "outline_grad_on": True, "outline_color": "#2040ff", "outline_grad_angle": 45}),
    "poluprozrachny": (ONE, {"opacity": 50, "outline": 8}),
    "bukvy_poluprozrachny": (ONE, {"color": "#ffffff80", "outline": 8}),
    "potertost": (ONE, {"wear": 45, "wear_seed": 7}),
    "potertost_silnaya": ("Звук", {"size": 160, "wear": 80, "wear_seed": 3}),
    "perspektiva": (ONE, {"warp": [-30, -20, 40, 25, 60, 30, -50, 10]}),
    "setka": (TWO, {"mesh": mesh}),
    "slovo_cvet": ('Сначала <font color="#ffd54a">проверим</font> звук', {}),
    "slovo_kursiv": ("Сначала <i>проверим</i> <b>звук</b>", {"bold": False}),
    "podcherknuto": ("Сначала <u>проверим</u> звук", {}),
    "zacherknuto": ("Сначала <s>проверим</s> звук", {}),
    "podcherknuto_20": ("Сначала <u>проверим</u> <s>звук</s>", {"size": 20, **PLAIN}),
    "podcherknuto_komiks": ("Сначала <u>проверим</u> <s>звук</s>", {"font": "Comic Sans MS", **PLAIN}),
    "marker": ('Сначала <font bg="#ffd54a" color="#000000">проверим</font> звук', PLAIN),
    "slovo_shrift": ('Сначала <font face="Comic Sans MS">проверим</font> звук', {}),
    "slovo_krupno": ('Сначала <font size="160%">проверим</font> звук,\nа потом <font size="60%">запишем</font> голос', {}),
    "emodzi": ("Звук ❤️ 👍 😀 готов", {}),
    "emodzi_cvet_kozhi": ("👍🏽 👩‍🚀 🇺🇦", {}),
    "znaki": ("★ ♥ ✓ № € → «»", {}),
    "chuzhie_bukvy": ("音声 テスト звук", {}),
    "tochechny": ("Fixedsys 123", {"font": "Fixedsys", "bold": False}),
    "tochechny_terminal": ("Terminal 123", {"font": "Terminal", "bold": False}),
}
MOMENTS = {"in": (0.25, 0.6), "out": (0.5,), "loop": (0.3, 0.8)}


def picture(items, width=W, height=H):
    image = QImage(width, height, QImage.Format.Format_ARGB32_Premultiplied)
    image.fill(Qt.GlobalColor.transparent)
    p = QPainter(image)
    p.setRenderHints(QPainter.RenderHint.Antialiasing | QPainter.RenderHint.TextAntialiasing | QPainter.RenderHint.SmoothPixmapTransform)
    bounds = None
    for text, style in items:
        bounds = S.draw_subtitle(p, text, style, width, height)
    p.end()
    return image, bounds


def save(name, image):
    """Обрезает по краскам; место обрезки — x и y."""
    a = np.frombuffer(image.constBits(), np.uint8).reshape(image.height(), image.bytesPerLine())[:, : image.width() * 4].reshape(image.height(), image.width(), 4)[..., 3]
    ys, xs = np.nonzero(a.any(1))[0], np.nonzero(a.any(0))[0]
    if not len(ys):
        return None
    x, y, w, h = int(xs[0]), int(ys[0]), int(xs[-1] - xs[0] + 1), int(ys[-1] - ys[0] + 1)
    image.copy(x, y, w, h).convertToFormat(QImage.Format.Format_ARGB32).save(os.path.join(OUT, name + ".png"))
    return [x, y, w, h]


def about(text, style):
    laid = S._layout(text, style, W, H)
    if laid is None:
        return {}
    font, fm, lines, widths, line_h, top, shift, bounds = laid
    info = QFontInfo(font)
    return {"lines": ["".join(c for c, _f in x) if not isinstance(x, str) else x for x in lines], "widths": [round(float(x), 4) for x in widths], "line": round(float(line_h), 4), "top": round(float(top), 4),
            "bases": [round(float(x), 4) for x in S.baselines(lines, font, fm, line_h, top)], "box": [round(x, 4) for x in (bounds.x(), bounds.y(), bounds.width(), bounds.height())],
            "ascent": round(fm.ascent(), 4), "descent": round(fm.descent(), 4), "leading": round(fm.leading(), 4), "spacing": round(fm.lineSpacing(), 4),
            "underline": round(fm.underlinePos(), 4), "strike": round(fm.strikeOutPos(), 4), "thick": round(fm.lineWidth(), 4), "family": info.family(), "style": info.styleName(), "pixel": info.pixelSize(), "exact": info.exactMatch()}


troubles = []
result = {"qt": PySide6.__version__, "size": [W, H], "ratio": app.primaryScreen().devicePixelRatio(), "default": DEFAULT_STYLE, "cases": {}}
for name, (text, own) in CASES.items():
    style = {**DEFAULT_STYLE, **own}
    try:
        image, bounds = picture([(text, style)])
        result["cases"][name] = {"text": text, "style": own, "place": save(name, image), "drawn": [round(x, 4) for x in (bounds.x(), bounds.y(), bounds.width(), bounds.height())], **about(text, style)}
    except Exception as e:                                  # одна неудача остальным не мешает
        troubles.append(f"{name}: {type(e).__name__}: {e}")
# Анимации: старая программа сама готовит стиль и текст на заданный миг
import inspect
result["animate"] = str(inspect.signature(S.animate))
for kind, names, key in (("in", ANIM_IN, "anim_in"), ("out", ANIM_OUT, "anim_out"), ("loop", ANIM_LOOP, "anim_loop")):
    for what in names:
        if what == "none":
            continue
        for part in MOMENTS[kind]:
            name = f"anim_{kind}_{what}_{int(part * 100):02d}"
            style = {**DEFAULT_STYLE, key: what}
            length = 2000
            at = part * 400 if kind == "in" else length - part * 300 if kind == "out" else part * 1000
            try:
                now = S.animate(style, int(at), length, ONE) if len(inspect.signature(S.animate).parameters) >= 4 else S.animate(style, int(at), length)
                text, ready = (now if isinstance(now, tuple) and isinstance(now[0], str) else (ONE, now)) if now is not None else (ONE, style)
                image, _b = picture([(text, ready)])
                result["cases"][name] = {"text": ONE, "style": {key: what}, "at": int(at), "length": length, "place": save(name, image)}
            except Exception as e:
                troubles.append(f"{name}: {type(e).__name__}: {e}")
# Способы наложения: формула на всех сочетаниях яркости
steps = np.linspace(0, 1, 33)
cb, cs = np.meshgrid(steps, steps)
result["blend"] = {m: [round(float(x), 6) for x in R.blend_rgb(m, cb, cs).ravel()] for m in ("multiply", "screen", "overlay", "soft_light")}
# Ширины букв у шрифтов: место каждой буквы сверяется отдельно от картинки
result["advances"] = {}
for family in ("Arial", "Comic Sans MS", "Georgia", "Times New Roman", "Verdana", "Impact"):
    for bold in (False, True):
        f = QFont(family)
        f.setPixelSize(56)
        f.setBold(bold)
        m = QFontMetricsF(f)
        result["advances"][f"{family}|{int(bold)}"] = {c: round(m.horizontalAdvance(c), 4) for c in "абвгдежзийклмнопрстуфхцчшщъыьэюяАБВГДЖШЩЮЯ .,!?-—0123456789AVTo"} | {w: round(m.horizontalAdvance(w), 4) for w in ("AVTo", "Тату", "ГУД", "проверим звук")}
result["troubles"] = troubles
with open(os.path.join(OUT, "etalon.json"), "w", encoding="utf8", newline="\n") as f:
    json.dump(result, f, ensure_ascii=False, indent=1)
print("снято", len(result["cases"]), "не вышло", len(troubles))
print("\n".join(troubles[:20]))
