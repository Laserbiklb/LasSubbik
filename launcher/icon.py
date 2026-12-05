import sys
from PySide6.QtCore import Qt, QRectF
from PySide6.QtGui import QImage, QPainter, QColor, QFont, QPainterPath, QLinearGradient, QFontDatabase, QGuiApplication
app = QGuiApplication([])
fams = QFontDatabase.families(); fam = next((f for f in ("Inter", "Liberation Sans", "DejaVu Sans") if f in fams), fams[0]); print(fam)
def draw(size):
    img = QImage(size, size, QImage.Format_ARGB32); img.fill(Qt.transparent); p = QPainter(img); p.setRenderHints(QPainter.Antialiasing | QPainter.TextAntialiasing)
    g = QLinearGradient(0, 0, 0, size); g.setColorAt(0, QColor("#4a74c4")); g.setColorAt(1, QColor("#34548f"))
    p.setPen(Qt.NoPen); p.setBrush(g); r = size * 0.22; p.drawRoundedRect(QRectF(size * 0.03, size * 0.03, size * 0.94, size * 0.94), r, r)
    f = QFont(fam); f.setBold(True); f.setPixelSize(round(size * 0.5)); f.setLetterSpacing(QFont.PercentageSpacing, 96)
    path = QPainterPath(); path.addText(0, 0, f, "LS"); b = path.boundingRect()
    p.translate(size / 2 - b.center().x(), size / 2 - b.center().y()); p.fillPath(path, QColor("#ffffff")); p.end(); return img
draw(256).save("icon.png"); draw(1024).scaled(512, 512, Qt.KeepAspectRatio, Qt.SmoothTransformation).save("icon_big.png")
for s in (16, 24, 32, 48, 64, 128, 256): draw(s).save(f"i{s}.png")
