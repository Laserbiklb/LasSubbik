#pragma once
// Речь во FLAC без потерь: на сервер уходит примерно вдвое меньше, чем WAV.
#include <cstdint>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace media {
// 16 кГц, моно, 16 бит; звук берётся по частям. Пусто — не вышло или остановлено
std::string flacOf(std::int64_t count, const std::function<std::vector<float>(std::int64_t from, std::int64_t to)> &read, std::stop_token stop = {});
}
