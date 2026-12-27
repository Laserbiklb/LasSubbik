#pragma once
// Избирательный проход (Mamba): слой, которого нет ни в ONNX, ни у видеокарт. Нужен «Сильной» чистке голоса.
// Для каждой строки: h = 2^(шаг · скорость) · h + шаг · b · u,  y = c · h + d · u; у канала 16 состояний.
#include <cstdint>

namespace neuro {

inline constexpr int kScanStates = 16;
struct ScanJob {
    const float *u = nullptr;                      // строки × кадры × каналы
    const float *params = nullptr;                 // строки × кадры × (rank + 16 + 16): откуда шаг, b, c
    const float *weight = nullptr, *bias = nullptr;           // шаг = softplus(params · weight + bias); rank × каналы, каналы
    const float *rate = nullptr;                   // каналы × 16, уже умножено на log2(e)
    const float *skip = nullptr;                   // каналы
    float *y = nullptr;
    std::int64_t frames = 0, channels = 0, rank = 0;
    bool backwards = false;                        // от последнего кадра к первому
};
// Каналы from…to (from кратно 8) одной строки: каналы друг от друга не зависят. fast — командами AVX2
void scanRow(const ScanJob &j, std::int64_t row, std::int64_t from, std::int64_t to, bool fast);
bool fastScan();                                   // есть ли они у этого процессора

}  // namespace neuro
