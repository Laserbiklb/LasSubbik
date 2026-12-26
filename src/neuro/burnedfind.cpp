#include "burnedfind.h"
#include "richtext.h"
#include <algorithm>
#include <cmath>

namespace neuro {
using core::Cell;
using core::Part;

namespace {
Cell cellOf(const Part &p, int w, int h) { return {std::max(0, int(p.x0 * w)), std::max(0, int(p.y0 * h)), std::min(w, int(std::ceil(p.x1 * w))), std::min(h, int(std::ceil(p.y1 * h)))}; }
Part partOf(const Cell &c, const Cell &in, int w, int h) { return {double(in.x0 + c.x0) / w, double(in.y0 + c.y0) / h, double(in.x0 + c.x1) / w, double(in.y0 + c.y1) / h}; }
bool letter(char32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c != 0xD7 && c != 0xF7 && !(c >= 0x2000 && c < 0x2E80) && !(c >= 0x3000 && c < 0x3040) && !(c >= 0xFE00 && c < 0xFF21) && c < 0x1F000); }
core::Dots fourth(const core::Dots &s) {
    core::Dots r{(s.w + 3) / 4, (s.h + 3) / 4, {}};
    r.rgb.reserve(std::size_t(r.w) * std::size_t(r.h) * 3);
    for (int y = 0; y < s.h; y += 4) for (int x = 0; x < s.w; x += 4) for (int c = 0; c < 3; ++c) r.rgb.push_back(s.rgb[(std::size_t(y) * std::size_t(s.w) + std::size_t(x)) * 3 + std::size_t(c)]);
    return r;
}
// Строка в малом размере и сером: похожа ли на прежнюю, видно и на движущемся фоне. Отличие в одну букву надписи и так не делит
constexpr int kLookWide = 160, kLookHigh = 16;
std::vector<float> lookOf(const core::Dots &s, const Cell &c) {
    const core::Dots d = core::resized(core::cut(s, c), kLookWide, kLookHigh);
    std::vector<float> r(d.rgb.size() / 3);
    double sum = 0, all = 0;
    for (std::size_t i = 0; i < r.size(); ++i) { r[i] = float(d.rgb[i * 3] * 3 + d.rgb[i * 3 + 1] * 6 + d.rgb[i * 3 + 2]); sum += r[i]; }
    for (float &v : r) { v -= float(sum / double(r.size())); all += double(v) * v; }
    for (float &v : r) v = float(v / std::sqrt(std::max(all, 1.)));
    return r;
}
double match(const std::vector<float> &a, const std::vector<float> &b) {
    double r = 0;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) r += double(a[i]) * b[i];
    return r;
}
bool same(const Cell &a, const Cell &b) {
    const int by = std::max(2, a.h() / 6);
    return std::max({std::abs(a.x0 - b.x0), std::abs(a.x1 - b.x1), std::abs(a.y0 - b.y0), std::abs(a.y1 - b.y1)}) <= by;
}
bool still(const core::Dots &a, const core::Dots &b) {
    if (a.w != b.w || a.h != b.h || a.rgb.empty()) return false;
    std::int64_t sum = 0;
    for (std::size_t i = 0; i < a.rgb.size(); ++i) sum += std::abs(int(a.rgb[i]) - int(b.rgb[i]));
    return double(sum) / double(a.rgb.size()) < .6;
}
}  // namespace

std::shared_ptr<const core::Dots> BurnedFinder::picture(Room &r, std::int64_t frame) {
    r.check();
    std::shared_ptr<const core::Dots> p;
    if (m_ahead.valid()) if (auto got = m_ahead.get(); m_aheadFrame == frame) p = std::move(got);
    if (!p) p = m_job.picture(frame);
    r.check();
    if (!p) throw std::runtime_error("кадр не собрался");
    return p;
}

std::vector<core::SeenText> BurnedFinder::texts(Room &r, const core::Dots &whole, const core::Dots &view, const Cell &field, bool again) {
    std::vector<core::ReadLine> lines;
    if (!again) lines = m_sight.said(r, view, m_sight.find(r, view), .6);
    else {
        std::vector<Line> now;
        for (const Cell &c : m_sight.find(r, view)) {
            Line l{c, lookOf(view, c), {}, 0};
            const auto was = std::find_if(m_known.begin(), m_known.end(), [&](const Line &k) { return k.age < 3 && same(k.at, c) && match(k.look, l.look) > .9; });
            if (was != m_known.end()) { l.said = was->said; l.age = was->age + 1; if (l.said) l.said->at = c; }
            else if (auto one = m_sight.said(r, view, {c}, .6); !one.empty()) l.said = std::move(one[0]);
            if (l.said) lines.push_back(*l.said);
            now.push_back(std::move(l));
        }
        m_known = std::move(now);
    }
    std::erase_if(lines, [](const core::ReadLine &l) { const std::u32string t = core::decode(l.text); return std::count_if(t.begin(), t.end(), letter) < 2; });
    std::vector<core::SeenText> out;
    for (const core::ReadBlock &b : core::blocksOf(std::move(lines), view.h)) out.push_back({b.text, partOf(b.at, field, whole.w, whole.h)});
    return out;
}

void BurnedFinder::run(Room &r, const std::function<void(const BurnedDoing &)> &progress) {
    // Кадр, который готовится впрок, дождаться при любом исходе: кадры берутся у того, кто нас позвал. Сам кадр ещё пригодится
    struct Wait { std::future<std::shared_ptr<const core::Dots>> &f; ~Wait() { if (f.valid()) f.wait(); } } const hold{m_ahead};
    BurnedDoing d;
    d.gpu = r.card() >= 0;
    d.loading = true;
    d.part = m_part;                               // второй раз — с того же места
    progress(d);
    m_sight.load(r);
    d.loading = false;
    const std::int64_t step = std::max<std::int64_t>(1, std::lround(m_job.fps * .16));
    std::int64_t all = 0;
    for (const core::BurnedSpan &s : m_job.where) all += s.to - s.from;
    constexpr double kSearch = .85;                // доля хода; остальное — края
    for (; m_stretch < m_job.where.size() && !m_seen; ++m_stretch, m_next = -1) {
        const core::BurnedSpan &s = m_job.where[m_stretch];
        std::int64_t before = 0;
        for (std::size_t i = 0; i < m_stretch; ++i) before += m_job.where[i].to - m_job.where[i].from;
        if (m_next < 0) m_next = s.from;
        for (; m_next < s.to; m_next += step) {
            const auto whole = picture(r, m_next);
            if (m_next + step < s.to) {
                m_aheadFrame = m_next + step;
                m_ahead = std::async(std::launch::async, [this, n = m_aheadFrame] { return m_job.picture(n); });
            }
            const Cell field = cellOf(m_job.region, whole->w, whole->h);
            const core::Dots view = core::cut(*whole, field);
            core::Dots small = fourth(view);
            if (!still(small, m_last)) {
                m_lines = texts(r, *whole, view, field, true);
                ++m_looked;
                m_last = std::move(small);
            }
            m_search.see(m_next, m_lines);
            d.found = m_search.count();
            d.part = m_part = kSearch * double(before + m_next - s.from) / double(std::max<std::int64_t>(1, all));
            progress(d);
        }
        m_search.see(s.to, {});                    // дальше видео нет
        m_last = {};
        m_known.clear();
    }
    if (!m_seen) { m_all = m_search.done(m_job.fps, step); m_seen = true; }
    d.of = int(m_all.size());
    for (; m_refined < m_all.size(); ++m_refined) {
        d.now = int(m_refined) + 1;
        d.part = m_part = kSearch + (1 - kSearch) * double(m_refined) / double(m_all.size());
        progress(d);
        const core::Burning &b = m_all[m_refined];
        const auto s = std::find_if(m_job.where.begin(), m_job.where.end(), [&](const core::BurnedSpan &x) { return b.track.front().frame >= x.from && b.track.front().frame < x.to; });
        m_done.push_back(core::refined(m_all, m_refined, s->from, s->to, step, [&](std::int64_t frame, const Part &where) {
            const auto whole = picture(r, frame);
            const Cell field = cellOf(where, whole->w, whole->h);
            std::vector<Part> out;
            if (field.w() >= 8 && field.h() >= 8) for (const Cell &c : m_sight.find(r, core::cut(*whole, field))) out.push_back(partOf(c, field, whole->w, whole->h));
            return out;
        }, [&](std::int64_t frame, const Part &where) {
            const auto whole = picture(r, frame);
            const Cell field = cellOf(where, whole->w, whole->h);
            return field.w() >= 8 && field.h() >= 8 ? texts(r, *whole, core::cut(*whole, field), field) : std::vector<core::SeenText>();
        }));
    }
}

}  // namespace neuro
