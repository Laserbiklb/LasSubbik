#pragma once
// «Чистка голоса». «Лёгкая» — DPDFNet: шум и эхо, на процессоре.
#include "bench.h"
#include "cleanvoice.h"

namespace neuro {

// io.net не нужен. Ложь — остановлено; бросает Trouble
bool cleanLight(Bench &bench, const std::filesystem::path &model, std::int64_t length, hear::CleanIo io, std::stop_token stop);

}  // namespace neuro
