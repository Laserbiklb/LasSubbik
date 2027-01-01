#include "json.h"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>

namespace core {
namespace {
const std::string kNoString;
const Json::Array kNoArray;
const Json::Object kNoObject;
const Json kNull;

void quote(std::string &out, const std::string &s) {
    out += '"';
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c < 0x20) {
            static constexpr char hex[] = "0123456789abcdef";
            out += "\\u00";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else out += ch;
    }
    out += '"';
}

struct Parser {
    const char *p, *end;
    int depth = 0;

    void space() { while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p; }
    bool word(std::string_view w) {
        if (std::size_t(end - p) < w.size() || std::string_view(p, w.size()) != w) return false;
        p += w.size();
        return true;
    }
    bool hex4(unsigned &v) {
        if (end - p < 4) return false;
        const auto r = std::from_chars(p, p + 4, v, 16);
        if (r.ptr != p + 4) return false;
        p += 4;
        return true;
    }
    static void utf8(std::string &s, unsigned c) {
        if (c < 0x80) s += char(c);
        else if (c < 0x800) { s += char(0xC0 | c >> 6); s += char(0x80 | (c & 63)); }
        else if (c < 0x10000) { s += char(0xE0 | c >> 12); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); }
        else { s += char(0xF0 | c >> 18); s += char(0x80 | (c >> 12 & 63)); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); }
    }
    bool string(std::string &s) {
        if (p >= end || *p != '"') return false;
        ++p;
        for (;;) {
            const char *from = p;
            while (p < end && *p != '"' && *p != '\\') ++p;
            s.append(from, p);
            if (p >= end) return false;
            if (*p++ == '"') return true;
            if (p >= end) return false;
            switch (*p++) {
            case '"': s += '"'; break;
            case '\\': s += '\\'; break;
            case '/': s += '/'; break;
            case 'n': s += '\n'; break;
            case 'r': s += '\r'; break;
            case 't': s += '\t'; break;
            case 'b': s += '\b'; break;
            case 'f': s += '\f'; break;
            case 'u': {
                unsigned c, d;
                if (!hex4(c)) return false;
                if (c >= 0xD800 && c < 0xDC00) {
                    if (!word("\\u") || !hex4(d) || d < 0xDC00 || d > 0xDFFF) return false;
                    c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00);
                }
                utf8(s, c);
                break;
            }
            default: return false;
            }
        }
    }
    bool value(Json &out) {
        space();
        if (p >= end || depth > 100) return false;
        switch (*p) {
        case 'n': out = Json(); return word("null");
        case 't': out = Json(true); return word("true");
        case 'f': out = Json(false); return word("false");
        case '"': { std::string s; if (!string(s)) return false; out = Json(std::move(s)); return true; }
        case '[': {
            ++p; ++depth;
            Json::Array a;
            space();
            if (p < end && *p == ']') ++p;
            else for (;;) {
                Json v;
                if (!value(v)) return false;
                a.push_back(std::move(v));
                space();
                if (p >= end) return false;
                const char c = *p++;
                if (c == ']') break;
                if (c != ',') return false;
            }
            --depth;
            out = Json(std::move(a));
            return true;
        }
        case '{': {
            ++p; ++depth;
            Json::Object o;
            space();
            if (p < end && *p == '}') ++p;
            else for (;;) {
                std::string k;
                Json v;
                space();
                if (!string(k)) return false;
                space();
                if (p >= end || *p++ != ':' || !value(v)) return false;
                o.emplace_back(std::move(k), std::move(v));
                space();
                if (p >= end) return false;
                const char c = *p++;
                if (c == '}') break;
                if (c != ',') return false;
            }
            --depth;
            out = Json(std::move(o));
            return true;
        }
        default: {
            const char *q = p;
            bool real = false;
            while (q < end && (std::string_view("+-.eE0123456789").find(*q) != std::string_view::npos)) { real |= *q == '.' || *q == 'e' || *q == 'E'; ++q; }
            if (q == p) return false;
            if (!real) {
                std::int64_t i;
                const auto r = std::from_chars(p, q, i);
                if (r.ec == std::errc() && r.ptr == q) { p = q; out = Json(i); return true; }
            }
            double d;
            const auto r = std::from_chars(p, q, d);
            if (r.ec != std::errc() || r.ptr != q) return false;
            p = q;
            out = Json(d);
            return true;
        }
        }
    }
};
}  // namespace

bool Json::toBool(bool def) const { const bool *b = std::get_if<bool>(&m_v); return b ? *b : def; }
std::int64_t Json::toInt(std::int64_t def) const {
    if (const auto *i = std::get_if<std::int64_t>(&m_v)) return *i;
    if (const auto *d = std::get_if<double>(&m_v)) return std::abs(*d) < 9e18 ? std::int64_t(*d) : def;
    return def;
}
double Json::toDouble(double def) const {
    if (const auto *d = std::get_if<double>(&m_v)) return *d;
    if (const auto *i = std::get_if<std::int64_t>(&m_v)) return double(*i);
    return def;
}
const std::string &Json::toString() const { const auto *s = std::get_if<std::string>(&m_v); return s ? *s : kNoString; }
const Json::Array &Json::array() const { const auto *a = std::get_if<Array>(&m_v); return a ? *a : kNoArray; }
const Json::Object &Json::object() const { const auto *o = std::get_if<Object>(&m_v); return o ? *o : kNoObject; }

const Json &Json::operator[](std::string_view key) const {
    for (const auto &[k, v] : object()) if (k == key) return v;
    return kNull;
}

void Json::set(std::string key, Json v) {
    if (!isObject()) m_v = Object();
    Object &all = std::get<Object>(m_v);
    for (auto &[k, old] : all) if (k == key) { old = std::move(v); return; }       // такое имя уже есть — новое значение вместо прежнего
    all.emplace_back(std::move(key), std::move(v));
}

bool Json::identical(const Json &o) const {
    if (m_v.index() != o.m_v.index()) return false;
    if (const auto *a = std::get_if<Array>(&m_v)) { const auto &b = std::get<Array>(o.m_v); return std::equal(a->begin(), a->end(), b.begin(), b.end(), [](const Json &x, const Json &y) { return x.identical(y); }); }
    if (const auto *a = std::get_if<Object>(&m_v)) { const auto &b = std::get<Object>(o.m_v); return std::equal(a->begin(), a->end(), b.begin(), b.end(), [](const auto &x, const auto &y) { return x.first == y.first && x.second.identical(y.second); }); }
    if (const auto *a = std::get_if<double>(&m_v)) return std::bit_cast<std::uint64_t>(*a) == std::bit_cast<std::uint64_t>(std::get<double>(o.m_v));
    if (const auto *a = std::get_if<std::string>(&m_v)) return *a == std::get<std::string>(o.m_v);
    if (const auto *a = std::get_if<bool>(&m_v)) return *a == std::get<bool>(o.m_v);
    if (const auto *a = std::get_if<std::int64_t>(&m_v)) return *a == std::get<std::int64_t>(o.m_v);
    return true;
}
std::string Json::dump() const { std::string s; dump(s); return s; }

void Json::dump(std::string &out) const {
    char buf[40];
    switch (m_v.index()) {
    case 0: out += "null"; break;
    case 1: out += std::get<bool>(m_v) ? "true" : "false"; break;
    case 2: out.append(buf, std::to_chars(buf, buf + sizeof buf, std::get<std::int64_t>(m_v)).ptr); break;
    case 3: {
        const double d = std::get<double>(m_v);
        if (!std::isfinite(d)) { out += '0'; break; }
        const std::string_view s(buf, std::size_t(std::to_chars(buf, buf + sizeof buf, d).ptr - buf));
        out += s;
        if (s.find_first_of(".e") == s.npos) out += ".0";  // остаётся дробным и после чтения
        break;
    }
    case 4: quote(out, std::get<std::string>(m_v)); break;
    case 5: {
        out += '[';
        bool first = true;
        for (const Json &v : std::get<Array>(m_v)) { if (!first) out += ','; first = false; v.dump(out); }
        out += ']';
        break;
    }
    default: {
        out += '{';
        bool first = true;
        for (const auto &[k, v] : std::get<Object>(m_v)) { if (!first) out += ','; first = false; quote(out, k); out += ':'; v.dump(out); }
        out += '}';
    }
    }
}

bool Json::parse(std::string_view text, Json &out) {
    Parser p{text.data(), text.data() + text.size()};
    if (!p.value(out)) return false;
    p.space();
    return p.p == p.end;
}

}  // namespace core
