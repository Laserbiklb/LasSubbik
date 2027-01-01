#include "spell.h"
#include <algorithm>
#include <string_view>
#include <unordered_set>

namespace core {
namespace {
bool cyrillic(char32_t c) { return (c >= U'А' && c <= U'я') || c == U'Ё' || c == U'ё'; }
bool latin(char32_t c) { return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z'); }
bool letter(char32_t c) { return cyrillic(c) || latin(c); }
char32_t low(char32_t c) { return c == U'Ё' ? U'ё' : (c >= U'А' && c <= U'Я') || (c >= U'A' && c <= U'Z') ? c + 32 : c; }
// Буквы других языков: «і», «ї», «é», «ü»
bool strange(char32_t c) { return !letter(c) && ((c >= 0x400 && c <= 0x52F) || (c >= 0xC0 && c <= 0x24F && c != 0xD7 && c != 0xF7)); }
bool big(char32_t c) { return letter(c) && low(c) != c; }
std::size_t bytes(char32_t c) { return c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4; }
std::size_t units(std::u32string_view s) { std::size_t n = 0; for (const char32_t c : s) n += c > 0xFFFF ? 2 : 1; return n; }
std::string utf8(std::u32string_view s) { std::string r; for (const char32_t c : s) append(r, c); return r; }
// Насколько слова не похожи. Соседние буквы местами и частые русские путаницы — «и» и «е», «о» и «а», «т» и «д» — дешевле
double far_(std::u32string_view a, std::u32string_view b) {
    const auto swap = [](char32_t x, char32_t y) {
        if (x == y) return 0.;
        static constexpr std::u32string_view pairs[] = {U"оа", U"еи", U"её", U"ея", U"иы", U"эе", U"ая", U"бп", U"вф", U"гк", U"дт", U"жш", U"зс", U"шщ", U"ьъ", U"ie", U"ae", U"ea", U"ck", U"sc", U"sz"};
        for (const auto &p : pairs) if ((p[0] == x && p[1] == y) || (p[0] == y && p[1] == x)) return .5;
        return 1.;
    };
    std::vector<std::vector<double>> d(a.size() + 1, std::vector<double>(b.size() + 1));
    for (std::size_t i = 0; i <= a.size(); ++i) for (std::size_t j = 0; j <= b.size(); ++j) {
        if (!i || !j) { d[i][j] = double(i + j); continue; }
        d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + swap(a[i - 1], b[j - 1])});
        if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + .7);
    }
    return d[a.size()][b.size()];
}
// Вариант отличается от написанного только запятыми
bool commas(std::string_view a, std::string_view b) {
    std::string x, y;
    for (const char c : a) if (c != ',') x += c;
    for (const char c : b) if (c != ',') y += c;
    return a != b && x == y;
}
Flaw flawOf(const std::string &type, const std::string &category) {
    if (type == "misspelling") return Flaw::Spelling;
    if (type == "typographical" || category == "PUNCTUATION" || category == "TYPOGRAPHY") return Flaw::Punctuation;
    if (type == "grammar" || category == "GRAMMAR") return Flaw::Grammar;
    if (type == "duplication") return Flaw::Repeat;
    if (type == "whitespace") return Flaw::Spaces;
    if (type == "inconsistency") return Flaw::Consistency;
    if (type == "style" || category == "STYLE") return Flaw::Style;
    return Flaw::Other;
}
}  // namespace

bool russianText(std::string_view s) {
    std::size_t ru = 0, en = 0;
    for (const char32_t c : decode(s)) { ru += cyrillic(c); en += latin(c); }
    return ru >= en;
}
std::string lowered(std::string_view s) { std::string r; for (const char32_t c : decode(s)) append(r, low(c)); return r; }

std::vector<WordAt> wordsToCheck(std::string_view s) {
    const std::u32string u = decode(s);
    std::vector<WordAt> r;
    std::size_t at = 0;
    const auto joint = [](char32_t c) { return c == U'\'' || c == U'’' || c == U'-'; };
    for (std::size_t i = 0; i < u.size();) {
        if (!letter(u[i])) { at += bytes(u[i++]); continue; }
        std::size_t j = i, n = 0, caps = 0, wide = 0;
        for (; j < u.size() && (letter(u[j]) || (joint(u[j]) && j + 1 < u.size() && letter(u[j + 1]))); ++j) { wide += bytes(u[j]); n += letter(u[j]); caps += big(u[j]); }
        // Рядом цифра или «_» — это не слово: «mp4», «файл_2»
        const auto odd = [](char32_t c) { return (c >= U'0' && c <= U'9') || c == U'_' || c == U'@' || c == U'#' || strange(c); };
        const bool code = (i > 0 && odd(u[i - 1])) || (j < u.size() && odd(u[j]));
        if (n >= 3 && !code && caps != n && !(big(u[i]) && i > 0)) r.push_back({at, at + wide});
        at += wide;
        i = j;
    }
    return r;
}

std::vector<Slip> checkWords(const std::string &text, Speller &d) {
    std::vector<Slip> r;
    for (const WordAt &w : wordsToCheck(text)) {
        const std::string word = text.substr(w.from, w.to - w.from), small_ = lowered(word);
        if (d.knows(small_) || d.knows(word)) continue;
        Slip s;
        s.from = w.from;
        s.to = w.to;
        const std::u32string first = decode(word);
        std::vector<std::string> all = d.options(small_);  // самый похожий — первым
        const std::u32string me = decode(small_);
        std::stable_sort(all.begin(), all.end(), [&](const std::string &x, const std::string &y) { return far_(me, decode(lowered(x))) < far_(me, decode(lowered(y))); });
        for (const std::string &o : all) {
            if (s.options.size() == 5) break;
            std::u32string u = decode(o);
            if (o == small_ || u.empty()) continue;
            if (big(first[0]) && cyrillic(u[0])) u[0] = u[0] == U'ё' ? U'Ё' : big(u[0]) ? u[0] : u[0] - 32;
            else if (big(first[0]) && latin(u[0]) && !big(u[0])) u[0] -= 32;
            if (const std::string x = utf8(u); std::find(s.options.begin(), s.options.end(), x) == s.options.end()) s.options.push_back(x);
        }
        r.push_back(std::move(s));
    }
    return r;
}

// ---------------------------------------------------------------- LanguageTool

std::vector<SpellBatch> spellBatches(std::span<const std::string> texts, std::size_t chunk) {
    std::vector<SpellBatch> r;
    for (const bool ru : {true, false}) {
        std::size_t size = chunk + 1;
        for (std::size_t i = 0; i < texts.size(); ++i) {
            const std::u32string u = decode(texts[i]);
            if (std::none_of(u.begin(), u.end(), letter) || std::any_of(u.begin(), u.end(), [](char32_t c) { return strange(c) && c >= 0x400; }) || russianText(texts[i]) != ru) continue;
            const std::size_t n = units(u);
            if (size + n + 2 > chunk) { r.push_back({}); r.back().russian = ru; size = 0; }
            SpellBatch &b = r.back();
            if (size) { b.text += "\n\n"; }
            b.lines.push_back(i);
            b.starts.push_back(size);
            b.text += texts[i];
            size += n + 2;
        }
    }
    return r;
}

std::string spellForm(const SpellBatch &b) {
    std::string r = b.russian ? "language=ru-RU" : "language=en-US";
    r += "&disabledRules=UPPERCASE_SENTENCE_START&text=";      // фраза часто продолжается в следующей реплике — со строчной
    static constexpr char hex[] = "0123456789ABCDEF";
    for (const char c : b.text) {
        const auto k = static_cast<unsigned char>(c);
        if ((k >= '0' && k <= '9') || (k >= 'a' && k <= 'z') || (k >= 'A' && k <= 'Z') || k == '-' || k == '_' || k == '.' || k == '~') r += c;
        else { r += '%'; r += hex[k >> 4]; r += hex[k & 15]; }
    }
    return r;
}

bool readAnswer(const SpellBatch &b, const std::string &json, std::span<const std::string> texts, std::vector<std::vector<Slip>> &out) {
    Json j;
    if (!Json::parse(json, j) || !j["matches"].isArray()) return false;
    out.resize(texts.size());
    for (const Json &m : j["matches"].array()) {
        const std::int64_t off = m["offset"].toInt(-1), length = m["length"].toInt(-1);
        if (off < 0 || length < 0 || b.starts.empty()) continue;
        const std::size_t k = std::size_t(std::upper_bound(b.starts.begin(), b.starts.end(), std::size_t(off)) - b.starts.begin()) - 1, line = b.lines[k];
        // Знаки UTF-16 → байты
        const std::string &text = texts[line];
        const std::size_t a = std::size_t(off) - b.starts[k], z = a + std::size_t(length);
        std::size_t unit = 0, byte = 0;
        Slip s;
        bool from = false, to = false;
        const std::u32string u = decode(text);
        std::size_t first = 0;
        for (std::size_t i = 0;; ++i) {
            if (unit == a) { s.from = byte; from = true; first = i; }
            if (unit == z) { s.to = byte; to = true; }
            if (i == u.size() || unit > z) break;
            unit += u[i] > 0xFFFF ? 2 : 1;
            byte += bytes(u[i]);
        }
        if (!from || !to) continue;                        // ошибка на стыке двух реплик
        const Json &rule = m["rule"];
        s.kind = flawOf(rule["issueType"].toString(), rule["category"]["id"].toString());
        if (s.kind == Flaw::Other) s.category = rule["category"]["name"].toString();
        s.message = m["message"].toString();
        for (const Json &x : m["replacements"].array()) if (s.options.size() < 5) if (const std::string &v = x["value"].toString(); !v.empty() || s.to > s.from) s.options.push_back(v);
        const std::string was = text.substr(s.from, s.to - s.from);
        if (s.kind != Flaw::Spelling && !s.options.empty() && commas(was, s.options[0])) s.kind = Flaw::Comma;
        // Имя посреди фразы — не ошибка
        if (s.kind == Flaw::Spelling && first > 0 && first < u.size() && big(u[first])) {
            std::size_t i = first;
            while (i > 0 && (isSpace(u[i - 1]) || u[i - 1] == U'«' || u[i - 1] == U'"' || u[i - 1] == U'—' || u[i - 1] == U'-') && u[i - 1] != U'\n') --i;
            if (i > 0 && u[i - 1] != U'.' && u[i - 1] != U'!' && u[i - 1] != U'?' && u[i - 1] != U'…' && u[i - 1] != U'\n') continue;
        }
        out[line].push_back(std::move(s));
    }
    for (const std::size_t i : b.lines) std::stable_sort(out[i].begin(), out[i].end(), [](const Slip &x, const Slip &y) { return x.from < y.from; });
    return true;
}

// ---------------------------------------------------------------- исправление

bool mend(RichText &t, std::size_t from, std::size_t to, const std::string &was, const std::string &with) {
    if (from > to || to > t.text.size() || t.text.compare(from, to - from, was) != 0) return false;
    t.text.replace(from, to - from, with);
    const auto moved = [&](std::size_t x, bool end) { return x <= from ? x : x >= to ? x - (to - from) + with.size() : end ? from + with.size() : from; };
    std::vector<WordSpan> r;
    for (WordSpan w : t.words) {
        // Конец оформления ровно в начале вставки остаётся; кусок внутри слова распространяется на всё слово
        w.from = w.from < to || from == to ? moved(w.from, false) : w.from - (to - from) + with.size();
        w.to = moved(w.to, true);
        if (!r.empty()) w.from = std::max(w.from, r.back().to);
        if (w.from < w.to) r.push_back(std::move(w));
    }
    t.words = std::move(r);
    return true;
}

// ---------------------------------------------------------------- память

void SpellBook::want(std::vector<std::string> texts) {
    std::unordered_set<std::string_view> seen;             // смотрит на буквы в texts: забираем их после, вторым проходом
    seen.reserve(texts.size());
    std::vector<std::size_t> keep;
    for (std::size_t i = 0; i < texts.size(); ++i) if (!texts[i].empty() && seen.insert(texts[i]).second) keep.push_back(i);
    std::vector<std::string> r;
    r.reserve(keep.size());
    for (const std::size_t i : keep) r.push_back(std::move(texts[i]));
    m_wanted = std::move(r);
}
std::vector<std::string> SpellBook::todo(double now) const {
    const bool again = now - m_offline >= kRetry;
    std::vector<std::string> r;
    for (const std::string &t : m_wanted) if (const auto i = m_all.find(t); i == m_all.end() || (again && !i->second.online)) r.push_back(t);
    return r;
}
double SpellBook::retryAt() const {
    for (const std::string &t : m_wanted) if (const auto i = m_all.find(t); i != m_all.end() && !i->second.online) return m_offline + kRetry;
    return 0;
}
void SpellBook::put(std::span<const std::string> texts, std::vector<std::vector<Slip>> found, bool online, double now) {
    found.resize(texts.size());
    for (std::size_t i = 0; i < texts.size(); ++i) m_all[texts[i]] = {std::move(found[i]), online};
    if (!online) m_offline = now;
    if (m_all.size() > 20000) {
        const std::set<std::string> keep(m_wanted.begin(), m_wanted.end());
        std::erase_if(m_all, [&](const auto &x) { return !keep.contains(x.first); });
    }
}
void SpellBook::setOwn(std::set<std::string> words) { m_own = std::move(words); }
std::vector<Slip> SpellBook::without(const std::string &text, std::vector<Slip> all) const {
    std::erase_if(all, [&](const Slip &s) { return s.kind == Flaw::Spelling && s.to <= text.size() && m_own.contains(lowered(std::string_view(text).substr(s.from, s.to - s.from))); });
    return all;
}
std::vector<Slip> SpellBook::slips(const std::string &text) const { const auto i = m_all.find(text); return i == m_all.end() ? std::vector<Slip>() : without(text, i->second.slips); }

}  // namespace core
