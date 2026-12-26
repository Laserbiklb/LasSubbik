#pragma once
// «Стереть», «Быстро»: LaMa дорисовывает место под маской. Квадраты 512 × 512, см. core/erasing.h
#include "bench.h"
#include "erasing.h"

namespace neuro {

// file — lama_fp32.onnx. Ответ — как просит core::Fill; бросает Stopped и Trouble
std::vector<std::vector<float>> erased(Bench &bench, const std::filesystem::path &file, const std::vector<core::FillSheet> &in, std::stop_token stop, Bench::Done *how = nullptr);

}  // namespace neuro
