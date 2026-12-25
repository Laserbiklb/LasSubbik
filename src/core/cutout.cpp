#include "cutout.h"
#include "sequence.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>

namespace core {
namespace {
constexpr int kEven = 28, kNear = 34;                      // отличие от фона: у края картинки и при заливке
constexpr double kShare = .6, kMost = .97, kLeast = .01;
constexpr int kSoft = 2;                                   // ширина плавного края
const std::string &place() { static const std::string s = dataName("cut/"); return s; }
bool locked(const Project &p, const Clip &c) { const auto t = p.get<Track>(c.track); return t && t->locked; }
}  // namespace

bool cutFlat(std::span<std::uint8_t> dots, int w, int h) {
    if (w <= 0 || h <= 0 || dots.size() != std::size_t(w) * std::size_t(h) * 4) return false;
    const std::size_t all = std::size_t(w) * std::size_t(h);
    const auto solid = [&](std::size_t i) { return dots[i * 4 + 3] >= 128; };
    // Край — точки у границы картинки или у прозрачного места
    std::vector<std::uint32_t> edge;
    std::size_t opaque = 0;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
        if (!solid(i)) continue;
        ++opaque;
        if (!x || !y || x == w - 1 || y == h - 1 || !solid(i - 1) || !solid(i + 1) || !solid(i - std::size_t(w)) || !solid(i + std::size_t(w))) edge.push_back(std::uint32_t(i));
    }
    if (edge.empty()) return false;
    std::array<int, 3> back{};
    for (std::size_t c = 0; c < 3; ++c) {
        std::array<std::size_t, 256> count{};
        for (const std::uint32_t i : edge) ++count[dots[std::size_t(i) * 4 + c]];
        std::size_t seen = 0;
        for (int v = 0; v < 256; ++v) if ((seen += count[std::size_t(v)]) * 2 >= edge.size()) { back[c] = v; break; }
    }
    const auto away = [&](std::size_t i) { int r = 0; for (std::size_t c = 0; c < 3; ++c) r = std::max(r, std::abs(int(dots[i * 4 + c]) - back[c])); return r; };
    std::size_t even = 0;
    for (const std::uint32_t i : edge) even += away(i) < kEven;
    if (double(even) < kShare * double(edge.size())) return false;
    // Заливка от края: такое же пятно внутри рисунка остаётся
    std::vector<std::uint8_t> gone(all);
    std::vector<std::uint32_t> todo;
    std::size_t taken = 0;
    const auto touch = [&](std::size_t i) { if (!gone[i] && solid(i) && away(i) < kNear) { gone[i] = 1; ++taken; todo.push_back(std::uint32_t(i)); } };
    for (const std::uint32_t i : edge) touch(i);
    while (!todo.empty()) {
        const std::size_t i = todo.back(), x = i % std::size_t(w);
        todo.pop_back();
        if (x) touch(i - 1);
        if (x + 1 < std::size_t(w)) touch(i + 1);
        if (i >= std::size_t(w)) touch(i - std::size_t(w));
        if (i + std::size_t(w) < all) touch(i + std::size_t(w));
    }
    if (double(taken) > kMost * double(opaque) || double(taken) < kLeast * double(opaque)) return false;
    // Плавный край: точка у границы — смесь фона и предмета. Предмет — самая непохожая на фон точка рядом
    struct Soft { std::size_t at; std::array<std::uint8_t, 4> dot; };
    std::vector<Soft> soft;
    const auto around = [&](int x, int y, int r, const auto &f) { for (int v = std::max(0, y - r); v <= std::min(h - 1, y + r); ++v) for (int u = std::max(0, x - r); u <= std::min(w - 1, x + r); ++u) f(std::size_t(v) * std::size_t(w) + std::size_t(u)); };
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
        if (gone[i] || !solid(i)) continue;
        bool by = false;
        around(x, y, kSoft, [&](std::size_t k) { by = by || gone[k]; });
        if (!by) continue;
        std::size_t thing = i;
        int most = away(i);
        around(x, y, kSoft, [&](std::size_t k) { if (!gone[k] && solid(k)) if (const int d = away(k); d > most) { most = d; thing = k; } });
        double up = 0, down = 0;
        for (std::size_t c = 0; c < 3; ++c) { const double f = int(dots[thing * 4 + c]) - back[c]; up += (int(dots[i * 4 + c]) - back[c]) * f; down += f * f; }
        const double part = down > 0 ? std::clamp(up / down, 0., 1.) : 1;
        if (part >= 1) continue;
        Soft s{i, {}};
        for (std::size_t c = 0; c < 3; ++c) s.dot[c] = part > 0 ? std::uint8_t(std::clamp(std::lround((int(dots[i * 4 + c]) - (1 - part) * back[c]) / part), 0L, 255L)) : dots[i * 4 + c];
        s.dot[3] = std::uint8_t(std::lround(part * dots[i * 4 + 3]));
        soft.push_back(s);
    }
    for (std::size_t i = 0; i < all; ++i) if (gone[i]) for (std::size_t c = 0; c < 4; ++c) dots[i * 4 + c] = 0;
    for (const Soft &s : soft) for (std::size_t c = 0; c < 4; ++c) dots[s.at * 4 + c] = s.dot[c];
    return true;
}

bool isCut(const Project &p, const Clip &c) { const auto m = p.get<Media>(c.media); return m && m->source; }
bool canCut(const Project &p, const Clip &c) {
    const auto m = p.get<Media>(c.media);
    return m && m->type == int(MediaType::Image) && !m->source && !locked(p, c);
}
bool canUncut(const Project &p, const Clip &c) {
    const auto m = p.get<Media>(c.media);
    return m && m->source && p.get<Media>(m->source) && !locked(p, c);
}

Id cutFor(const Project &p, const Media &source) {
    Id r;
    p.each<Media>([&](const Media &m) { if (m.source == source.id && m.source && m.taken == source.print) r = m.id; });
    return r;
}

bool putCut(Project &p, const std::vector<Id> &clips, const Id &source, Media cut) {
    const auto from = p.get<Media>(source);
    if (!from) return false;
    std::vector<Clip> list;
    for (const Id &id : clips) if (const auto c = p.get<Clip>(id); c && c->media == source && canCut(p, *c)) list.push_back(*c);
    if (list.empty()) return false;
    if (!p.get<Media>(cut.id)) {
        if (!cut.id) cut.id = Id::make();
        cut.source = source;
        cut.taken = from->print;
        p.put(cut);
    }
    for (Clip &c : list) { c.media = cut.id; p.put(std::move(c)); }
    return true;
}

bool dropCut(Project &p, const std::vector<Id> &clips) {
    bool any = false;
    for (const Id &id : clips) if (const auto c = p.get<Clip>(id); c && canUncut(p, *c)) {
        Clip n = *c;
        n.media = p.get<Media>(c->media)->source;
        p.put(std::move(n));
        any = true;
    }
    return any;
}

std::vector<CutSource> cutSources(const Project &p) {
    std::vector<CutSource> r;
    std::set<Id> seen;
    p.each<Clip>([&](const Clip &c) {
        const auto m = p.get<Media>(c.media);
        const auto from = m && m->source && seen.insert(m->id).second ? p.get<Media>(m->source) : nullptr;
        if (from) r.push_back({from->id, from->path, m->taken});
    });
    return r;
}

bool renewSource(Project &p, const Id &media, std::int64_t size, const std::string &print) {
    const auto from = p.get<Media>(media);
    if (!from) return false;
    std::vector<Clip> list;
    p.each<Clip>([&](const Clip &c) { if (const auto m = p.get<Media>(c.media); m && m->source == media && m->taken != print) list.push_back(c); });
    if (list.empty()) return false;
    Media n = *from;
    n.size = size;
    n.print = print;
    p.put(n);
    for (Clip &c : list) { c.media = media; p.put(std::move(c)); }
    return true;
}

std::string freeCut(const fs::path &data, const std::string &name) {
    std::error_code ec;
    for (int n = 1;; ++n) if (const std::string s = "cut/" + std::to_string(n); !fs::exists(data / fromUtf8(s), ec)) return s + "/" + name + ".png";
}

std::set<std::string> cutsIn(const State &s) {
    std::set<std::string> r;
    const auto see = [&](const ObjectPtr &o) { if (o && o->kind() == Kind::Media) if (const auto &m = static_cast<const Media &>(*o); m.path.starts_with(place())) r.insert(m.path); };
    s.project.table(Kind::Media).each(see);
    for (const StepPtr &x : s.steps) {
        if (const std::string &raw = x->stored(); !raw.empty() && raw.find(place()) == std::string::npos) continue;
        for (const Change &c : x->changes()) { see(c.before); see(c.after); }
    }
    return r;
}

void sweepCuts(const fs::path &data, const std::set<std::string> &keep, std::int64_t snapshot) {
    std::set<std::string> used;                            // папки, в которых лежит нужное
    for (const std::string &s : keep) if (s.starts_with(place())) used.insert(s.substr(place().size(), s.find('/', place().size()) - place().size()));
    std::error_code ec;
    std::vector<fs::path> old;
    for (fs::directory_iterator it(data / "cut", ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = toUtf8(it->path().filename());
        std::error_code no;
        if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos || used.contains(name) || !it->is_directory(no)) continue;
        const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(fs::file_time_type::clock::now() - fs::last_write_time(it->path(), no)).count();
        if (no || nowMs() - age > snapshot) continue;      // только что записанная ещё не встала в проект
        old.push_back(it->path());
    }
    for (const fs::path &f : old) {
        std::vector<fs::path> files;
        for (fs::directory_iterator it(f, ec), end; !ec && it != end; it.increment(ec)) if (it->path().extension() == ".png") files.push_back(it->path());
        for (const fs::path &x : files) fs::remove(x, ec);
        fs::remove(f, ec);                                 // чужое внутри — папка остаётся
    }
}

}  // namespace core
