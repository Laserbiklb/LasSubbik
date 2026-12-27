#pragma once
// «Отделить голос от музыки»: BandIt v2
#include "bench.h"
#include "voicesplit.h"

namespace neuro {

struct SplitDone { bool stopped = false; Bench::Done how; };
// io.net не нужен. Бросает Trouble
SplitDone splitVoice(Bench &bench, const std::filesystem::path &model, std::int64_t length, hear::SplitIo io, std::stop_token stop, bool cpu = false);

}  // namespace neuro
