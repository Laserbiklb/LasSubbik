#pragma once
// «Прочитать текст в рамке…»: какой клип читается и куда встаёт прочитанное. Глава «Субтитры», «Точные правила».
#include "cueplace.h"
#include "sequence.h"
#include <optional>

namespace core {

struct Part { double x0 = 0, y0 = 0, x1 = 0, y1 = 0; bool operator==(const Part &) const = default; };        // доли кадра проекта
std::shared_ptr<const Clip> clipOnTop(const Project &p, std::int64_t time);    // верхний видеоклип видимых дорожек
Project withoutOver(const Project &p);                     // одно видео: ни масок, ни надписей, ни рисунков и картинок, ни эффектов
// Только этот клип на своём месте: ни масок, ни надписей, ни эффектов, ни прозрачности. Кадр в scale раз больше
Project clipAlone(const Project &p, const Id &clip, double scale);
double shotScale(const Project &p, const Part &box);       // мелкое читается по крупному кадру; у исходника точек может быть больше, чем у проекта
// Реплика с прочитанным: до трёх секунд от этого кадра и не дальше клипа. Надпись не внизу посередине — реплика встаёт туда же
Id addRead(Project &p, std::int64_t time, const std::string &text, const Part &box, const Names &names = {});
Json placeLike(const Project &p, const Part &box);         // своё место реплики; пусто — обычное

}  // namespace core
