#include "caret.h"
#include "captionform.h"
#include <algorithm>
#include <cmath>

namespace letters {

namespace {
std::size_t step(const std::string &s, std::size_t i) { do ++i; while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80); return std::min(i, s.size()); }
}  // namespace

CaretMap::CaretMap(const core::RichText &t, const Laid &l, const core::CueStyle &s, const core::Ride *ride) : m_text(t.text), m_frame{l.frame.left, l.frame.top, l.frame.right, l.frame.bottom}, m_high(l.lineHigh), m_form(std::make_shared<Form>(l, s)) {
    if (ride && !ride->still()) { m_ride = ride->plane; m_rides = true; }
    struct Cell { double left = 1e300, right = -1e300; };
    std::vector<std::map<std::size_t, Cell>> cells(l.rows.size());
    const auto put = [&](int piece, std::size_t at, double x, double wide) { Cell &c = cells[std::size_t(l.pieces[std::size_t(piece)].line)][at]; c.left = std::min(c.left, x); c.right = std::max(c.right, x + wide); };
    for (const Letter &x : l.letters) put(x.piece, x.at, x.x, x.width);
    for (const Emoji &e : l.emojis) put(e.piece, e.at, e.x, e.width);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (cells[i].empty()) continue;
        Row r;
        r.from = cells[i].begin()->first;
        // У лигатуры и буквы со знаком одна ячейка на несколько байтов: она кончается, где начинается следующая или пробел
        for (auto c = cells[i].begin(); c != cells[i].end(); ++c) {
            const std::size_t next = std::next(c) == cells[i].end() ? m_text.size() : std::next(c)->first;
            std::size_t end = c->first;
            while (end < next && !core::isSpace(core::decode(m_text.substr(end, step(m_text, end) - end))[0])) end = step(m_text, end);
            if (end == c->first) end = step(m_text, end);
            r.stops.insert_or_assign(end, c->second.right);
            r.to = end;
        }
        for (const auto &[at, c] : cells[i]) r.stops[at] = c.left;          // начало буквы главнее конца прежней
        double base = 0;
        for (const Piece &p : l.pieces) if (p.line == int(i)) { r.up = std::max(r.up, p.metrics.up); r.down = std::max(r.down, p.metrics.down); base = p.base; r.space = std::max(r.space, p.px * .27); }
        r.up = base - r.up;
        r.down = base + r.down;
        m_rows.push_back(std::move(r));
    }
}

double CaretMap::x(const Row &r, std::size_t byte) const {
    const auto next = r.stops.lower_bound(byte);
    if (next == r.stops.end()) return r.stops.rbegin()->second;
    if (next->first == byte || next == r.stops.begin()) return next->second;
    const auto before = std::prev(next);
    return before->second + (next->second - before->second) * double(byte - before->first) / double(next->first - before->first);
}

Point CaretMap::out(double x, double y) const {
    core::Spot q{(x - m_frame.left) / std::max(1., m_frame.wide()), (y - m_frame.top) / std::max(1., m_frame.high())};
    if (m_form->bent()) q = m_form->mesh().beyond(q.x, q.y);
    const Point p = m_form->on(q);
    if (!m_rides) return p;
    const core::Spot z = m_ride(p.x, p.y);
    return {z.x, z.y};
}

std::size_t CaretMap::rowOf(std::size_t byte) const {
    std::size_t i = 0;
    while (i + 1 < m_rows.size() && m_rows[i + 1].from <= byte) ++i;
    return i;
}

std::optional<CaretMap::Bar> CaretMap::caret(std::size_t byte, std::string_view tail) const {
    if (m_rows.empty()) return {};
    const Row &r = m_rows[rowOf(byte)];
    double at = x(r, byte), top = r.up, bottom = r.down;
    // Дальше последней буквы строки: каждый пробел и перенос отодвигает курсор
    std::string rest = byte > r.to ? m_text.substr(r.to, byte - r.to) : std::string();
    rest += tail;
    for (const char c : rest) {
        if (c == '\n') { at = (m_frame.left + m_frame.right) / 2; top += m_high; bottom += m_high; }
        else if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) at += r.space;
    }
    return Bar{out(at, top), out(at, bottom)};
}

std::vector<std::array<Point, 4>> CaretMap::marks(std::size_t from, std::size_t to) const {
    std::vector<std::array<Point, 4>> all;
    for (const Row &r : m_rows) {
        const std::size_t a = std::max(from, r.from), b = std::min(to, r.to);
        if (a >= b) continue;
        // На изгибе полоса тоже гнётся: по кусочкам
        const double left = x(r, a), right = x(r, b);
        const int n = m_form->bent() ? std::clamp(int(std::ceil((right - left) / 12)), 1, 64) : 1;
        for (int i = 0; i < n; ++i) {
            const double l = left + (right - left) * i / n, z = left + (right - left) * (i + 1) / n;
            all.push_back({out(l, r.up), out(z, r.up), out(z, r.down), out(l, r.down)});
        }
    }
    return all;
}

std::size_t CaretMap::at(Point p) const {
    std::size_t best = 0;
    double least = 1e300;
    for (const Row &r : m_rows) for (std::size_t b = r.from;; b = step(m_text, b)) {
        const Point a = out(x(r, b), r.up), z = out(x(r, b), r.down);
        const double dx = z.x - a.x, dy = z.y - a.y, k = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / std::max(1e-9, dx * dx + dy * dy), 0., 1.);
        if (const double d = std::hypot(p.x - a.x - dx * k, p.y - a.y - dy * k); d < least) { least = d; best = b; }
        if (b >= r.to || b >= m_text.size()) break;
    }
    return best;
}

}  // namespace letters
