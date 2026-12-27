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

// «Бережная» и «Сильная»: нейросети отдают сразу звук, окнами по window отсчётов. Соседние окна заходят на overlap
// и сливаются на его середине длиной fade. io.net получает lanes каналов × window отсчётов; каналы одинаковы — один
struct CleanWindows { int window, overlap, fade; };
inline constexpr CleanWindows kGentle{48000 * 4, 48000, 24000}, kStrong{48000 * 8, 48000 * 2, 48000 * 2};
bool cleanWindows(std::int64_t length, const CleanIo &io, const CleanWindows &w);

}  // namespace hear
