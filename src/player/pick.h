#pragma once
// «Взять с видео»: какого цвета точка кадра на входе эффекта.
#include "feed.h"
#include "sequence.h"
#include <d3d11.h>
#include <optional>
#include <stop_token>

namespace player {
// x и y — точки кадра проекта. Берётся среднее по 5 × 5 точкам: зерно не мешает. Долго — в своём потоке; пусто — не вышло или точка мимо видео
std::optional<core::Rgb> colorAt(Indexes &indexes, const LUID &card, const core::Project &p, const core::Id &clip, int effect, std::int64_t time, double x, double y);
}
