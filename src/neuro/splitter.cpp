#include "splitter.h"

namespace neuro {

SplitDone splitVoice(Bench &bench, const std::filesystem::path &model, std::int64_t length, hear::SplitIo io, std::stop_token stop, bool cpu) {
    using namespace hear;
    constexpr std::size_t bins = kSplitBins, frames = kSplitFrames;
    SplitDone r;
    // Каждый кусок — отдельная работа помощника: видеокарта не справилась посреди счёта — процессор продолжает с того же места
    io.net = [&](const std::vector<float> &x) {
        std::vector<float> v(frames * bins * 2);
        const Tensor in({1, kSplitFrames, kSplitBins, 2}, x);
        const Bench::Done how = bench.work(stop, [&](Room &room) {
            // Слои — по отдельности: склеенные, видеокарта складывает полосы частот неверно, и голос выходит чужим
            const bool cuda = !cpu && room.cuda();
            const Tensor got = std::move(room.load(model, cpu, {{"chunks", 1}, {"frames", kSplitFrames}}, true, 0, cuda)->run({{"spec", in}}, {{"speech"}})[0].value);
            if (got.type != Type::Float || got.count() != v.size()) throw std::runtime_error("нейросеть ответила не той таблицей");
            const float *g = got.as<float>();              // в ответе — частоты × кадры
            for (std::size_t k = 0; k < bins; ++k) for (std::size_t f = 0; f < frames; ++f) for (std::size_t c = 0; c < 2; ++c) v[(f * bins + k) * 2 + c] = g[(k * frames + f) * 2 + c];
        }, Bench::Use::Heavy);
        r.how.gpu = how.gpu && !cpu;
        if (how.fellBack) { r.how.fellBack = cpu = true; r.how.why = how.why; }
        return v;
    };
    try { r.stopped = !hear::splitVoice(length, io) || stop.stop_requested(); } catch (const Stopped &) { r.stopped = true; }
    return r;
}

}  // namespace neuro
