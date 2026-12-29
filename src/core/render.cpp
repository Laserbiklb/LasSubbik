#include "render.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <string_view>

namespace core {
namespace {
constexpr const char *kBox[] = {"mp4", "mov", "mkv", "webm"}, *kCodec[] = {"h264", "h265", "av1", "vp9", "prores422", "prores4444"};
constexpr const char *kSize[] = {"project", "720p", "1080p", "1440p", "2160p", "1920x1080", "3840x2160", "1080x1920", "own"};
constexpr const char *kQuality[] = {"high", "usual", "small"}, *kSound[] = {"aac", "opus", "pcm"}, *kNorm[] = {"keep", "-14", "-23"};
constexpr const char *kPart = "_отрезок";

template <class E, std::size_t N> E named(const char *const (&list)[N], const Json &j, E usual) {
    for (std::size_t i = 0; i < N; ++i) if (j.toString() == list[i]) return E(i);
    return usual;
}
template <class T> bool has(const std::vector<T> &v, T x) { return std::find(v.begin(), v.end(), x) != v.end(); }
int even(double v) { const int i = int(std::lround(v)); return std::max(2, i - i % 2); }     // нечётное уменьшается на 1
bool prores(RenderCodec c) { return c == RenderCodec::ProRes422 || c == RenderCodec::ProRes4444; }
std::string lessonKey(const RenderJob &j, bool speed) {
    return std::string(j.cpu() ? "cpu " : "gpu ") + kCodec[int(j.setup.codec)] + (speed && j.setup.quick ? " quick" : "");
}
double mix(const std::map<std::string, double> &m, const std::string &key, double now) {
    const auto i = m.find(key);
    return i == m.end() ? now : .4 * i->second + .6 * now;
}
}  // namespace

Json renderJson(const RenderSetup &s) {
    Json j{Json::Object{}};
    j.set("box", kBox[int(s.box)]);
    j.set("codec", kCodec[int(s.codec)]);
    j.set("size", kSize[int(s.size)]);
    if (s.size == RenderSize::Own) { j.set("ownW", s.ownW); j.set("ownH", s.ownH); }
    j.set("quality", kQuality[int(s.quality)]);
    j.set("fpsNum", s.fpsNum);
    j.set("fpsDen", s.fpsDen);
    j.set("cpu", s.cpu);
    j.set("quick", s.quick);
    j.set("ten", s.ten);
    j.set("clear", s.clear);
    j.set("sound", kSound[int(s.sound)]);
    j.set("norm", kNorm[int(s.norm)]);
    j.set("subs", s.subs);
    return j;
}

RenderSetup renderSetup(const Json &j) {
    RenderSetup s;
    s.box = named(kBox, j["box"], s.box);
    s.codec = named(kCodec, j["codec"], s.codec);
    s.size = named(kSize, j["size"], s.size);
    s.ownW = int(std::clamp<std::int64_t>(j["ownW"].toInt(), 0, 16384));
    s.ownH = int(std::clamp<std::int64_t>(j["ownH"].toInt(), 0, 16384));
    if (s.size == RenderSize::Own && (s.ownW < 16 || s.ownH < 16)) s.size = RenderSize::Project;
    s.quality = named(kQuality, j["quality"], s.quality);
    s.fpsNum = j["fpsNum"].toInt();
    s.fpsDen = j["fpsDen"].toInt(1);
    if (s.fpsNum <= 0 || s.fpsDen <= 0 || s.fpsNum > 240 * s.fpsDen) { s.fpsNum = 0; s.fpsDen = 1; }
    s.cpu = j["cpu"].toBool();
    s.quick = j["quick"].toBool();
    s.ten = j["ten"].toBool();
    s.clear = j["clear"].toBool();
    s.sound = named(kSound, j["sound"], s.sound);
    s.norm = named(kNorm, j["norm"], s.norm);
    s.subs = j["subs"].toBool(true);
    return s;
}

const RenderCan::One *RenderCan::of(RenderCodec c) const {
    return c == RenderCodec::H264 ? &h264 : c == RenderCodec::H265 ? &h265 : c == RenderCodec::Av1 ? &av1 : nullptr;
}

std::vector<RenderCodec> renderCodecs(RenderBox b) {
    using enum RenderCodec;
    switch (b) {
    case RenderBox::Mp4: return {H264, H265, Av1};
    case RenderBox::Mov: return {H264, H265, ProRes422, ProRes4444};
    case RenderBox::Mkv: return {H264, H265, Av1, Vp9};
    default: return {Vp9, Av1};
    }
}

std::vector<RenderSound> renderSounds(RenderBox b) {
    using enum RenderSound;
    switch (b) {
    case RenderBox::Mp4: return {Aac};
    case RenderBox::Mov: return {Aac, Plain};
    case RenderBox::Mkv: return {Aac, Opus, Plain};
    default: return {Opus};
    }
}

bool renderCpuOnly(RenderCodec c) { return c == RenderCodec::Vp9 || prores(c); }
bool renderCanClear(RenderBox b, RenderCodec c) { return c == RenderCodec::ProRes4444 || (b == RenderBox::WebM && c == RenderCodec::Vp9); }

TenBits renderTen(const RenderSetup &s) {
    if (prores(s.codec)) return TenBits::Always;
    if (s.codec == RenderCodec::H264 || (s.codec == RenderCodec::Vp9 && s.clear)) return TenBits::Never;
    return TenBits::Free;
}

int renderMost(RenderCodec c) { return c == RenderCodec::Av1 ? 8192 : 16384; }

GpuNo renderGpu(const RenderSetup &s, const RenderCan &can, int w, int h) {
    const RenderCan::One *o = can.maker == RenderMaker::Cpu ? nullptr : can.of(s.codec);
    if (!o || !o->on) return GpuNo::Codec;
    if (s.ten && !o->ten) return GpuNo::Ten;
    return std::max(w, h) > o->most ? GpuNo::Size : GpuNo::Fine;
}

RenderSetup renderFit(RenderSetup s, const RenderCan &can, int projectW, int projectH) {
    if (const auto c = renderCodecs(s.box); !has(c, s.codec)) s.codec = c[0];
    if (const auto a = renderSounds(s.box); !has(a, s.sound)) s.sound = a[0];
    if (!renderCanClear(s.box, s.codec)) s.clear = false;
    if (const TenBits t = renderTen(s); t != TenBits::Free) s.ten = t == TenBits::Always;
    if (s.codec == RenderCodec::ProRes4444) s.quick = false;
    if (s.size == RenderSize::Own) { if (s.ownW < 16 || s.ownH < 16 || std::max(s.ownW, s.ownH) > renderMost(s.codec)) s.size = RenderSize::Project; } else { s.ownW = s.ownH = 0; if (!renderSizeFits(s.size, s.codec, projectW, projectH)) s.size = RenderSize::Project; }
    const RenderFrame f = renderFrame(s, projectW, projectH);
    if (renderGpu(s, can, f.w, f.h) != GpuNo::Fine) s.cpu = true;
    return s;
}

RenderFrame renderFrame(const RenderSetup &s, int projectW, int projectH) { return renderFrame(s.size, projectW, projectH, s.ownW, s.ownH); }

void renderRate(double fps, std::int64_t &num, std::int64_t &den) {
    fps = std::clamp(fps, 1., 240.);
    for (const int whole : {24, 30, 48, 60, 120}) if (std::abs(fps - whole * 1000. / 1001) < .006) { num = whole * 1000; den = 1001; return; }
    num = std::llround(fps * 1000);
    den = 1000;
    const std::int64_t g = std::gcd(num, den);
    num /= g;
    den /= g;
}

RenderFrame renderFrame(RenderSize size, int projectW, int projectH, int ownW, int ownH) {
    const double w = std::max(1, projectW), h = std::max(1, projectH);
    RenderFrame f;
    int exactW = 0, exactH = 0, less = 0;
    switch (size) {
    case RenderSize::Project: break;
    case RenderSize::P720: less = 720; break;
    case RenderSize::P1080: less = 1080; break;
    case RenderSize::P1440: less = 1440; break;
    case RenderSize::P2160: less = 2160; break;
    case RenderSize::Hd: exactW = 1920; exactH = 1080; break;
    case RenderSize::Uhd: exactW = 3840; exactH = 2160; break;
    case RenderSize::Tall: exactW = 1080; exactH = 1920; break;
    case RenderSize::Own: if (ownW >= 16 && ownH >= 16) { exactW = even(ownW); exactH = even(ownH); } break;
    }
    if (!exactW) {
        const double k = less ? less / std::min(w, h) : 1;
        f.w = f.picW = even(w * k);
        f.h = f.picH = even(h * k);
        return f;
    }
    f.w = exactW;
    f.h = exactH;
    const double k = std::min(f.w / w, f.h / h);
    const auto near2 = [](double v, int most) { return std::clamp(int(std::lround(v / 2)) * 2, 2, most); };
    f.picW = near2(w * k, f.w);
    f.picH = near2(h * k, f.h);
    if ((f.w - f.picW) / 2 < 2 && (f.h - f.picH) / 2 < 2) { f.picW = f.w; f.picH = f.h; }
    f.x = (f.w - f.picW) / 4 * 2;
    f.y = (f.h - f.picH) / 4 * 2;
    return f;
}

bool renderSizeFits(RenderSize s, RenderCodec c, int projectW, int projectH) {
    const RenderFrame f = renderFrame(s, projectW, projectH);
    return std::max(f.w, f.h) <= renderMost(c);
}

RenderSpan renderWhole(const Project &p) { return {0, projectEnd(p), false}; }

std::optional<RenderSpan> renderPart(const Project &p) {
    const auto s = p.settings();
    if (s->rangeIn < 0 && s->rangeOut < 0) return {};
    const std::int64_t end = projectEnd(p), from = std::max<std::int64_t>(0, s->rangeIn), to = s->rangeOut < 0 ? end : std::min(end, s->rangeOut);
    if (to - from < kFlicks / 10) return {};
    return RenderSpan{from, to, true};
}

RenderClock renderClock(const Project &p, const RenderSetup &s, const RenderSpan &span) {
    const Grid own(p);
    RenderClock c{span.from, s.fpsNum > 0 ? s.fpsNum : own.num, s.fpsNum > 0 ? s.fpsDen : own.den, 0};
    if (c.num * own.den == own.num * c.den) c.frames = own.nearest(span.to) - own.nearest(span.from);     // ровно кадры проекта
    else c.frames = std::llround(double(span.to - span.from) / double(kFlicks) * double(c.num) / double(c.den));
    c.frames = std::max<std::int64_t>(1, c.frames);
    return c;
}

Grid renderGrid(const RenderClock &c, std::int64_t &first) {
    // До нулевого кадра ролика сетка тянется к началу проекта, и время внутри клипов считается как в целом ролике
    Grid grid(c.num, c.den);
    first = grid.frame(c.from);
    grid.shift = c.from - grid.time(first);
    return grid;
}

std::vector<RenderPiece> renderPieces(const RenderClock &c, bool part) {
    std::int64_t first = 0;
    const Grid grid = renderGrid(c, first);
    if (grid.shift) return {{0, c.frames, false}};             // кадры стоят мимо общей сетки: целые участки взять негде
    const auto edge = [&](std::int64_t k) { const std::int64_t t = k * 5 * kFlicks, f = grid.frame(t); return grid.time(f) < t ? f + 1 : f; };
    std::vector<RenderPiece> r;
    const std::int64_t last = first + c.frames;
    for (std::int64_t k = c.from / (5 * kFlicks); edge(k) < last; ++k) {
        const std::int64_t a = std::max(first, edge(k)), b = std::min(last, edge(k + 1));
        if (a < b) r.push_back({a - first, b - a, a == edge(k) && (b == edge(k + 1) || !part)});
    }
    return r;
}

int renderNumber(RenderMaker m, RenderCodec c, RenderQuality q) {
    const auto pick = [&](int high, int usual, int small) { return q == RenderQuality::High ? high : q == RenderQuality::Usual ? usual : small; };
    if (prores(c)) return 0;
    if (c == RenderCodec::Vp9) return pick(24, 31, 38);
    if (c == RenderCodec::Av1) return m == RenderMaker::Amf ? pick(100, 124, 152) : m == RenderMaker::Cpu ? pick(24, 30, 38) : pick(25, 31, 38);
    return pick(17, 21, 26) + (m == RenderMaker::Cpu ? 0 : 2);
}

int renderSoundRate(RenderSound s) { return s == RenderSound::Aac ? 320000 : s == RenderSound::Opus ? 256000 : 48000 * 2 * 24; }
double renderLoudness(RenderNorm n) { return n == RenderNorm::Tv ? -23 : -14; }

RenderSetup renderPreset(BuiltIn b, const RenderCan &can, int projectW, int projectH) {
    RenderSetup s;
    s.norm = RenderNorm::Net;
    switch (b) {
    case BuiltIn::YouTube: s.size = RenderSize::Hd; s.quality = RenderQuality::High; break;
    case BuiltIn::YouTube4K:
        s.size = RenderSize::Uhd;
        s.quality = RenderQuality::High;
        s.codec = RenderCodec::H265;
        if (renderGpu(s, can, 3840, 2160) != GpuNo::Fine) s.codec = RenderCodec::H264;
        break;
    case BuiltIn::Shorts: s.size = RenderSize::Tall; break;
    case BuiltIn::Telegram: s.size = std::min(projectW, projectH) < 720 ? RenderSize::Project : RenderSize::P720; s.quality = RenderQuality::Small; break;
    }
    return renderFit(s, can, projectW, projectH);
}

bool renderSame(RenderSetup a, RenderSetup b) { a.subs = b.subs = true; return a == b; }

// ---------------------------------------------------------------- имя файла

std::string renderSuffix(RenderBox b) { return std::string(".") + kBox[int(b)]; }

std::string renderName(std::string typed) {
    std::erase_if(typed, [](char c) { return (unsigned char)(c) < 32 || c == 127 || std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos; });
    const auto trim = [&] {
        const auto a = typed.find_first_not_of(" ."), b = typed.find_last_not_of(" .");
        typed = a == std::string::npos ? std::string() : typed.substr(a, b - a + 1);
    };
    const auto low = [](std::string s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; };
    trim();
    for (const char *e : kBox) {
        const std::string end = std::string(".") + e;
        if (typed.size() > end.size() && low(typed).ends_with(end)) { typed.resize(typed.size() - end.size()); trim(); break; }
    }
    // Windows смотрит на имя до первой точки: «con.что-то» тоже занято
    const auto dot = typed.find('.');
    std::string base = low(typed.substr(0, dot));
    while (base.ends_with(' ')) base.pop_back();
    const bool port = base.size() == 4 && (base.starts_with("com") || base.starts_with("lpt")) && base[3] >= '1' && base[3] <= '9';
    if (port || base == "con" || base == "prn" || base == "aux" || base == "nul") typed.insert(dot == std::string::npos ? typed.size() : dot, "_");
    return typed;
}

bool renderNameFits(const std::string &name, RenderBox b) {
    std::size_t n = 0;                                         // знаков, как считает Windows: UTF-16
    for (const unsigned char c : name) n += (c & 0xC0) != 0x80 ? (c >= 0xF0 ? 2 : 1) : 0;
    return n + 4 + renderSuffix(b).size() + 5 <= 255;
}

std::string renderPartName(std::string name, bool part) {
    const std::string_view tail = kPart;
    if (part == name.ends_with(tail)) return name;
    if (part) return name + std::string(tail);
    name.resize(name.size() - tail.size());
    return name;
}

// ---------------------------------------------------------------- прикидки

Json RenderLessons::json() const {
    Json j{Json::Object{}};
    for (const auto &[name, list] : {std::pair{"size", &size}, std::pair{"speed", &speed}}) {
        Json one{Json::Object{}};
        for (const auto &[k, v] : *list) one.set(k, v);
        j.set(name, std::move(one));
    }
    return j;
}

RenderLessons RenderLessons::read(const Json &j) {
    RenderLessons l;
    for (const auto &[k, v] : j["size"].object()) if (const double d = v.toDouble(); d >= .1 && d <= 10) l.size[k] = d;
    for (const auto &[k, v] : j["speed"].object()) if (const double d = v.toDouble(); d > 0 && d < 1000) l.speed[k] = d;
    return l;
}

double renderVideoBytes(const RenderJob &j, double k) {
    const double points = double(j.frame.picW) * j.frame.picH, frames = double(j.clock.frames);
    if (prores(j.setup.codec)) {                               // битрейт записан в самом формате: для 1920×1080 и 30 кадров
        const double rate = j.setup.codec == RenderCodec::ProRes4444 ? 330e6 : j.setup.quality == RenderQuality::High ? 220e6 : j.setup.quality == RenderQuality::Usual ? 147e6 : 102e6;
        return rate / 8 / 30 * frames * points / (1920. * 1080) * k;
    }
    double bits = .085 * std::pow(2, (23 - renderNumber(RenderMaker::Cpu, RenderCodec::H264, j.setup.quality)) / 6.);
    if (j.setup.codec == RenderCodec::H265) bits *= .6;
    if (j.setup.codec == RenderCodec::Vp9) bits *= .65;
    if (j.setup.codec == RenderCodec::Av1) bits *= .5;
    if (j.setup.quick) bits *= 1.33;
    return points * frames * bits / 8 * k;
}

double renderSoundBytes(const RenderJob &j) { return j.sound ? renderSoundRate(j.setup.sound) / 8. * j.seconds() : 0; }

double renderBytes(const RenderJob &j, const RenderLessons &l) {
    const auto k = l.size.find(lessonKey(j, false));
    return renderVideoBytes(j, k == l.size.end() ? 1 : k->second) + renderSoundBytes(j);
}

RenderTime renderTime(const RenderJob &j, const RenderLessons &l) {
    const double work = double(j.clock.frames) * j.frame.w * j.frame.h / 1e6;
    const auto k = l.speed.find(lessonKey(j, true));
    if (k != l.speed.end()) return {1 + work * k->second, true};
    return {1 + work * (j.cpu() ? .03 : .002), false};
}

void renderLearnSize(RenderLessons &l, const RenderJob &j, double bytes) {
    const double plain = renderVideoBytes(j), now = (bytes - renderSoundBytes(j)) / plain;
    if (!(plain > 0) || !(now > 0)) return;
    const std::string key = lessonKey(j, false);
    l.size[key] = std::clamp(mix(l.size, key, now), .1, 10.);
}

void renderLearnSpeed(RenderLessons &l, const RenderJob &j, double seconds) {
    const double work = double(j.clock.frames) * j.frame.w * j.frame.h / 1e6;
    if (seconds < 3 || work <= 0) return;
    const std::string key = lessonKey(j, true);
    l.speed[key] = mix(l.speed, key, (seconds - 1) / work);
}

ShownSize renderShownSize(double bytes) {
    const double mega = bytes / 1048576;
    if (mega < 20) return {double(std::max<std::int64_t>(1, std::llround(mega))), false};
    if (const double r = double(std::llround(mega / 5)) * 5; r < 1024) return {r, false};
    return {double(std::llround(mega / 1024 * 10)) / 10, true};
}

ShownTime renderShownTime(double seconds) {
    if (const int s = int(std::lround(std::max(0., seconds) / 5)) * 5; s < 60) return {0, 0, std::max(5, s)};
    const int m = int(std::max<std::int64_t>(1, std::llround(seconds / 60)));
    return {m / 60, m % 60, 0};
}

void RenderPace::add(double now, double part) {
    part = std::clamp(part, 0., 1.);
    m_percent = std::max(m_percent, std::min(99, int(part * 100)));
    m_marks.emplace_back(now, part);
    while (m_marks.size() > 2 && m_marks[1].first <= now - 10) m_marks.pop_front();
}
std::optional<double> RenderPace::left() const {
    if (m_marks.size() < 2) return {};
    const auto [t0, a] = m_marks.front();
    const auto [t1, b] = m_marks.back();
    if (t1 - t0 < 1 || b <= a) return {};
    return (1 - b) * (t1 - t0) / (b - a);
}

}  // namespace core
