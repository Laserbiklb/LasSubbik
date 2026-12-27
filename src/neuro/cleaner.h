#pragma once
// «Чистка голоса». «Лёгкая» — DPDFNet: шум и эхо, на процессоре. «Бережная» — MossFormer2: только шум. «Сильная» — Voice Isolator 1.5: шум, музыка, чужие голоса.
#include "bench.h"
#include "cleanvoice.h"

namespace neuro {

// io.net не нужен. Ложь — остановлено; бросает Trouble
bool cleanLight(Bench &bench, const std::filesystem::path &model, std::int64_t length, hear::CleanIo io, std::stop_token stop);

// «Бережная» и «Сильная»: видеокарта, а не справилась — процессор. io.net не нужен. Бросает Trouble
struct CleanDone { bool stopped = false; Bench::Done how; };
CleanDone cleanWhole(Bench &bench, const std::filesystem::path &model, const hear::CleanWindows &windows, std::int64_t length, hear::CleanIo io, std::stop_token stop, bool cpu = false);

}  // namespace neuro
