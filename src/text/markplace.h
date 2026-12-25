#pragma once
// Водяной знак на этом кадре: место, угол, анимация. Глава «Рисунки, картинки, оформление».
#include "decor.h"
#include "stack.h"

namespace letters {

// Пусто — знака нет. Место в углу считается по самому тексту
std::optional<Shown> markAt(const core::Project &p, const core::WaterMark &m, std::int64_t time, std::int64_t end, Fonts &fonts);

}  // namespace letters
