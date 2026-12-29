#include "decor.h"
#include "sequence.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace core {

bool WaterMark::seen() const { return on && !hidden && text.find_first_not_of(" \t\r\n") != std::string::npos; }

CueStyle markStyle() {
    CueStyle s;
    s.size = 34;
    s.bold = false;
    s.outline.width = 2;
    s.shadow = false;
    s.opacity = 55;
    s.offset = 30;
    return s;
}

WaterMark markOf(const Project &p) {
    WaterMark m;
    const Json &j = p.settings()->mark;
    m.style = markStyle();
    if (!j.isObject()) return m;
    m.on = j["on"].toBool();
    m.text = j["text"].toString();
    if (j["style"].isObject()) m.style = styleFrom(j["style"]);
    m.bind = j["bind"];
    m.corners = j["corners"].toBool();
    m.seconds = int(std::clamp<std::int64_t>(j["seconds"].toInt(10), 1, 3600));
    if (const auto lane = p.get<Track>(kMarkTrack)) m.hidden = !lane->visible;
    return m;
}

void setMark(Project &p, const WaterMark &m) {
    if (p.at || markOf(p) == m) return;                    // внутри составного знака нет
    const auto lane = p.get<Track>(kMarkTrack);
    const Json before = p.settings()->mark;
    Json j{Json::Object()};
    j.set("on", m.on);
    j.set("text", m.text);
    j.set("style", toJson(m.style));
    j.set("corners", m.corners);
    j.set("seconds", m.seconds);
    if (!m.bind.isNull()) j.set("bind", m.bind);
    // Выключили — место помнится до следующего раза
    const bool known = lane || (before.isObject() && !before["place"].isNull());
    const double place = lane ? lane->order : known ? before["place"].toDouble() : 0;
    if (!m.on && known) j.set("place", place);
    ProjectSettings s = *p.settings();
    s.mark = std::move(j);
    p.put(std::move(s));
    if (!m.on) { if (lane) p.erase<Track>(kMarkTrack); return; }
    if (lane) return;
    const Id fresh = addTrack(p, TrackType::Mark, {});     // сначала — под субтитрами, над остальным
    Track n = *p.get<Track>(fresh);
    p.erase<Track>(fresh);
    n.id = kMarkTrack;
    n.name = "Вотермарка";
    n.height = kMarkHeight;
    if (known) n.order = place;
    p.put(std::move(n));
}

double markLane(const Project &p) { const auto t = p.get<Track>(kMarkTrack); return t ? t->order : kOnTop; }

void turnMark(Project &p, bool on) {
    WaterMark m = markOf(p);
    if (on && !m.on && m.style.side == 0 && m.style.offset == 30) {
        const auto s = p.settings();
        m.style.side = std::max(0., std::floor(s->width * 1080. / std::min(s->width, s->height) / 2 - 240));
    }
    m.on = on;
    setMark(p, m);
}

Project markStage(const Project &p, const WaterMark &m) {
    Project r;
    ProjectSettings s = *p.settings();
    s.mark = {};
    s.subs = {};
    r.put(std::move(s));
    Track t;
    t.id = {kMark.a, 2};
    t.type = int(TrackType::Subs);
    r.put(t);
    Cue c;
    c.id = kMark;
    c.track = t.id;
    c.end = std::max<std::int64_t>(projectEnd(p), kFlicks);
    c.text = m.text;
    c.style = toJson(m.style);
    r.put(std::move(c));
    return r;
}
WaterMark markFrom(const Project &stage, WaterMark m) {
    if (const auto c = stage.get<Cue>(kMark)) m.style = styleOf(stage, *c);
    return m;
}

MarkSlot markSlot(const WaterMark &m, std::int64_t time, std::int64_t end) {
    const auto ms = [](std::int64_t t) { return double(t) * 1000 / double(kFlicks); };
    time = std::max<std::int64_t>(0, time);
    if (!m.corners) return {-1, ms(time), ms(std::max(end, kFlicks / 25))};
    const std::int64_t one = std::int64_t(m.seconds) * kFlicks, n = time / one;
    const std::int64_t last = end > n * one ? std::min(one, end - n * one) : one;       // ролик кончился раньше смены
    return {int(n % 4), ms(time - n * one), ms(last)};
}

Cover coverOf(const Project &p) {
    const Json &j = p.settings()->cover;
    if (!j.isObject()) return {};
    return {j["on"].toBool(), Id::parse(j["media"].toString()), j["own"].toBool()};
}
void setCover(Project &p, const Cover &c) {
    if (coverOf(p) == c) return;
    Json j{Json::Object()};
    j.set("on", c.on);
    if (c.media) j.set("media", c.media.text());
    j.set("own", c.own);
    ProjectSettings s = *p.settings();
    s.cover = std::move(j);
    p.put(std::move(s));
}
void putCover(Project &p, const Media &file, bool own) {
    const Id was = coverOf(p).media;
    Media m = file;
    m.id = {};
    m.type = int(MediaType::Image);
    p.each<Media>([&](const Media &x) { if (x.type == m.type && x.path == m.path && x.size == m.size && x.print == m.print) m.id = x.id; });
    if (!m.id) { m.id = Id::make(); p.put(m); }
    setCover(p, {true, m.id, own});
    if (!was || was == m.id) return;
    bool used = false;
    p.each<Clip>([&](const Clip &c) { used = used || c.media == was; });
    if (p.whole) used = true;                      // внутри составных он тоже может лежать
    if (!used) p.erase<Media>(was);
}

std::set<std::string> coversIn(const State &s) {
    static const std::string kWhere = dataName("cover_");
    std::set<std::string> r;
    const auto see = [&](const ObjectPtr &o) { if (o && o->kind() == Kind::Media) if (const auto &m = static_cast<const Media &>(*o); m.path.starts_with(kWhere)) r.insert(m.path); };
    s.project.table(Kind::Media).each(see);
    for (const StepPtr &x : s.steps) {
        if (const std::string &raw = x->stored(); !raw.empty() && raw.find(kWhere) == std::string::npos) continue;
        for (const Change &c : x->changes()) { see(c.before); see(c.after); }
    }
    return r;
}

void sweepCovers(const fs::path &data, const std::set<std::string> &keep, std::int64_t snapshot) {
    std::error_code ec;
    std::vector<fs::path> old;
    for (fs::directory_iterator it(data, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path &f = it->path();
        const std::string name = toUtf8(f.filename());
        std::error_code no;
        const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(fs::file_time_type::clock::now() - fs::last_write_time(f, no)).count();
        if (no || nowMs() - age > snapshot || f.extension() != ".png") continue;      // только что записанный ещё не встал в проект
        if ((name.starts_with("cover_frame_") || name.starts_with("cover_gpt_") || name == "gpt_frame.png") && !keep.contains(dataName(name))) old.push_back(f);
    }
    for (const fs::path &f : old) fs::remove(f, ec);
}

std::string freeCover(const fs::path &data, const std::string &name) {
    std::error_code ec;
    for (int n = 1;; ++n) if (const std::string s = name + "_" + std::to_string(n) + ".png"; !fs::exists(data / fromUtf8(s), ec)) return s;
}

}  // namespace core
