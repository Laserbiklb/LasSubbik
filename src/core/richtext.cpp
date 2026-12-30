#include "richtext.h"
#include <algorithm>

namespace core {

void RichText::add(std::string_view s, const WordLook &look) {
    if (s.empty()) return;
    const std::size_t from = text.size();
    text += s;
    if (look.plain()) return;
    if (!words.empty() && words.back().to == from && words.back().look == look) words.back().to = text.size();
    else words.push_back({from, text.size(), look});
}

WordLook RichText::at(std::size_t byte) const {
    for (const WordSpan &w : words) if (byte >= w.from && byte < w.to) return w.look;
    return {};
}

Json toJson(const std::vector<WordSpan> &words) {
    Json::Array all;
    for (const WordSpan &w : words) {
        Json j(Json::Object{{"from", std::int64_t(w.from)}, {"to", std::int64_t(w.to)}});
        const WordLook &k = w.look;
        if (k.bold) j.set("b", true);
        if (k.italic) j.set("i", true);
        if (k.under) j.set("u", true);
        if (k.strike) j.set("s", true);
        if (!k.color.empty()) j.set("color", k.color);
        if (!k.back.empty()) j.set("back", k.back);
        if (!k.face.empty()) j.set("face", k.face);
        if (k.size) j.set("size", k.size);
        if (k.thin) j.set("nb", true);
        if (k.upright) j.set("ni", true);
        if (Json own; !k.style.empty() && Json::parse(k.style, own)) j.set("style", std::move(own));
        all.push_back(std::move(j));
    }
    return Json(std::move(all));
}

std::vector<WordSpan> wordsFrom(const Json &j, std::size_t length) {
    std::vector<WordSpan> r;
    for (const Json &x : j.array()) {
        const std::int64_t from = x["from"].toInt(-1), to = x["to"].toInt(-1);
        if (from < 0 || to <= from || std::size_t(to) > length || (!r.empty() && std::size_t(from) < r.back().to)) continue;
        WordSpan w{std::size_t(from), std::size_t(to), {x["b"].toBool(), x["i"].toBool(), x["u"].toBool(), x["s"].toBool(), x["color"].toString(), x["back"].toString(), x["face"].toString(), int(std::clamp<std::int64_t>(x["size"].toInt(), 0, 1000))}};
        w.look.thin = x["nb"].toBool();
        w.look.upright = x["ni"].toBool();
        if (x["style"].isObject()) w.look.style = x["style"].dump();
        if (!w.look.plain()) r.push_back(std::move(w));
    }
    return r;
}

std::u32string decode(std::string_view s) {
    std::u32string r;
    r.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char a = static_cast<unsigned char>(s[i]);
        const int n = a < 0x80 ? 1 : a >= 0xC2 && a < 0xE0 ? 2 : a >= 0xE0 && a < 0xF0 ? 3 : a >= 0xF0 && a < 0xF5 ? 4 : 0;
        char32_t c = n == 1 ? a : n == 2 ? a & 0x1F : n == 3 ? a & 0x0F : a & 0x07;
        bool good = n && i + std::size_t(n) <= s.size();
        for (int k = 1; good && k < n; ++k) { const unsigned char b = static_cast<unsigned char>(s[i + std::size_t(k)]); good = (b & 0xC0) == 0x80; c = (c << 6) | (b & 0x3F); }
        good = good && !(n == 3 && (c < 0x800 || (c >= 0xD800 && c < 0xE000))) && !(n == 4 && (c < 0x10000 || c > 0x10FFFF));
        r.push_back(good ? c : U'\uFFFD');
        i += good ? std::size_t(n) : 1;
    }
    return r;
}

void append(std::string &s, char32_t c) {
    if (c < 0x80) s += char(c);
    else if (c < 0x800) { s += char(0xC0 | (c >> 6)); s += char(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { s += char(0xE0 | (c >> 12)); s += char(0x80 | ((c >> 6) & 0x3F)); s += char(0x80 | (c & 0x3F)); }
    else { s += char(0xF0 | (c >> 18)); s += char(0x80 | ((c >> 12) & 0x3F)); s += char(0x80 | ((c >> 6) & 0x3F)); s += char(0x80 | (c & 0x3F)); }
}

bool isSpace(char32_t c) { return (c >= 9 && c <= 13) || c == 0x20 || c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000; }

}  // namespace core
