#pragma once
// Таймлайн без окна: что лежит на дорожках, где какая дорожка, масштаб, прокрутка и слежение за воспроизведением.
#include "sequence.h"
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace core {

// Вид клипа на таймлайне: от него цвет
enum class Look { Video, Voice, Music, Record, Subs, Image, Mask, Compound, Drawing };   // Voice — звук из видео, Record — запись озвучки

struct Bar {
    std::int64_t start = 0, end = 0;               // флики
    Id id;
    Kind kind = Kind::Clip;
    Look look = Look::Video;
    int tint = -1;                                 // цвет персонажа у реплики; −1 — нет
    bool off = false;                              // «Выключить клип»
    ObjectPtr what;                                // сам клип, реплика или маска
    std::shared_ptr<const Media> media;            // у клипа
};
using WayNames = std::array<std::string, 4>;       // «Стереть», «Размытие», «Цвет», «Маска для привязки»
std::string barName(const Bar &b, const WayNames &ways = {});         // имя файла, текст реплики или чем закрывает маска, одной строкой
std::string barSpeed(const Bar &b);                // «1,5×», «1× назад»; обычная скорость — пусто
int barKeys(const Bar &b);                         // сколько кадров с ключами

struct TrackRow {
    std::shared_ptr<const Track> track;
    std::vector<Bar> bars;                         // по началу
    std::int64_t end = 0;
    std::string note;                              // дорожка водяного знака: его текст — полоска во весь ролик, клипов на ней нет
    const Bar *at(std::int64_t time) const;        // клип в этом месте; двоичный поиск
    std::size_t from(std::int64_t time) const;     // первый, кто кончается позже
};
// Дорожки сверху вниз. Нетронутые правкой строки у новой версии те же самые
struct Rows {
    std::vector<std::shared_ptr<const TrackRow>> rows;
    std::int64_t end = 0;
};
Rows rowsOf(const Project &p);
Rows rowsOf(const Project &p, const Project &was, const Rows &before);

// Место дорожки по высоте, точки от верха первой. Нерастянутые делят свободное место поровну
struct Lane { int y = 0, h = 0, below = 0; };              // below — полоска кривой под дорожкой
inline constexpr int kLaneSound = 34;                          // ниже на звуке не помещается линия громкости
inline constexpr int kLaneLow = 22, kLaneHigh = 54, kLaneMin = 16, kLaneMax = 240;
std::vector<Lane> lanes(const Rows &r, int height);
inline constexpr int kCurveHeight = 40;
void openCurve(std::vector<Lane> &l, int row);     // раздвинуть под этой дорожкой место для полоски
int lanesHeight(const std::vector<Lane> &l);
int lineAt(const std::vector<Lane> &l, int y);     // между какими встанет то, что сюда принесли: номер строки под этим местом
int laneAt(const std::vector<Lane> &l, int y);     // −1 — ниже последней или на полоске кривой

// Что видно по времени: секунда у левого края и точек в секунде
struct TimeView {
    static constexpr double kMin = 1, kMax = 48000, kUsual = 123.7 / 6;
    double start = 0, scale = kUsual;
    double x(double seconds) const { return (seconds - start) * scale; }
    double at(double px) const { return start + px / scale; }
    bool operator==(const TimeView &) const = default;
};
// Весь ролик в окне, справа остаётся немного места
TimeView fitView(double end, double width);
double lowestScale(double end, double width);      // мельче — только если ролик иначе не помещается
TimeView boundView(TimeView v, double end, double width);   // дальше конца — не больше половины окна
TimeView zoomView(const TimeView &v, double scale, double px, double end, double width);   // точка под мышью стоит
// Бегущая линия доходит до середины и остаётся там, у конца ролика таймлайн упирается в край
TimeView followView(TimeView v, double line, double end, double width);
TimeView centerView(TimeView v, double line, double end, double width);
// Плавный переход вида: k от 0 до 1; неподвижная точка масштаба не дрожит
TimeView between(const TimeView &a, const TimeView &b, double k);
// Ползунок масштаба, 0–1: одинаковый ход — во столько же раз
double scaleToSlider(double scale, double lowest);
double sliderToScale(double part, double lowest);

}  // namespace core
