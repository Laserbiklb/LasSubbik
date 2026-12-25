#pragma once
// Целые знаки (графемы) и эмодзи: буква с ударением, флаг или склейка из людей — один знак.
#include <string_view>
#include <vector>

namespace letters {

struct Sign { std::size_t from = 0, to = 0; bool emoji = false; };         // места в строке из знаков Юникода
std::vector<Sign> signs(std::u32string_view s);
bool joins(char32_t c);                            // пробел, который строку не рвёт
bool splits(char32_t c);                           // пробел между словами

}  // namespace letters
