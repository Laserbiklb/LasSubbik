#pragma once
// Сжатие собранного кадра для кэша на диске: 10 бит, почти без потерь — каждое число отличается не больше чем на 1 из 1023.
// Считается процессором, один кадр — один поток; главное здесь — скорость чтения.
#include <cstdint>
#include <string>
#include <string_view>

namespace core {

// Точка — 32 бита: R, G, B по 10 бит с младших, старшие два — единицы (DXGI_FORMAT_R10G10B10A2). pitch — байтов в строке
void packFrame(const void *rgb10, std::size_t pitch, int w, int h, std::string &out);
bool unpackFrame(std::string_view in, int w, int h, void *rgb10, std::size_t pitch);   // ложь — данные испорчены

}  // namespace core
