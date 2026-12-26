#include "eraser.h"
#include <algorithm>

namespace neuro {

std::vector<std::vector<float>> erased(Bench &bench, const std::filesystem::path &file, const std::vector<core::FillSheet> &in, std::stop_token stop, Bench::Done *how) {
    std::vector<std::vector<float>> all;
    const auto done = bench.work(stop, [&](Room &r) {
        all.clear();                                       // видеокарта не справилась — считаем заново на процессоре
        const auto model = r.load(file);
        constexpr std::int64_t n = core::kFillNet;
        // По одной: разное число картинок за раз заставляет видеокарту готовиться заново
        for (const core::FillSheet &s : in) {
            r.check();
            const Tensor image({1, 3, n, n}, s.rgb), mask({1, 1, n, n}, s.hole);
            const Tensor y = std::move(model->run({{"image", image}, {"mask", mask}}, {{model->outs.at(0).name}}).at(0).value);
            if (y.type != Type::Float || y.count() != s.rgb.size()) throw std::runtime_error("заливка ответила не той таблицей");
            std::vector<float> out(y.as<float>(), y.as<float>() + y.count());
            for (float &v : out) v = std::clamp(v / 255.f, 0.f, 1.f);
            all.push_back(std::move(out));
        }
    });
    if (how) *how = done;
    return all;
}

}  // namespace neuro
