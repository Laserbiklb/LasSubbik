#include "tokens.h"
#include "json.h"
#include <hb.h>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace hear {
namespace {
std::u32string wide(std::string_view s) {
    std::u32string r;
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        const int more = c < 0x80 ? 0 : c >> 5 == 6 ? 1 : c >> 4 == 14 ? 2 : c >> 3 == 30 ? 3 : -1;
        char32_t v = more < 0 ? 0xFFFD : more == 0 ? c : c & (0x3F >> more);
        ++i;
        for (int k = 0; k < more; ++k) {
            if (i >= s.size() || (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) { v = 0xFFFD; break; }
            v = v << 6 | (static_cast<unsigned char>(s[i++]) & 0x3F);
        }
        r += v;
    }
    return r;
}
void put(std::string &s, char32_t c) {
    if (c < 0x80) s += char(c);
    else if (c < 0x800) { s += char(0xC0 | c >> 6); s += char(0x80 | (c & 63)); }
    else if (c < 0x10000) { s += char(0xE0 | c >> 12); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); }
    else { s += char(0xF0 | c >> 18); s += char(0x80 | (c >> 12 & 63)); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); }
}
hb_unicode_funcs_t *table() { return hb_unicode_funcs_get_default(); }

// «е» с отдельным ударением и «é» — одно и то же слово: сводится к слитному виду
void apart(char32_t c, std::u32string &out) {
    hb_codepoint_t a, b;
    if (!hb_unicode_decompose(table(), c, &a, &b)) { out += c; return; }
    apart(a, out);
    if (b) out += char32_t(b);
}
std::u32string joined(const std::u32string &text) {
    if (std::all_of(text.begin(), text.end(), [](char32_t c) { return c < 0x300; })) return text;
    const auto order = [](char32_t c) { return hb_unicode_combining_class(table(), c); };
    std::u32string s;
    for (char32_t c : text) apart(c, s);
    for (std::size_t i = 1; i < s.size(); ++i)
        for (std::size_t k = i; k && order(s[k]) && order(s[k - 1]) > order(s[k]); --k) std::swap(s[k], s[k - 1]);
    std::u32string r;
    std::size_t base = std::u32string::npos;
    int before = 0;                                // класс предыдущего оставшегося знака
    for (char32_t c : s) {
        const int now = int(order(c));
        hb_codepoint_t one;
        if (base != std::u32string::npos && (before < now || (before == 0 && base + 1 == r.size())) && hb_unicode_compose(table(), r[base], c, &one)) { r[base] = one; continue; }
        if (!now) base = r.size();
        before = now;
        r += c;
    }
    return r;
}

enum : unsigned { Upper = 1, Lower = 2, Both = 4, Digit = 8, Space = 16, Letter = 32 };       // Both — годится и туда, и туда
unsigned kindOf(char32_t c) {
    if ((c >= 9 && c <= 13) || c == 0x20 || c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000) return Space;
    switch (hb_unicode_general_category(table(), c)) {
    case HB_UNICODE_GENERAL_CATEGORY_UPPERCASE_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_TITLECASE_LETTER: return Upper | Letter;
    case HB_UNICODE_GENERAL_CATEGORY_LOWERCASE_LETTER: return Lower | Letter;
    case HB_UNICODE_GENERAL_CATEGORY_MODIFIER_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_OTHER_LETTER: return Both | Letter;
    case HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK: return Both;
    case HB_UNICODE_GENERAL_CATEGORY_DECIMAL_NUMBER:
    case HB_UNICODE_GENERAL_CATEGORY_LETTER_NUMBER:
    case HB_UNICODE_GENERAL_CATEGORY_OTHER_NUMBER: return Digit;
    default: return 0;
    }
}
}  // namespace

// Правило словаря:
// [^\r\n\p{L}\p{N}]?[\p{Lu}\p{Lt}\p{Lm}\p{Lo}\p{M}]*[\p{Ll}\p{Lm}\p{Lo}\p{M}]+ | [^\r\n\p{L}\p{N}]?[\p{Lu}\p{Lt}\p{Lm}\p{Lo}\p{M}]+[\p{Ll}\p{Lm}\p{Lo}\p{M}]*
// | \p{N} |  ?[^\s\p{L}\p{N}]+[\r\n/]* | \s*[\r\n]+ | \s+(?!\S) | \s+
std::vector<std::string> splitWords(const std::u32string &t) {
    std::vector<std::string> out;
    const std::size_t n = t.size();
    std::vector<unsigned> k(n);
    for (std::size_t i = 0; i < n; ++i) k[i] = kindOf(t[i]);
    const auto line = [&](std::size_t i) { return t[i] == U'\r' || t[i] == U'\n'; };
    const auto word = [&](std::size_t i) -> std::size_t {          // конец слова или i
        std::size_t up = i;
        while (up < n && k[up] & (Upper | Both)) ++up;
        std::size_t end = up;
        while (end < n && k[end] & (Lower | Both)) ++end;
        if (end > up) return end;
        for (std::size_t p = up; p > i; --p) if (k[p - 1] & Both) return p;        // строчной служит последний знак без размера
        return up;
    };
    for (std::size_t i = 0; i < n;) {
        std::size_t end = i;
        if (!line(i) && !(k[i] & (Letter | Digit))) {              // знак или пробел перед словом
            end = word(i + 1);
            if (end == i + 1) end = word(i);
        } else {
            end = word(i);
        }
        if (end == i && k[i] & Digit) end = i + 1;
        if (end == i) {
            std::size_t p = i + (t[i] == U' ' ? 1 : 0);
            const std::size_t from = p;
            while (p < n && !(k[p] & (Space | Letter | Digit))) ++p;
            if (p > from) {
                while (p < n && (line(p) || t[p] == U'/')) ++p;
                end = p;
            }
        }
        if (end == i) {                            // остались пробелы и строки
            std::size_t p = i, after = i;
            while (p < n && k[p] & Space) { ++p; if (line(p - 1)) after = p; }
            end = after > i ? after : p == n ? p : p - i > 1 ? p - 1 : p;
        }
        std::string s;
        for (; i < end; ++i) put(s, t[i]);
        out.push_back(std::move(s));
    }
    return out;
}

Tokens::Tokens(const std::filesystem::path &file) {
    std::ifstream f(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(f)), {});
    core::Json j;
    if (!core::Json::parse(text, j)) throw std::runtime_error("словарь нейросети не читается");
    // В словаре байты записаны видимыми знаками: печатные — собой, остальные — подряд с U+0100
    std::unordered_map<char32_t, char> back;
    char32_t next = 256, shown[256];
    for (int b = 0; b < 256; ++b) {
        const bool self = (b >= 33 && b <= 126) || (b >= 161 && b <= 172) || b >= 174;
        shown[b] = self ? char32_t(b) : next++;
        back[shown[b]] = char(b);
    }
    const auto bytes = [&](const std::string &s) {
        std::string r;
        for (char32_t c : wide(s)) {
            const auto it = back.find(c);
            if (it == back.end()) throw std::runtime_error("в словаре нейросети чужой знак");
            r += it->second;
        }
        return r;
    };
    const core::Json &model = j["model"];
    const auto keep = [&](std::int64_t id) -> std::string & {
        if (id < 0 || id > 1'000'000) throw std::runtime_error("в словаре нейросети чужой номер");
        if (std::size_t(id) >= m_words.size()) m_words.resize(std::size_t(id) + 1);
        return m_words[std::size_t(id)];
    };
    m_ids.reserve(model["vocab"].object().size());
    for (const auto &[name, id] : model["vocab"].object()) {
        std::string b = bytes(name);
        keep(id.toInt(-1)) = b;
        m_ids.emplace(std::move(b), id.toInt());
    }
    for (int b = 0; b < 256; ++b) {
        const auto it = m_ids.find(std::string(1, char(b)));
        if (it == m_ids.end()) throw std::runtime_error("в словаре нейросети нет всех букв");
        m_byte[b] = it->second;
    }
    int turn = 0;
    m_pairs.reserve(model["merges"].array().size());
    for (const core::Json &p : model["merges"].array()) {
        std::string a, b;
        if (p.isArray() && p.array().size() == 2) { a = p.array()[0].toString(); b = p.array()[1].toString(); }
        else { const std::string &s = p.toString(); const auto gap = s.find(' '); if (gap != std::string::npos) { a = s.substr(0, gap); b = s.substr(gap + 1); } }
        a = bytes(a);
        b = bytes(b);
        const auto x = m_ids.find(a), y = m_ids.find(b), z = m_ids.find(a + b);
        if (x == m_ids.end() || y == m_ids.end() || z == m_ids.end()) throw std::runtime_error("в словаре нейросети чужая пара");
        m_pairs.emplace(std::uint64_t(x->second) << 32 | std::uint64_t(y->second), std::pair(turn++, z->second));
    }
    for (const core::Json &a : j["added_tokens"].array()) m_special[a["content"].toString()] = a["id"].toInt();
}

void Tokens::merge(std::string_view word, std::vector<std::int64_t> &out) const {
    std::vector<std::int64_t> s;
    for (char c : word) s.push_back(m_byte[static_cast<unsigned char>(c)]);
    for (;;) {
        int best = -1;
        std::uint64_t what = 0;
        std::int64_t into = 0;
        for (std::size_t i = 0; i + 1 < s.size(); ++i) {
            const std::uint64_t pair = std::uint64_t(s[i]) << 32 | std::uint64_t(s[i + 1]);
            const auto it = m_pairs.find(pair);
            if (it != m_pairs.end() && (best < 0 || it->second.first < best)) { best = it->second.first; what = pair; into = it->second.second; }
        }
        if (best < 0) break;
        std::size_t n = 0;
        for (std::size_t i = 0; i < s.size(); ++n)
            if (i + 1 < s.size() && (std::uint64_t(s[i]) << 32 | std::uint64_t(s[i + 1])) == what) { s[n] = into; i += 2; }
            else s[n] = s[i++];
        s.resize(n);
    }
    out.insert(out.end(), s.begin(), s.end());
}

std::vector<std::int64_t> Tokens::encode(std::string_view text) const {
    std::vector<std::int64_t> r;
    for (const std::string &w : splitWords(joined(wide(text)))) merge(w, r);
    return r;
}

std::string Tokens::decode(const std::vector<std::int64_t> &ids) const {
    std::string r;
    for (auto id : ids) if (id >= 0 && std::size_t(id) < m_words.size()) r += m_words[std::size_t(id)];
    return r;
}

std::int64_t Tokens::special(const std::string &name) const {
    const auto it = m_special.find(name);
    if (it == m_special.end()) throw std::runtime_error("в словаре нейросети нет метки " + name);
    return it->second;
}

}  // namespace hear
