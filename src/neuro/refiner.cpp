#include "refiner.h"
#include "erasing.h"
#include <algorithm>
#include <cmath>
#include <fstream>

namespace neuro {
namespace {
constexpr double kScale = .18215;                          // во столько раз сжатый кадр у этой нейросети мельче
constexpr int kText = 77 * 768;

std::vector<float> emptyText(const std::filesystem::path &file) {      // ответ на пустой запрос; .npy — заголовок и числа подряд
    std::ifstream f(file, std::ios::binary);
    std::vector<char> all((std::istreambuf_iterator<char>(f)), {});
    constexpr std::size_t size = std::size_t(kText) * 4;
    if (all.size() < size + 10 || std::string(all.begin() + 1, all.begin() + 6) != "NUMPY") throw std::runtime_error("файл нейросети испорчен");
    std::vector<float> r(static_cast<std::size_t>(kText));
    std::memcpy(r.data(), all.data() + all.size() - size, size);
    return r;
}
Tensor halves(std::vector<std::int64_t> d, const std::vector<float> &v) {
    std::vector<std::uint16_t> h(v.size());
    std::transform(v.begin(), v.end(), h.begin(), toHalf);
    return Tensor(Type::Half, std::move(d), h.data());
}
std::vector<float> floats(const Tensor &t) {
    if (t.type == Type::Float) return {t.as<float>(), t.as<float>() + t.count()};
    if (t.type != Type::Half) throw std::runtime_error("нейросеть ответила не теми числами");
    std::vector<float> r(t.count());
    std::transform(t.as<std::uint16_t>(), t.as<std::uint16_t>() + r.size(), r.begin(), fromHalf);
    return r;
}
}  // namespace

std::vector<core::Pixels> refined(Bench &bench, const std::filesystem::path &folder, const std::vector<core::Pixels> &frames, const std::vector<core::Hole> &holes,
                                  const std::vector<core::Pixels> &prior, std::stop_token stop, const std::function<void(double)> &progress, int most, bool cpu, Noise noise, bool tint) {
    const int n = int(frames.size()), W = n ? frames[0].w : 0, H = n ? frames[0].h : 0;
    if (n < core::kRefineFrames || holes.size() != frames.size() || prior.size() != frames.size() || W % 8 || H % 8) throw std::runtime_error("не те кадры для «Максимума»");
    const double k = std::min(1., std::sqrt(double(most) / (double(W) * H)));
    const int w = std::max(64, int(W * k) / 8 * 8), h = std::max(64, int(H * k) / 8 * 8), lw = w / 8, lh = h / 8;
    const bool less = w != W || h != H;
    const std::size_t dots = std::size_t(w) * std::size_t(h), one = std::size_t(lw) * std::size_t(lh) * 4;
    constexpr int by = 8;                                  // настолько шире дыра, которую нейросеть рисует заново
    std::vector<core::Hole> wide;
    for (const core::Hole &x : holes) {
        core::Hole s(dots);
        if (!less) s = x;
        else for (int y = 0; y < H; ++y) for (int c = 0; c < W; ++c) if (x[std::size_t(y) * std::size_t(W) + std::size_t(c)])
            for (const int j : {int(std::int64_t(y) * h / H), int((std::int64_t(y + 1) * h - 1) / H)}) for (const int i : {int(std::int64_t(c) * w / W), int((std::int64_t(c + 1) * w - 1) / W)}) s[std::size_t(j) * std::size_t(w) + std::size_t(i)] = 1;
        wide.push_back(core::swollen(s, w, h, by));
    }
    const auto picture = [&](const core::Pixels &full, const core::Hole *off) {    // −1…1, по плоскостям; под дырой — чёрное
        const core::Pixels p = less ? core::resized(full, w, h) : full;
        std::vector<float> v(dots * 3, -1.f);
        for (std::size_t i = 0; i < dots; ++i) if (!off || !(*off)[i]) for (std::size_t c = 0; c < 3; ++c) v[c * dots + i] = float(p.data[i] >> c * 10 & 1023) / 511.5f - 1.f;
        return v;
    };
    if (!noise) noise = core::Draws(42);
    std::vector<core::Pixels> result;

    bench.work(stop, [&](Room &room) {
        if (room.card() < 0 && !cpu) throw NoCard("видеокарты нет");
        const std::vector<float> text = emptyText(folder / "text_embeds.npy");
        const Tensor text1 = halves({1, 77, 768}, text);
        std::vector<float> many;
        for (int i = 0; i < core::kRefineFrames; ++i) many.insert(many.end(), text.begin(), text.end());
        const Tensor texts = halves({core::kRefineFrames, 77, 768}, many);
        double did = 0;
        // Доли — по числу счётов: сжать, два шага, развернуть
        const int windows = int(core::refineWindows(n, false).size() + core::refineWindows(n, true).size()) + (n > core::kRefineFrames * 2 ? 2 : 0);
        const double all = n * .3 + windows * 22. + n * .2;
        const auto tell = [&](double x) { room.check(); did += x; if (progress) progress(std::min(1., did / all)); };
        const auto file = [&](const char *part) { return folder / (std::string(part) + ".onnx"); };
        const auto model = [&](const char *part, const Room::Sizes &sizes) { return room.load(file(part), cpu, sizes, true); };
        const Room::Sizes full{{"N", 1}, {"H", h}, {"W", w}}, small_{{"N", 1}, {"h", lh}, {"w", lw}}, step{{"F", core::kRefineFrames}, {"h", lh}, {"w", lw}};

        const auto packed = [&](const std::vector<float> &v) {                      // кадр → сжатый
            const Tensor x({1, 3, h, w}, v);
            const std::vector<float> m = floats(model("vae_encoder", full)->run({{"image", x}}, {{"moments"}})[0].value), z = noise(one);
            if (m.size() != one * 2) throw std::runtime_error("нейросеть ответила не той таблицей");
            std::vector<float> r(one);
            for (std::size_t i = 0; i < one; ++i) r[i] = float((m[i] + std::exp(.5 * std::clamp(double(m[one + i]), -30., 20.)) * z[i]) * kScale);
            return r;
        };
        const auto shown = [&](const std::vector<float> &v) {                       // сжатый → кадр
            std::vector<float> z(v);
            for (float &x : z) x = float(x / kScale);
            const Tensor t({1, 4, lh, lw}, z);
            const std::vector<float> got = floats(model("vae_decoder", small_)->run({{"latents", t}}, {{"image"}})[0].value);
            if (got.size() != dots * 3) throw std::runtime_error("нейросеть ответила не той таблицей");
            core::Pixels p{w, h, std::vector<std::uint32_t>(dots, 3u << 30)};
            for (std::size_t i = 0; i < dots; ++i) for (std::size_t c = 0; c < 3; ++c) p.data[i] |= std::uint32_t(std::clamp(got[c * dots + i] / 2.f + .5f, 0.f, 1.f) * 1023.f + .5f) << c * 10;
            return p;
        };
        using Lat = std::vector<std::vector<float>>;                                // по кадрам
        // Два шага по окнам: что нарисовано — в lat
        const auto drawn = [&](const std::vector<std::vector<float>> &pictures, const std::vector<const core::Hole *> &shut, Lat lat) {
            const int count = int(lat.size());
            Lat cond;                                                               // сжатый кадр с чёрной дырой и где она
            for (int i = 0; i < count; ++i) {
                cond.push_back(packed(pictures[std::size_t(i)]));
                for (int y = 0; y < lh; ++y) for (int x = 0; x < lw; ++x) cond.back().push_back(shut[std::size_t(i)] && (*shut[std::size_t(i)])[std::size_t(y) * 8 * std::size_t(w) + std::size_t(x) * 8] ? 0.f : 1.f);
                tell(.1);
            }
            room.unload(file("vae_encoder"));
            const auto together = [&](const Lat &l, const core::PaintPart &q) { std::vector<float> v; for (int i = q.from; i < q.to; ++i) v.insert(v.end(), l[std::size_t(i)].begin(), l[std::size_t(i)].end()); return v; };
            for (int s = 0; s < 2; ++s) {
                const auto parts = core::refineWindows(count, s == 1);
                const Tensor when({1}, std::vector<std::int64_t>{core::kRefineSteps[s]});
                // Сначала подсказки всех окон, потом рисование: вместе две большие нейросети в видеопамять не влезают
                std::vector<std::vector<Got>> hints;
                std::vector<Want> names;
                {
                    const auto m = model("brushnet", step);
                    for (const auto &x : m->outs) names.push_back({x.name});
                    for (const auto &q : parts) {
                        const Tensor x = halves({q.size(), 4, lh, lw}, together(lat, q)), c = halves({q.size(), 5, lh, lw}, together(cond, q));
                        hints.push_back(m->run({{"sample", x}, {"timestep", when}, {"text", texts}, {"cond", c}}, names));
                        tell(9);
                    }
                }
                room.unload(file("brushnet"));
                Lat next(lat.size());
                {
                    const auto m = model("unet", {});
                    for (std::size_t j = 0; j < parts.size(); ++j) {
                        const auto &q = parts[j];
                        std::vector<float> x = together(lat, q);
                        const Tensor sample = halves({q.size(), 4, lh, lw}, x);
                        std::vector<Input> in{{"sample", sample}, {"timestep", when}, {"text", text1}};
                        for (std::size_t i = 0; i < names.size(); ++i) in.emplace_back(names[i].name, hints[j][i].value);
                        const std::vector<float> e = floats(m->run(in, {{"noise"}})[0].value);
                        hints[j].clear();
                        if (e.size() != x.size()) throw std::runtime_error("нейросеть ответила не той таблицей");
                        core::refineStep(x, e, s);
                        int over = 0;
                        while (over < q.size() && !next[std::size_t(q.from + over)].empty()) ++over;
                        const std::vector<float> share = core::refineShare(over, q.size());
                        for (int i = 0; i < q.size(); ++i) {
                            auto &to = next[std::size_t(q.from + i)];
                            const float *from = x.data() + std::size_t(i) * one, mine = share[std::size_t(i)];
                            if (to.empty()) to.assign(from, from + one); else for (std::size_t v = 0; v < one; ++v) to[v] = to[v] * (1 - mine) + from[v] * mine;
                        }
                        tell(13);
                    }
                }
                room.unload(file("unet"));
                lat = std::move(next);
            }
            return lat;
        };
        const auto noisy = [&](const std::vector<float> &x, const float *z) { std::vector<float> r(one); for (std::size_t i = 0; i < one; ++i) r[i] = float(core::kRefineStart * x[i] + core::kRefineNoise * z[i]); return r; };

        const std::vector<float> start = noise(one * core::kRefineFrames);
        Lat lat;
        std::vector<std::vector<float>> pictures;
        std::vector<const core::Hole *> shut;
        for (int i = 0; i < n; ++i) { lat.push_back(packed(picture(prior[std::size_t(i)], nullptr))); tell(.1); }
        for (int i = 0; i < n; ++i) { pictures.push_back(picture(frames[std::size_t(i)], &wide[std::size_t(i)])); shut.push_back(&wide[std::size_t(i)]); }
        if (n > core::kRefineFrames * 2) {                 // сперва 22 кадра со всего куска: они держат одну картинку от начала до конца
            std::vector<int> some;
            for (int i = 0; i < core::kRefineFrames; ++i) some.push_back(int(i * (double(n) / core::kRefineFrames)));
            std::vector<std::vector<float>> p;
            std::vector<const core::Hole *> s;
            Lat l;
            for (std::size_t j = 0; j < some.size(); ++j) { const std::size_t i = std::size_t(some[j]); p.push_back(pictures[i]); s.push_back(shut[i]); l.push_back(noisy(lat[i], start.data() + j * one)); }
            l = drawn(p, s, std::move(l));
            for (std::size_t j = 0; j < some.size(); ++j) {
                const std::size_t i = std::size_t(some[j]);
                const core::Pixels made = shown(l[j]);
                for (std::size_t d = 0; d < dots; ++d) for (std::size_t c = 0; c < 3; ++c) pictures[i][c * dots + d] = float(made.data[d] >> c * 10 & 1023) / 511.5f - 1.f;
                lat[i] = std::move(l[j]);
                shut[i] = nullptr;
            }
            room.unload(file("vae_decoder"));
        }
        for (int i = 0; i < n; ++i) lat[std::size_t(i)] = noisy(lat[std::size_t(i)], start.data() + std::size_t(i % core::kRefineFrames) * one);
        lat = drawn(pictures, shut, std::move(lat));

        result = frames;
        for (int i = 0; i < n; ++i) {
            const std::size_t f = std::size_t(i);
            core::Pixels made = shown(lat[f]);
            if (tint) core::untint(made, less ? core::resized(frames[f], w, h) : frames[f], wide[f]);
            if (less) made = core::resized(made, W, H);
            const std::vector<float> share = core::refineCover(holes[f], W, H, int(std::ceil(by / k)));
            for (std::size_t d = 0; d < share.size(); ++d) if (share[d] > 0) {
                std::uint32_t v = 3u << 30;
                for (int c = 0; c < 3; ++c) v |= std::uint32_t(float(made.data[d] >> c * 10 & 1023) * share[d] + float(result[f].data[d] >> c * 10 & 1023) * (1 - share[d]) + .5f) << c * 10;
                result[f].data[d] = v;
            }
            tell(.2);
        }
        room.unload(file("vae_decoder"));
    }, Bench::Use::Heavy);
    return result;
}

}  // namespace neuro
