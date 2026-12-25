#pragma once
// «Без пересжатия», часть вторая: годится ли сам файл.
#include "feed.h"
#include "untouched.h"

namespace render {

struct Original {
    std::filesystem::path file;
    std::shared_ptr<const core::FrameIndex> index;
    int first = 0;                                         // кадр файла, с которого начинается ролик: опорный
    std::int64_t frames = 0;
    double bytes = 0;                                      // сколько примерно займёт картинка
};
// Пусто — нужен обычный рендер. Читает начало файла и одну группу кадров у конца ролика: звать из своего потока
std::optional<Original> originalOf(const core::Project &p, const core::RenderSetup &s, const core::RenderSpan &span, player::Indexes &indexes, std::stop_token stop = {});

}  // namespace render
