#include "fontshelf.h"
#include <algorithm>
#include <map>

namespace core {
namespace {
// Строчными: латиница и русские буквы
std::string lower(const std::string &s) {
    std::string r = s;
    for (std::size_t i = 0; i < r.size(); ++i) {
        auto a = static_cast<unsigned char>(r[i]);
        if (a >= 'A' && a <= 'Z') { r[i] = char(a + 32); continue; }
        if (a != 0xD0 || i + 1 >= r.size()) continue;
        const auto b = static_cast<unsigned char>(r[i + 1]);
        if (b == 0x81) { r[i] = '\xD1'; r[i + 1] = '\x91'; }                       // Ё
        else if (b >= 0x90 && b <= 0x9F) r[i + 1] = char(b + 0x20);                        // А–П
        else if (b >= 0xA0 && b <= 0xAF) { r[i] = '\xD1'; r[i + 1] = char(b - 0x20); } // Р–Я
        ++i;
    }
    return r;
}
std::string order(const std::string &s) { std::string r = lower(s); for (std::size_t i = 0; i + 1 < r.size(); ++i) if (r[i] == '\xD1' && r[i + 1] == '\x91') { r[i] = '\xD0'; r[i + 1] = '\xB5'; } return r; }      // «Ё» — рядом с «Е»
auto place(const std::vector<std::string> &l, const std::string &f) { return std::find_if(l.begin(), l.end(), [&](const std::string &x) { return sameFont(x, f); }); }
bool has(const std::vector<std::string> &l, const std::string &f) { return place(l, f) != l.end(); }
void change(std::vector<std::string> &l, const std::vector<std::string> &fonts, bool on) {
    for (const std::string &f : fonts) {
        const auto i = place(l, f);
        if (on && i == l.end()) l.push_back(f);
        if (!on && i != l.end()) l.erase(i);
    }
}
bool belongs(const FontInfo &f, const FontShelf &s, int section) {
    if (section == kAllFonts) return f.here;
    if (section == kFavoriteFonts) return s.favorite(f.name);
    if (section < kOwnFonts) return f.group == section - kCatalogFonts;
    return s.in(section - kOwnFonts, f.name);
}
}  // namespace

bool sameFont(const std::string &a, const std::string &b) { return a.size() == b.size() && lower(a) == lower(b); }
bool fontBefore(const std::string &a, const std::string &b) { const std::string x = order(a), y = order(b); return x != y ? x < y : a < b; }

bool FontShelf::favorite(const std::string &f) const { return has(favorites, f); }
void FontShelf::setFavorite(const std::vector<std::string> &fonts, bool on) { change(favorites, fonts, on); }
bool FontShelf::in(int c, const std::string &f) const { return c >= 0 && c < int(own.size()) && has(own[std::size_t(c)].fonts, f); }
void FontShelf::put(int c, const std::vector<std::string> &fonts, bool on) { if (c >= 0 && c < int(own.size())) change(own[std::size_t(c)].fonts, fonts, on); }
void FontShelf::used(const std::string &f) {
    if (const auto i = place(recent, f); i != recent.end()) recent.erase(i);
    recent.insert(recent.begin(), f);
    if (recent.size() > 30) recent.resize(30);
}

std::string FontShelf::tidy(std::string n) {
    const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!n.empty() && blank(n.back())) n.pop_back();
    n.erase(n.begin(), std::find_if_not(n.begin(), n.end(), blank));
    std::size_t at = 0;
    for (int i = 0; i < kFontCategoryName && at < n.size(); ++i) do ++at; while (at < n.size() && (static_cast<unsigned char>(n[at]) & 0xC0) == 0x80);
    n.resize(at);
    while (!n.empty() && blank(n.back())) n.pop_back();
    return n;
}
bool FontShelf::taken(const std::string &name, int except) const {
    for (int i = 0; i < int(own.size()); ++i) if (i != except && sameFont(own[std::size_t(i)].name, name)) return true;
    return false;
}
int FontShelf::add(const std::string &name) {
    constexpr int n = int(std::size(kFontColors));
    int color = kFontColors[int(own.size()) % n];
    for (int i = n - 1; i >= 0; --i) if (std::none_of(own.begin(), own.end(), [&](const FontCategory &c) { return c.color == kFontColors[i]; })) color = kFontColors[i];
    own.push_back({name, color, {}});
    return int(own.size()) - 1;
}
void FontShelf::drop(int c) { if (c >= 0 && c < int(own.size())) own.erase(own.begin() + c); }

int fontCount(const std::vector<FontInfo> &fonts, const FontShelf &s, int section) { return int(std::count_if(fonts.begin(), fonts.end(), [&](const FontInfo &f) { return belongs(f, s, section); })); }

std::vector<FontLine> fontLines(const std::vector<FontInfo> &fonts, const FontShelf &s, int section, const std::string &search) {
    const std::string what = lower(search);
    const auto fits = [&](const FontInfo &f) { return (!s.russian || f.russian) && (what.empty() || lower(f.name).find(what) != std::string::npos); };
    // Порядок: недавние, новые (свежие первыми), дальше — свой у раздела
    std::map<std::string, int> recent, own;
    for (const std::string &f : s.recent) recent.try_emplace(lower(f), int(recent.size()));
    const auto *list = section == kFavoriteFonts ? &s.favorites : section >= kOwnFonts && section - kOwnFonts < int(s.own.size()) ? &s.own[std::size_t(section - kOwnFonts)].fonts : nullptr;
    if (list) for (const std::string &f : *list) own.try_emplace(lower(f), int(own.size()));
    const bool catalog = section >= kCatalogFonts && section < kOwnFonts;
    const auto sorted = [&](std::vector<int> v, bool plain) {
        struct Key { int recent; std::int64_t added; int own; std::string name; };
        std::vector<std::pair<Key, int>> k;
        for (const int i : v) {
            const FontInfo &f = fonts[std::size_t(i)];
            const std::string n = lower(f.name);
            const auto r = recent.find(n);
            const auto o = own.find(n);
            const int late = r == recent.end() || plain ? 1000 : r->second;
            k.push_back({{late, late < 1000 || plain ? 0 : f.added, o != own.end() ? o->second : catalog ? i : 0, order(n)}, i});
        }
        std::sort(k.begin(), k.end(), [](const auto &a, const auto &b) {
            if (a.first.recent != b.first.recent) return a.first.recent < b.first.recent;
            if (a.first.added != b.first.added) return a.first.added > b.first.added;
            if (a.first.own != b.first.own) return a.first.own < b.first.own;
            return a.first.name != b.first.name ? a.first.name < b.first.name : a.second < b.second;
        });
        for (std::size_t i = 0; i < k.size(); ++i) v[i] = k[i].second;
        return v;
    };
    std::vector<FontLine> r;
    const auto group = [&](FontLine::Kind kind, const auto &take, bool plain = false) {
        std::vector<int> v;
        for (int i = 0; i < int(fonts.size()); ++i) if (fits(fonts[std::size_t(i)]) && take(fonts[std::size_t(i)])) v.push_back(i);
        if (v.empty()) return;
        r.push_back({kind, -1, int(v.size())});
        for (const int i : sorted(std::move(v), plain)) r.push_back({FontLine::Font, i, 0});
    };
    if (section != kAllFonts) { group(FontLine::Section, [&](const FontInfo &f) { return belongs(f, s, section); }); return r; }
    group(FontLine::Favorites, [&](const FontInfo &f) { return f.here && s.favorite(f.name); });
    group(FontLine::All, [&](const FontInfo &f) { return f.here && !s.favorite(f.name); });
    if (!what.empty()) group(FontLine::Catalog, [](const FontInfo &f) { return !f.here; }, true);
    return r;
}

FontsLeft fontsLeft(const std::vector<FontInfo> &fonts, int section) {
    FontsLeft r;
    if (section < kCatalogFonts || section >= kOwnFonts) return r;
    for (int i = 0; i < int(fonts.size()); ++i) if (const FontInfo &f = fonts[std::size_t(i)]; f.group == section - kCatalogFonts && !f.here) { r.fonts.push_back(i); r.size += f.size; }
    return r;
}

}  // namespace core
