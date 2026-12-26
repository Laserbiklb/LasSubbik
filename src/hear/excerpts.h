#pragma once
// Какими кусками отдавать речь нейросети: чем длиннее отрывок, тем лучше она держит имена и смысл.
#include <cstdint>
#include <vector>

namespace hear {

struct Part { std::int64_t from = 0, to = 0; bool operator==(const Part &) const = default; };         // отсчёты 16 кГц

// speech — где говорят, по порядку; length — длина звука.
// Отрывок не длиннее 170 секунд, пауза внутри не длиннее 20, по краям запас в четверть секунды.
// Речь без единой паузы дольше 170 секунд режется в самом тихом месте последних 15 секунд
std::vector<Part> excerpts(const std::vector<Part> &speech, const std::vector<float> &sound);

}  // namespace hear
