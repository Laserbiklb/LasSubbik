#pragma once
// «Без пересжатия», часть первая: по проекту видно, что картинка ролика — это кусок одного видео как есть.
// Подходит ли сам файл (кодек, размер, частота, опорный кадр) — смотрит рендер.
#include "render.h"

namespace core {

struct Untouched {
    Media media;
    std::shared_ptr<const Clip> clip;
};
// Пусто — картинка менялась или настройки рендера требуют кодировать заново
std::optional<Untouched> untouched(const Project &p, const RenderSetup &s, const RenderSpan &span);

}  // namespace core
