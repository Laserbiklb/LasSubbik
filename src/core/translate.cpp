#include "translate.h"
#include "spell.h"
#include "tracktools.h"
#include <algorithm>
#include <map>
#include <optional>

namespace core {
namespace {
bool blank(std::string_view s) { for (const char32_t c : decode(s)) if (!isSpace(c)) return false; return true; }
// Оформление, которому нет простого тега
WordLook rest(WordLook k) { k.bold = k.italic = k.under = k.strike = false; k.color.clear(); return k; }
std::vector<WordLook> setsOf(const RichText &t) {
    std::vector<WordLook> r;
    for (const WordSpan &w : t.words) if (const WordLook k = rest(w.look); !k.plain() && std::find(r.begin(), r.end(), k) == r.end()) r.push_back(k);
    return r;
}
char small(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }
bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

struct Tag { std::string name, value; bool close = false; std::size_t size = 0; };
// Знакомый тег в начале s; value — цвет или номер набора
std::optional<Tag> tagAt(std::string_view s) {
    const std::size_t end = s.find('>');
    if (end == std::string_view::npos || end < 2 || end > 200) return {};
    std::string_view in = s.substr(1, end - 1);
    Tag t;
    t.size = end + 1;
    if (in.front() == '/') { t.close = true; in.remove_prefix(1); }
    std::size_t n = 0;
    while (n < in.size() && ((in[n] >= 'a' && in[n] <= 'z') || (in[n] >= 'A' && in[n] <= 'Z'))) t.name += small(in[n++]);
    in.remove_prefix(n);
    while (!in.empty() && (space(in.back()) || (t.name == "br" && in.back() == '/'))) in.remove_suffix(1);
    const bool simple = t.name == "b" || t.name == "i" || t.name == "u" || t.name == "s" || t.name == "br";
    if (simple || t.close) return in.empty() && (simple || t.name == "font" || t.name == "span") ? std::optional(t) : std::nullopt;
    if ((t.name != "font" && t.name != "span") || in.empty() || !space(in.front())) return {};
    // color="…" или id="…": кавычки бывают любые или никаких
    std::string flat;
    for (const char c : in) if (!space(c) && c != '"' && c != '\'') flat += c;
    const std::string_view key = t.name == "font" ? "color=" : "id=";
    if (!std::string_view(flat).starts_with(key)) return {};
    t.value = flat.substr(key.size());
    return t;
}
bool color(const std::string &s) { return (s.size() == 7 || s.size() == 9) && s[0] == '#' && std::all_of(s.begin() + 1, s.end(), [](char c) { c = small(c); return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }); }

// «[12] текст», а в запасном виде — «12. текст», «12) текст», «12: текст», «12| текст»
std::optional<std::pair<int, std::string_view>> lineOf(std::string_view s, bool loose) {
    std::size_t i = 0;
    const auto skip = [&] { while (i < s.size() && space(s[i])) ++i; };
    skip();
    if (!loose) { if (i >= s.size() || s[i++] != '[') return {}; skip(); }
    std::int64_t n = 0;
    const std::size_t digits = i;
    for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; ++i) n = std::min<std::int64_t>(n * 10 + (s[i] - '0'), 1'000'000'000);
    if (i == digits) return {};
    skip();
    if (i >= s.size() || (loose ? std::string_view(".):|").find(s[i]) == std::string_view::npos : s[i] != ']')) return {};
    ++i;
    if (loose && (i >= s.size() || !space(s[i]))) return {};       // «12.5» — не номер
    s.remove_prefix(i);
    if (blank(s)) return {};
    return std::pair{int(n), s};
}
void swapIn(std::string &s, std::string_view what, const std::string &with) { if (const auto i = s.find(what); i != std::string::npos) s.replace(i, what.size(), with); }
void line(std::string &to, const std::string &s) { std::size_t n = s.size(); while (n && space(s[n - 1])) --n; to.append(s, 0, n); to += '\n'; }
}  // namespace

std::string printOf(const Cue &c) { return c.text + '\0' + toJson(wordsFrom(c.words, c.text.size())).dump(); }

ToTranslate toTranslate(const Project &p) {
    struct Row { std::shared_ptr<const Cue> cue; double order = 0; bool locked = false; };
    std::map<Id, std::pair<double, bool>> tracks;
    p.each<Track>([&](const Track &t) { tracks[t.id] = {t.order, t.locked}; });
    std::vector<Row> rows;
    p.table(Kind::Cue).each([&](const ObjectPtr &o) {
        Row r{std::static_pointer_cast<const Cue>(o)};
        if (const auto t = tracks.find(r.cue->track); t != tracks.end()) { r.order = t->second.first; r.locked = t->second.second; }
        rows.push_back(std::move(r));
    });
    // Как в списке реплик
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        if (a.cue->start != b.cue->start) return a.cue->start < b.cue->start;
        return a.order != b.order ? a.order < b.order : a.cue->id < b.cue->id;
    });
    ToTranslate r;
    for (const Row &row : rows) {
        const Cue &c = *row.cue;
        const bool again = !blank(c.original);
        const std::string &text = again ? c.original : c.text;
        r.all.push_back(text);
        if (row.locked || blank(text)) continue;
        r.cues.push_back({c.id, int(r.all.size()), {text, wordsFrom(again ? c.originalWords : c.words, text.size())}, printOf(c)});
    }
    return r;
}

std::string before(const ToTranslate &t, int number, int count) {
    std::string r;
    for (int i = std::max(0, number - 1 - count); i < number - 1 && i < int(t.all.size()); ++i) {
        const std::string &s = t.all[std::size_t(i)];
        if (blank(s)) continue;
        if (!r.empty()) r += '\n';
        r += s;
    }
    return r;
}

std::string markupOf(const RichText &t, bool breaks) {
    const auto sets = setsOf(t);
    std::string r;
    bool gap = false;                              // пробелы подряд — один, по краям — ни одного
    const auto piece = [&](std::size_t from, std::size_t to, const WordLook &k) {
        std::string open, close, in;
        const auto tag = [&](const std::string &o, const char *c) { open += o; close.insert(0, c); };
        if (const auto i = std::find(sets.begin(), sets.end(), rest(k)); i != sets.end()) tag("<span id=\"k" + std::to_string(i - sets.begin() + 1) + "\">", "</span>");
        if (!k.color.empty()) tag("<font color=\"" + k.color + "\">", "</font>");
        if (k.bold) tag("<b>", "</b>");
        if (k.italic) tag("<i>", "</i>");
        if (k.under) tag("<u>", "</u>");
        if (k.strike) tag("<s>", "</s>");
        for (const char32_t c : decode(std::string_view(t.text).substr(from, to - from))) {
            if (breaks && c == '\n') { in += "<br>"; gap = false; continue; }
            if (!breaks && isSpace(c)) { gap = true; continue; }
            if (gap) { if (!in.empty()) in += ' '; else if (!r.empty()) r += ' '; gap = false; }
            if (c == '<') in += "&lt;"; else if (c == '>') in += "&gt;"; else if (c == '&') in += "&amp;"; else append(in, c);
        }
        if (!in.empty()) r += open + in + close;
    };
    std::size_t at = 0;
    for (const WordSpan &w : t.words) { if (w.from > at) piece(at, w.from, {}); piece(w.from, w.to, w.look); at = w.to; }
    if (at < t.text.size()) piece(at, t.text.size(), {});
    return r;
}

RichText fromMarkup(std::string_view s, const RichText &from) {
    const auto sets = setsOf(from);
    struct Sign { char32_t c; std::size_t look; };
    std::vector<WordLook> looks{{}};
    std::vector<std::vector<Sign>> lines(1);
    int open[4]{};
    std::vector<std::string> fonts;
    std::vector<int> spans;                        // −1 — незнакомый: он показан буквами, и закрывающий тоже
    const auto now = [&] {
        WordLook k;
        for (const int n : spans) if (n >= 0) k = sets[std::size_t(n)];
        k.bold = open[0] > 0; k.italic = open[1] > 0; k.under = open[2] > 0; k.strike = open[3] > 0;
        if (!fonts.empty()) k.color = fonts.back();
        return k;
    };
    const auto put = [&](std::string_view t) { for (const char32_t c : decode(t)) if (c == '\n') lines.emplace_back(); else lines.back().push_back({c, looks.size() - 1}); };
    for (std::size_t i = 0; i < s.size();) {
        const std::string_view in = s.substr(i);
        if (in[0] == '<') if (const auto t = tagAt(in)) {
            bool known = true;
            if (t->name == "br") { if (!t->close) lines.emplace_back(); }
            else if (t->name == "font") {
                if (t->close) { if (!fonts.empty()) fonts.pop_back(); }
                else if (color(t->value)) fonts.push_back(t->value);
                else known = false;
            } else if (t->name == "span") {
                if (t->close) { known = spans.empty() || spans.back() >= 0; if (!spans.empty()) spans.pop_back(); }
                else {
                    int n = -1;
                    for (std::size_t k = 0; k < sets.size(); ++k) if (t->value == "k" + std::to_string(k + 1)) n = int(k);
                    spans.push_back(n);
                    known = n >= 0;
                }
            } else {
                int &n = open[t->name == "b" ? 0 : t->name == "i" ? 1 : t->name == "u" ? 2 : 3];
                if (!t->close) ++n; else if (n > 0) --n;
            }
            if (known) looks.push_back(now()); else put(in.substr(0, t->size));
            i += t->size;
            continue;
        }
        if (in[0] == '&') {
            static constexpr std::pair<std::string_view, std::string_view> codes[] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&amp;", "&"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&#x27;", "'"}, {"&apos;", "'"}, {"&nbsp;", "\xC2\xA0"}};
            const auto c = std::find_if(std::begin(codes), std::end(codes), [&](const auto &x) { return in.starts_with(x.first); });
            if (c != std::end(codes)) { put(c->second); i += c->first.size(); continue; }
        }
        std::size_t n = 1;
        while (n < in.size() && in[n] != '<' && in[n] != '&') ++n;
        put(in.substr(0, n));
        i += n;
    }
    RichText r;
    for (const auto &l : lines) {
        std::size_t a = 0, b = l.size();
        while (a < b && isSpace(l[a].c)) ++a;
        while (b > a && isSpace(l[b - 1].c)) --b;
        if (a == b) continue;
        if (!r.text.empty()) r.add("\n", {});
        while (a < b) {
            std::string part;
            const std::size_t look = l[a].look;
            for (; a < b && l[a].look == look; ++a) append(part, l[a].c);
            r.add(part, looks[look]);
        }
    }
    return r;
}

std::vector<std::vector<std::size_t>> chatParts(const std::vector<CueToTranslate> &cues) {
    std::vector<std::vector<std::size_t>> r;
    std::size_t signs = 0;
    for (std::size_t i = 0; i < cues.size(); ++i) {
        const std::size_t n = decode(markupOf(cues[i].from, false)).size();
        if (r.empty() || r.back().size() >= 100 || signs + n > 7000) { r.emplace_back(); signs = 0; }
        r.back().push_back(i);
        signs += n;
    }
    return r;
}

std::string chatText(const std::vector<CueToTranslate> &part, int k, int n, const ChatRules &rules) {
    std::string r;
    line(r, rules.how);
    line(r, rules.format);
    if (std::any_of(part.begin(), part.end(), [](const CueToTranslate &c) { return !c.from.words.empty(); })) line(r, rules.tags);
    if (n > 1) { std::string s = rules.part; swapIn(s, "{k}", std::to_string(k)); swapIn(s, "{n}", std::to_string(n)); r += '\n'; line(r, s); }
    r += '\n';
    for (const CueToTranslate &c : part) r += "[" + std::to_string(c.number) + "] " + markupOf(c.from, false) + "\n";
    return r;
}

ChatAnswer readChat(std::string_view answer, const std::vector<CueToTranslate> &part) {
    ChatAnswer r;
    std::map<int, std::size_t> places;
    for (std::size_t i = 0; i < part.size(); ++i) places[part[i].number] = i;
    std::map<std::size_t, RichText> found;
    bool any = false;
    for (const bool loose : {false, true}) {
        for (std::size_t i = 0; i <= answer.size();) {
            const std::size_t end = std::min(answer.find('\n', i), answer.size());
            if (const auto l = lineOf(answer.substr(i, end - i), loose)) {
                any = true;
                if (const auto p = places.find(l->first); p != places.end() && !found.contains(p->second)) if (RichText t = fromMarkup(l->second, part[p->second].from); !t.text.empty()) found.emplace(p->second, std::move(t));
            }
            i = end + 1;
        }
        if (any) break;
    }
    for (std::size_t i = 0; i < part.size(); ++i) if (!found.contains(i)) r.missing.push_back(part[i].number);
    r.found.assign(std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
    return r;
}

namespace {
void swapAll(std::string &s, std::string_view from, std::string_view to) { for (std::size_t i = 0; (i = s.find(from, i)) != std::string::npos; i += to.size()) s.replace(i, from.size(), to); }
std::string_view trimmed(std::string_view s) {
    while (!s.empty() && std::string_view(" \t\r\n").find(s.front()) != s.npos) s.remove_prefix(1);
    while (!s.empty() && std::string_view(" \t\r\n").find(s.back()) != s.npos) s.remove_suffix(1);
    return s;
}
constexpr std::string_view kOpen[] = {"\"", "«", "“"}, kClose[] = {"\"", "»", "”"};
template <std::size_t N> std::size_t quoteAt(std::string_view s, const std::string_view (&all)[N], bool end) { for (const auto q : all) if (end ? s.ends_with(q) : s.starts_with(q)) return q.size(); return 0; }
}  // namespace

std::string questionFor(const ToTranslate &t, const CueToTranslate &c, bool around) {
    // Без оформления буквы уходят как есть; с оформлением — с тегами вокруг слов
    std::string text = c.from.text;
    const bool tags = !c.from.words.empty();
    if (tags) { text = markupOf(c.from, true); swapAll(text, "<br>", "\n"); }
    text = trimmed(text);
    const std::string keep = tags ? " Keep the HTML tags around the same words." : "";
    std::string near_;
    int count = 0;
    // Следующей реплики нет: небольшая модель вставляет её перевод в эту
    if (around) for (int i = std::min(c.number, int(t.all.size())) - 1; i >= 0 && count < 4; --i) {
        const std::string_view s = trimmed(t.all[std::size_t(i)]);
        if (s.empty()) continue;
        ++count;
        near_ = std::string(s) + (near_.empty() ? "" : "\n") + near_;
    }
    if (count < 2) return "Translate the following text into Russian. Note that you should only output the translated result without any additional explanation." + keep + "\n\n" + text;
    return "[Background Information]\n" + near_ + "\n\nPlease translate the following text into Russian, taking the provided background information into consideration. Only output the translated result without any additional explanation." + keep + "\n\n[Source Text]\n" + text;
}

namespace {
bool russian(char32_t c) { return c >= 0x400 && c < 0x460; }
bool latin(char32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
// Продолжение фразы начато с большой буквы — оригинал был с маленькой. Есть в нём имена — не трогаем: вдруг перевод начат с имени
void continued(RichText &to, std::string_view from) {
    const std::u32string a = decode(trimmed(from)), b = decode(to.text);
    if (a.empty() || b.size() < 2 || a[0] < 'a' || a[0] > 'z' || b[0] < 0x410 || b[0] > 0x42F || (b[1] >= 0x410 && b[1] <= 0x42F)) return;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i] >= 'A' && a[i] <= 'Z' && !(a[i] == 'I' && (i + 1 == a.size() || !latin(a[i + 1])) && (!i || !latin(a[i - 1])))) return;
    to.text.replace(0, 2, lowered(std::string_view(to.text).substr(0, 2)));
}
}  // namespace

bool strayed(std::string_view s, const RichText &from) {
    s = trimmed(s);
    for (const std::string_view label : {"[Информация", "[Background", "[Контекст", "[Фон"}) if (s.starts_with(label)) return true;
    const std::u32string a = decode(s), b = decode(from.text);
    if (a.size() > b.size() * 2 + 25 && from.words.empty()) return true;
    for (std::size_t i = 1; i < a.size(); ++i) if ((russian(a[i]) && latin(a[i - 1])) || (latin(a[i]) && russian(a[i - 1]))) return true;
    return false;
}

RichText readAnswer(std::string_view s, const RichText &from) {
    s = trimmed(s);
    for (const std::string_view word : {"[Source Text]", "[Translation]", "[Источник текста]", "[Исходный текст]", "[Перевод]", "Перевод:", "Translation:"}) if (s.starts_with(word)) s = trimmed(s.substr(word.size()));
    if (!quoteAt(trimmed(from.text), kOpen, false)) if (const std::size_t a = quoteAt(s, kOpen, false), b = quoteAt(s, kClose, true); a && b && s.size() >= a + b) s = trimmed(s.substr(a, s.size() - a - b));
    const bool one = trimmed(from.text).find('\n') == std::string_view::npos;
    std::string text;
    for (std::size_t i = 0; i <= s.size();) {
        const std::size_t end = std::min(s.find('\n', i), s.size());
        if (const auto l = trimmed(s.substr(i, end - i)); !l.empty()) text += (text.empty() ? "" : one ? " " : "<br>") + std::string(l);
        i = end + 1;
    }
    if (from.words.empty()) {                      // тегов не просили: всё, что похоже на них, — буквы
        swapAll(text, "&", "&amp;");
        swapAll(text, "<", "&lt;");
        swapAll(text, "&lt;br>", "<br>");
    }
    RichText r = fromMarkup(text, from);
    continued(r, from.text);
    return r;
}

PlacedTranslation placeTranslated(const Project &view, const std::vector<Translated> &all) {
    PlacedTranslation r{view};
    for (const Translated &t : all) {
        if (blank(t.text.text)) continue;
        const auto was = view.get<Cue>(t.id);
        const auto track = was ? view.get<Track>(was->track) : nullptr;
        if (!was || (track && track->locked) || printOf(*was) != t.was) { ++r.skipped; continue; }
        Cue c = *was;
        if (blank(c.original)) { c.original = c.text; c.originalWords = c.words; }
        c.text = t.text.text;
        c.words = t.text.words.empty() ? Json() : toJson(t.text.words);
        r.project.put(std::move(c));
        ++r.done;
    }
    return r;
}

}  // namespace core
