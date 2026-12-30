#include "lay.h"
#include "unicode.h"
#include <algorithm>
#include <cmath>
#include <functional>

namespace letters {
namespace {
struct Part { std::u32string text; core::WordLook look; std::vector<std::size_t> at; };       // at — место каждого знака в тексте
using Line = std::vector<Part>;
struct Word { Line parts; };

core::WordLook common(const core::WordLook &a, const core::WordLook &b) {
    core::WordLook r;
    r.bold = a.bold && b.bold; r.italic = a.italic && b.italic; r.under = a.under && b.under; r.strike = a.strike && b.strike;
    if (a.color == b.color) r.color = a.color;
    if (a.back == b.back) r.back = a.back;
    if (a.face == b.face) r.face = a.face;
    if (a.size == b.size) r.size = a.size;
    r.thin = a.thin && b.thin; r.upright = a.upright && b.upright;
    if (a.style == b.style) r.style = a.style;
    return r;
}
void join(Line &to, const Part &p) {
    if (to.empty() || !(to.back().look == p.look)) { to.push_back(p); return; }
    to.back().text += p.text;
    to.back().at.insert(to.back().at.end(), p.at.begin(), p.at.end());
}
Line lineOf(const std::vector<Word> &w, std::size_t from, std::size_t to) {
    Line r;
    for (std::size_t i = from; i < to; ++i) {
        // Пробел внутри подчёркнутой или цветной фразы — с её оформлением
        if (i > from) join(r, {U" ", common(w[i - 1].parts.back().look, w[i].parts.front().look), {w[i - 1].parts.back().at.back() + 1}});
        for (const Part &p : w[i].parts) join(r, p);
    }
    return r;
}

struct Pen {
    const core::CueStyle &s;
    Fonts &fonts;
    double px, gap;                                // размер строки и «Между буквами» в точках кадра
    double factor(const core::WordLook &k) const { return k.size ? std::clamp(k.size, 30, 300) / 100. : 1; }
    FontWish wish(const core::WordLook &k) const { return {k.face.empty() ? s.face : k.face, k.bold || (s.bold && !k.thin), k.italic || (s.italic && !k.upright)}; }

    // Кусок строки одного вида. last — он в строке последний: после последней буквы интервала нет
    double set(const Part &p, bool last, double x, double base, int piece, Laid *out) const {
        const double size = px * factor(p.look), extra = gap * factor(p.look), from = x;
        const auto face = fonts.face(wish(p.look));
        if (!face) return 0;
        const std::vector<Sign> all = signs(p.text);
        for (std::size_t i = 0; i < all.size();) {
            if (all[i].emoji) {
                const std::u32string e = p.text.substr(all[i].from, all[i].to - all[i].from);
                double wide = size * 1.37;
                if (const auto f = fonts.emoji()) { wide = 0; for (const Placed &g : f->shape(e, size)) wide += g.advance; }
                if (out) { Emoji m; for (const char32_t c : e) core::append(m.what, c); m.x = x; m.base = base; m.px = size; m.width = wide; m.piece = piece; m.at = p.at[all[i].from]; out->emojis.push_back(std::move(m)); }
                x += wide + (last && i + 1 == all.size() ? 0 : extra);
                ++i;
                continue;
            }
            // Подряд буквы, которые есть в одном шрифте
            const auto fits = [&](const Sign &g) { for (std::size_t c = g.from; c < g.to; ++c) if (!core::isSpace(p.text[c]) && p.text[c] != 0xFE0E && p.text[c] != 0x200D && !face->has(p.text[c])) return false; return true; };
            const bool own = fits(all[i]);
            std::size_t e = i + 1;
            while (e < all.size() && !all[e].emoji && fits(all[e]) == own) ++e;
            std::u32string run = p.text.substr(all[i].from, all[e - 1].to - all[i].from);
            auto f = face;
            if (!own) if (const auto o = fonts.other(run, wish(p.look))) {
                f = o;
                // Подобранный шрифт знает не все письменности: остальному подберётся свой
                const auto known = [&](const Sign &g) { for (std::size_t c = g.from; c < g.to; ++c) if (!core::isSpace(p.text[c]) && p.text[c] != 0xFE0E && p.text[c] != 0x200D && !f->has(p.text[c])) return false; return true; };
                std::size_t k = i + 1;
                const bool first = known(all[i]);
                while (k < e && known(all[k]) == first) ++k;
                if (k < e) { e = k; run = p.text.substr(all[i].from, all[e - 1].to - all[i].from); if (!first) if (const auto other = fonts.other(run, wish(p.look))) f = other; }
            }
            const std::vector<Placed> set = f->shape(run, size, extra == 0);
            for (std::size_t g = 0; g < set.size(); ++g) {
                if (out && !core::isSpace(run[set[g].at])) out->letters.push_back({f, set[g].glyph, x + set[g].x, base + set[g].y, size, piece, p.at[all[i].from + set[g].at], set[g].advance});
                x += set[g].advance;
                const bool whole = g + 1 == set.size() || set[g + 1].at != set[g].at;      // буква с надстрочными — одна
                if (whole && !(last && e == all.size() && g + 1 == set.size())) x += extra;
            }
            i = e;
        }
        return x - from;
    }
    double width(const Line &l) const { double w = 0; for (std::size_t i = 0; i < l.size(); ++i) w += set(l[i], i + 1 == l.size(), 0, 0, 0, nullptr); return w; }
};

// Слово шире строки делится по целым знакам
std::vector<Word> broken(const Word &w, const Pen &pen, double most) {
    std::vector<Word> r(1);
    for (const Part &p : w.parts)
        for (const Sign &g : signs(p.text)) {
            const Part one{p.text.substr(g.from, g.to - g.from), p.look, {p.at.begin() + std::ptrdiff_t(g.from), p.at.begin() + std::ptrdiff_t(g.to)}};
            Line with = r.back().parts;
            join(with, one);
            if (!r.back().parts.empty() && pen.width(with) > most) { r.emplace_back(); with.clear(); join(with, one); }
            r.back().parts = std::move(with);
        }
    return r;
}

std::vector<Line> wrapped(const std::vector<Word> &w, const Pen &pen, double most) {
    std::map<std::pair<std::size_t, std::size_t>, double> known;
    const auto wide = [&](std::size_t a, std::size_t b) { const auto [i, fresh] = known.try_emplace({a, b}); if (fresh) i->second = pen.width(lineOf(w, a, b)); return i->second; };
    const auto greedy = [&](double limit) {
        std::vector<std::size_t> cuts{0};
        for (std::size_t i = 1; i < w.size(); ++i) if (wide(cuts.back(), i + 1) > limit) cuts.push_back(i);
        cuts.push_back(w.size());
        return cuts;
    };
    std::vector<std::size_t> cuts = greedy(most);
    if (const std::size_t rows = cuts.size() - 1; rows >= 2) {
        // Самая узкая ширина, при которой строк столько же: строки выходят ровнее
        double lo = 0, hi = most;
        for (std::size_t i = 0; i < w.size(); ++i) lo = std::max(lo, wide(i, i + 1));
        for (int i = 0; i < 14; ++i) { const double mid = (lo + hi) / 2; if (greedy(mid).size() - 1 <= rows) hi = mid; else lo = mid; }
        if (auto even = greedy(hi); even.size() - 1 == rows) cuts = std::move(even);
        if (rows == 2) {                           // рядом есть знак — разрыв после него
            const double limit = std::min(most, std::max(wide(0, cuts[1]), wide(cuts[1], w.size())) * 1.15);
            double best = 1e300;
            for (std::size_t k = 1; k < w.size(); ++k) {
                if (std::u32string_view(U",.!?:;…—").find(w[k - 1].parts.back().text.back()) == std::u32string_view::npos) continue;
                if (const double m = std::max(wide(0, k), wide(k, w.size())); m <= limit && m < best) { best = m; cuts[1] = k; }
            }
        }
    }
    std::vector<Line> r;
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) r.push_back(lineOf(w, cuts[i], cuts[i + 1]));
    return r;
}

std::vector<std::vector<Word>> paragraphs(const core::RichText &t) {
    std::vector<std::vector<Word>> r(1);
    bool open = false;
    std::size_t byte = 0;
    std::size_t span = 0;
    for (const char32_t c : core::decode(t.text)) {
        while (span < t.words.size() && t.words[span].to <= byte) ++span;
        const core::WordLook look = span < t.words.size() && t.words[span].from <= byte ? t.words[span].look : core::WordLook{};
        if (c == '\n') { r.emplace_back(); open = false; }
        else if (splits(c)) open = false;
        else {
            if (!open) r.back().emplace_back();
            open = true;
            join(r.back().back().parts, {std::u32string(1, c), look, {byte}});
        }
        std::string one;
        core::append(one, c);
        byte += one.size();
    }
    return r;
}

struct Block { std::vector<Line> lines; std::vector<std::pair<double, double>> extra; double line = 0, high = 0; Metrics m; };
Block blockOf(const core::RichText &t, const std::vector<std::vector<Word>> &text, const Pen &pen, double most) {
    Block b;
    const auto main = pen.fonts.face(pen.wish({}));
    if (!main) return b;
    b.m = main->metrics(pen.px);
    if (pen.s.column) {                            // «Столбиком»: каждый знак — своя строка, пробел и перенос — пустая
        const std::u32string u = core::decode(t.text);
        std::vector<std::size_t> bytes{0};
        for (const char32_t c : u) { std::string one; core::append(one, c); bytes.push_back(bytes.back() + one.size()); }
        for (const Sign &g : signs(u)) {
            if (splits(u[g.from])) { b.lines.emplace_back(); continue; }
            b.lines.push_back({{u.substr(g.from, g.to - g.from), t.at(bytes[g.from]), {bytes.begin() + std::ptrdiff_t(g.from), bytes.begin() + std::ptrdiff_t(g.to)}}});
        }
    } else for (const auto &p : text) {
        std::vector<Word> words;
        for (const Word &w : p) if (pen.width(w.parts) > most) for (Word &x : broken(w, pen, most)) words.push_back(std::move(x)); else words.push_back(w);
        if (!words.empty()) for (Line &l : wrapped(words, pen, most)) b.lines.push_back(std::move(l));
    }
    if (b.lines.empty()) return b;
    const double one = b.m.up + b.m.down + b.m.gap;
    b.line = one * std::max(10., pen.s.lines) / 100;
    b.high = b.line * double(b.lines.size() - 1) + one;
    for (const Line &l : b.lines) {                // увеличенные слова раздвигают строки
        std::pair<double, double> e{};
        for (const Part &p : l) if (p.look.size > 100) if (const auto f = pen.fonts.face(pen.wish(p.look))) { const Metrics x = f->metrics(pen.px * pen.factor(p.look)); e = {std::max(e.first, x.up - b.m.up), std::max(e.second, x.down - b.m.down)}; }
        b.high += e.first + e.second;
        b.extra.push_back(e);
    }
    return b;
}
}  // namespace

Laid lay(const core::RichText &t, const core::CueStyle &s, int width, int height, Fonts &fonts) {
    Laid r;
    const std::u32string all = core::decode(t.text);
    if (width <= 0 || height <= 0 || std::all_of(all.begin(), all.end(), core::isSpace)) return r;
    r.scale = std::min(width, height) / 1080.;
    const auto text = paragraphs(t);
    const double most = s.frameWide > 0 ? std::max(8., s.frameWide * r.scale) : width * .86, tall = s.frameHigh * r.scale;
    const auto with = [&](double size) { return Pen{s, fonts, size * r.scale, s.letters * r.scale}; };
    double size = s.size;
    Block b = blockOf(t, text, with(size), most);
    if (b.lines.empty()) return r;
    if (tall > 0 && b.high > tall) {               // не влезает в свою высоту — буквы мельче
        double lo = std::min(.1, size), hi = size;
        for (int i = 0; i < 12; ++i) { const double mid = (lo + hi) / 2; if (blockOf(t, text, with(mid), most).high <= tall) lo = mid; else hi = mid; }
        b = blockOf(t, text, with(size = lo), most);
    }
    const Pen pen = with(size);
    r.px = pen.px;
    r.lineHigh = b.line;
    std::vector<double> widths;
    for (const Line &l : b.lines) widths.push_back(pen.width(l));
    const double wide = s.frameWide > 0 ? most : *std::max_element(widths.begin(), widths.end()), high = tall > 0 ? tall : b.high;
    const double center = width / 2. + s.side * r.scale, by = s.offset * r.scale;
    const double top = s.edge == core::CueStyle::Top ? by : s.edge == core::CueStyle::Center ? (height - high) / 2 - by : height - by - high;
    r.frame = {center - wide / 2, top, center + wide / 2, top + high};
    double base = top + (high - b.high) / 2 + b.m.up;
    for (std::size_t i = 0; i < b.lines.size(); ++i) {
        base += b.extra[i].first;
        double x = center - widths[i] / 2;
        Row row{x, base, widths[i], {}};
        for (std::size_t k = 0; k < b.lines[i].size(); ++k) {
            const Part &p = b.lines[i][k];
            Piece one;
            one.look = p.look;
            one.px = pen.px * pen.factor(p.look);
            if (const auto f = fonts.face(pen.wish(p.look))) one.metrics = f->metrics(one.px);
            one.x = x;
            one.base = base;
            one.line = int(i);
            one.width = pen.set(p, k + 1 == b.lines[i].size(), x, base, int(r.pieces.size()), &r);
            x += one.width;
            for (const char32_t c : p.text) core::append(row.text, c);
            r.pieces.push_back(std::move(one));
        }
        r.rows.push_back(std::move(row));
        base += b.line + b.extra[i].second;
    }
    return r;
}

Contours outlineOf(const Laid &l, int piece) {
    Contours r;
    for (const Letter &g : l.letters) if (piece < 0 || g.piece == piece) r.add(*g.face->outline(g.glyph), g.px, g.x, g.y);
    for (std::size_t i = 0; i < l.pieces.size(); ++i) {
        const Piece &p = l.pieces[i];
        if (piece >= 0 && int(i) != piece) continue;
        if (p.look.under) r.box(p.x, p.base + p.metrics.under, p.width, p.metrics.thick);
        if (p.look.strike) r.box(p.x, p.base - p.metrics.strike - p.metrics.thick / 2, p.width, p.metrics.thick);
    }
    return r;
}

}  // namespace letters
