#include "follower.h"
#include "formline.h"
#include "formtables.h"
#include <algorithm>
#include <cmath>
#include <future>

namespace neuro {
namespace {
constexpr std::size_t kCells = 64 * 64, kDeep = 256, kThin = 64, kNear = 6, kNames = 16;      // кадров в памяти: шесть последних и первый
constexpr int kLostAfter = 12;
constexpr double kSame = .6;
constexpr std::int64_t kBlock = 24;                        // назад кадры берутся пачкой по порядку: так читать быстрее

std::vector<float> floats(const Tensor &t, std::size_t n, const char *what) {
    if (t.type != Type::Float || t.count() != n) throw std::runtime_error(std::string("слежение: не та таблица — ") + what);
    return {t.as<float>(), t.as<float>() + n};
}
double unlike(const core::Dots &a, const core::Dots &b) {
    if (a.rgb.size() != b.rgb.size() || a.rgb.empty()) return 255;
    std::int64_t s = 0;
    for (std::size_t i = 0; i < a.rgb.size(); ++i) s += std::abs(int(a.rgb[i]) - int(b.rgb[i]));
    return double(s) / double(a.rgb.size());
}
}  // namespace

std::vector<FormPoint> formPoints(const core::FollowStart &s, bool click) {
    std::vector<FormPoint> r;
    if (!click) r = {{s.from, 2}, {s.to, 3}};
    for (const core::HintDot &d : s.dots) r.push_back({{d.x, d.y}, d.yes ? 1 : 0});
    return r;
}

std::vector<float> formPixels(const core::Dots &picture) {
    constexpr float mean[3]{.485f, .456f, .406f}, std_[3]{.229f, .224f, .225f};
    const core::Dots s = core::resized(picture, kFormSide, kFormSide);
    constexpr std::size_t n = std::size_t(kFormSide) * kFormSide;
    if (s.rgb.size() != n * 3) return {};
    float table[3][256];
    for (int c = 0; c < 3; ++c) for (int v = 0; v < 256; ++v) table[c][v] = (float(v) / 255.f - mean[c]) / std_[c];
    std::vector<float> r(n * 3);
    for (std::size_t c = 0; c < 3; ++c) for (std::size_t i = 0; i < n; ++i) r[c * n + i] = table[c][s.rgb[i * 3 + c]];
    return r;
}

std::vector<float> FormMemory::step(const std::vector<float> &pixels, const std::vector<FormPoint> &points, std::stop_token stop) {
    std::vector<float> mask;
    Seen now;
    const auto how = m_bench->work(stop, [&](Room &r) {
        const auto net = [&](const wchar_t *name) { return r.load(m_folder / name, m_cpu); };
        const auto eye = net(L"vision_encoder.onnx"), hand = net(L"mask_decoder.onnx"), keep = net(L"memory_encoder.onnx");
        const Tensor x({1, 3, kFormSide, kFormSide}, pixels);
        auto seen = eye->run({{"pixel_values", x}}, {{"feats0", true}, {"feats1", true}, {"feats2"}, {"pos2"}});
        const std::vector<float> look = floats(seen[2].value, kDeep * kCells, "кадр");
        std::vector<float> with(look);                     // кадр вместе с тем, что помним
        if (!m_first) for (std::size_t c = 0; c < kDeep; ++c) for (std::size_t i = 0; i < kCells; ++i) with[c * kCells + i] += kNoMemory[c];
        else {
            r.check();
            const std::vector<float> place = floats(seen[3].value, kDeep * kCells, "места");
            const auto turned = [](const std::vector<float> &v) { std::vector<float> t(v.size()); for (std::size_t c = 0; c < kDeep; ++c) for (std::size_t i = 0; i < kCells; ++i) t[i * kDeep + c] = v[c * kCells + i]; return t; };
            std::vector<float> tokens, places, pointers;
            const auto add = [&](const Seen &s, std::size_t when) {
                tokens.insert(tokens.end(), s.tokens.begin(), s.tokens.end());
                for (std::size_t i = 0; i < s.places.size(); ++i) places.push_back(s.places[i] + kWhen[when][i % kThin]);
            };
            add(*m_first, kNear);
            for (std::size_t k = std::min(kNear, m_past.size()); k; --k) add(m_past[m_past.size() - k], k - 1);
            const auto name = [&](const Seen &s) { pointers.insert(pointers.end(), s.pointer.begin(), s.pointer.end()); };
            name(*m_first);
            for (std::size_t k = 0; k < std::min(kNames - 1, m_past.size()); ++k) name(m_past[m_past.size() - 1 - k]);
            const std::int64_t many = std::int64_t(tokens.size() / kThin), few = std::int64_t(pointers.size() / kThin);
            const Tensor a({kCells, 1, kDeep}, turned(look)), b({kCells, 1, kDeep}, turned(place)), c({many, 1, kThin}, tokens), d({many, 1, kThin}, places), e({few, 1, kThin}, pointers), f({few, 1, kThin}, std::vector<float>(pointers.size()));
            const auto y = net(L"memory_attention.onnx")->run({{"current_vision_features", a}, {"current_vision_position_embeddings", b}, {"spatial_memory", c}, {"spatial_memory_position_embeddings", d}, {"pointer_memory", e}, {"pointer_memory_position_embeddings", f}}, {{"conditioned_features"}});
            const std::vector<float> v = floats(y[0].value, kDeep * kCells, "память");
            for (std::size_t q = 0; q < kDeep; ++q) for (std::size_t i = 0; i < kCells; ++i) with[q * kCells + i] = v[i * kDeep + q];
        }
        r.check();
        std::vector<float> at;
        std::vector<std::int32_t> kind;
        for (const FormPoint &p : points) { at.push_back(float(p.at.x * kFormSide)); at.push_back(float(p.at.y * kFormSide)); kind.push_back(p.kind); }
        if (points.empty()) { at = {0, 0}; kind = {-1}; }
        const std::int64_t n = std::int64_t(kind.size());
        const Tensor g({1, kDeep, 64, 64}, with), h({1, 1, n, 2}, at), k(Type::Int32, {1, 1, n}, kind.data()), raw({1, kDeep, 64, 64}, look);
        auto y = hand->run({{"feats0", seen[0].kept}, {"feats1", seen[1].kept}, {"feats2", g}, {"input_points", h}, {"input_labels", k}}, {{"pred_masks"}, {"high_res_masks", true}, {"object_pointer"}, {"object_score_logits"}});
        const std::uint8_t clicked = !points.empty();
        const Tensor from(Type::Bool, {1}, &clicked);
        const auto z = keep->run({{"vision_features", raw}, {"pred_masks_high_res", y[1].kept}, {"is_mask_from_pts", from}}, {{"memory_tokens"}, {"memory_pos_enc"}});
        now = {floats(z[0].value, 512 * kThin, "запись"), floats(z[1].value, 512 * kThin, "место записи"), floats(y[2].value, kDeep, "имя предмета")};
        mask = floats(y[0].value, std::size_t(kFormMask) * kFormMask, "форма");
        if (!(floats(y[3].value, 1, "уверенность")[0] > 0)) mask.clear();
    }, Bench::Use::Heavy);
    m_cpu = m_cpu || how.fellBack;
    m_how.gpu = how.gpu && !m_cpu;
    if (how.fellBack) { m_how.fellBack = true; m_how.why = how.why; }
    if (!m_first) m_first = std::move(now);
    else { m_past.push_back(std::move(now)); if (m_past.size() >= kNames) m_past.erase(m_past.begin()); }
    return mask;
}

std::vector<core::Spot> findForm(const core::Dots &picture, const std::vector<FormPoint> &points, const FormNet &net, std::stop_token stop) {
    if (picture.w <= 0 || picture.h <= 0) return {};
    const auto y = net(formPixels(picture), points, stop);
    return y.empty() ? std::vector<core::Spot>{} : core::formLine(y.data(), kFormMask, kFormMask, double(picture.w) / picture.h);
}

// Сколько края рамки занято найденным, 0…1. Предмет в рамке касается её местами, а фон лежит вдоль неё
static double along(const std::vector<float> &mask, const core::Spot &a, const core::Spot &b) {
    constexpr int n = kFormMask, steps = 64;
    if (mask.size() != std::size_t(n) * n) return 0;
    int in = 0;
    const auto look = [&](double x, double y) { in += mask[std::size_t(std::clamp(int(y * n), 0, n - 1)) * n + std::size_t(std::clamp(int(x * n), 0, n - 1))] > 0; };
    const double dx = (b.x - a.x) * .02, dy = (b.y - a.y) * .02;
    for (int i = 0; i < steps; ++i) { const double k = (i + .5) / steps, x = a.x + (b.x - a.x) * k, y = a.y + (b.y - a.y) * k; look(x, a.y + dy); look(x, b.y - dy); look(a.x + dx, y); look(b.x - dx, y); }
    return in / (steps * 4.);
}

std::optional<Thing> findThing(const core::Dots &p, const std::vector<FormPoint> &told, const std::function<FormNet()> &make, std::stop_token stop) {
    if (p.w <= 0 || p.h <= 0) return {};
    std::vector<FormPoint> points = told;
    const auto pixels = formPixels(p);
    Thing whole{make()(pixels, points, stop), {0, 0, p.w, p.h}};
    // Рамка просторная — и нейросеть взяла фон. Тогда подсказка: предмет посередине. Сразу её давать нельзя: у кольца там пусто
    if (points.size() == 2 && points[0].kind == 2 && points[1].kind == 3 && (whole.mask.empty() || along(whole.mask, points[0].at, points[1].at) > .1)) {
        points.push_back({{(points[0].at.x + points[1].at.x) / 2, (points[0].at.y + points[1].at.y) / 2}, 1});
        std::vector<float> better = make()(pixels, points, stop);
        if (!better.empty()) whole.mask = std::move(better); else points = told;
    }
    constexpr int n = kFormMask;
    int x0 = n, y0 = n, x1 = -1, y1 = -1;
    if (whole.mask.size() == std::size_t(n) * n) for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) if (whole.mask[std::size_t(y) * n + std::size_t(x)] > 0) { x0 = std::min(x0, x); x1 = std::max(x1, x + 1); y0 = std::min(y0, y); y1 = std::max(y1, y + 1); }
    if (x1 < 0) return {};
    // Участок — найденное с полем; почти вся картинка — крупнее уже некуда
    const double pad = std::max(x1 - x0, y1 - y0) * .12 + 2;
    const auto to = [](double v, int size) { return std::clamp(int(std::lround(v * size / n)), 0, size); };
    const core::Cell at{to(x0 - pad, p.w), to(y0 - pad, p.h), to(x1 + pad, p.w), to(y1 + pad, p.h)};
    if (at.w() < 16 || at.h() < 16 || (at.w() > p.w * .8 && at.h() > p.h * .8)) return whole;
    core::Dots part{at.w(), at.h(), std::vector<std::uint8_t>(std::size_t(at.w()) * std::size_t(at.h()) * 3)};
    for (int y = 0; y < part.h; ++y) std::copy_n(p.rgb.begin() + (std::ptrdiff_t(y + at.y0) * p.w + at.x0) * 3, std::ptrdiff_t(part.w) * 3, part.rgb.begin() + std::ptrdiff_t(y) * part.w * 3);
    const auto inside = [&](double x, double y) { return core::Spot{std::clamp((x * p.w - at.x0) / at.w(), 0., 1.), std::clamp((y * p.h - at.y0) / at.h(), 0., 1.)}; };
    std::vector<FormPoint> again{{inside(double(x0) / n, double(y0) / n), 2}, {inside(double(x1) / n, double(y1) / n), 3}};
    for (const FormPoint &q : points) if (q.kind < 2) again.push_back({inside(q.at.x, q.at.y), q.kind});
    Thing close{make()(formPixels(part), again, stop), at};
    if (close.mask.size() != std::size_t(n) * n) return whole;
    // Вблизи увидела другое — верим первому взгляду
    std::size_t both = 0, any = 0;
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        const double px = at.x0 + (x + .5) * at.w() / n, py = at.y0 + (y + .5) * at.h() / n;
        const bool now = close.mask[std::size_t(y) * n + std::size_t(x)] > 0, was = whole.mask[std::size_t(std::min(n - 1, int(py * n / p.h))) * n + std::size_t(std::min(n - 1, int(px * n / p.w)))] > 0;
        both += now && was;
        any += now || was;
    }
    return double(both) > .75 * double(any) ? close : whole;
}

FollowEnd followForm(const FollowJob &job, const FormNet &net, std::stop_token stop, const std::function<void(int, int, const core::FormAt *)> &progress) {
    struct Ready { bool there = false; core::Dots little; std::vector<float> pixels; };
    const std::int64_t way = job.to < job.from ? -1 : 1;
    const int count = int(std::llabs(job.to - job.from)) + 1;
    std::map<std::int64_t, std::shared_ptr<const core::Dots>> block;
    core::Dots before;                                     // кадр, на который смотрела подготовка: одинаковый готовить незачем
    const auto prepare = [&](std::int64_t frame) {
        Ready r;
        std::shared_ptr<const core::Dots> p;
        if (way > 0) p = job.picture(frame);
        else {
            if (!block.contains(frame)) { block.clear(); for (std::int64_t i = std::max(job.to, frame - kBlock + 1); i <= frame && !stop.stop_requested(); ++i) block[i] = job.picture(i); }
            p = block[frame];
        }
        if (!p || stop.stop_requested()) return r;
        r.there = true;
        r.little = core::resized(*p, 96, 54);
        if (unlike(r.little, before) >= kSame) r.pixels = formPixels(*p);
        before = r.little;
        return r;
    };
    FollowEnd end;
    std::vector<core::Spot> last;                          // последний найденный контур
    int misses = 0;
    std::future<Ready> ahead;
    const auto points = formPoints(job.start, false);
    try {
        for (int i = 0; i < count; ++i) {
            const std::int64_t frame = job.from + way * i;
            Ready now = ahead.valid() ? ahead.get() : prepare(frame);
            if (stop.stop_requested()) throw Stopped{};
            if (!now.there) throw Trouble(Trouble::Failed, "кадр не собрался");
            if (i + 1 < count) ahead = std::async(std::launch::async, prepare, frame + way);
            core::FormAt at{frame, {}};
            // Одинаковый кадр — прежний ответ; сразу после кадра без предмета — последний найденный контур
            if (now.pixels.empty()) at.line = last;
            else {
                ++end.looked;
                const auto y = net(now.pixels, i ? std::vector<FormPoint>{} : points, stop);
                if (!y.empty()) at.line = core::formLine(y.data(), kFormMask, kFormMask, job.aspect);
            }
            if (at.line.empty()) {
                ++misses;
                if (end.found.empty() || misses >= kLostAfter) { end.lost = end.found.empty() ? frame : end.found.back().frame; break; }
                if (progress) progress(i + 1, count, nullptr);
                continue;
            }
            end.missed += misses;
            misses = 0;
            last = at.line;
            end.found.push_back(std::move(at));
            if (progress) progress(i + 1, count, &end.found.back());
        }
    } catch (const Stopped &) { end.stopped = true; }
    if (ahead.valid()) ahead.wait();
    if (end.lost < 0) end.missed += misses;
    return end;
}

}  // namespace neuro
