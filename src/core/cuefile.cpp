#include "cuefile.h"
#include <algorithm>
#include <array>
#include <map>

namespace core {
namespace {
using U = std::u32string;
using UV = std::u32string_view;

// ---------------------------------------------------------------- кодировка

constexpr char16_t k1251[64] = {
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
    0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x0098, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
    0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
    0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457};
constexpr char16_t k1252[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};
char32_t of1251(unsigned char c) { return c < 0x80 ? c : c >= 0xC0 ? char32_t(0x410 + c - 0xC0) : k1251[c - 0x80]; }
char32_t of1252(unsigned char c) { return c >= 0x80 && c < 0xA0 ? k1252[c - 0x80] : c; }
bool latin(char32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool cyrillic(char32_t c) { return c >= 0x400 && c <= 0x52F && !(c >= 0x482 && c <= 0x489); }
bool digit(char32_t c) { return c >= '0' && c <= '9'; }

bool isUtf8(std::string_view s) {
    // Знак «�» в самом файле — не ошибка: ищем только настоящие
    std::size_t good = 0;
    for (const char32_t c : decode(s)) good += c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    return good == s.size();                       // битый байт считается за три, а занимает один
}

// Слов со смесью кириллицы и латиницы больше, чем чисто русских, — файл западный
bool western(std::string_view s) {
    std::size_t mixed = 0, own = 0;
    bool c = false, l = false, other = false;
    const auto end = [&] { mixed += c && l; own += c && !l && !other; c = l = other = false; };
    for (const char x : s) {
        const char32_t k = of1251(static_cast<unsigned char>(x));
        if (cyrillic(k)) c = true; else if (latin(k)) l = true; else if (k == 0xB5) other = true; else end();
    }
    end();
    return mixed > own;
}

std::string wide(std::string_view s, bool big) {
    std::string r;
    const auto unit = [&](std::size_t i) { const auto a = static_cast<unsigned char>(s[i]), b = static_cast<unsigned char>(s[i + 1]); return char32_t(big ? a << 8 | b : b << 8 | a); };
    std::size_t i = 0;
    for (; i + 1 < s.size(); i += 2) {
        const char32_t a = unit(i);
        if (a >= 0xD800 && a < 0xDC00 && i + 3 < s.size()) if (const char32_t b = unit(i + 2); b >= 0xDC00 && b < 0xE000) { append(r, 0x10000 + ((a - 0xD800) << 10) + (b - 0xDC00)); i += 2; continue; }
        append(r, a >= 0xD800 && a < 0xE000 ? U'\uFFFD' : a);
    }
    if (i < s.size()) append(r, U'\uFFFD');
    return r;
}

// ---------------------------------------------------------------- строки и время

std::vector<U> linesOf(std::string_view utf8) {
    const U s = decode(utf8);
    std::vector<U> r(1);
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') { if (i + 1 < s.size() && s[i + 1] == '\n') ++i; r.emplace_back(); }
        else if (s[i] == '\n') r.emplace_back();
        else r.back() += s[i];
    }
    return r;
}
UV trimmed(UV s) {
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
    return s;
}
char32_t lower(char32_t c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
bool begins(UV s, UV what) { if (s.size() < what.size()) return false; for (std::size_t i = 0; i < what.size(); ++i) if (lower(s[i]) != lower(what[i])) return false; return true; }
bool same(UV a, UV b) { return a.size() == b.size() && begins(a, b); }
std::string narrow(UV s) { std::string r; for (const char32_t c : s) append(r, c); return r; }

std::int64_t number(UV s) { std::int64_t r = 0; for (const char32_t c : s) r = std::min<std::int64_t>(r * 10 + (c - '0'), 1'000'000'000); return r; }
std::int64_t milli(UV h, UV m, UV s, UV part) {
    std::int64_t f = number(part);
    for (std::size_t i = part.size(); i < 3; ++i) f *= 10;
    return ((number(h) * 60 + number(m)) * 60 + number(s)) * 1000 + f;
}
// Время, которое кончается у end; первый знак его сюда не нужен
std::optional<std::int64_t> timeBefore(UV s) {
    const auto digits = [&] { std::size_t n = 0; while (n < s.size() && digit(s[s.size() - 1 - n])) ++n; const UV r = s.substr(s.size() - n); s.remove_suffix(n); return r; };
    const UV part = digits();
    if (part.empty() || part.size() > 3 || s.empty() || (s.back() != ',' && s.back() != '.')) return {};
    s.remove_suffix(1);
    const UV sec = digits();
    if (sec.empty() || sec.size() > 2 || s.empty() || s.back() != ':') return {};
    s.remove_suffix(1);
    const UV min = digits();
    if (min.empty()) return {};
    if (min.size() <= 2 && !s.empty() && s.back() == ':') { s.remove_suffix(1); if (const UV h = digits(); !h.empty()) return milli(h, min, sec, part); }
    return milli({}, min.size() > 2 ? min.substr(min.size() - 2) : min, sec, part);
}
std::optional<std::int64_t> timeAfter(UV s) {
    const auto digits = [&] { std::size_t n = 0; while (n < s.size() && digit(s[n])) ++n; const UV r = s.substr(0, n); s.remove_prefix(n); return r; };
    if (!s.empty() && (s.front() == '-' || s.front() == U'\u2212')) s.remove_prefix(1);
    UV a = digits();
    if (a.empty() || s.empty() || s.front() != ':') return {};
    s.remove_prefix(1);
    UV b = digits(), c;
    if (b.empty() || b.size() > 2 || s.empty()) return {};
    if (s.front() == ':') { s.remove_prefix(1); c = digits(); if (c.empty() || c.size() > 2 || s.empty()) return {}; }
    else { if (a.size() > 2) return {}; c = b; b = a; a = {}; }
    if (s.front() != ',' && s.front() != '.') return {};
    s.remove_prefix(1);
    const UV part = digits();
    if (part.empty()) return {};
    return milli(a, b, c, part.substr(0, 3));
}
struct Times { std::int64_t start, end; };
std::optional<Times> timesIn(UV s) {
    for (std::size_t at = s.find(U"-->"); at != UV::npos; at = s.find(U"-->", at + 1)) {
        UV left = s.substr(0, at), right = s.substr(at + 3);
        while (!left.empty() && isSpace(left.back())) left.remove_suffix(1);
        while (!right.empty() && isSpace(right.front())) right.remove_prefix(1);
        const auto a = timeBefore(left), b = timeAfter(right);
        if (a && b) return Times{*a, *b};
    }
    return {};
}

// ---------------------------------------------------------------- текст с тегами

enum Mark { Bold, Italic, Under, Strike };
using Marks = std::array<bool, 4>;

// Буквы с оформлением, строка за строкой
struct Pen {
    struct Sign { char32_t c; Marks look; };
    std::vector<std::vector<Sign>> lines{1};
    Marks base{};                                  // стиль строки .ass
    std::array<int, 4> open{};                     // открытые теги <b> и другие
    std::array<std::optional<bool>, 4> set{};      // {\b1}, {\b0}
    Marks now() const { Marks r; for (int i = 0; i < 4; ++i) r[std::size_t(i)] = set[std::size_t(i)] ? *set[std::size_t(i)] || open[std::size_t(i)] > 0 : base[std::size_t(i)] || open[std::size_t(i)] > 0; return r; }
    void put(char32_t c) { lines.back().push_back({c, now()}); }
    void line() { lines.emplace_back(); }
    // Края строк отрезаны, пустые строки убраны
    RichText text() const {
        RichText r;
        for (const auto &l : lines) {
            std::size_t a = 0, b = l.size();
            while (a < b && isSpace(l[a].c)) ++a;
            while (b > a && isSpace(l[b - 1].c)) --b;
            if (a == b) continue;
            if (!r.text.empty()) r.add("\n", {});
            for (std::size_t i = a; i < b;) {
                std::string s;
                const Marks m = l[i].look;
                for (; i < b && l[i].look == m; ++i) append(s, l[i].c);
                WordLook k;
                k.bold = m[Bold]; k.italic = m[Italic]; k.under = m[Under]; k.strike = m[Strike];
                r.add(s, k);
            }
        }
        return r;
    }
};

struct Look { Marks marks{}; };
using Styles = std::map<std::string, Look>;
// Имя стиля — без учёта регистра, русское тоже
char32_t small(char32_t c) { return c >= 0x410 && c <= 0x42F ? c + 32 : c >= 0x400 && c <= 0x40F ? c + 80 : c >= 0xC0 && c <= 0xDE && c != 0xD7 ? c + 32 : lower(c); }
std::string key(UV s) { s = trimmed(s); while (!s.empty() && s.front() == '*') s.remove_prefix(1); std::string r; for (const char32_t c : s) append(r, small(c)); return r; }

// Блок {\…}: возвращает, рисуется ли дальше фигура
bool braces(Pen &pen, UV s, const Styles *styles, bool drawing) {
    // Внутри скобок — \t(…), \clip(…): к оформлению слов не относится
    U flat;
    int deep = 0;
    for (const char32_t c : s) { if (c == '(') ++deep; else if (c == ')') deep = std::max(0, deep - 1); else if (!deep) flat += c; }
    const UV f = flat;
    for (std::size_t i = f.find(U'\\'); i != UV::npos;) {
        const std::size_t next = f.find(U'\\', i + 1);
        const UV tag = trimmed(f.substr(i + 1, (next == UV::npos ? f.size() : next) - i - 1));
        i = next;
        if (tag.empty()) continue;
        const UV rest = tag.substr(1);
        const bool plain = std::all_of(rest.begin(), rest.end(), digit);
        const char32_t c = tag[0];
        const int which = c == 'b' ? Bold : c == 'i' ? Italic : c == 'u' ? Under : c == 's' ? Strike : -1;
        if (which >= 0 && plain) {
            if (rest.empty()) pen.set[std::size_t(which)].reset();
            else { const std::int64_t n = number(rest); const bool on = which == Bold ? n == 1 || n >= 600 : n != 0; pen.set[std::size_t(which)] = on; if (!on) pen.open[std::size_t(which)] = 0; }
        } else if (c == 'r' && !begins(tag, U"rnd")) {
            pen.set = {};
            pen.open = {};
            if (styles && !rest.empty()) if (const auto k = styles->find(key(rest)); k != styles->end()) for (int m = 0; m < 4; ++m) pen.set[std::size_t(m)] = k->second.marks[std::size_t(m)];
        } else if (c == 'p' && plain && !rest.empty()) drawing = number(rest) > 0;
    }
    return drawing;
}

const std::map<std::string, char32_t> &named() {
    static const std::map<std::string, char32_t> all = [] {
        // От U+00A0 подряд
        static const char *const latin1 = "nbsp iexcl cent pound curren yen brvbar sect uml copy ordf laquo not shy reg macr deg plusmn sup2 sup3 acute micro para middot cedil sup1 ordm raquo frac14 frac12 frac34 iquest "
            "Agrave Aacute Acirc Atilde Auml Aring AElig Ccedil Egrave Eacute Ecirc Euml Igrave Iacute Icirc Iuml ETH Ntilde Ograve Oacute Ocirc Otilde Ouml times Oslash Ugrave Uacute Ucirc Uuml Yacute THORN szlig "
            "agrave aacute acirc atilde auml aring aelig ccedil egrave eacute ecirc euml igrave iacute icirc iuml eth ntilde ograve oacute ocirc otilde ouml divide oslash ugrave uacute ucirc uuml yacute thorn yuml";
        std::map<std::string, char32_t> r{{"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"OElig", 0x152}, {"oelig", 0x153}, {"Scaron", 0x160}, {"scaron", 0x161}, {"Yuml", 0x178}, {"fnof", 0x192}, {"circ", 0x2C6}, {"tilde", 0x2DC},
            {"ensp", 0x2002}, {"emsp", 0x2003}, {"thinsp", 0x2009}, {"zwnj", 0x200C}, {"zwj", 0x200D}, {"lrm", 0x200E}, {"rlm", 0x200F}, {"ndash", 0x2013}, {"mdash", 0x2014}, {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"sbquo", 0x201A}, {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"bdquo", 0x201E},
            {"dagger", 0x2020}, {"Dagger", 0x2021}, {"bull", 0x2022}, {"hellip", 0x2026}, {"permil", 0x2030}, {"prime", 0x2032}, {"Prime", 0x2033}, {"lsaquo", 0x2039}, {"rsaquo", 0x203A}, {"oline", 0x203E}, {"frasl", 0x2044}, {"euro", 0x20AC}, {"image", 0x2111}, {"weierp", 0x2118}, {"real", 0x211C}, {"trade", 0x2122}, {"alefsym", 0x2135},
            {"larr", 0x2190}, {"uarr", 0x2191}, {"rarr", 0x2192}, {"darr", 0x2193}, {"harr", 0x2194}, {"crarr", 0x21B5}, {"lArr", 0x21D0}, {"uArr", 0x21D1}, {"rArr", 0x21D2}, {"dArr", 0x21D3}, {"hArr", 0x21D4}, {"forall", 0x2200}, {"part", 0x2202}, {"exist", 0x2203}, {"empty", 0x2205}, {"nabla", 0x2207}, {"isin", 0x2208}, {"notin", 0x2209}, {"ni", 0x220B},
            {"prod", 0x220F}, {"sum", 0x2211}, {"minus", 0x2212}, {"lowast", 0x2217}, {"radic", 0x221A}, {"prop", 0x221D}, {"infin", 0x221E}, {"ang", 0x2220}, {"and", 0x2227}, {"or", 0x2228}, {"cap", 0x2229}, {"cup", 0x222A}, {"int", 0x222B}, {"there4", 0x2234}, {"sim", 0x223C}, {"cong", 0x2245}, {"asymp", 0x2248}, {"ne", 0x2260}, {"equiv", 0x2261}, {"le", 0x2264}, {"ge", 0x2265},
            {"sub", 0x2282}, {"sup", 0x2283}, {"nsub", 0x2284}, {"sube", 0x2286}, {"supe", 0x2287}, {"oplus", 0x2295}, {"otimes", 0x2297}, {"perp", 0x22A5}, {"sdot", 0x22C5}, {"lceil", 0x2308}, {"rceil", 0x2309}, {"lfloor", 0x230A}, {"rfloor", 0x230B}, {"lang", 0x2329}, {"rang", 0x232A}, {"loz", 0x25CA}, {"spades", 0x2660}, {"clubs", 0x2663}, {"hearts", 0x2665}, {"diams", 0x2666},
            {"thetasym", 0x3D1}, {"upsih", 0x3D2}, {"piv", 0x3D6}};
        const auto row = [&](std::string_view names, char32_t first) {
            for (std::size_t i = 0; i < names.size();) { const std::size_t e = std::min(names.find(' ', i), names.size()); if (names.substr(i, e - i) != "-") r.emplace(std::string(names.substr(i, e - i)), first); ++first; i = e + 1; }
        };
        row(latin1, 0xA0);
        row("Alpha Beta Gamma Delta Epsilon Zeta Eta Theta Iota Kappa Lambda Mu Nu Xi Omicron Pi Rho - Sigma Tau Upsilon Phi Chi Psi Omega", 0x391);
        row("alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho sigmaf sigma tau upsilon phi chi psi omega", 0x3B1);
        return r;
    }();
    return all;
}

// «&…;» у начала s: знак и сколько букв он занял
std::optional<std::pair<char32_t, std::size_t>> codeAt(UV s, bool every) {
    const std::size_t end = s.substr(0, 40).find(U';');
    if (end == UV::npos || end < 2) return {};
    const UV name = s.substr(1, end - 1);
    if (name[0] == '#') {
        const bool hex = name.size() > 1 && lower(name[1]) == 'x';
        const UV n = name.substr(hex ? 2 : 1);
        std::uint32_t v = 0;
        if (n.empty() || n.size() > 8) return {};
        for (const char32_t c : n) {
            const char32_t l = lower(c);
            if (!digit(c) && !(hex && l >= 'a' && l <= 'f')) return {};
            v = v * (hex ? 16 : 10) + std::uint32_t(digit(c) ? c - '0' : l - 'a' + 10);
        }
        if (!v || v > 0x10FFFF || (v >= 0xD800 && v < 0xE000)) return {};
        return std::pair{v < 0x20 ? U' ' : char32_t(v), end + 1};
    }
    std::string k;
    for (const char32_t c : name) { if (!latin(c) && !digit(c)) return {}; k += char(every ? c : lower(c)); }
    if (!every && k != "amp" && k != "lt" && k != "gt" && k != "nbsp") return {};
    const auto i = named().find(k);
    if (i == named().end()) return {};
    return std::pair{i->second, end + 1};
}

// Тег у «<»: сколько букв он занял; 0 — это не тег, а буква
std::size_t tagAt(Pen &pen, UV s, bool &skip) {
    const std::size_t end = s.find(U'>');
    if (end == UV::npos || end < 2) return 0;
    UV in = s.substr(1, end - 1);
    // Метка времени VTT
    if (digit(in[0])) return std::all_of(in.begin(), in.end(), [](char32_t c) { return digit(c) || c == ':' || c == '.' || c == ','; }) && in.find(U':') != UV::npos ? end + 1 : 0;
    const bool close = in[0] == '/';
    if (close) in.remove_prefix(1);
    std::size_t n = 0;
    std::string name;
    while (n < in.size() && latin(in[n])) name += char(lower(in[n++]));
    if (name.empty() || (n < in.size() && !isSpace(in[n]) && in[n] != '.' && in[n] != '/')) return 0;
    const int which = name == "b" ? Bold : name == "i" ? Italic : name == "u" ? Under : name == "s" ? Strike : -1;
    if (which >= 0) {
        int &open = pen.open[std::size_t(which)];
        if (!close) ++open; else if (open > 0) --open;
    } else if (name == "br") { if (!skip) pen.line(); }
    else if (name == "rt") skip = !close;
    else if (name != "font" && name != "v" && name != "c" && name != "lang" && name != "ruby") return 0;
    return end + 1;
}

// Одна реплика .srt или .vtt
RichText marked(const std::vector<UV> &lines, bool vtt) {
    Pen pen;
    bool skip = false;                             // внутри <rt>
    for (std::size_t k = 0; k < lines.size(); ++k) {
        if (k) pen.line();
        const UV s = lines[k];
        for (std::size_t i = 0; i < s.size();) {
            const UV rest = s.substr(i);
            if (rest.starts_with(U"{\\\\")) { if (!skip) { pen.put('{'); pen.put('\\'); } i += 3; continue; }
            if (rest.starts_with(U"{\\")) if (const std::size_t e = rest.find(U'}'); e != UV::npos) { braces(pen, rest.substr(1, e - 1), nullptr, false); i += e + 1; continue; }
            if (rest[0] == '<') if (const std::size_t n = tagAt(pen, rest, skip)) { i += n; continue; }
            if (rest[0] == '&') if (const auto c = codeAt(rest, vtt)) { if (!skip) pen.put(c->first); i += c->second; continue; }
            if (!skip) pen.put(rest[0]);
            ++i;
        }
    }
    return pen.text();
}

// ---------------------------------------------------------------- .srt и .vtt

bool numeral(UV s) { s = trimmed(s); return !s.empty() && std::all_of(s.begin(), s.end(), digit); }

void take(CueFile &f, const Times &t, const std::vector<UV> &lines, bool vtt) {
    if (t.end <= t.start) return;
    RichText r = marked(lines, vtt);
    if (!r.text.empty()) f.cues.push_back({t.start, t.end, std::move(r), 0});
}

void readSrt(CueFile &f, const std::vector<U> &lines) {
    std::optional<Times> now;
    std::vector<UV> text;
    for (const U &l : lines) {
        const auto t = timesIn(l);
        if (!t) { if (now) text.push_back(l); continue; }
        // Над временем: номер — всегда лишний, другая строка — метка, если перед ней пусто
        if (now && !text.empty()) if (numeral(text.back()) || (!trimmed(text.back()).empty() && text.size() > 1 && trimmed(text[text.size() - 2]).empty())) text.pop_back();
        if (now) take(f, *now, text, false);
        now = t;
        text.clear();
    }
    if (now) take(f, *now, text, false);
}

void readVtt(CueFile &f, const std::vector<U> &lines) {
    for (std::size_t i = 1; i < lines.size();) {
        while (i < lines.size() && trimmed(lines[i]).empty()) ++i;
        std::size_t e = i;
        while (e < lines.size() && !trimmed(lines[e]).empty()) ++e;
        if (i == e) break;
        bool service = false;
        for (const UV w : {UV(U"NOTE"), UV(U"STYLE"), UV(U"REGION")}) service = service || (UV(lines[i]).starts_with(w) && (lines[i].size() == w.size() || isSpace(lines[i][w.size()])));
        std::optional<Times> now;
        std::vector<UV> text;
        for (; i < e && !service; ++i) {
            const auto t = timesIn(lines[i]);
            if (!t) { if (now) text.push_back(lines[i]); continue; }
            if (now && !text.empty() && numeral(text.back())) text.pop_back();
            if (now) take(f, *now, text, true);
            now = t;
            text.clear();
        }
        if (now) take(f, *now, text, true);
        i = e;
    }
}

// ---------------------------------------------------------------- .ass и .ssa

std::vector<UV> fields(UV s, std::size_t most) {
    std::vector<UV> r;
    while (r.size() + 1 < most) { const std::size_t c = s.find(U','); if (c == UV::npos) break; r.push_back(s.substr(0, c)); s.remove_prefix(c + 1); }
    r.push_back(s);
    return r;
}
std::vector<std::string> format(UV s) { std::vector<std::string> r; for (const UV x : fields(s, 1000)) r.push_back(key(x)); return r; }
int whole(UV s) { s = trimmed(s); const bool minus = !s.empty() && s.front() == '-'; if (minus) s.remove_prefix(1); std::size_t n = 0; while (n < s.size() && digit(s[n])) ++n; const int v = int(number(s.substr(0, n))); return minus ? -v : v; }

std::optional<std::int64_t> assTime(UV s) {
    s = trimmed(s);
    std::vector<UV> p;
    for (std::size_t c = s.find(U':'); c != UV::npos; c = s.find(U':')) { p.push_back(s.substr(0, c)); s.remove_prefix(c + 1); }
    p.push_back(s);
    if (p.size() < 2 || p.size() > 3) return {};
    const std::size_t dot = p.back().find_first_of(U".,");
    const UV part = dot == UV::npos ? UV() : p.back().substr(dot + 1);
    p.back() = p.back().substr(0, dot);
    for (const UV x : p) if (x.empty() || !std::all_of(x.begin(), x.end(), digit)) return {};
    if (!std::all_of(part.begin(), part.end(), digit)) return {};
    const std::int64_t h = p.size() == 3 ? number(p[0]) : 0;
    return ((h * 60 + number(p[p.size() - 2])) * 60 + number(p.back())) * 1000 + number(part) * 10;      // доли — сотые, сколько бы цифр ни было
}

RichText drawnText(UV s, const Marks &base, const Styles &styles, bool breaks) {
    Pen pen;
    pen.base = base;
    bool drawing = false;
    const auto put = [&](char32_t c) { if (!drawing) pen.put(c); };
    for (std::size_t i = 0; i < s.size();) {
        const UV rest = s.substr(i);
        if (rest[0] == '{') if (const std::size_t e = rest.find(U'}'); e != UV::npos) { drawing = braces(pen, rest.substr(1, e - 1), &styles, drawing); i += e + 1; continue; }
        if (rest[0] == '\\' && rest.size() > 1) {
            const char32_t c = rest[1];
            if (c == 'N' || (c == 'n' && breaks)) { if (!drawing) pen.line(); i += 2; continue; }
            if (c == 'n' || c == 'h') { put(c == 'n' ? U' ' : U'\u00A0'); i += 2; continue; }
            if (c == '{' || c == '}') { put(c); i += 2; continue; }
        }
        put(rest[0] == '\t' ? U' ' : rest[0]);
        ++i;
    }
    return pen.text();
}

struct Line_ { std::int64_t start = 0, end = 0; long long order = 0; U text; };          // запись .ass из видео
void readAss(CueFile &f, const std::vector<U> &lines, const std::vector<Line_> &inside = {}) {
    enum Part { Other, Info, StylesPart, Events } part = Other;
    Styles styles;
    std::string firstStyle;
    bool old = false, breaks = false;
    std::vector<std::string> look, order;
    struct Raw { std::int64_t start, end; int layer; std::string style; UV text; };
    std::vector<Raw> all;
    for (const U &full : lines) {
        UV s = trimmed(full);
        if (s.empty() || s.front() == ';') continue;
        if (s.front() == '[') {
            part = same(s, U"[Script Info]") ? Info : same(s, U"[V4+ Styles]") || same(s, U"[V4 Styles]") ? StylesPart : same(s, U"[Events]") ? Events : Other;
            if (same(s, U"[V4 Styles]")) old = true;
            if (part == StylesPart || part == Events) (part == Events ? order : look).clear();
            continue;
        }
        const std::size_t colon = s.find(U':');
        if (colon == UV::npos) continue;
        const std::string name = key(s.substr(0, colon));
        const UV value = s.substr(colon + 1);
        if (part == Info) {
            if (name == "wrapstyle") breaks = whole(value) == 2;
            if (name == "scripttype") old = key(value) == "v4.00";
        } else if (part == StylesPart && name == "format") look = format(value);
        else if (part == StylesPart && name == "style") {
            static const std::vector<std::string> usual{"name", "fontname", "fontsize", "primarycolour", "secondarycolour", "outlinecolour", "backcolour", "bold", "italic", "underline", "strikeout"}, before{"name", "fontname", "fontsize", "primarycolour", "secondarycolour", "tertiarycolour", "backcolour", "bold", "italic"};
            const auto &by = !look.empty() ? look : old ? before : usual;
            const auto v = fields(value, 1000);
            const auto at = [&](const char *what) { for (std::size_t i = 0; i < by.size() && i < v.size(); ++i) if (by[i] == what) return v[i]; return UV(); };
            Look k;
            const int bold = whole(at("bold"));
            k.marks = {bold == -1 || bold == 1 || bold >= 600, whole(at("italic")) != 0, whole(at("underline")) != 0, whole(at("strikeout")) != 0};
            const std::string id = key(at("name"));
            if (styles.empty()) firstStyle = id;
            styles[id] = k;
        } else if ((part == Events || part == Other) && name == "format" && part == Events) order = format(value);
        else if (name == "dialogue" && part != StylesPart && part != Info) {
            static const std::vector<std::string> usual{"layer", "start", "end", "style", "name", "marginl", "marginr", "marginv", "effect", "text"}, before{"marked", "start", "end", "style", "name", "marginl", "marginr", "marginv", "effect", "text"};
            const auto &by = !order.empty() ? order : old ? before : usual;
            const auto v = fields(value, by.size());
            if (v.size() < by.size()) continue;
            Raw r{0, 0, 0, {}, v.back()};
            std::optional<std::int64_t> a, b;
            for (std::size_t i = 0; i + 1 < by.size(); ++i) {
                if (by[i] == "start") a = assTime(v[i]);
                else if (by[i] == "end") b = assTime(v[i]);
                else if (by[i] == "layer") r.layer = whole(v[i]);
                else if (by[i] == "style") r.style = key(v[i]);
            }
            if (!a || !b || *b <= *a) continue;
            r.start = *a;
            r.end = *b;
            all.push_back(std::move(r));
        }
    }
    // В видео у записи свой порядок полей: номер, слой, стиль, имя, отступы, эффект, текст
    for (const Line_ &l : inside) if (const auto v = fields(l.text, 9); v.size() == 9) all.push_back({l.start, l.end, whole(v[1]), key(v[2]), v[8]});
    for (const Raw &r : all) {                     // стили бывают и ниже реплик
        auto k = styles.find(r.style);
        if (k == styles.end()) k = styles.find("default");
        if (k == styles.end()) k = styles.find(firstStyle);
        RichText t = drawnText(r.text, k == styles.end() ? Marks{} : k->second.marks, styles, breaks);
        if (!t.text.empty()) f.cues.push_back({r.start, r.end, std::move(t), r.layer});
    }
}

// ---------------------------------------------------------------- запись

std::string saved(const RichText &t, bool vtt) {
    // Строки без пустых и без пробелов по краям; оформление — тегами внутри строки
    const std::string_view all = t.text;
    std::string r;
    for (std::size_t from = 0; from <= all.size();) {
        std::size_t to = all.find('\n', from);
        if (to == std::string_view::npos) to = all.size();
        const U line = decode(all.substr(from, to - from));
        std::vector<std::size_t> at{from};         // где в тексте каждый знак
        for (const char32_t c : line) { std::string x; append(x, c); at.push_back(at.back() + x.size()); }
        std::size_t a = 0, b = line.size();
        while (a < b && isSpace(line[a])) ++a;
        while (b > a && isSpace(line[b - 1])) --b;
        from = to + 1;
        if (a == b) continue;
        static const char *const names[] = {"b", "i", "u", "s"};
        const auto marks = [&](std::size_t i) { const WordLook k = t.at(at[i]); return Marks{k.bold, k.italic, k.under, k.strike}; };
        const UV s = UV(line).substr(0, b);
        for (std::size_t i = a; i < b;) {
            const Marks m = marks(i);
            for (int k = 0; k < 4; ++k) if (m[std::size_t(k)]) r += std::string("<") + names[k] + ">";
            for (; i < b && marks(i) == m; ++i) {
                const UV rest = s.substr(i);
                const char32_t c = rest[0], next = rest.size() > 1 ? rest[1] : 0;
                if (c == '{' && next == '\\' && marks(i + 1) == m) { r += "{\\"; continue; }      // сама косая придёт следующей
                if (c == '<' && (vtt || next == '/' || latin(next) || digit(next))) { r += "&lt;"; continue; }
                if (c == '&') {
                    std::size_t n = 1;
                    while (n < rest.size() && (latin(rest[n]) || digit(rest[n]) || (n == 1 && rest[n] == '#'))) ++n;
                    if (vtt || (n > 1 && n < rest.size() && rest[n] == ';')) { r += "&amp;"; continue; }
                }
                if (c == '>' && (vtt || (i >= a + 2 && s[i - 1] == '-' && s[i - 2] == '-'))) { r += "&gt;"; continue; }
                append(r, c);
            }
            for (int k = 3; k >= 0; --k) if (m[std::size_t(k)]) r += std::string("</") + names[k] + ">";
        }
        r += "\r\n";
    }
    return r;
}

std::string clock(std::int64_t ms, char dot) {
    const auto two = [](std::int64_t v) { return (v < 10 ? "0" : "") + std::to_string(v); };
    const std::int64_t f = ms % 1000;
    return two(ms / 3600000) + ":" + two(ms / 60000 % 60) + ":" + two(ms / 1000 % 60) + dot + (f < 100 ? "0" : "") + (f < 10 ? "0" : "") + std::to_string(f);
}
}  // namespace

std::optional<std::string> textOf(std::string_view s) {
    std::string r;
    bool wide16 = true;
    if (s.starts_with(std::string_view("\xFF\xFE\0\0", 4)) || s.starts_with(std::string_view("\0\0\xFE\xFF", 4))) return {};
    if (s.starts_with("\xFF\xFE")) r = wide(s.substr(2), false);
    else if (s.starts_with("\xFE\xFF")) r = wide(s.substr(2), true);
    else if (s.starts_with("\xEF\xBB\xBF")) { wide16 = false; for (const char32_t c : decode(s.substr(3))) append(r, c); }
    else {
        const std::string_view head = s.substr(0, 4096);
        std::size_t zero[2]{};
        for (std::size_t i = 0; i < head.size(); ++i) zero[i % 2] += head[i] == 0;
        const std::size_t odd = head.size() / 2, even = head.size() - odd;
        if (odd && zero[1] * 10 >= odd * 3 && zero[0] * 20 < even) r = wide(s, false);
        else if (odd && zero[0] * 10 >= even * 3 && zero[1] * 20 < odd) r = wide(s, true);
        else {
            wide16 = false;
            if (isUtf8(s)) r = s;
            else { const bool west = western(s); for (const char c : s) append(r, west ? of1252(static_cast<unsigned char>(c)) : of1251(static_cast<unsigned char>(c))); }
        }
    }
    const U first = decode(std::string_view(r).substr(0, 16384)).substr(0, 4096);
    std::size_t odd = 0;
    for (const char32_t c : first) { if (!c && !wide16) return {}; odd += (c < 0x20 && c != 9 && c != 10 && c != 13) || (c >= 0x7F && c < 0xA0); }
    if (odd * 100 > first.size()) return {};
    return r;
}

CueFormat formatOf(std::string_view utf8) {
    const auto lines = linesOf(utf8);
    if (const UV one = lines[0]; one.starts_with(U"WEBVTT") && (one.size() == 6 || one[6] == ' ' || one[6] == '\t')) return CueFormat::Vtt;
    bool ass = false;
    for (const U &l : lines) {
        const UV s = trimmed(l);
        if (timesIn(s)) return CueFormat::Srt;
        ass = ass || same(s, U"[Script Info]") || same(s, U"[V4+ Styles]") || same(s, U"[V4 Styles]") || same(s, U"[Events]") || begins(s, U"Dialogue:");
    }
    return ass ? CueFormat::Ass : CueFormat::Srt;
}

namespace {
void finish(CueFile &f) {
    std::stable_sort(f.cues.begin(), f.cues.end(), [](const FileCue &a, const FileCue &b) { return a.layer != b.layer ? a.layer < b.layer : a.start < b.start; });
    f.state = f.cues.empty() ? CueFile::Empty : CueFile::Good;
}
}  // namespace

CueFile readTrack(const std::vector<RawCue> &raw, RawKind kind, std::string_view header) {
    CueFile f;
    f.format = kind == RawKind::Ass ? CueFormat::Ass : kind == RawKind::Vtt ? CueFormat::Vtt : CueFormat::Srt;
    struct One { std::int64_t start, length; std::string_view bytes; bool wide16; };
    std::vector<One> all;
    std::string joined;                            // кодировка у дорожки одна
    for (const RawCue &r : raw) {
        One o{r.start, r.length, r.bytes, false};
        if (kind == RawKind::Mov) {                // два байта длины, текст, дальше — оформление
            if (o.bytes.size() < 2) continue;
            const std::size_t n = std::size_t(static_cast<unsigned char>(o.bytes[0])) << 8 | static_cast<unsigned char>(o.bytes[1]);
            o.bytes = o.bytes.substr(2, n);
            o.wide16 = o.bytes.starts_with("\xFE\xFF");
        }
        while (!o.bytes.empty() && !o.bytes.back()) o.bytes.remove_suffix(1);
        if (o.bytes.find_first_not_of(" \t\r\n") == std::string_view::npos) continue;
        if (!o.wide16) { joined += o.bytes; joined += '\n'; }
        all.push_back(o);
    }
    std::stable_sort(all.begin(), all.end(), [](const One &a, const One &b) { return a.start < b.start; });
    const bool utf = isUtf8(joined), west = !utf && western(joined);
    const auto text = [&](const One &o) {
        if (o.wide16) return wide(o.bytes.substr(2), true);
        if (utf) return std::string(o.bytes);
        std::string s;
        for (const char c : o.bytes) append(s, west ? of1252(static_cast<unsigned char>(c)) : of1251(static_cast<unsigned char>(c)));
        return s;
    };
    const std::int64_t by = all.empty() ? 0 : std::max<std::int64_t>(0, -all.front().start);       // началась раньше картинки — сдвигается вся
    std::vector<Line_> inside;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const One &o = all[i];
        const std::int64_t length = o.length > 0 ? o.length : i + 1 < all.size() ? std::clamp<std::int64_t>(all[i + 1].start - o.start, 300, 7000) : 3000;
        const Times t{o.start + by, o.start + by + length};
        const std::string s = text(o);
        if (kind == RawKind::Ass) {
            Line_ l{t.start, t.end, 0, decode(s)};
            l.order = whole(UV(l.text).substr(0, l.text.find(U',')));
            inside.push_back(std::move(l));
            continue;
        }
        const auto lines = linesOf(s);
        std::vector<UV> full;
        for (const U &l : lines) if (!trimmed(l).empty()) full.push_back(l);
        take(f, t, full, kind == RawKind::Vtt);
    }
    if (kind == RawKind::Ass) {
        std::stable_sort(inside.begin(), inside.end(), [](const Line_ &a, const Line_ &b) { return a.order < b.order; });
        const auto h = textOf(header);
        readAss(f, linesOf(h ? *h : std::string()), inside);
    }
    finish(f);
    return f;
}

CueFile readCues(std::string_view bytes) {
    CueFile f;
    const auto text = textOf(bytes);
    if (!text) { f.state = CueFile::Unreadable; return f; }
    f.format = formatOf(*text);
    const auto lines = linesOf(*text);
    if (f.format == CueFormat::Vtt) readVtt(f, lines); else if (f.format == CueFormat::Ass) readAss(f, lines); else readSrt(f, lines);
    finish(f);
    return f;
}

std::vector<LaidCue> layCues(const std::vector<FileCue> &cues, const Grid &grid) {
    std::vector<LaidCue> r;
    std::vector<std::int64_t> ends;                // конец последней реплики на каждой дорожке
    std::size_t floor = 0;                         // дорожки этого слоя .ass начинаются здесь
    for (std::size_t i = 0; i < cues.size(); ++i) {
        if (i && cues[i].layer != cues[i - 1].layer) floor = ends.size();
        const std::int64_t a = grid.nearest(cues[i].start * (kFlicks / 1000)), b = std::max(a + 1, grid.nearest(cues[i].end * (kFlicks / 1000)));
        LaidCue c{grid.time(a), grid.time(b), 0, i};
        std::size_t lane = floor;
        while (lane < ends.size() && ends[lane] > c.start) ++lane;
        if (lane == ends.size()) ends.push_back(0);
        ends[lane] = c.end;
        c.lane = int(lane);
        r.push_back(c);
    }
    return r;
}

std::string writeCues(const std::vector<SavedCue> &cues, CueFormat format, const Grid &grid) {
    const bool vtt = format == CueFormat::Vtt;
    // Вверх, чтобы реплика началась на своём кадре, а не на прошлом
    const auto ms = [&](std::int64_t t) { const std::int64_t n = grid.nearest(t) * 1000 * grid.den; return (n + grid.num - 1) / grid.num; };
    std::string r;
    int number = 0;
    for (const SavedCue &c : cues) {
        const std::string text = saved(c.text, vtt);
        if (text.empty()) continue;
        ++number;
        if (!vtt) r += std::to_string(number) + "\r\n";
        r += clock(ms(c.start), vtt ? '.' : ',') + " --> " + clock(ms(c.end), vtt ? '.' : ',') + "\r\n" + text + "\r\n";
    }
    if (!number) return {};
    return "\xEF\xBB\xBF" + (vtt ? "WEBVTT\r\n\r\n" + r : r);
}

}  // namespace core
