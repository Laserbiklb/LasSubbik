#include "holder.h"
#include "settle.h"
#include <algorithm>
#include <cmath>
#include <future>
#include <map>

namespace neuro {
namespace {
constexpr std::size_t kSide = std::size_t(kDotSide), kGrid = 1024, kLayers = 12, kFeature = 768;
constexpr int kLostAfter = 4;                              // негодных кадров подряд
constexpr std::int64_t kBlock = 12;
constexpr double kWide = 2;                                // во столько раз шире смотрим, когда предмет потерялся
constexpr double kLike = .35, kLikeLast = .6, kSure = .8, kPart = .3;  // похож на первый кадр; на прошлый; настолько, что можно по нему подгонять

struct View { int x = 0, y = 0, side = 1; };               // квадрат картинки, который видит нейросеть
// most — больше этого участок не бывает
View viewOf(const core::Corners &c, double grow, int most) {
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    for (const core::Spot &s : c) { x0 = std::min(x0, s.x); y0 = std::min(y0, s.y); x1 = std::max(x1, s.x); y1 = std::max(y1, s.y); }
    View v;
    v.side = std::min(std::max(kDotSide, int(std::lround(2 * grow * std::max(x1 - x0, y1 - y0)))), std::max(kDotSide, most));
    v.x = int(std::lround((x0 + x1) / 2 - v.side / 2.));
    v.y = int(std::lround((y0 + y1) / 2 - v.side / 2.));
    return v;
}
// За краем картинки — её крайние точки
std::vector<float> pixelsOf(const core::Dots &p, const View &v) {
    core::Dots c;
    c.w = c.h = v.side;
    c.rgb.resize(std::size_t(v.side) * std::size_t(v.side) * 3);
    std::vector<std::size_t> at(std::size_t(v.side));
    for (int i = 0; i < v.side; ++i) at[std::size_t(i)] = std::size_t(std::clamp(v.x + i, 0, p.w - 1)) * 3;
    for (int j = 0; j < v.side; ++j) {
        const std::uint8_t *from = p.rgb.data() + std::size_t(std::clamp(v.y + j, 0, p.h - 1)) * std::size_t(p.w) * 3;
        std::uint8_t *to = c.rgb.data() + std::size_t(j) * std::size_t(v.side) * 3;
        for (const std::size_t x : at) { *to++ = from[x]; *to++ = from[x + 1]; *to++ = from[x + 2]; }
    }
    if (v.side != kDotSide) c = core::resized(c, kDotSide, kDotSide);
    std::vector<float> r(kSide * kSide * 3);
    for (std::size_t k = 0; k < 3; ++k) for (std::size_t i = 0; i < kSide * kSide; ++i) r[k * kSide * kSide + i] = float(c.rgb[i * 3 + k]) / 127.5f - 1.f;
    return r;
}
// Какую часть рамки занимают согласные точки
double spread(const std::vector<core::Spot> &v) {
    if (v.size() < 3) return 0;
    auto p = v;
    std::sort(p.begin(), p.end(), [](const core::Spot &a, const core::Spot &b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    std::vector<core::Spot> h;
    for (int side = 0; side < 2; ++side) {
        const std::size_t base = h.size();
        for (const core::Spot &s : p) {
            while (h.size() >= base + 2) { const core::Spot &a = h[h.size() - 2], &b = h.back(); if ((b.x - a.x) * (s.y - a.y) - (b.y - a.y) * (s.x - a.x) > 0) break; h.pop_back(); }
            h.push_back(s);
        }
        h.pop_back();
        std::reverse(p.begin(), p.end());
    }
    double s = 0;
    for (std::size_t i = 0; i < h.size(); ++i) s += h[i].x * h[(i + 1) % h.size()].y - h[(i + 1) % h.size()].x * h[i].y;
    return std::abs(s) / 2;
}
core::Corners moved(const core::Corners &c, const core::Plane &p) { core::Corners r; for (std::size_t i = 0; i < 4; ++i) r[i] = p(c[i].x, c[i].y); return r; }
}  // namespace

DotSeen DotMemory::step(const std::vector<float> &pixels, const std::vector<core::Spot> &start, std::stop_token stop) {
    DotSeen seen;
    KeptPtr next;
    if (!start.empty()) m_start = start;
    const auto how = m_bench->work(stop, [&](Room &r) {
        seen = {};
        if (start.empty() && !(m_state && r.holds(m_state))) { seen.forgot = true; return; }
        const auto net = r.load(m_folder / L"tapnext.onnx", m_cpu);
        const std::int64_t n = std::int64_t(m_start.size());
        std::vector<float> at;
        for (const core::Spot &s : m_start) { at.push_back(float(s.x)); at.push_back(float(s.y)); }
        const Tensor frame({1, 3, kDotSide, kDotSide}, pixels), points({n, 2}, at), first({1}, std::vector<float>{start.empty() ? 0.f : 1.f});
        Tensor none;
        if (!start.empty()) { none.type = Type::Half; none.dims = {std::int64_t(kLayers), std::int64_t(kGrid) + n, 4, std::int64_t(kFeature)}; none.data.resize(std::size_t(bytesOf(none.type, none.dims))); }
        std::vector<Input> in{{"frame", frame}, {"points", points}, {"first", first}};
        if (start.empty()) in.push_back({"state", m_state}); else in.push_back({"state", none});
        auto y = net->run(in, {{"spot"}, {"seen"}, {"next", true}});
        if (y[0].value.count() != std::size_t(n) * 2 || y[1].value.count() != std::size_t(n)) throw std::runtime_error("слежение: не та таблица");
        for (std::size_t i = 0; i < std::size_t(n); ++i) {
            seen.at.push_back({y[0].value.as<float>()[i * 2], y[0].value.as<float>()[i * 2 + 1]});
            seen.seen.push_back(y[1].value.as<float>()[i] > 0);
        }
        next = y[2].kept;
    }, Bench::Use::Heavy);
    m_cpu = m_cpu || how.fellBack;
    m_how.gpu = how.gpu && !m_cpu;
    if (how.fellBack) { m_how.fellBack = true; m_how.why = how.why; }
    m_state = std::move(next);
    return seen;
}

HoldEnd holdOn(const HoldJob &job, const DotNet &net, std::stop_token stop, const std::function<void(int, int, bool)> &progress) {
    using Picture = std::shared_ptr<const core::Dots>;
    const std::int64_t way = job.to < job.from ? -1 : 1;
    const int count = int(std::llabs(job.to - job.from)) + 1;
    std::map<std::int64_t, Picture> block;
    const auto fetch = [&](std::int64_t frame) -> Picture {
        if (way > 0) return job.picture(frame);
        if (!block.contains(frame)) { block.clear(); for (std::int64_t i = std::max(job.to, frame - kBlock + 1); i <= frame && !stop.stop_requested(); ++i) block[i] = job.picture(i); }
        return block[frame];
    };
    std::future<Picture> ahead;
    HoldEnd end;

    // Дальше — в точках картинки: она бывает меньше кадра проекта
    double k = 1, unit = 1;
    core::Corners start{}, last{};
    core::Likeness sample, recent;                             // каким предмет был на первом кадре и на последнем годном
    struct Grid { std::vector<core::Spot> dots; core::Plane base; double turn = 0, size = 1; } grid;
    core::PathAt now;                                      // последнее годное: от первого кадра, точки картинки
    core::PathAt before;                                   // и годное до него: куда предмет движется
    struct Clear { Picture picture; core::PathAt pose; core::Corners at; } clear;        // последний кадр, где предмет виден хорошо
    View view;
    int bad = 0, shown = 0;                                // shown — сколько точек было видно сразу после установки сетки
    bool searching = false;

    // Сетка — на кадре p, где предмет стоит в at; закрытые места пропускаем. where — участок, он не меняется до следующей сетки по размеру
    const auto plant = [&](const Picture &p, const core::PathAt &pose, const core::Corners &at, const View &where, std::size_t least) {
        core::MaskBox b = job.box;
        b.at = at;
        std::vector<core::Spot> dots = core::trackDots(job.look, b, p->w, p->h), places, keep, in;
        const core::Plane home = pose.plane.back();
        for (const core::Spot &s : dots) places.push_back(home(s.x, s.y));
        const std::vector<bool> open = sample.open(*p, pose.plane, places);
        for (std::size_t q = 0; q < dots.size(); ++q) {
            const core::Spot s{(dots[q].x - where.x) * kDotSide / where.side, (dots[q].y - where.y) * kDotSide / where.side};
            if (open[q] && s.x > 0 && s.y > 0 && s.x < kDotSide && s.y < kDotSide) { keep.push_back(dots[q]); in.push_back(s); }
        }
        if (keep.size() < least) return false;
        grid = {std::move(keep), pose.plane, pose.turn, pose.size};
        view = where;
        net(pixelsOf(*p, view), in, stop);
        ++end.grids;
        shown = 0;
        return true;
    };
    const auto most = [](const Picture &p) { return std::max(p->w, p->h); };
    try {
        for (int i = 0; i < count; ++i) {
            const std::int64_t frame = job.from + way * i;
            const Picture p = ahead.valid() ? ahead.get() : fetch(frame);
            if (stop.stop_requested()) throw Stopped{};
            if (!p) throw Trouble(Trouble::Failed, "кадр не собрался");
            if (i + 1 < count) ahead = std::async(std::launch::async, fetch, frame + way);
            if (!i) {
                k = double(p->w) / job.w;
                unit = p->w / 960.;
                for (std::size_t c = 0; c < 4; ++c) start[c] = {job.box.at[c].x * k, job.box.at[c].y * k};
                last = start;
                sample = core::Likeness(*p, job.look, start);
                recent = sample;
                now.frame = frame;
                before = now;
                end.found.push_back(now);
                clear = {p, now, start};
                if (!core::quadGood(start) || sample.plain() || !plant(p, now, start, viewOf(start, 1, most(p)), 6)) { end.blank = true; end.lost = frame; break; }
                if (progress) progress(1, count, true);
                continue;
            }
            // Участок едет за предметом, но размер держит: от перемены размера нейросеть сбивается
            if (!searching) {
                const View next = viewOf(last, 1, most(p));
                view = {next.x + (next.side - view.side) / 2, next.y + (next.side - view.side) / 2, view.side};
            }
            const std::vector<float> pixels = pixelsOf(*p, view);
            DotSeen y = net(pixels, {}, stop);
            if (y.forgot) {
                if (!plant(clear.picture, clear.pose, clear.at, searching ? view : viewOf(clear.at, 1, most(p)), 6)) { end.lost = end.found.back().frame; break; }
                y = net(pixelsOf(*p, view), {}, stop);
            }
            std::vector<core::Pair> pairs;
            for (std::size_t q = 0; q < y.at.size() && q < grid.dots.size(); ++q) if (y.seen[q]) pairs.push_back({grid.dots[q], {view.x + y.at[q].x * view.side / kDotSide, view.y + y.at[q].y * view.side / kDotSide}});
            const int all = int(grid.dots.size()), visible = int(pairs.size());
            const double reach = std::max(2.5 * unit, 1.2 * view.side / kDotSide);
            const auto m = core::movedAs(pairs, reach, job.surface);
            const bool first = !shown;                     // первый шаг после установки сетки
            if (first) shown = std::max(1, visible);
            const auto fits = [&](const core::Plane &to, core::Corners &quad) {
                for (const core::Spot &s : start) if (!(to.depth(s.x, s.y) > 0)) return false;
                quad = moved(start, to);
                const double area = core::quadArea(quad), was = core::quadArea(last), ratio = area / std::max(was, 1e-9);
                if (!core::quadGood(quad) || area < 16) return false;
                if (searching) return ratio >= .4 && ratio <= 2.5;
                double far_ = 0;
                for (std::size_t c = 0; c < 4; ++c) far_ = std::max(far_, std::hypot(quad[c].x - last[c].x, quad[c].y - last[c].y));
                return ratio >= .75 && ratio <= 1.33 && far_ <= std::max(40 * unit, .6 * std::sqrt(was)) * (1 + bad);
            };
            core::PathAt found;
            found.frame = frame;
            core::Corners quad{};
            bool good = false, exact = false;
            if (m) {
                found.plane = grid.base.then(m->plane);
                found.turn = grid.turn + m->turn;
                found.size = grid.size * m->size;
                good = fits(found.plane, quad) && m->count >= (searching ? std::max(12, int(std::ceil(.15 * all))) : std::max(6, int(std::ceil(.12 * all))));
                if (good && job.surface) {
                    std::vector<core::Spot> at;
                    for (std::size_t q = 0; q < pairs.size(); ++q) if (m->good[q]) at.push_back(pairs[q].now);
                    good = spread(at) >= .2 * core::quadArea(quad);
                }
            }
            if (i == 1 && (!m || m->count < std::max(6, int(std::ceil(.12 * all))))) { end.blank = true; end.lost = job.from; break; }
            // Нейросеть ошибается на точку-другую, а изредка и сильнее: ставим точно по картинке первого кадра.
            // Не вышло от её ответа — от прежнего движения предмета
            std::vector<core::Plane> tries;
            if (good) tries.push_back(found.plane);
            if (!searching) { tries.push_back(now.plane.then(before.plane.back().then(now.plane))); tries.push_back(now.plane); }
            // Из подошедших — самое похожее. Закрытый предмет похож мало, зато его открытая часть стоит точно
            double best = 0;
            const bool told = good;                        // первым стоит ответ нейросети
            for (std::size_t t = 0; t < tries.size(); ++t) {
                core::Plane to = tries[t];
                core::Corners at{};
                if (!fits(to, at) || !sample.settle(*p, to, 4 * reach, job.surface)) continue;
                const double like = sample.alike(*p, to), part = like > .95 ? 1 : sample.seen(*p, to);
                if ((like < kSure && (t || !told || like < .2 || part < kPart)) || like + part <= best || !fits(to, at)) continue;
                best = like + part;
                found.plane = to;
                quad = at;
                good = exact = true;
                if (like > .99) break;
            }
            if (exact && !job.surface) {
                const auto &a = found.plane.m;
                found.size = std::hypot(a[0], a[3]);
                const double turn = std::atan2(a[3], a[0]) * 180 / 3.14159265358979323846;
                found.turn = turn + 360 * std::round((now.turn - turn) / 360);
            }
            // Точки могли зацепиться за то, что предмет закрыло, или за фон на его месте
            if (good && !exact) good = searching ? sample.alike(*p, found.plane) > .5 : sample.alike(*p, found.plane) > kLike || recent.alike(*p, now.plane.back().then(found.plane)) > kLikeLast;
            if (!good) {
                ++bad;
                if (!searching && (bad >= kLostAfter || visible < 4)) {
                    searching = true;                      // ищем шире, помня предмет таким, каким он был виден хорошо
                    plant(clear.picture, clear.pose, clear.at, viewOf(last, kWide, most(p)), 6);
                }
                if (progress) progress(i + 1, count, false);
                continue;
            }
            end.missed += bad;
            before = bad ? found : now;                    // после пропуска скорость неизвестна
            now = found;
            last = quad;
            bad = 0;
            recent = core::Likeness(*p, job.look, quad);
            if (exact && sample.alike(*p, now.plane) > .8) clear = {p, now, quad};
            end.found.push_back(found);
            if (progress) progress(i + 1, count, true);
            const View next = viewOf(last, 1, most(p));
            const bool resized = next.side > view.side * 1.3 || next.side * 1.3 < view.side;
            if (i + 1 < count && (searching || resized || visible * 2 < shown) && plant(p, now, last, next, 12)) searching = false;
        }
        if (end.lost < 0 && bad && double(bad) / job.fps > .3) end.lost = end.found.back().frame;
        else if (end.lost < 0) end.missed += bad;
    } catch (const Stopped &) { end.stopped = true; }
    catch (const std::exception &) { if (end.found.size() < 2) { if (ahead.valid()) ahead.wait(); throw; } end.broken = true; }      // найденное не пропадает
    if (ahead.valid()) ahead.wait();
    // Обратно в точки кадра проекта
    core::Plane big, small_;
    big.m = {1 / k, 0, 0, 0, 1 / k, 0, 0, 0, 1};
    small_.m = {k, 0, 0, 0, k, 0, 0, 0, 1};
    for (core::PathAt &a : end.found) a.plane = small_.then(a.plane).then(big);
    return end;
}

}  // namespace neuro
