#pragma once
// «Чистка голоса», «Лёгкая»: звук вокруг DPDFNet. Нейросеть идёт по 10 мс и помнит прошлое, поэтому запись делится
// на куски с разгоном и куски считаются сразу несколько.
#include <cstdint>
#include <functional>
#include <vector>

namespace hear {

inline constexpr int kCleanWindow = 960, kCleanStep = 480, kCleanBins = kCleanWindow / 2 + 1;
struct CleanIo {
    std::function<bool(std::int64_t from, float *out, int count)> read;        // стерео, всё внутри звука; ложь — остановлено
    // lanes дорожек × frames кадров × частоты × (вещественная, мнимая): шумное → чистое, каждая дорожка сама по себе
    std::function<std::vector<float>(const std::vector<float> &spectrum, int lanes, int frames)> net;
    std::function<bool(const float *voice, int count)> write;                  // подряд, стерео
    std::function<void(double)> progress;
};
// Ложь — остановлено. lanes — сколько кусков считать сразу
bool cleanVoice(std::int64_t length, const CleanIo &io, int lanes);

}  // namespace hear
