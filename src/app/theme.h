#pragma once
// Цвета, шрифт и значки. Числа — с листов макета WinKit, WinKit2 и TabSubsEmpty.
#include <QColor>
#include <QFont>
#include <QPainter>
#include <QPixmap>
#include <QProxyStyle>
#include <QString>
#include <cstddef>
#include <vector>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

// Надпись по имени из файла перевода res/i18n/lassubbik_ru.ts
// Надпись по имени, из любого потока. Когда её спрашивают сразу несколько потоков, Qt 6.12 порой отдаёт само имя,
// поэтому найденное хранится у нас, а ненайденное спрашивается ещё раз.
inline QString tx(const char *id) {
    static std::mutex lock;
    static std::map<std::string, QString, std::less<>> found;
    std::lock_guard l(lock);
    if (const auto i = found.find(std::string_view(id)); i != found.end()) return i->second;
    QString s = qtTrId(id);
    for (int n = 0; !found.empty() && n < 100 && s == QLatin1StringView(id); ++n) { std::this_thread::yield(); s = qtTrId(id); }
    if (s != QLatin1StringView(id)) found.emplace(id, s);
    return s;
}

namespace theme {

inline constexpr QRgb kWindow = 0xff1b1b1b, kTop = 0xff151515, kPanel = 0xff232323, kLine = 0xff343434;
inline constexpr QRgb kText = 0xffececec, kGray = 0xffa6a6a6, kMenuText = 0xffc9c9c9, kWhite = 0xffffffff;
inline constexpr QRgb kButton = 0xff2d2d2d, kButtonHover = 0xff383838, kButtonDown = 0xff242424, kToolOn = 0xff3d3d3d;
inline constexpr QRgb kBlue = 0xff2b6fe8, kBlueHover = 0xff3d7ef0, kBlueDown = 0xff235bc2, kAccent = 0xff4d94ff;
inline constexpr QRgb kLink = 0xffc9c9c9, kLinkHover = 0xffffffff, kLinkDown = 0xffa0a0a0;
// Ярко-синяя только кнопка «Рендер»; главная кнопка вкладки и окна — приглушённая
inline constexpr QRgb kCalm = 0xff22375c, kCalmHover = 0xff2b4674, kCalmDown = 0xff1c2e4d, kCalmText = 0xffcfe0ff;
inline constexpr QRgb kPicked = 0xff2b3445, kPickedMany = 0xff272c36, kMark = 0xffcfcfcf, kPlate = 0xff1e1e1e;
inline constexpr QRgb kTrack = 0xff484848, kTrackGray = 0xff8f8f8f, kKnob = 0xfff2f2f2, kOff = 0xff555555;
inline constexpr QRgb kError = 0xfff2555a, kSegment = 0xff434343, kPopupLine = 0xff474747, kPopupEdge = 0xff4a4a4a;
inline constexpr qreal kDisabled = .4;

void loadFonts();
std::vector<std::vector<std::byte>> fontFiles();  // Inter для надписей движка: обычный и полужирный
QFont inter(qreal px = 13, int weight = 400);

// Значок рисуется контуром цвета color; готовая картинка запоминается
void drawIcon(QPainter &p, const QString &name, const QRectF &where, const QColor &color);
void iconCentered(QPainter &p, const QString &name, const QRectF &box, qreal size, const QColor &color);

// Синяя обводка через промежуток: выбрано с клавиатуры
void focusRing(QPainter &p, const QRectF &r, qreal radius);
void round(QPainter &p, const QRectF &r, qreal radius, const QColor &fill);
// Линия внутри края, как inset box-shadow в макете
void innerLine(QPainter &p, const QRectF &r, qreal radius, qreal width, const QColor &c);
QColor brighter(const QColor &c, qreal k);  // filter: brightness(k)

// Общий вид Qt: полосы прокрутки, поля, задержка подсказки 0,5 с
class Style : public QProxyStyle {
public:
    Style();
    int styleHint(StyleHint h, const QStyleOption *o, const QWidget *w, QStyleHintReturn *r) const override;
    int pixelMetric(PixelMetric m, const QStyleOption *o, const QWidget *w) const override;
    void drawPrimitive(PrimitiveElement e, const QStyleOption *o, QPainter *p, const QWidget *w) const override;
    void drawComplexControl(ComplexControl c, const QStyleOptionComplex *o, QPainter *p, const QWidget *w) const override;
    QRect subControlRect(ComplexControl c, const QStyleOptionComplex *o, SubControl s, const QWidget *w) const override;
};
void apply();  // стиль, палитра и шрифт всей программы

}  // namespace theme

namespace theme {
// Строка в прямоугольнике: базовая линия на целом пикселе, как в браузере
// Почти полная непрозрачность: Qt на Windows не слушается NoSubpixelAntialias и рисует буквы
// с цветной каймой, а при непрозрачности чуть меньше 1 — сглаживает серым, как на макете.
inline constexpr qreal kGrayText = .999;
void text(QPainter &p, const QRectF &r, Qt::Alignment align, const QString &s, const QFont &f, const QColor &c, bool elide = false);
qreal textWidth(const QString &s, const QFont &f);
// Qt рисует только целые размеры: 12,5 — это 13, уменьшенное во столько раз
qreal fontScale(const QFont &f);
}  // namespace theme
