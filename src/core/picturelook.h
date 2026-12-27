#pragma once
// Оформление картинки: обводка, тень, появление. Хранится как стиль надписи, но сначала всё выключено.
// Глава «Обводка, тень, фон и сияние у картинки».
#include "cueanim.h"
#include "cuekeys.h"
#include "sequence.h"

namespace core {

CueStyle pictureStyle();                                   // новая картинка: ничего нет, числа — исходного стиля
CueStyle lookOf(const Clip &c);
void setLook(Clip &c, const CueStyle &s);
bool dressed(const CueStyle &s);                           // есть что рисовать под картинкой
bool painted(const CueStyle &s);                           // есть что рисовать на самой картинке: свечение внутри, внутренняя тень, выпуклость
// Ключи оформления лежат среди ключей клипа под именами look.outline.width, look.glowColor…: сами имена — как у надписи.
// Место, размер, поворот и видимость у картинки свои, см. placementAt
inline constexpr std::string_view kLook = "look.";
bool isLook(const std::string &row);                       // настройка оформления, у которой бывают ключи
std::vector<std::string> lookRows(const Clip &c);          // те, у которых ключи есть, по порядку панели; с приставкой
CueStyle lookAt(const Clip &c, std::int64_t time);         // вместе с ключами
bool decorated(const Clip &c);                             // оформление есть: само или в ключах
// Правка по тем же правилам, что у надписи: настройка с ключами меняется в ключах, остальное — у самой картинки.
// Картинки запертых дорожек не меняются. Ложь — менять нечего
bool restyleLook(Project &p, const std::vector<Id> &clips, const KeyPlace &at, const Restyle &f);
// Правка правилами реплики: f видит вместо картинок реплики с их видом и ключами; что изменилось, возвращается картинкам
// Выбраны и надписи, и картинки: у картинок меняются обводки, тень, фон, сияние, эффекты и изгиб, остальное — только у надписей
Restyle sharedOnly(const Restyle &f);
bool editAsCues(Project &p, const std::vector<Id> &clips, const std::function<bool(Project &, const Picked &)> &f);
bool repaintLook(Project &p, const std::vector<Id> &clips, const KeyPlace &at, Paint what, const Gradient &to);
const std::vector<int> &pictureAnims(AnimPart part);       // без тех, что по буквам
// Примерка на паузе: parts — что играет, ms — сколько прошло, still — сколько стоит между появлением и исчезанием
double demoLength(const Clip &c, const CueStyle &s, int parts, double still);
Motion demoMotion(const Clip &c, const CueStyle &s, int parts, double ms, double still);
Motion pictureMotion(const Clip &c, const CueStyle &s, std::int64_t time);
Placement movedBy(Placement p, const Motion &m);           // то же место вместе с движением; видимость — отдельно

}  // namespace core
