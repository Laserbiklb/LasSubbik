#include "project.h"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <limits>
#include <random>

namespace core {

std::string Id::text() const {
    static constexpr char hex[] = "0123456789abcdef";
    std::string s(32, '0');
    for (int i = 0; i < 16; ++i) { s[std::size_t(15 - i)] = hex[a >> (i * 4) & 15]; s[std::size_t(31 - i)] = hex[b >> (i * 4) & 15]; }
    return s;
}

Id Id::parse(std::string_view s) {
    Id r;
    if (s.size() != 32) return {};
    const char *p = s.data();
    if (std::from_chars(p, p + 16, r.a, 16).ptr != p + 16 || std::from_chars(p + 16, p + 32, r.b, 16).ptr != p + 32) return {};
    return r;
}

Id Id::make() {
    thread_local std::mt19937_64 g = [] {
        std::random_device d;
        std::seed_seq s{d(), d(), d(), d(), d(), d(), d(), d()};
        return std::mt19937_64(s);
    }();
    // Вид UUID версии 4
    return {(g() & ~0xF000ull) | 0x4000ull, (g() & ~(3ull << 62)) | (2ull << 62)};
}

Json levelsJson(const Levels &v) {
    Json::Array a;
    for (const LevelPoint &p : v) {
        Json::Array x{p.at, std::isfinite(p.db) ? Json(p.db) : Json()};
        if (p.ease != Ease::Linear) x.push_back(int(p.ease));
        a.push_back(std::move(x));
    }
    return a;
}
Levels parseLevels(const Json &j) {
    Levels r;
    for (const Json &x : j.array()) {
        const auto &a = x.array();
        if (a.size() < 2) continue;
        LevelPoint p{a[0].toInt(), a[1].isNull() ? -std::numeric_limits<double>::infinity() : a[1].toDouble()};
        if (a.size() > 2) p.ease = Ease(std::clamp<std::int64_t>(a[2].toInt(), 0, int(Ease::Hold)));
        r.push_back(p);
    }
    std::stable_sort(r.begin(), r.end(), [](const LevelPoint &a, const LevelPoint &b) { return a.at < b.at; });
    r.erase(std::unique(r.begin(), r.end(), [](const LevelPoint &a, const LevelPoint &b) { return a.at == b.at; }), r.end());
    return r;
}

void Fields::operator()(const char *n, std::string &v) { if (m_out) m_out->set(n, v); else if (const Json &j = (*m_in)[n]; j.isString()) v = j.toString(); }
void Fields::operator()(const char *n, std::int64_t &v) { if (m_out) m_out->set(n, v); else v = (*m_in)[n].toInt(v); }
void Fields::operator()(const char *n, int &v) { if (m_out) m_out->set(n, v); else v = int(std::clamp<std::int64_t>((*m_in)[n].toInt(v), INT32_MIN, INT32_MAX)); }
void Fields::operator()(const char *n, double &v) { if (m_out) m_out->set(n, v); else v = (*m_in)[n].toDouble(v); }
void Fields::operator()(const char *n, bool &v) { if (m_out) m_out->set(n, v); else v = (*m_in)[n].toBool(v); }
void Fields::operator()(const char *n, Id &v) { if (m_out) { if (v) m_out->set(n, v.text()); } else v = Id::parse((*m_in)[n].toString()); }
void Fields::operator()(const char *n, Json &v) { if (m_out) { if (!v.isNull()) m_out->set(n, v); } else v = (*m_in)[n]; }
void Fields::operator()(const char *n, Keys &v) { if (m_out) { if (!v.empty()) m_out->set(n, v.json()); } else v = Keys::parse((*m_in)[n]); }
void Fields::operator()(const char *n, std::vector<Effect> &v) { if (m_out) { if (!v.empty()) m_out->set(n, effectsJson(v)); } else v = parseEffects((*m_in)[n]); }

void Fields::operator()(const char *n, Levels &v) { if (m_out) { if (!v.empty()) m_out->set(n, levelsJson(v)); } else v = parseLevels((*m_in)[n]); }
void Fields::operator()(const char *n, SoundChain &v) { if (m_out) { if (!v.empty()) m_out->set(n, chainJson(v)); } else v = parseChain((*m_in)[n]); }
void Fields::operator()(const char *n, Edits &v) { if (m_out) { if (!v.empty()) m_out->set(n, editsJson(v)); } else v = parseEdits((*m_in)[n]); }
void Fields::operator()(const char *n, PlaceUse &v) {
    if (m_out) {
        if (v == PlaceUse()) return;
        Json j{Json::Object{{"kind", placeName(v.kind)}, {"strength", v.strength}, {"noise", v.noise}, {"away", v.away}}};
        if (v.scene) {
            const SceneSound &s = *v.scene;
            Json::Array tone;
            for (const double x : s.tone) tone.push_back(x);
            j.set("scene", Json::Object{{"room", s.room}, {"wet", s.wet}, {"bright", s.bright}, {"tone", std::move(tone)}, {"gain", s.gain}, {"name", s.name}, {"from", s.from}, {"to", s.to}});
        }
        m_out->set(n, std::move(j));
        return;
    }
    const Json &j = (*m_in)[n];
    const std::string kind = j["kind"].toString();
    v = {};
    for (int i = 0; i < kPlaceKinds; ++i) if (kind == placeName(Place(i))) v.kind = Place(i);     // незнакомое место — «Как есть»
    v.strength = int(std::clamp<std::int64_t>(j["strength"].toInt(v.strength), 0, 100));
    v.noise = int(std::clamp<std::int64_t>(j["noise"].toInt(v.noise), 0, 100));
    v.away = int(std::clamp<std::int64_t>(j["away"].toInt(v.away), 0, 100));
    if (const Json &z = j["scene"]; v.kind == Place::Scene && z.isObject()) {
        const auto number = [&](const Json &x, double low, double high, double usual) { const double d = x.toDouble(usual); return std::isfinite(d) ? std::clamp(d, low, high) : usual; };
        SceneSound s;
        s.room = number(z["room"], 0, 5, 0);
        s.wet = number(z["wet"], 0, .8, 0);
        s.bright = number(z["bright"], 1000, 12000, 6000);
        s.gain = number(z["gain"], -24, 12, 0);
        const auto &tone = z["tone"].array();
        for (std::size_t i = 0; i < s.tone.size() && i < tone.size(); ++i) s.tone[i] = number(tone[i], -18, 6, 0);
        s.name = z["name"].toString();
        s.from = z["from"].toInt();
        s.to = z["to"].toInt();
        v.scene = std::make_shared<const SceneSound>(std::move(s));
    }
    tidy(v);
}
void Fields::operator()(const char *n, BetterPtr &v) { if (m_out) { if (v) m_out->set(n, betterJson(*v)); } else v = parseBetter((*m_in)[n]); }
void Fields::operator()(const char *n, VoiceUse &v) {
    if (m_out) {
        if (v == VoiceUse()) return;
        Json j{Json::Object{{"kind", voiceName(v.kind)}, {"strength", v.strength}}};
        if (!v.on) j.set("on", false);
        if (v.changed) for (const auto &[k, x] : {std::pair<const char *, Json>{"pitch", v.tune.pitch}, {"keep", v.tune.keep}, {"sway", v.tune.sway}, {"with", v.tune.with}, {"flat", v.tune.flat}, {"lag", v.tune.lag}}) j.set(k, x);
        m_out->set(n, std::move(j));
        return;
    }
    const Json &j = (*m_in)[n];
    const std::string kind = j["kind"].toString();
    const auto number = [&](const char *k) { return int(std::clamp<std::int64_t>(j[k].toInt(0), -1000, 1000)); };
    v = {};
    for (int i = 0; i < kWhose; ++i) if (kind == voiceName(Whose(i))) v.kind = Whose(i);
    v.strength = int(std::clamp<std::int64_t>(j["strength"].toInt(v.strength), 0, 100));
    v.on = j["on"].toBool(true);
    if (v.changed = !j["pitch"].isNull(); v.changed) v.tune = {j["pitch"].toDouble(), j["keep"].toBool(true), number("sway"), number("with"), number("flat"), number("lag")};
    tidy(v);
}

namespace {
Json strokesJson(const Strokes &v) {
    Json::Array all;
    for (const Stroke &s : v) {
        Json j{Json::Object()};
        j.set("color", s.color);
        j.set("width", s.width);
        if (s.fill) j.set("fill", true);
        if (s.sharp) j.set("sharp", true);
        if (s.mark) j.set("mark", s.mark);
        Json::Array dots;                      // подряд: x, y, нажим
        dots.reserve(s.dots.size() * 3);
        for (const Dot &d : s.dots) { dots.push_back(d.x); dots.push_back(d.y); dots.push_back(d.press); }
        j.set("dots", std::move(dots));
        all.push_back(std::move(j));
    }
    return all;
}
Strokes parseStrokes(const Json &j) {
    Strokes r;
    for (const Json &x : j.array()) {
        Stroke s;
        if (const std::string &c = x["color"].toString(); (c.size() == 7 || c.size() == 9) && c[0] == '#' && c.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos) s.color = c;
        s.width = std::clamp(x["width"].toDouble(s.width), .5, 100000.);
        s.fill = x["fill"].toBool();
        s.sharp = x["sharp"].toBool();
        s.mark = int(std::clamp<std::int64_t>(x["mark"].toInt(), 0, INT32_MAX));
        const auto &d = x["dots"].array();
        // Испорченное число не должно ронять просмотр
        const auto at = [&](std::size_t i, double low, double high, double def) { const double v = d[i].toDouble(def); return std::isfinite(v) ? std::clamp(v, low, high) : def; };
        for (std::size_t i = 0; i + 2 < d.size(); i += 3) s.dots.push_back({at(i, -1000, 1000, 0), at(i + 1, -1000, 1000, 0), at(i + 2, 0, 1, 1)});
        if (!s.dots.empty()) r.push_back(std::move(s));
    }
    return r;
}
}  // namespace
void Fields::operator()(const char *n, std::shared_ptr<const Strokes> &v) { if (m_out) m_out->set(n, strokesJson(*v)); else v = std::make_shared<const Strokes>(parseStrokes((*m_in)[n])); }

namespace { constexpr const char *kNames[kKinds] = {"settings", "media", "track", "clip", "cue", "mask", "marker", "person", "drawing"}; }
const char *kindName(Kind k) { return kNames[int(k)]; }
bool kindFromName(std::string_view s, Kind &k) {
    for (int i = 0; i < kKinds; ++i) if (s == kNames[i]) { k = Kind(i); return true; }
    return false;
}

Json Object::json() const {
    Json j{Json::Object()};
    Fields f(j);
    f("id", const_cast<Id &>(id));
    const_cast<Object *>(this)->fields(f);  // при записи поля только читаются
    return j;
}

ObjectPtr readObject(Kind k, const Json &j) {
    std::shared_ptr<Object> o;
    switch (k) {
    case Kind::Settings: o = std::make_shared<ProjectSettings>(); break;
    case Kind::Media: o = std::make_shared<Media>(); break;
    case Kind::Track: o = std::make_shared<Track>(); break;
    case Kind::Clip: o = std::make_shared<Clip>(); break;
    case Kind::Cue: o = std::make_shared<Cue>(); break;
    case Kind::Mask: o = std::make_shared<Mask>(); break;
    case Kind::Marker: o = std::make_shared<Marker>(); break;
    case Kind::Person: o = std::make_shared<Person>(); break;
    case Kind::Drawing: o = std::make_shared<Drawing>(); break;
    }
    Fields f(j);
    f("id", o->id);
    if (!o->id) return nullptr;
    o->fields(f);
    return o;
}

void ProjectSettings::fields(Fields &f) { f("width", width); f("height", height); f("fpsNum", fpsNum); f("fpsDen", fpsDen); f("sized", sized); f("rated", rated); f("volume", volume); f("sounds", sounds); f("subs", subs); f("mark", mark); f("cover", cover); f("rangeIn", rangeIn); f("rangeOut", rangeOut); }
void Media::fields(Fields &f) { f("type", type); f("path", path); f("relative", relative); f("print", print); f("size", size); f("duration", duration); f("name", name); f("source", source); if (source) f("taken", taken); }
void Track::fields(Fields &f) {
    f("type", type); f("name", name); f("given", given); f("order", order); f("volume", volume); f("height", height);
    f("visible", visible); f("locked", locked); f("muted", muted); f("main", main); f("solo", solo); f("balance", balance); f("sounds", sounds); f("place", place); f("voice", voice);
    f("inside", inside); f("origin", origin);
    f("duckUnder", duck.under); f("duckBy", duck.by); f("duckFall", duck.fall); f("duckRise", duck.rise); f("duckSense", duck.sense); f("duckPause", duck.pause);
    duck.by = std::clamp(duck.by, -40., 0.);
    duck.fall = std::clamp(duck.fall, 0, 2000);
    duck.rise = std::clamp(duck.rise, 0, 3000);
    duck.sense = std::clamp(duck.sense, 10, 90);
    duck.pause = std::clamp(duck.pause, 0, 3000);
}
void Clip::fields(Fields &f) {
    f("inside", inside);
    f("track", track); f("media", media); f("link", link); f("group", group); f("start", start); f("length", length); f("in", in);
    f("speedNum", speedNum); f("speedDen", speedDen); f("reversed", reversed); f("volume", volume); f("size", size);
    f("out", out); f("keepPitch", keepPitch); f("turn", turn); f("x", x); f("y", y); f("opacity", opacity);
    f("left", left); f("right", right); f("top", top); f("bottom", bottom); f("keys", keys);
    f("effects", effects); f("joinTo", joinTo); f("look", look); f("bind", bind);
    int rise = int(fadeInShape), fall = int(fadeOutShape), which = int(channels), what = int(content);
    f("sounds", sounds); f("edits", edits); f("levels", levels); f("fadeIn", fadeIn); f("fadeOut", fadeOut); f("fadeInShape", rise); f("fadeOutShape", fall);
    f("channels", which); f("stream", stream); f("off", off); f("fit", fit); f("fitted", fitted); f("content", what);
    f("place", place); f("voice", voice); f("placeJoint", placeJoint); f("better", better);
    placeJoint = std::clamp<std::int64_t>(placeJoint, 0, kLongestJoint);
    fadeInShape = Fade(std::clamp(rise, 0, int(Fade::Tape)));
    fadeOutShape = Fade(std::clamp(fall, 0, int(Fade::Tape)));
    channels = Channels(std::clamp(which, 0, int(Channels::Mono)));
    content = SoundKind(std::clamp(what, 0, int(SoundKind::Mix)));
    if (joinTo) { f("joinType", joinType); f("joinLength", joinLength); f("joinSide", joinSide); joinType = std::clamp(joinType, 0, 15); joinSide = std::clamp(joinSide, 0, 3); }
    if (speedNum <= 0 || speedDen <= 0) speedNum = speedDen = 1;   // испорченная запись не должна ронять просмотр
}
void Cue::fields(Fields &f) { f("inside", inside); f("track", track); f("group", group); f("start", start); f("end", end); f("text", text); f("original", original); f("originalWords", originalWords); f("speaker", speaker); f("byHand", byHand); f("words", words); f("style", style); f("keys", keys); f("bind", bind); }
void Mask::fields(Fields &f) { f("inside", inside); f("track", track); f("group", group); f("start", start); f("end", end); f("shape", shape); f("fill", fill); f("keys", keys); f("bind", bind); }
void Drawing::fields(Fields &f) { f("inside", inside); f("track", track); f("group", group); f("start", start); f("end", end); f("name", name); f("strokes", strokes); f("bind", bind); }
void Person::fields(Fields &f) { f("name", name); f("color", color); f("style", style); f("voice", voice); color = std::clamp(color, 0, 0xffffff); }
void Marker::fields(Fields &f) { f("inside", inside); f("time", time); f("name", name); f("color", color); }

// ---------------------------------------------------------------- Table

namespace {
std::size_t bucketOf(const Id &id) { return std::size_t(id.a >> 56); }
template <class B> auto lower(B &b, const Id &id) { return std::lower_bound(b.begin(), b.end(), id, [](const ObjectPtr &o, const Id &i) { return o->id < i; }); }
}  // namespace

// Копия нужна, только если таблицу держит ещё кто-то. Своё правим на месте: пересчёт тысяч объектов — миллисекунды
template <class T> std::shared_ptr<T> Table::own(std::shared_ptr<const T> &p) {
    if (!p) return std::make_shared<T>();
    if (p.use_count() != 1) return std::make_shared<T>(*p);
    std::atomic_thread_fence(std::memory_order_acquire);   // прежний держатель мог только что дочитать
    return std::const_pointer_cast<T>(std::exchange(p, nullptr));
}

ObjectPtr Table::find(const Id &id) const {
    if (!m_root) return nullptr;
    const auto &b = (*m_root)[bucketOf(id)];
    if (!b) return nullptr;
    const auto it = lower(*b, id);
    return it != b->end() && (*it)->id == id ? *it : nullptr;
}

void Table::put(ObjectPtr o) {
    auto root = own(m_root);
    auto &slot = (*root)[bucketOf(o->id)];
    auto b = own(slot);
    const auto it = lower(*b, o->id);
    if (it != b->end() && (*it)->id == o->id) *it = std::move(o);
    else { b->insert(it, std::move(o)); ++m_size; }
    slot = std::move(b);
    m_root = std::move(root);
}

bool Table::erase(const Id &id) {
    if (!find(id)) return false;
    auto root = own(m_root);
    auto &slot = (*root)[bucketOf(id)];
    auto b = own(slot);
    b->erase(lower(*b, id));
    if (b->empty()) slot = nullptr;
    else slot = std::move(b);
    m_root = std::move(root);
    --m_size;
    return true;
}

void Table::each(const std::function<void(const ObjectPtr &)> &f) const {
    if (!m_root) return;
    for (const auto &b : *m_root) if (b) for (const ObjectPtr &o : *b) f(o);
}

void Table::diff(const Table &from, const Table &to, const std::function<void(const ObjectPtr &, const ObjectPtr &)> &f) {
    if (from.m_root == to.m_root) return;
    static const Bucket none;
    for (std::size_t i = 0; i < 256; ++i) {
        const Bucket *a = from.m_root && (*from.m_root)[i] ? (*from.m_root)[i].get() : &none;
        const Bucket *b = to.m_root && (*to.m_root)[i] ? (*to.m_root)[i].get() : &none;
        if (a == b) continue;
        auto x = a->begin(), y = b->begin();
        while (x != a->end() || y != b->end()) {
            if (y == b->end() || (x != a->end() && (*x)->id < (*y)->id)) f(*x++, nullptr);
            else if (x == a->end() || (*y)->id < (*x)->id) f(nullptr, *y++);
            else { if (*x != *y) f(*x, *y); ++x; ++y; }
        }
    }
}

// ---------------------------------------------------------------- Project

Project::Project() { put(ProjectSettings()); }

bool Project::hasContent() const {
    for (int i = 0; i < kKinds; ++i) if (Kind(i) != Kind::Settings && m_tables[std::size_t(i)].size()) return true;
    return false;
}

namespace {
// Точно разные — видно сразу, без перевода в текст: так меняется почти всё, что двигают и режут
bool plainlyDiffers(Kind k, const Object &a, const Object &b) {
    if (k == Kind::Clip) { const auto &x = static_cast<const Clip &>(a), &y = static_cast<const Clip &>(b); return x.start != y.start || x.length != y.length || x.in != y.in || !(x.track == y.track) || !(x.media == y.media) ||
                                   x.volume != y.volume || x.size != y.size || x.x != y.x || x.y != y.y || x.turn != y.turn || x.opacity != y.opacity || x.off != y.off || x.fadeIn != y.fadeIn || x.fadeOut != y.fadeOut; }
    if (k == Kind::Cue) { const auto &x = static_cast<const Cue &>(a), &y = static_cast<const Cue &>(b); return x.start != y.start || x.end != y.end || !(x.track == y.track) || x.text != y.text; }
    if (k == Kind::Mask) { const auto &x = static_cast<const Mask &>(a), &y = static_cast<const Mask &>(b); return x.start != y.start || x.end != y.end || !(x.track == y.track); }
    if (k == Kind::Drawing) {
        const auto &x = static_cast<const Drawing &>(a), &y = static_cast<const Drawing &>(b);
        return x.start != y.start || x.end != y.end || !(x.track == y.track) || (x.strokes != y.strokes && *x.strokes != *y.strokes);
    }
    return false;
}
// Записали то же самое — это не правка
bool alike(Kind k, const ObjectPtr &a, const ObjectPtr &b) { return a && b && !plainlyDiffers(k, *a, *b) && a->json().dump() == b->json().dump(); }
}  // namespace

std::vector<Change> diff(const Project &from, const Project &to, bool pieces) {
    std::vector<Change> r;
    for (int i = 0; i < kKinds; ++i)
        Table::diff(from.table(Kind(i)), to.table(Kind(i)), [&](const ObjectPtr &a, const ObjectPtr &b) {
            const bool piece = Kind(i) == Kind::Clip || Kind(i) == Kind::Cue || Kind(i) == Kind::Mask || Kind(i) == Kind::Drawing;
            if ((piece && !pieces) || !alike(Kind(i), a, b)) r.push_back({Kind(i), a, b});
        });
    return r;
}

void apply(Project &p, const std::vector<Change> &c, bool back) {
    for (const Change &x : c) {
        const ObjectPtr &to = back ? x.before : x.after;
        if (to) p.putObject(to);
        else p.eraseObject(x.kind, (back ? x.after : x.before)->id);
    }
}

Project withFps(Project p, std::int64_t num, std::int64_t den) {
    ProjectSettings s = *p.settings();
    s.fpsNum = num;
    s.fpsDen = den;
    p.put(s);
    // Номер ближайшего кадра и его точное время: ошибка не накапливается
    auto snap = [&](std::int64_t t) {
        const double frame = std::round(double(t) * double(num) / (double(kFlicks) * double(den)));
        return std::int64_t(std::llround(frame * double(den) * double(kFlicks) / double(num)));
    };
    for (std::int64_t *t : {&s.rangeIn, &s.rangeOut}) if (*t >= 0) *t = snap(*t);
    p.put(s);
    const std::int64_t one = snap(kFlicks * den / num);
    auto span = [&](std::int64_t &from, std::int64_t &to) { from = snap(from); to = std::max(snap(to), from + one); };
    // Два ключа попали на один кадр — второй уходит на следующий свободный
    auto keys = [&](Keys &k, std::int64_t was, std::int64_t now) {
        k.each([&](Row &r) {
            std::int64_t last = INT64_MIN;
            for (AnimKey &x : r.keys) {
                const std::int64_t t = std::max(snap(was + x.at), last == INT64_MIN ? last : snap(last + one));
                x.at = t - now;
                last = t;
            }
        });
    };
    const Project was = p;
    was.each<Clip>([&](const Clip &c) {
        const auto m = was.get<Media>(c.media);
        if (m && m->type == 1 && !c.link) return;  // одиночный звук остаётся на своём отсчёте
        Clip n = c;
        std::int64_t end = c.start + c.length;
        span(n.start, end);
        n.length = end - n.start;
        keys(n.keys, c.start, n.start);
        p.put(n);
    });
    was.each<Cue>([&](const Cue &c) { Cue n = c; span(n.start, n.end); keys(n.keys, c.start, n.start); p.put(n); });
    was.each<Mask>([&](const Mask &c) { Mask n = c; span(n.start, n.end); keys(n.keys, c.start, n.start); p.put(n); });
    was.each<Drawing>([&](const Drawing &c) { Drawing n = c; span(n.start, n.end); p.put(n); });
    was.each<Marker>([&](const Marker &c) { Marker n = c; n.time = snap(c.time); p.put(n); });
    return p;
}

bool same(const Project &a, const Project &b) {
    bool r = true;                                 // нашлось отличие — остальное не сверяется
    for (int i = 0; i < kKinds && r; ++i) Table::diff(a.table(Kind(i)), b.table(Kind(i)), [&](const ObjectPtr &x, const ObjectPtr &y) { r = r && alike(Kind(i), x, y); });
    return r;
}

}  // namespace core
