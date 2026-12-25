"""Таблицы Юникода для раскладки: что считать эмодзи и где кончается целый знак. Берутся из ICU, который есть в Windows 10 и 11.

  python snyat.py ../../src/text/unicode_tables.inc
"""
import ctypes
import sys

icu = ctypes.WinDLL("icu.dll")
icu.u_hasBinaryProperty.restype = ctypes.c_int8
v = (ctypes.c_uint8 * 4)()
icu.u_getUnicodeVersion(v)
EMOJI, SHOWN, MODIFIER, BASE, PICTURE = 57, 58, 59, 60, 64
BREAK = 0x1012                                     # UCHAR_GRAPHEME_CLUSTER_BREAK


def value(c):
    has = lambda p: icu.u_hasBinaryProperty(c, p)
    return icu.u_getIntPropertyValue(c, BREAK) | (32 if has(EMOJI) else 0) | (64 if has(SHOWN) else 0) | (128 if has(PICTURE) else 0)


rows, last, start = [], None, 0
for c in range(0x110001):
    now = value(c) if c < 0x110000 else None
    if now != last:
        if last:
            rows.append((start, c - 1, last))
        last, start = now, c
with open(sys.argv[1], "w", encoding="utf8", newline="\n") as f:
    f.write(f"// Юникод {v[0]}.{v[1]}, снято tools/unicode/snyat.py: от, до, вид границы (ICU) + 32 эмодзи + 64 цветной сам + 128 рисунок\n")
    for i in range(0, len(rows), 6):
        f.write(" ".join(f"{{0x{a:X}, 0x{b:X}, {k}}}," for a, b, k in rows[i:i + 6]) + "\n")
print(v[0], v[1], len(rows), hex(value(0x1F600)), hex(value(0x2764)), hex(value(0xFE0F)), hex(value(0x200D)), hex(value(0x1F1FA)), hex(value(0x31)), hex(value(0x1F3FD)))
