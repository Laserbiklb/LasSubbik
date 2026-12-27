#pragma once
// Речь во FLAC без потерь: на сервер уходит примерно вдвое меньше, чем WAV.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace media {
// 16 кГц, моно, 16 бит; звук берётся по частям. Пусто — не вышло или остановлено
std::string flacOf(std::int64_t count, const std::function<std::vector<float>(std::int64_t from, std::int64_t to)> &read, std::stop_token stop = {});
// 48 кГц, стерео, 24 бита — в файл. read кладёт count отсчётов с места from; ложь — остановлено. Ложь — не вышло или остановлено, файла нет
bool flacFile(const std::filesystem::path &file, std::int64_t count, const std::function<bool(std::int64_t from, float *out, int count)> &read, std::stop_token stop = {});
}
