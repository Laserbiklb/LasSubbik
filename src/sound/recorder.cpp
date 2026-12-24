#include "recorder.h"
#include "log.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <windows.h>

namespace sound {
namespace fs = std::filesystem;

Recorder::Recorder(Transport &t, std::unique_ptr<Input> input) : m_transport(t), m_input(std::move(input)) {}
Recorder::~Recorder() { finish(); }

fs::path Recorder::notePath(const fs::path &file) { fs::path p = file; p += ".json"; return p; }

void Recorder::open(Plan plan) {
    m_plan = std::move(plan);
    m_thread = std::thread([this] { run(); });
}

void Recorder::roll(std::int64_t from) {
    { std::lock_guard g(m_lock); m_from = from; m_rolling = true; m_queue.clear(); }
    m_wake.notify_all();
}

void Recorder::end(End why) { if (!m_ended.exchange(true) && onEnd) onEnd(why); }

void Recorder::run() {
    const auto ready = [&](Input::Trouble t, const std::string &why) { if (onReady) onReady(t, why); };
    std::error_code ec;
    if (const auto s = fs::space(m_plan.file.parent_path(), ec); !ec && s.available < kSpace) return ready(Input::Trouble::Broken, "disk");
    std::string why;
    const Input::Trouble t = m_input->start(m_plan.device, [this](const float *s, int n, double seconds, std::int64_t missed) {
        { std::lock_guard g(m_lock); if (!m_rolling || m_quit) return; m_queue.push_back({{s, s + n * m_input->channels()}, seconds, missed}); }
        m_wake.notify_all();
    }, [this](Input::Trouble x) { end(x == Input::Trouble::Lost ? End::Lost : End::Broken); }, why);
    if (t != Input::Trouble::None) return ready(t, why);
    if (const core::Error e = m_file.create(m_plan.file, m_input->rate(), m_input->channels()); e != core::Error::None) return ready(Input::Trouble::Broken, e == core::Error::NoSpace ? "disk" : "file");
    m_opened = true;
    remember();                                    // программа упадёт — запись найдётся
    ready(Input::Trouble::None, {});
    for (;;) {
        Chunk c;
        {
            std::unique_lock g(m_lock);
            m_wake.wait_for(g, std::chrono::milliseconds(200), [&] { return m_quit || !m_queue.empty(); });
            if (m_queue.empty()) { if (m_quit) { g.unlock(); release(); return; } if (m_rolling && !m_transport.output().alive()) { g.unlock(); end(End::NoOutput); } continue; }
            c = std::move(m_queue.front());
            m_queue.pop_front();
        }
        take(std::move(c));
        if (const auto now = GetTickCount64(); m_begun && now - m_noted > 2000) {
            m_noted = now;
            m_file.header();
            remember();
            if (const auto s = fs::space(m_plan.file.parent_path(), ec); !ec && s.available < kSpace) { m_full = true; end(End::Disk); }
        }
    }
}

void Recorder::take(Chunk c) {
    if (!m_begun && !m_transport.output().settled()) { m_held.push_back(std::move(c)); return; }
    release();
    if (!m_full) lay(c);
}

void Recorder::release() {
    for (const Chunk &c : std::exchange(m_held, {})) if (!m_full) lay(c);
}

bool Recorder::lay(const Chunk &c) {
    const int channels = m_input->channels(), rate = m_input->rate();
    const double step = 48000. / rate;             // отсчётов таймлайна в одном отсчёте микрофона
    std::int64_t n = std::int64_t(c.s.size()) / channels, skip = 0;
    const auto place = std::isfinite(c.seconds) ? m_transport.heardAt(c.seconds) : std::nullopt;
    if (!m_begun) {
        // Место первого куска нужно знать точно; звучавшее до пуска — не нужно
        if (!place) return false;
        skip = *place < double(m_from) ? std::int64_t(std::ceil((double(m_from) - *place) / step)) : 0;
        if (skip >= n) return false;
        m_begun = true;
        m_first = m_last = *place + double(skip) * step;
    } else {
        if (c.missed > 0) {                        // потерянное — тишиной той же длины: дальше всё на своих местах
            const std::vector<float> zero(std::size_t(std::min<std::int64_t>(c.missed, rate * 60)) * std::size_t(channels));
            if (m_file.add(zero.data(), std::int64_t(zero.size()) / channels) != core::Error::None) { m_full = true; end(End::Disk); return false; }
        }
        if (place) { m_last = *place; m_between = m_file.frames(); }
    }
    const std::int64_t room = m_plan.limit == INT64_MAX ? INT64_MAX : std::max<std::int64_t>(0, std::int64_t((double(m_plan.limit) - m_first) / step) - m_file.frames());
    n = std::min(n - skip, room);
    float peak = m_peak;
    for (std::int64_t i = skip * channels; i < (skip + n) * channels; ++i) peak = std::max(peak, std::abs(c.s[std::size_t(i)]));
    m_peak = peak;
    if (n > 0) if (const core::Error e = m_file.add(c.s.data() + skip * channels, n); e != core::Error::None) { m_full = true; end(End::Disk); return false; }
    m_frames = m_file.frames();
    if (n >= room) { m_full = true; end(End::Reached); return false; }
    return true;
}

void Recorder::remember() {
    core::Json j = m_plan.note.isNull() ? core::Json(core::Json::Object()) : m_plan.note;
    j.set("begun", m_begun);
    j.set("first", m_first);
    j.set("last", m_last);
    j.set("between", m_between);
    core::writeFile(notePath(m_plan.file), j.dump());
}

std::optional<Recording> Recorder::finish() {
    if (!m_thread.joinable()) return {};
    { std::lock_guard g(m_lock); m_quit = true; }
    m_wake.notify_all();
    m_thread.join();                               // дописывает то, что уже пришло
    m_input->stop();
    if (!m_opened) return {};
    Recording r{m_plan.file, m_input->rate(), m_input->channels(), m_file.frames(), 0};
    remember();
    m_file.close();
    if (!m_begun) r.frames = 0;
    return complete(std::move(r), m_first, m_last, m_between);
}

std::optional<Recording> Recorder::complete(Recording r, double first, double last, std::int64_t between) {
    std::error_code ec;
    if (r.frames < r.rate / 10) { fs::remove(r.file, ec); fs::remove(notePath(r.file), ec); return {}; }
    r.at = std::llround(first);
    r.straightened = straighten(r.file, r, first, last, between);
    return r;
}

// Настоящая частота микрофона — по часам вывода: ролик человек слышал по ним
bool Recorder::straighten(const fs::path &file, Recording &r, double first, double last, std::int64_t between) {
    if (between <= 0) return false;
    const double must = double(between) * 48000 / r.rate, apart = last - first - must, ratio = (last - first) / must;
    r.drift = apart / 48;
    if (std::abs(apart) <= 240) return false;
    if (std::abs(ratio - 1) > .0005) { core::warn("record.clock", {{"ms", int(r.drift)}}); return false; }      // так часы не врут: ошибка меток времени
    auto in = WavFile::open(file);
    if (!in) return false;
    fs::path made = file;
    made += ".tmp";
    std::error_code ec;
    fs::remove(made, ec);
    WavWriter out;
    if (out.create(made, r.rate, r.channels) != core::Error::None) return false;
    const std::int64_t total = std::llround(double(in->frames()) * ratio);
    constexpr int kWing = 24, kPortion = 1 << 16;
    std::vector<double> window(kWing * 2);
    std::vector<float> have, made_(std::size_t(kPortion) * std::size_t(r.channels));
    bool ok = true;
    for (std::int64_t at = 0; ok && at < total; at += kPortion) {
        const int n = int(std::min<std::int64_t>(kPortion, total - at));
        const std::int64_t a = std::int64_t(double(at) / ratio) - kWing, b = std::int64_t(double(at + n) / ratio) + kWing + 2;
        const std::int64_t x = std::max<std::int64_t>(0, a), y = std::min(in->frames(), b);
        have.assign(std::size_t(b - a) * std::size_t(r.channels), 0.f);
        ok = x >= y || in->read(x, have.data() + (x - a) * r.channels, y - x);
        for (int i = 0; i < n; ++i) {
            const double p = double(at + i) / ratio;
            const std::int64_t whole = std::int64_t(std::floor(p));
            const double part = p - double(whole);
            double sum = 0;
            for (int k = 0; k < kWing * 2; ++k) {
                const double d = double(k - kWing + 1) - part, t = d * 3.14159265358979, w = .5 + .5 * std::cos(t / kWing);
                sum += window[std::size_t(k)] = std::abs(d) >= kWing ? 0 : (std::abs(d) < 1e-9 ? 1 : std::sin(t) / t) * w;
            }
            for (int c = 0; c < r.channels; ++c) {
                double v = 0;
                for (int k = 0; k < kWing * 2; ++k) v += have[std::size_t((whole + k - kWing + 1 - a) * r.channels + c)] * window[std::size_t(k)];
                made_[std::size_t(i * r.channels + c)] = float(v / sum);
            }
        }
        ok = ok && out.add(made_.data(), n) == core::Error::None;
    }
    ok = out.close() == core::Error::None && ok;
    in.reset();                                    // открытый файл Windows подменить не даст
    if (!ok || core::replaceFile(made, file) != core::Error::None) { fs::remove(made, ec); return false; }
    r.frames = total;
    return true;
}

std::optional<Recording> Recorder::rescue(const fs::path &file, core::Json &note) {
    std::string s;
    std::error_code ec;
    if (core::readFile(notePath(file), s) != core::Error::None || !core::Json::parse(s, note)) return {};
    Recording r;
    {
        const auto f = WavFile::open(file);
        if (!f) { fs::remove(notePath(file), ec); return {}; }
        r = {file, f->rate(), f->channels(), note["begun"].toBool(false) ? f->frames() : 0, 0};
    }
    return complete(std::move(r), note["first"].toDouble(0), note["last"].toDouble(0), note["between"].toInt(0));
}

}  // namespace sound
