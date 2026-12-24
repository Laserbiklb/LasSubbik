#pragma once
// Распаковка deflate и zlib: нужна там, где нет чужих библиотек. Испорченные данные — ложь, а не падение.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace core {
// size — сколько должно получиться; больше не распаковывается. zlib — с заголовком, иначе голый deflate
bool inflate(const std::uint8_t *in, std::size_t count, std::vector<std::uint8_t> &out, std::size_t size, bool zlib = true);
}
