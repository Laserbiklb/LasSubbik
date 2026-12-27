// «Стереть», «Хорошо», без нейросети: куски и переход между ними, расширение дыр, перенос фона, окна внимания, заходы
#include "painting.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

using namespace core;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

int main() {
    for (const int n : {1, 11, 17, 18, 31, 79, 200}) for (const std::int64_t dots : {30000ll, 327680ll, 522240ll}) {        // заходы: каждый кадр один раз, соседей хватает, длина одна
        const auto all = sweeps(n, dots);
        int next = 0;
        bool fine = true;
        for (const Sweep &x : all) {
            fine = fine && x.own.from == next && x.own.to > next && x.size == all[0].size && x.from >= 0 && x.from + x.size <= n && x.size <= 32
                && x.from <= std::max(0, x.own.from - 8) && x.from + x.size >= std::min(n, x.own.to + 8);
            next = x.own.to;
        }
        CHECK(fine && next == n && (all[0].size <= 17 || all[0].size * dots <= 7000000));
    }
    // Куски: следующий — только если за перекрытием ещё есть кадры
    CHECK(paintPieces(0).empty());
    CHECK(paintPieces(1) == std::vector<PaintPart>{{0, 1}});
    CHECK(paintPieces(80) == std::vector<PaintPart>{{0, 80}});
    CHECK(paintPieces(81) == std::vector<PaintPart>{{0, 80}, {70, 81}});
    CHECK(paintPieces(150) == std::vector<PaintPart>{{0, 80}, {70, 150}});
    CHECK(paintPieces(151).size() == 3);
    for (const int n : {1, 79, 80, 81, 95, 150, 151, 500}) for (const int piece : {80, 40, 20}) {
        const auto p = paintPieces(n, piece);
        bool whole = p.back().to == n, smooth = true;
        double last = -1;
        for (int f = 0; f < n; ++f) {
            double sum = 0;
            for (std::size_t k = 0; k < p.size(); ++k) { const double v = paintShare(p, k, f); if (v < 0 || v > 1) whole = false; sum += v; }
            whole = whole && std::abs(sum - 1) < 1e-9;
            if (const double v = paintShare(p, 0, f); last >= 0 && last - v > .5 && p.size() > 1 && p[1].from + 2 < p[0].to) smooth = false; else last = v;
        }
        CHECK(whole);
        CHECK(smooth);
    }

    // Дыра растёт ромбом и не вылезает за край
    {
        Hole h(20 * 12);
        h[5 * 20 + 1] = 1;
        const Hole r = widened(h, 20, 12);
        bool same = true;
        for (int y = 0; y < 12; ++y) for (int x = 0; x < 20; ++x) same = same && r[std::size_t(y * 20 + x)] == (std::abs(x - 1) + std::abs(y - 5) <= 4 ? 1 : 0);
        CHECK(same);
    }

    // Фон едет на 3 точки вправо за кадр, дыра стоит: всё, что хоть раз видно, приходит точь-в-точь
    const int w = 48, h = 16, n = 8;
    const auto world = [](int x, int y) { return std::uint32_t((x * 7919 + y * 104729) & 0x3fffffff) | 3u << 30; };
    std::vector<Pixels> frames;
    std::vector<Hole> holes;
    for (int i = 0; i < n; ++i) {
        Pixels p{w, h, {}};
        Hole m;
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { const bool in = x >= 20 && x < 29 && y >= 4 && y < 10; m.push_back(in); p.data.push_back(in ? 5u : world(x - 3 * i, y)); }
        frames.push_back(p);
        holes.push_back(m);
    }
    const auto still = [&](float dx) { Moves m; for (int i = 0; i < w * h; ++i) { m.push_back(dx); m.push_back(0); } return m; };
    const std::vector<Moves> fore(n - 1, still(3)), back(n - 1, still(-3));
    {
        const Carried r = carried(frames, holes, fore, back);
        bool right = true, all = true;
        for (int i = 0; i < n; ++i) for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            const std::size_t at = std::size_t(y * w + x);
            if (r.left[std::size_t(i)][at]) { all = false; continue; }
            right = right && r.frames[std::size_t(i)].data[at] == world(x - 3 * i, y);
        }
        CHECK(right);
        CHECK(all);
    }
    {   // Туда и обратно не сходится — не верим и не берём
        const Carried r = carried(frames, holes, fore, fore);
        CHECK(r.left == holes && r.frames[3].data == frames[3].data);
    }
    {   // Ничего не движется: под дырой никогда не видно
        const std::vector<Moves> zero(n - 1, still(0));
        CHECK(carried(frames, holes, zero, zero).left == holes);
    }
    {   // Уехало за край — брать нечего, чёрного не появляется
        const std::vector<Moves> out(n - 1, still(1000)), in(n - 1, still(-1000));
        CHECK(carried(frames, holes, out, in).left == holes);
    }
    {   // Ни разу не открылось — «Быстро» дорисовывает один кадр, остальные берут у него; окно видит дыру и соседей, не то, что под ней
        const std::vector<Moves> zero(n - 1, still(0));
        int calls = 0;
        const FillNet flat = [&](const std::vector<FillSheet> &in) {
            ++calls;
            CHECK(in.size() == 1 && in[0].hole.size() == std::size_t(kFillNet) * std::size_t(kFillNet));
            const double share = double(std::count(in[0].hole.begin(), in[0].hole.end(), 1.f)) / double(in[0].hole.size());
            CHECK(share > .005 && share < .5);
            return std::vector<std::vector<float>>{std::vector<float>(in[0].rgb.size(), .5f)};
        };
        const Carried r = carriedWhole(frames, holes, zero, zero, flat);
        bool same = true, kept = true;
        for (int i = 0; i < n; ++i) for (std::size_t d = 0; d < std::size_t(w * h); ++d) {
            const std::uint32_t v = r.frames[std::size_t(i)].data[d];
            if (holes[0][d]) same = same && v == (512u | 512u << 10 | 512u << 20 | 3u << 30) && !r.left[std::size_t(i)][d];
            else kept = kept && v == frames[std::size_t(i)].data[d];
        }
        CHECK(calls == 1 && same && kept);
        // Всё видно в других кадрах — не нужна; не ответила — остаётся как было; движению не верим — по кадру за раз и не вечно
        calls = 0;
        CHECK(carriedWhole(frames, holes, fore, back, flat).left == carried(frames, holes, fore, back).left && !calls);
        CHECK(carriedWhole(frames, holes, zero, zero, [](const std::vector<FillSheet> &) { return std::vector<std::vector<float>>(); }).left == holes);
        CHECK(carriedWhole(frames, holes, zero, zero, {}).left == holes);
        const Carried odd = carriedWhole(frames, holes, fore, fore, flat);
        CHECK(calls == 4 && std::count(odd.left.begin(), odd.left.end(), Hole(std::size_t(w * h))) == 4);
    }
    {   // Квадрат кладётся обратно точка в точку: нейросеть, которая ничего не меняет, ничего и не меняет — и у большой дыры
        for (const int side : {60, 700}) {
            Pixels p{side + 100, side / 2 + 40, {}};
            Hole m;
            for (int y = 0; y < p.h; ++y) for (int x = 0; x < p.w; ++x) { p.data.push_back(std::uint32_t(x * 1000 / p.w) | std::uint32_t(y * 1000 / p.h) << 10 | 300u << 20 | 3u << 30); m.push_back(x >= 50 && x < 50 + side && y >= 20 && y < p.h - 20); }
            const Pixels r = filledOnce(p, m, [](const std::vector<FillSheet> &in) { return std::vector<std::vector<float>>{in[0].rgb}; });
            int worst = 0;
            for (std::size_t i = 0; i < p.data.size(); ++i) for (int c = 0; c < 3; ++c) worst = std::max(worst, std::abs(int(r.data[i] >> c * 10 & 1023) - int(p.data[i] >> c * 10 & 1023)));
            CHECK(worst <= 12);
            CHECK(filledOnce(p, Hole(p.data.size()), {}).data == p.data);
        }
    }
    CHECK(carried({}, {}, {}, {}).frames.empty());

    // Окна внимания: каждое место ровно в одном окне и находится по order
    for (const auto &[fw, fh] : {std::pair(60, 40), {240, 136}, {8, 8}, {28, 14}}) for (const bool full : {false, true}) {
        Hole m(std::size_t(fw * fh));
        if (full) std::fill(m.begin(), m.end(), std::uint8_t(1)); else m[std::size_t(fh / 2 * fw + fw / 2)] = 1;
        const Seats s = seatsOf(fw, fh, {m});
        const std::int64_t nw = (fw - 1) / 3 + 1, nh = (fh - 1) / 3 + 1, none = nw * nh;
        CHECK(s.wide % 9 == 0 && s.high % 5 == 0 && s.wide >= nw && s.high >= nh && s.all.size() == std::size_t(s.wide * s.high));
        CHECK(s.closeCount % 4 == 0 && s.closeCount > 0 && s.restCount > 0);
        CHECK(s.close.size() == std::size_t(s.closeCount * 193) && s.rest.size() == std::size_t(s.restCount * 45) && s.order.size() == std::size_t(none));
        bool good = true;
        for (std::int64_t i = 0; i < none; ++i) {
            const std::int64_t o = s.order[std::size_t(i)], window = o / 45, k = o % 45;
            good = good && (window < s.closeCount ? s.close[std::size_t(window * 193 + k)] : s.rest[std::size_t((window - s.closeCount) * 45 + k)]) == i;
        }
        for (const auto v : s.close) good = good && v >= 0 && v <= none;
        CHECK(good);
        bool once = true;                                  // в окне и вокруг него место не повторяется, пока картинка больше окна с запасом
        if (nw > 27 && nh > 15) for (std::int64_t q = 0; q < s.closeCount; ++q) { std::multiset<std::int64_t> seen; for (int k = 0; k < 193; ++k) if (const auto v = s.close[std::size_t(q * 193 + k)]; v != none) seen.insert(v); for (const auto v : seen) once = once && seen.count(v) == 1; }
        CHECK(once);
    }

    // Каждая точка стороны видна, за краем пусто
    for (const int side : {8, 40, 136, 240}) {
        const auto m = seatCuts(side);
        bool good = m.size() % std::size_t(side) == 0;
        for (int x = 0; x < side; ++x) { float sum = 0; for (std::size_t i = std::size_t(x); i < m.size(); i += std::size_t(side)) sum += m[i]; good = good && sum >= 1 && sum <= 3; }
        CHECK(good);
    }

    // Заходы: каждый кадр хоть в одном, вместе чётно, опорные не повторяют соседних
    for (const int count : {2, 3, 7, 12, 20, 40, 80}) {
        std::set<int> seen;
        bool good = true;
        for (const Glance &g : glances(count)) {
            seen.insert(g.own.begin(), g.own.end());
            std::set<int> both(g.own.begin(), g.own.end());
            for (const int i : g.rare) good = good && i >= 0 && i < count && both.insert(i).second;
            good = good && std::is_sorted(g.rare.begin(), g.rare.end()) && (count <= 7 || both.size() % 2 == 0 || g.rare.empty());
        }
        CHECK(good);
        CHECK(int(seen.size()) == count);
    }
    std::printf("проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
