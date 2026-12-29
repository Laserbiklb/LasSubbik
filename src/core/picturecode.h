#pragma once
// Короткий код всего, от чего зависит картинка кадра. Один и тот же код — та же картинка.
// По нему находят готовый кадр: правка сама обесценивает только то, что затронула, а сдвинутый целиком кусок остаётся готовым.
#include "render.h"
#include "sequence.h"
#include <functional>

namespace core {

class PaintPlans;                                          // «Стереть», «Хорошо»: paintgroups.h

// Меняется вместе с расчётом картинки: прежние готовые кадры больше не подходят
inline constexpr int kPictureVersion = 1;

// Размер и дата файла; пусто — файла нет
using Stamp = std::function<std::string(const std::string &path)>;
inline constexpr const char *kFontStamp = "шрифт:";            // с этого начинается вопрос не о файле, а о шрифте с таким именем
// Пусто — готового кадра быть не может: пустое место или файл пропал
// paint — куски «Хорошо»: от них зависит и картинка. Нет их — в коде только сам выбор качества
std::string pictureCode(const Project &p, std::int64_t frame, const Grid &g, const Stamp &stamp, PaintPlans *paint = nullptr);

// Дорожка самого верхнего, что видно в этот миг кроме надписей; 1e300 — ничего. Надписи под ней лежат уже на кадре, остальные — поверх него
double topCover(const Project &p, std::int64_t time);

// Только видео под маской на дорожке order: без надписей, картинок, рисунков и масок. Пусто — видео там нет или файл пропал
std::string videoCode(const Project &p, std::int64_t frame, const Grid &g, const Stamp &stamp, double order, PaintPlans *paint = nullptr);

// То же для участка готового ролика: ещё надписи, водяной знак, поля и кадры в секунду. count кадров начиная с кадра ролика from.
// Настроек кодировщика здесь нет: их сравнивает тот, кто хранит участок. face — какой файл у шрифта с этим именем.
// Пусто — файл пропал, и участок хранить нельзя
std::string pieceCode(const Project &p, const RenderSetup &s, const RenderClock &c, std::int64_t from, std::int64_t count, const Stamp &stamp, const Stamp &face);

// Куски таймлайна между стыками клипов: внутри куска на экране одни и те же клипы
struct Stretch {
    std::int64_t from = 0, to = 0;                 // кадры, to не входит
    std::vector<Id> clips;                         // снизу вверх; пустых мест в списке нет
};
std::vector<Stretch> stretches(const Project &p);

}  // namespace core
