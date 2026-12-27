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

CleanDone cleanWhole(Bench &bench, const std::filesystem::path &model, const hear::CleanWindows &windows, std::int64_t length, hear::CleanIo io, std::stop_token stop, bool cpu) {
    CleanDone r;
    io.net = [&](const std::vector<float> &x, int lanes, int wide) {
        std::vector<float> y;
        for (int n = 0; n < lanes; ++n) {
            const Tensor in({1, wide}, std::vector<float>(x.begin() + std::ptrdiff_t(n) * wide, x.begin() + std::ptrdiff_t(n + 1) * wide));
            const std::size_t before = y.size();
            const Bench::Done how = bench.work(stop, [&](Room &room) {
                y.resize(before);
                const Tensor got = std::move(room.load(model, cpu, {}, true)->run({{"sound", in}}, {{"voice"}})[0].value);
                if (got.type != Type::Float || got.count() != std::size_t(wide)) throw std::runtime_error("нейросеть ответила не той таблицей");
                y.insert(y.end(), got.as<float>(), got.as<float>() + wide);
            });
            r.how.gpu = how.gpu && !cpu;
            if (how.fellBack) { r.how.fellBack = cpu = true; r.how.why = how.why; }
        }
        return y;
    };
    try { r.stopped = !hear::cleanWindows(length, io, windows) || stop.stop_requested(); } catch (const Stopped &) { r.stopped = true; }
    return r;
}

}  // namespace neuro
