#include "anim.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace core {

double easing(double k, Ease e, const Curve &c) {
    k = std::clamp(k, 0., 1.);
    switch (e) {
    case Ease::Linear: return k;
    case Ease::Smooth: return k * k * (3 - 2 * k);
    case Ease::In: return k * k * k;
    case Ease::Out: return 1 - (1 - k) * (1 - k) * (1 - k);
    case Ease::Hold: return k < 1 ? 0 : 1;
    case Ease::Custom: break;
    }
    if (k <= 0 || k >= 1) return k;
    const auto at = [](double t, double a, double b) { return 3 * (1 - t) * (1 - t) * t * a + 3 * (1 - t) * t * t * b + t * t * t; };
    const double x1 = std::clamp(c[0], 0., 1.), x2 = std::clamp(c[2], 0., 1.);
    double lo = 0, hi = 1;                                     // по x кривая только растёт
    for (int i = 0; i < 48; ++i) { const double m = (lo + hi) / 2; (at(m, x1, x2) < k ? lo : hi) = m; }
    return at((lo + hi) / 2, c[1], c[3]);
}

namespace {
auto after(const Row &r, std::int64_t at) { return std::upper_bound(r.keys.begin(), r.keys.end(), at, [](std::int64_t t, const AnimKey &k) { return t < k.at; }); }
}

Value valueAt(const Row &r, std::int64_t at) {
    if (r.keys.empty()) return {};
    const auto b = after(r, at);
    if (b == r.keys.begin()) return b->value;
    const auto a = b - 1;
    if (b == r.keys.end() || a->at == at || r.blend == Blend::Step || a->value.n.size() != b->value.n.size()) return a->value;
    const double k = easing(double(at - a->at) / double(b->at - a->at), a->ease, a->curve);
    Value v = a->value;
    for (std::size_t i = 0; i < v.n.size(); ++i) v.n[i] += (b->value.n[i] - v.n[i]) * k;
    return v;
}

int keyAt(const Row &r, std::int64_t at, std::int64_t half) {
    int best = -1;
    const auto b = after(r, at);
    for (auto i = b == r.keys.begin() ? b : b - 1; i != r.keys.end() && i <= b; ++i)
        if (const std::int64_t d = std::llabs(i->at - at); d <= half && (best < 0 || d < std::llabs(r.keys[std::size_t(best)].at - at))) best = int(i - r.keys.begin());
    return best;
}

int segmentAt(const Row &r, std::int64_t at, std::int64_t half) {
    const int n = int(r.keys.size());
    if (n < 2) return -1;
    if (const int k = keyAt(r, at, half); k >= 0) return std::min(k, n - 2);
    const int i = int(after(r, at) - r.keys.begin()) - 1;
    return i < 0 || i >= n - 1 ? -1 : i;
}

const Row *Keys::find(const std::string &name) const { const auto i = m_rows.find(name); return i == m_rows.end() ? nullptr : i->second.get(); }
void Keys::set(const std::string &name, Row r) { if (r.keys.empty()) m_rows.erase(name); else m_rows[name] = std::make_shared<const Row>(std::move(r)); }
std::vector<std::string> Keys::names() const { std::vector<std::string> r; for (const auto &x : m_rows) r.push_back(x.first); return r; }
std::vector<std::int64_t> Keys::frames() const {
    std::vector<std::int64_t> r;
    for (const auto &x : m_rows) for (const AnimKey &k : x.second->keys) r.push_back(k.at);
    std::sort(r.begin(), r.end());
    r.erase(std::unique(r.begin(), r.end()), r.end());
    return r;
}
void Keys::each(const std::function<void(Row &)> &f) { for (const std::string &n : names()) { Row r = *m_rows[n]; f(r); set(n, std::move(r)); } }
bool Keys::operator==(const Keys &o) const {
    return std::equal(m_rows.begin(), m_rows.end(), o.m_rows.begin(), o.m_rows.end(), [](const auto &a, const auto &b) { return a.first == b.first && (a.second == b.second || *a.second == *b.second); });
}

// {"size":{"blend":0,"keys":[[время, плавность, [числа] или "слово", [своя кривая]], …]}}
Json Keys::json() const {
    if (m_rows.empty()) return {};
    Json all{Json::Object()};
    for (const auto &x : m_rows) {
        Json::Array list;
        for (const AnimKey &k : x.second->keys) {
            Json::Array n, one{Json(k.at), Json(int(k.ease))};
            for (double v : k.value.n) n.push_back(Json(v));
            one.push_back(k.value.n.empty() ? Json(k.value.word) : Json(std::move(n)));
            if (k.ease == Ease::Custom || k.curve != AnimKey{}.curve) { Json::Array c; for (double v : k.curve) c.push_back(Json(v)); one.push_back(Json(std::move(c))); }
            list.push_back(Json(std::move(one)));
        }
        Json row{Json::Object()};
        row.set("blend", int(x.second->blend));
        row.set("keys", Json(std::move(list)));
        all.set(x.first, std::move(row));
    }
    return all;
}

Keys Keys::parse(const Json &j) {
    Keys r;
    if (!j.isObject()) return r;
    for (const auto &x : j.object()) {
        Row row;
        row.blend = Blend(std::clamp<std::int64_t>(x.second["blend"].toInt(), 0, 2));
        for (const Json &one : x.second["keys"].array()) {
            const auto &a = one.array();
            if (a.size() < 3) continue;
            AnimKey k;
            k.at = a[0].toInt();
            const std::int64_t e = a[1].toInt();
            k.ease = e >= 0 && e <= int(Ease::Custom) ? Ease(e) : Ease::Linear;
            if (a[2].isString()) k.value.word = a[2].toString();
            else for (const Json &v : a[2].array()) k.value.n.push_back(v.toDouble());
            if (k.value.n.empty() && !a[2].isString()) continue;
            if (a.size() > 3 && a[3].array().size() == 4) for (std::size_t i = 0; i < 4; ++i) k.curve[i] = a[3].array()[i].toDouble();
            row.keys.push_back(std::move(k));
        }
        std::stable_sort(row.keys.begin(), row.keys.end(), [](const AnimKey &a, const AnimKey &b) { return a.at < b.at; });
        row.keys.erase(std::unique(row.keys.begin(), row.keys.end(), [](const AnimKey &a, const AnimKey &b) { return a.at == b.at; }), row.keys.end());
        r.set(x.first, std::move(row));
    }
    return r;
}

namespace {
void clampAll(Value &v, const Limits &l) { for (double &x : v.n) x = std::clamp(x, l.min, l.max); }
void insert(Row &r, std::int64_t at, Value v) {
    const auto i = r.keys.begin() + (after(r, at) - r.keys.begin());
    AnimKey k;
    if (i != r.keys.begin()) { k.ease = (i - 1)->ease; k.curve = (i - 1)->curve; }   // разделённый отрезок сохраняет плавность
    k.at = at;
    k.value = std::move(v);
    r.keys.insert(i, std::move(k));
}
}  // namespace

void change(Keys &keys, const std::string &name, Blend b, Value &base, const Value &now, const Edit &e, const Limits &l) {
    Value v = now;
    clampAll(v, l);
    const Row *had = keys.find(name);
    Row r = had ? *had : Row{b, {}};
    if (r.keys.empty()) {
        if (e.inside && e.record) { insert(r, e.at, std::move(v)); keys.set(name, std::move(r)); }
        else base = std::move(v);
        return;
    }
    if (const int i = e.inside ? keyAt(r, e.at, e.half) : -1; i >= 0) r.keys[std::size_t(i)].value = std::move(v);
    else if (e.inside && e.record) insert(r, e.at, std::move(v));
    else {
        const Value was = valueAt(r, e.at);
        for (AnimKey &k : r.keys) {
            if (r.blend != Blend::Number || k.value.n.size() != v.n.size() || was.n.size() != v.n.size()) { k.value = v; continue; }
            for (std::size_t n = 0; n < v.n.size(); ++n) k.value.n[n] += now.n[n] - was.n[n];
            clampAll(k.value, l);
        }
    }
    keys.set(name, std::move(r));
}

bool putKey(Keys &keys, const std::string &name, Blend b, const Value &base, const Edit &e) {
    const Row *had = keys.find(name);
    Row r = had ? *had : Row{b, {}};
    if (!e.inside || keyAt(r, e.at, e.half) >= 0) return false;
    insert(r, e.at, r.keys.empty() ? base : valueAt(r, e.at));
    keys.set(name, std::move(r));
    return true;
}

bool dropKey(Keys &keys, const std::string &name, Value &base, const Edit &e) {
    const Row *had = keys.find(name);
    const int i = had ? keyAt(*had, e.at, e.half) : -1;
    if (i < 0) return false;
    Row r = *had;
    if (r.keys.size() == 1) base = r.keys[0].value;
    r.keys.erase(r.keys.begin() + i);
    keys.set(name, std::move(r));
    return true;
}

void moveKeys(Keys &keys, std::int64_t from, std::int64_t to, std::int64_t half) {
    for (const std::string &n : keys.names()) {
        Row r = *keys.find(n);
        const int i = keyAt(r, from, half);
        if (i < 0) continue;
        AnimKey k = r.keys[std::size_t(i)];
        r.keys.erase(r.keys.begin() + i);
        if (const int j = keyAt(r, to, half); j >= 0) r.keys.erase(r.keys.begin() + j);
        k.at = to;
        r.keys.insert(r.keys.begin() + (after(r, to) - r.keys.begin()), std::move(k));
        keys.set(n, std::move(r));
    }
}

void easeAll(Keys &keys, const std::string &name, Ease e, const Curve &c) {
    const Row *had = keys.find(name);
    if (!had) return;
    Row r = *had;
    for (AnimKey &k : r.keys) { k.ease = e; k.curve = c; }
    keys.set(name, std::move(r));
}

}  // namespace core
