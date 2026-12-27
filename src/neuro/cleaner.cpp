#include "cleaner.h"
#include <algorithm>
#include <thread>

namespace neuro {

bool cleanLight(Bench &bench, const std::filesystem::path &model, std::int64_t length, hear::CleanIo io, std::stop_token stop) {
    const int lanes = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 8);      // половина потоков остаётся просмотру
    io.net = [&](const std::vector<float> &x, int n, int frames) {
        std::vector<float> r;
        const Tensor in({n, frames, hear::kCleanBins, 2}, x);
        bench.work(stop, [&](Room &room) {
            const Tensor got = room.load(model, true, {}, false, 1)->steps(in, "spec", "state_in", "spec_e", "state_out");
            if (got.type != Type::Float || got.count() != x.size()) throw std::runtime_error("нейросеть ответила не той таблицей");
            r.assign(got.as<float>(), got.as<float>() + got.count());
        });
        return r;
    };
    try { return hear::cleanVoice(length, io, lanes) && !stop.stop_requested(); } catch (const Stopped &) { return false; }
}

}  // namespace neuro
