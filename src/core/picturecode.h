#pragma once
// Короткий код всего, от чего зависит картинка кадра. Один и тот же код — та же картинка.
// По нему находят готовый кадр: правка сама обесценивает только то, что затронула, а сдвинутый целиком кусок остаётся готовым.
#include "sequence.h"
#include <functional>

namespace core {

// Меняется вместе с расчётом картинки: прежние готовые кадры больше не подходят
inline constexpr int kPictureVersion = 1;

// Размер и дата файла; пусто — файла нет
using Stamp = std::function<std::string(const std::string &path)>;
// Пусто — готового кадра быть не может: пустое место или файл пропал
std::string pictureCode(const Project &p, std::int64_t frame, const Grid &g, const Stamp &stamp);

// Куски таймлайна между стыками клипов: внутри куска на экране одни и те же клипы
struct Stretch {
    std::int64_t from = 0, to = 0;                 // кадры, to не входит
    std::vector<Id> clips;                         // снизу вверх; пустых мест в списке нет
};
std::vector<Stretch> stretches(const Project &p);

}  // namespace core
