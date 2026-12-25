#pragma once
// Оформление картинки: обводка, тень, появление. Хранится как стиль надписи, но сначала всё выключено.
// Глава «Обводка, тень, фон и сияние у картинки».
#include "cueanim.h"
#include "sequence.h"

namespace core {

CueStyle pictureStyle();                                   // новая картинка: ничего нет, числа — исходного стиля
CueStyle lookOf(const Clip &c);
void setLook(Clip &c, const CueStyle &s);
bool dressed(const CueStyle &s);                           // есть что рисовать под картинкой
const std::vector<int> &pictureAnims(AnimPart part);       // без тех, что по буквам
// Примерка на паузе: parts — что играет, ms — сколько прошло, still — сколько стоит между появлением и исчезанием
double demoLength(const Clip &c, const CueStyle &s, int parts, double still);
Motion demoMotion(const Clip &c, const CueStyle &s, int parts, double ms, double still);
Motion pictureMotion(const Clip &c, const CueStyle &s, std::int64_t time);
Placement movedBy(Placement p, const Motion &m);           // то же место вместе с движением; видимость — отдельно

}  // namespace core
