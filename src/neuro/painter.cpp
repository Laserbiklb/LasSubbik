#include "painter.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <numeric>

namespace neuro {
namespace {
using Dims = std::vector<std::int64_t>;
double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

Tensor halfOf(Dims d, const std::vector<float> &v) {
    std::vector<std::uint16_t> h(v.size());
    std::transform(v.begin(), v.end(), h.begin(), toHalf);
    return Tensor(Type::Half, std::move(d), h.data());
}
Tensor blank(Dims d) { Tensor t; t.type = Type::Half; t.dims = std::move(d); t.data.resize(std::size_t(bytesOf(t.type, t.dims))); return t; }
Tensor slice(const Tensor &t, std::int64_t i) {
    Tensor r;
    r.type = t.type;
    r.dims = t.dims;
    r.dims[0] = 1;
    const std::size_t n = t.data.size() / std::size_t(t.dims[0]);
    r.data.assign(t.data.begin() + std::ptrdiff_t(n * std::size_t(i)), t.data.begin() + std::ptrdiff_t(n * std::size_t(i + 1)));
    return r;
}
Tensor stacked(const std::vector<const Tensor *> &all) {
    Tensor r;
    r.type = all[0]->type;
    r.dims = all[0]->dims;
    r.dims[0] = std::int64_t(all.size());
    r.data.reserve(all[0]->data.size() * all.size());
    for (const Tensor *t : all) r.data.insert(r.data.end(), t->data.begin(), t->data.end());
    return r;
}

struct Work {
    Room &room;
    const std::filesystem::path &folder;
    const bool cpu;
    PaintTime *time;
    std::vector<Got> run(const char *part, const std::vector<Input> &in, const std::vector<Want> &out) {
        const double from = now();
        // Стороны в моделях названы по входу и месту: feats0, feats2…
        Room::Sizes sizes;
        for (const Input &x : in) { const Dims &d = x.value ? x.value->dims : x.kept->dims; for (std::size_t i = 0; i < d.size(); ++i) sizes[x.name + std::to_string(i)] = d[i]; }
        const bool apart = std::string(part) == "paint_draw" || std::string(part) == "paint_show";       // вторую DirectML в одно действие не сливает вовсе
        auto r = room.load(folder / (std::string(part) + ".onnx"), cpu, sizes, apart, 0, !cpu && room.cuda())->run(in, out);
        if (time) (*time)[part].push_back(now() - from);
        return r;
    }
    KeptPtr keep(const char *part, const std::vector<Input> &in, const char *out) { return std::move(run(part, in, {{out, true}})[0].kept); }
    Tensor take(const char *part, const std::vector<Input> &in, const char *out) { return std::move(run(part, in, {{out}})[0].value); }
    void drop(std::initializer_list<const char *> parts) { for (const char *p : parts) room.unload(folder / (std::string(p) + ".onnx")); }
};
}  // namespace

std::vector<core::Pixels> painted(Bench &bench, const std::filesystem::path &folder, const std::vector<core::Pixels> &frames, const std::vector<core::Hole> &given,
                                  std::stop_token stop, const std::function<void(double)> &progress, bool cpu, PaintTime *time, const core::FillNet &fill) {
    const int n = int(frames.size());
    if (n < 2 || given.size() != frames.size() || frames[0].w % 8 || frames[0].h % 8) throw std::runtime_error("не те кадры для заливки");
    const int w = frames[0].w, h = frames[0].h;
    const std::int64_t W = w, H = h;
    const std::size_t dots = std::size_t(w) * std::size_t(h);
    std::vector<core::Hole> holes;
    for (const core::Hole &x : given) holes.push_back(core::widened(x, w, h));
    const auto picture = [&](const core::Pixels &p, const core::Hole *off) {       // −1…1, по плоскостям; off — где пусто
        std::vector<float> v(dots * 3);
        for (std::size_t i = 0; i < dots; ++i) if (!off || !(*off)[i]) for (std::size_t c = 0; c < 3; ++c) v[c * dots + i] = float(p.data[i] >> c * 10 & 1023) / 511.5f - 1.f;
        return Tensor({1, 3, H, W}, v);
    };
    const auto numbers = [&](const core::Hole &m) { return Tensor({1, 1, H, W}, std::vector<float>(m.begin(), m.end())); };
    const auto flowOf = [&](const Tensor &t, std::int64_t i) {
        const float *p = t.as<float>() + std::size_t(i) * dots * 2;
        core::Moves m(dots * 2);
        for (std::size_t k = 0; k < dots; ++k) { m[k * 2] = p[k]; m[k * 2 + 1] = p[dots + k]; }
        return m;
    };
    const auto tensorOf = [&](const core::Moves &m) {
        std::vector<float> v(dots * 2);
        for (std::size_t k = 0; k < dots; ++k) { v[k] = m[k * 2]; v[dots + k] = m[k * 2 + 1]; }
        return Tensor({1, 2, H, W}, v);
    };
    const auto on = [](bool yes) { return Tensor({1}, std::vector<float>{yes ? 1.f : 0.f}); };
    const Tensor yes = on(true), no = on(false);
    std::vector<core::Pixels> result;

    std::string why = "видеокарты нет";
    bench.work(stop, [&](Room &room) { try {
        if (room.card() < 0 && !cpu) throw NoCard(why);
        Work net{room, folder, cpu, time};
        // Доли — по замерам на GTX и RTX: движение, перенос, рисование
        const auto tell = [&](double x) { room.check(); if (progress) progress(x); };

        // 1. Движение между соседними кадрами, в обе стороны
        std::vector<core::Moves> flows[2];
        {
            struct Seen { KeptPtr map, net, ctx; } last;
            for (int i = 0; i < n; ++i) {
                tell(.3 * i / n);
                const Tensor x = picture(frames[std::size_t(i)], nullptr);
                auto got = net.run("raft_look", {{"frame", x}}, {{"here", true}, {"net", true}, {"ctx", true}});
                Seen s{got[0].kept, got[1].kept, got[2].kept};
                if (i) for (int k = 0; k < 2; ++k) {
                    const Seen &a = k ? s : last, &b = k ? last : s;
                    flows[k].push_back(flowOf(net.take("raft_move", {{"here", a.map}, {"there", b.map}, {"net", a.net}, {"ctx", a.ctx}}, "flow"), 0));
                }
                last = std::move(s);
            }
            last = {};
            net.drop({"raft_look", "raft_move"});
        }

        // 2. Под маской движения не видно — достроить
        const int m = n - 1;
        for (int k = 0; k < 2; ++k) {
            const auto at = [&](int i) { return std::size_t(k ? m - 1 - i : i); };             // обратное — задом наперёд
            const auto hole = [&](int i) -> const core::Hole & { return holes[at(i) + std::size_t(k)]; };
            std::vector<Tensor> fine, look;
            for (const core::Sweep &sweep : core::sweeps(m, std::int64_t(dots))) {
                tell(.3 + .1 * k + .03 * sweep.own.from / m);
                const int p0 = sweep.from, p1 = p0 + sweep.size;
                std::vector<float> f, z;
                for (int i = p0; i < p1; ++i) {
                    const core::Moves &v = flows[k][at(i)];
                    const core::Hole &o = hole(i);
                    for (std::size_t c = 0; c < 2; ++c) for (std::size_t j = 0; j < dots; ++j) f.push_back(o[j] ? 0.f : v[j * 2 + c]);
                    z.insert(z.end(), o.begin(), o.end());
                }
                const Tensor flow({p1 - p0, 2, H, W}, f), mask({p1 - p0, 1, H, W}, z);
                const auto got = net.run("fill_look", {{"flow", flow}, {"mask", mask}}, {{"fine"}, {"now"}});
                for (int i = sweep.own.from; i < sweep.own.to; ++i) { fine.push_back(slice(got[0].value, i - p0)); look.push_back(slice(got[1].value, i - p0)); }
            }
            const Tensor none = blank(look[0].dims);
            std::vector<KeptPtr> back(static_cast<std::size_t>(m)), fore = back;
            const auto pass = [&](const char *part, std::vector<KeptPtr> &out, bool backwards) {
                KeptPtr last, prev;
                for (int j = 0; j < m; ++j) {
                    room.check();
                    const std::size_t i = std::size_t(backwards ? m - 1 - j : j);
                    std::vector<Input> in{{"now", look[i]}, {"on", j ? yes : no}};
                    if (last) in.emplace_back("last", last); else in.emplace_back("last", none);
                    if (prev) in.emplace_back("prev", prev); else in.emplace_back("prev", none);
                    if (!backwards) in.emplace_back("back", back[i]);
                    out[i] = net.keep(part, in, "out");
                    prev = std::move(last);
                    last = out[i];
                }
            };
            pass("fill_back", back, true);
            pass("fill_fore", fore, false);
            for (int i = 0; i < m; ++i) {
                room.check();
                const std::size_t j = std::size_t(i);
                const core::Moves got = flowOf(net.take("fill_show", {{"fine", fine[j]}, {"now", look[j]}, {"back", back[j]}, {"fore", fore[j]}}, "flow"), 0);
                const core::Hole &o = hole(i);
                core::Moves &v = flows[k][at(i)];
                for (std::size_t d = 0; d < dots; ++d) if (o[d]) { v[d * 2] = got[d * 2]; v[d * 2 + 1] = got[d * 2 + 1]; }
            }
        }
        net.drop({"fill_look", "fill_back", "fill_fore", "fill_show"});

        // 3. Фон — из кадров, где он виден
        // «Быстро» подвела — не беда: рисуем без неё, как раньше
        const core::FillNet quick = !fill ? core::FillNet() : [&](const std::vector<core::FillSheet> &in) {
            try { return fill(in); } catch (const Stopped &) { throw; } catch (const Trouble &) { return std::vector<std::vector<float>>(); }
        };
        const core::Carried moved = core::carriedWhole(frames, holes, flows[0], flows[1], quick, [&] { room.check(); });
        tell(.55);

        // 4. Остальное дорисовать: по одиннадцать кадров и опорные
        const std::size_t fw = std::size_t(w / 4), fh = std::size_t(h / 4);
        std::vector<Tensor> look, masks;
        std::vector<core::Hole> thin;
        for (std::size_t i = 0; i < std::size_t(n); ++i) {
            const Tensor x = picture(moved.frames[i], &moved.left[i]), a = numbers(holes[i]), b = numbers(moved.left[i]);
            look.push_back(net.take("paint_look", {{"frame", x}, {"mask", a}, {"left", b}}, "now"));
            std::vector<float> z(fw * fh * 2);
            core::Hole t(fw * fh);
            for (std::size_t y = 0; y < fh; ++y) for (std::size_t c = 0; c < fw; ++c) {
                const std::size_t from4 = y * 4 * std::size_t(w) + c * 4;
                t[y * fw + c] = holes[i][from4];
                z[y * fw + c] = holes[i][from4];
                z[fw * fh + y * fw + c] = moved.left[i][from4];
            }
            masks.push_back(halfOf({1, 2, std::int64_t(fh), std::int64_t(fw)}, z));
            thin.push_back(std::move(t));
            tell(.55 + .05 * double(i) / n);
        }
        net.drop({"paint_look"});
        std::vector<std::vector<float>> sum(static_cast<std::size_t>(n));                        // 0…1, только дыры
        auto windows = core::glances(n);
        // Кадр попадает в несколько заходов; каждый следующий весит столько же, сколько все прежние вместе
        std::vector<int> visits(static_cast<std::size_t>(n)), seen(static_cast<std::size_t>(n));
        for (const auto &q : windows) for (const int i : q.own) ++visits[std::size_t(i)];
        std::vector<std::vector<float>> share;
        for (const auto &q : windows) { share.emplace_back(); for (const int i : q.own) { const int k = seen[std::size_t(i)]++; share.back().push_back(std::ldexp(1.f, (k ? k : 1) - visits[std::size_t(i)])); } }
        // Заходы с одинаковым числом кадров — подряд: на каждый новый размер видеокарта готовится заново
        std::vector<std::size_t> turn(windows.size());
        std::iota(turn.begin(), turn.end(), std::size_t(0));
        std::stable_sort(turn.begin(), turn.end(), [&](std::size_t a, std::size_t b) { const auto key = [&](std::size_t i) { return std::pair(windows[i].own.size() + windows[i].rare.size(), windows[i].own.size()); }; return key(a) < key(b); });
        const core::Seats s = core::seatsOf(int(fw), int(fh), thin);                              // по дырам всего куска: тоже чтобы размер не менялся
        // Числа восьми слоёв лежат отдельно и подаются в один и тот же слой по очереди
        std::vector<std::vector<Tensor>> layers(8);
        {
            std::ifstream f(folder / "paint_draw.bin", std::ios::binary);
            const auto any = room.load(folder / "paint_draw.onnx", true);
            for (auto &layer : layers) for (const Model::Slot &x : any->ins) {
                if (x.name[0] != 'w' || x.name == "wide") continue;
                Tensor t;
                t.type = x.type;
                t.dims = x.dims;
                t.data.resize(std::size_t(bytesOf(t.type, t.dims)));
                if (!f.read(t.data.data(), std::streamsize(t.data.size()))) throw std::runtime_error("файл модели заливки короче, чем нужно");
                layer.push_back(std::move(t));
            }
            net.drop({"paint_draw"});
        }
        const auto table = [](int side) { const std::vector<float> v = core::seatCuts(side); return halfOf({std::int64_t(v.size()) / side, side}, v); };
        const Tensor high = table(int(fh)), wide = table(int(fw));
        const Tensor places({s.high, s.wide}, s.all), close({4, s.closeCount / 4, 193}, s.close), rest({s.restCount, 45}, s.rest), order({std::int64_t(s.order.size())}, s.order);
        // Тремя проходами по нескольку заходов: в видеопамяти сразу лежит только то, что считает этот проход
        struct Visit { std::vector<Tensor> joined; Tensor seats; };
        std::map<int, Tensor> known;                       // места опорных кадров
        constexpr std::size_t kVisits = 8;
        for (std::size_t first = 0; first < windows.size(); first += kVisits) {
        const std::size_t past = std::min(windows.size(), first + kVisits);
        const auto part = [&](double pass, std::size_t g) { tell(.6 + .4 * (double(first) + double(past - first) * pass + double(g - first) * (pass < .2 ? .2 : pass < .8 ? .65 : .15)) / double(windows.size())); };
        std::vector<Visit> batch(past - first);
        for (std::size_t g = first; g < past; ++g) {
            part(0, g);
            const core::Glance &q = windows[turn[g]];
            const std::size_t count = q.own.size();
            std::vector<KeptPtr> back(count), fore(count);
            for (int k = 0; k < 2; ++k) for (std::size_t j = 0; j < count; ++j) {
                const std::size_t at = k ? j : count - 1 - j, i = std::size_t(q.own[at]);
                const std::size_t f = std::size_t(std::clamp(int(i) - k, 0, m - 1));
                const Tensor flow = tensorOf(flows[k][f]), check = tensorOf(flows[1 - k][f]);
                std::vector<Input> in{{"flow", flow}, {"check", check}, {"masks", masks[i]}, {"on", j ? yes : no}};
                if (k) in.emplace_back("now", back[at]); else in.emplace_back("now", look[i]);
                if (j) in.emplace_back("last", k ? fore[at - 1] : back[at + 1]); else if (k) in.emplace_back("last", back[at]); else in.emplace_back("last", look[i]);
                (k ? fore : back)[at] = net.keep(k ? "paint_fore" : "paint_back", in, "out");
            }
            std::vector<Tensor> &joined = batch[g - first].joined, seats;
            for (std::size_t j = 0; j < count; ++j) {
                const std::size_t i = std::size_t(q.own[j]);
                joined.push_back(net.take("paint_join", {{"now", look[i]}, {"back", back[j]}, {"fore", fore[j]}, {"masks", masks[i]}}, "out"));
            }
            for (const Tensor &t : joined) seats.push_back(net.take("paint_take", {{"now", t}}, "out"));
            std::vector<const Tensor *> row;
            for (const Tensor &x : seats) row.push_back(&x);
            for (const int i : q.rare) {
                auto &x = known[i];
                if (x.data.empty()) x = net.take("paint_take", {{"now", look[std::size_t(i)]}}, "out");
                row.push_back(&x);
            }
            batch[g - first].seats = stacked(row);
        }
        net.drop({"paint_back", "paint_fore", "paint_join", "paint_take"});
        for (std::size_t g = first; g < past; ++g) {
            part(.2, g);
            Tensor &seats = batch[g - first].seats;
            const std::int64_t count = seats.dims[0];
            if (g > first && batch[g - first - 1].seats.dims[0] != count) net.drop({"paint_draw"});
            KeptPtr now;
            for (std::size_t i = 0; i < layers.size(); ++i) {
                room.check();
                std::vector<std::int64_t> t;
                for (std::size_t j = i % 2; std::int64_t(j) < count; j += 2) t.push_back(std::int64_t(j));
                const Tensor turns({std::int64_t(t.size())}, t);
                std::vector<Input> in{{"turn", turns}, {"high", high}, {"wide", wide}, {"places", places}, {"near", close}, {"rest", rest}, {"order", order}};
                if (now) in.emplace_back("seats", now); else in.emplace_back("seats", seats);
                for (std::size_t k = 0; k < layers[i].size(); ++k) in.emplace_back("w" + std::to_string(k), layers[i][k]);
                if (i + 1 < layers.size()) now = net.keep("paint_draw", in, "out"); else { Tensor y = net.take("paint_draw", in, "out"); seats = std::move(y); }
            }
        }
        net.drop({"paint_draw"});
        for (std::size_t g = first; g < past; ++g) {
            part(.85, g);
            const core::Glance &q = windows[turn[g]];
            const std::vector<Tensor> &joined = batch[g - first].joined;
            for (std::size_t j = 0; j < joined.size(); ++j) {
                const Tensor one = slice(batch[g - first].seats, std::int64_t(j)), shown = net.take("paint_show", {{"now", joined[j]}, {"seats", one}}, "frame");
                if (shown.type != Type::Float || shown.count() != dots * 3) throw std::runtime_error("заливка ответила не той таблицей");
                auto &to = sum[std::size_t(q.own[j])];
                if (to.empty()) to.resize(dots * 3);
                const float mine = share[turn[g]][j];
                const float *p = shown.as<float>();
                for (std::size_t i = 0; i < to.size(); ++i) to[i] += mine * (p[i] + 1.f) / 2.f;
            }
        }
        net.drop({"paint_show"});
        }
        result = frames;
        for (std::size_t i = 0; i < std::size_t(n); ++i) for (std::size_t d = 0; d < dots; ++d) if (holes[i][d]) {
            std::uint32_t v = 3u << 30;
            for (std::size_t c = 0; c < 3; ++c) v |= std::uint32_t(std::clamp(sum[i][c * dots + d], 0.f, 1.f) * 1023.f + .5f) << c * 10;
            result[i].data[d] = v;
        }
        tell(1);
    } catch (const Trouble &t) { why = t.what(); throw; } }, Bench::Use::Heavy);
    return result;
}

}  // namespace neuro
