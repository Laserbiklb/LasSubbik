#include "edits.h"
#include "compound.h"
#include "log.h"
#include "sequence.h"
#include "splitting.h"
#include <algorithm>
#include <charconv>

namespace sound {
namespace {
constexpr std::int64_t kSample = core::kFlicks / 48000;
constexpr int kPart = 65536;
namespace fs = std::filesystem;

std::int64_t lengthOf(const core::Media &m) { return m.duration > 0 ? (m.duration + kSample - 1) / kSample : INT64_MAX / 4; }
core::Span inside(core::Span s, std::int64_t length) { return {std::clamp<std::int64_t>(s.from, 0, length), std::clamp<std::int64_t>(s.to, 0, length)}; }

// Имя: ключ-начало-конец.wav
bool parseName(const std::string &s, std::string &key, core::Span &at) {
    if (s.size() < 38 || !s.ends_with(".wav") || s[32] != '-') return false;
    const char *p = s.data() + 33, *end = s.data() + s.size() - 4;
    const auto a = std::from_chars(p, end, at.from);
    if (a.ec != std::errc() || a.ptr == end || *a.ptr != '-') return false;
    const auto b = std::from_chars(a.ptr + 1, end, at.to);
    key = s.substr(0, 32);
    return b.ec == std::errc() && b.ptr == end && at.from < at.to;
}

struct Counting {                                  // звук по шагам, от исходного файла
    media::Sound file;
    SplitReader split;
    bool good;
    std::unique_ptr<core::EditChain> chain;
    Counting(const core::Media &m, const core::Edits &e, std::stop_token stop) {
        good = !e.empty() && SplitReader::have(e) && file.open(core::realPath(m.path), e[0].stream, e[0].channels == core::Channels::Center) == media::Fail::None;
        if (good) chain = std::make_unique<core::EditChain>(e, lengthOf(m), [this, stop](std::int64_t at, float *o, int n) { return file.read(at, o, n, stop); }, split.files());
    }
};
Baked of(core::Error e) { return e == core::Error::NoSpace ? Baked::NoSpace : Baked::Failed; }
}  // namespace

bool SplitReader::have(const core::Edits &e) {
    std::error_code ec;
    return std::all_of(e.begin(), e.end(), [&](const core::EditStep &x) { return (x.type != core::SoundEdit::Split && x.type != core::SoundEdit::Clean) || fs::exists(core::realPath(x.file), ec); });
}
bool SplitReader::read(const std::string &file, std::int64_t from, float *out, int count) {
    auto &s = m_open[file];
    if (!s) {
        auto n = std::make_unique<media::Sound>();
        if (n->open(core::realPath(file)) != media::Fail::None) return false;
        s = std::move(n);
    }
    return s->read(from, out, count);
}

EditStore::EditStore() : m_thread([this](std::stop_token s) { run(s); }) {}
EditStore::~EditStore() {
    m_thread.request_stop();
    { std::lock_guard g(m_lock); m_stop.request_stop(); }
    m_wake.notify_all();
}

void EditStore::setFolder(const fs::path &folder, std::function<void()> make) {
    {
        std::lock_guard g(m_lock);
        m_make = std::move(make);
        if (folder == m_folder) return;
        m_folder = folder;
        m_files.clear();
        m_failed.clear();
        m_scanned = false;
        m_stop.request_stop();                     // считалось в прежнюю папку
        ++m_turn;
    }
    m_wake.notify_all();
}

void EditStore::scan() {
    fs::path folder;
    { std::lock_guard g(m_lock); if (m_scanned) return; folder = m_folder; }
    decltype(m_files) found;
    std::error_code ec;
    if (!folder.empty()) for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        auto r = std::make_shared<ReadyEdit>();
        std::string key;
        core::Span at;
        if (!parseName(core::toUtf8(it->path().filename()), key, at)) continue;
        r->path = it->path();
        r->file = WavFile::open(r->path);
        r->from = at.from;
        r->to = at.to;
        if (r->file && r->file->channels() == 2 && r->file->frames() == at.to - at.from) found.emplace(key, std::move(r));
    }
    std::lock_guard g(m_lock);
    if (m_scanned || folder != m_folder) return;
    m_scanned = true;
    m_files.merge(found);
}

std::shared_ptr<const ReadyEdit> EditStore::find(const std::string &key, core::Span need) const {
    std::lock_guard g(m_lock);
    std::shared_ptr<const ReadyEdit> best;
    std::int64_t most = 0;
    const auto [a, b] = m_files.equal_range(key);
    for (auto i = a; i != b; ++i) {
        const std::int64_t common = std::min(need.to, i->second->to) - std::max(need.from, i->second->from);
        if (common > most) { most = common; best = i->second; }
    }
    return best;
}

EditStore::State EditStore::state(const core::Clip &c, const core::Media &m) const {
    if (c.edits.empty()) return State::Ready;
    if (core::coveredBySplit(c, lengthOf(m))) return SplitReader::have({c.edits.back()}) ? State::Ready : State::Lost;
    const std::string key = core::editsKey(m, c.edits);
    const core::Span need = inside(core::heardOf(c), lengthOf(m));
    if (const auto r = find(key, need); r && r->from <= need.from && r->to >= need.to) return State::Ready;
    std::lock_guard g(m_lock);
    return m_failed.contains(key + m.path) ? State::Lost : State::Working;
}

void EditStore::want(const core::Project &view) {
    const core::Project p = core::everythingOf(view);      // и у клипов внутри составных
    std::vector<Job> jobs;
    p.each<core::Clip>([&](const core::Clip &c) {
        if (c.edits.empty()) return;
        const auto m = p.get<core::Media>(c.media);
        if (!m || core::coveredBySplit(c, lengthOf(*m))) return;
        const core::Span need = inside(core::heardOf(c), lengthOf(*m));
        if (need.from >= need.to) return;
        const std::string key = core::editsKey(*m, c.edits);
        // Половины после разреза — одним файлом, если они рядом
        const auto i = std::find_if(jobs.begin(), jobs.end(), [&](const Job &j) { return j.key == key && need.from <= j.need.to + kSpare && need.to >= j.need.from - kSpare; });
        if (i == jobs.end()) jobs.push_back({key, m->path, *m, c.edits, need});
        else i->need = {std::min(i->need.from, need.from), std::max(i->need.to, need.to)};
    });
    {
        std::lock_guard g(m_lock);
        if (jobs.empty() && m_jobs.empty()) return;
        if (!m_now.empty() && std::none_of(jobs.begin(), jobs.end(), [&](const Job &j) { return j.key == m_now; })) m_stop.request_stop();
        m_jobs = std::move(jobs);
        m_failed.clear();                          // вдруг место освободили, а файл вернули
        ++m_turn;
    }
    m_wake.notify_all();
}

void EditStore::run(std::stop_token stop) {
    int seen = 0;
    for (;;) {
        Job job;
        std::stop_token cancel;
        {
            std::unique_lock g(m_lock);
            if (!m_wake.wait(g, stop, [&] { return m_turn != seen; })) return;
            if (!m_scanned) {
                g.unlock();
                scan();
                g.lock();
                if (!m_files.empty() && onChange) { g.unlock(); onChange(); g.lock(); }
            }
            const int turn = m_turn;
            const auto need = [&](const Job &j) {
                if (m_folder.empty() || m_failed.contains(j.key + j.path)) return false;
                const auto [a, b] = m_files.equal_range(j.key);
                return std::none_of(a, b, [&](const auto &x) { return x.second->from <= j.need.from && x.second->to >= j.need.to; });
            };
            const auto i = std::find_if(m_jobs.begin(), m_jobs.end(), need);
            if (i == m_jobs.end()) { seen = turn; continue; }
            job = *i;
            m_now = job.key;
            m_stop = {};
            cancel = m_stop.get_token();
            m_progress = 0;
        }
        const Baked r = bake(job.media, job.edits, {job.need.from - kSpare, job.need.to + kSpare}, cancel, [&](double v) { m_progress = v; });
        {
            std::lock_guard g(m_lock);
            m_now.clear();
            if (r != Baked::Done && r != Baked::Stopped) m_failed.insert(job.key + job.path);
        }
        if (stop.stop_requested()) return;
        if (r != Baked::Done && r != Baked::Stopped) core::warn("edit.bake", {{"why", int(r)}});
        if (r != Baked::Stopped && onChange) onChange();
    }
}

Baked EditStore::bake(const core::Media &m, const core::Edits &e, core::Span need, std::stop_token stop, const Progress &progress) {
    need = inside(need, lengthOf(m));
    const std::string key = core::editsKey(m, e);
    fs::path folder;
    std::function<void()> make;
    std::vector<std::shared_ptr<const ReadyEdit>> have;
    {
        scan();
        std::lock_guard g(m_lock);
        folder = m_folder;
        make = m_make;
        for (auto [i, b] = m_files.equal_range(key); i != b; ++i) have.push_back(i->second);
    }
    if (need.from >= need.to) return Baked::Done;
    for (const auto &r : have) if (r->from <= need.from && r->to >= need.to) return Baked::Done;
    if (folder.empty()) return Baked::Failed;
    Counting count(m, e, stop);
    if (!count.good) return Baked::NoSource;
    if (make) make();
    std::error_code ec;
    fs::create_directories(folder, ec);
    const std::string name = key + '-' + std::to_string(need.from) + '-' + std::to_string(need.to);
    const fs::path part = folder / core::fromUtf8(name + '-' + core::Id::make().text().substr(0, 8) + ".part"), ready = folder / core::fromUtf8(name + ".wav");
    if (const auto space = fs::space(folder, ec); !ec && space.available < std::uintmax_t(need.to - need.from) * 8 + (64u << 20)) return Baked::NoSpace;
    const auto drop = [&](Baked r) { fs::remove(part, ec); return r; };
    {
        WavWriter w;
        if (const core::Error err = w.create(part, 48000, 2); err != core::Error::None) return drop(of(err));
        std::vector<float> s(std::size_t(kPart) * 2);
        for (std::int64_t at = need.from; at < need.to;) {
            if (stop.stop_requested()) { w.close(); return drop(Baked::Stopped); }
            int n = int(std::min<std::int64_t>(kPart, need.to - at));
            bool done = false;
            for (const auto &r : have) if (r->from <= at && r->to > at) {      // уже посчитано раньше: то же до бита
                n = int(std::min<std::int64_t>(n, r->to - at));
                if ((done = r->file->read(at - r->from, s.data(), n))) break;
            } else if (r->from > at) n = int(std::min<std::int64_t>(n, r->from - at));
            if (!done && !count.chain->read(at, s.data(), n)) { w.close(); return drop(stop.stop_requested() ? Baked::Stopped : Baked::NoSource); }      // не прочиталось — файл испорчен
            if (const core::Error err = w.add(s.data(), n); err != core::Error::None) { w.close(); return drop(of(err)); }
            at += n;
            if (progress) progress(double(at - need.from) / double(need.to - need.from));
        }
        if (const core::Error err = w.close(); err != core::Error::None) return drop(of(err));
    }
    if (const core::Error err = core::replaceFile(part, ready); err != core::Error::None) return drop(of(err));
    auto r = std::make_shared<ReadyEdit>();
    r->from = need.from;
    r->to = need.to;
    r->path = ready;
    r->file = WavFile::open(ready);
    if (!r->file) return Baked::Failed;
    std::lock_guard g(m_lock);
    if (folder != m_folder) { r->file.reset(); fs::remove(ready, ec); return Baked::Stopped; }     // проект за это время переехал
    // Куски поменьше больше не нужны
    for (auto [i, b] = m_files.equal_range(key); i != b;)
        if (i->second->from >= r->from && i->second->to <= r->to) { if (i->second->path != ready) fs::remove(i->second->path, ec); i = m_files.erase(i); }
        else ++i;
    m_files.emplace(key, std::move(r));
    return Baked::Done;
}

void EditStore::sweep(const std::set<std::string> &keep) {
    scan();
    fs::path folder;
    std::vector<fs::path> old;
    {
        std::lock_guard g(m_lock);
        folder = m_folder;
        for (auto i = m_files.begin(); i != m_files.end();)
            if (keep.contains(i->first) || std::any_of(m_jobs.begin(), m_jobs.end(), [&](const Job &j) { return j.key == i->first; })) ++i;
            else { old.push_back(i->second->path); i = m_files.erase(i); }
    }
    if (folder.empty()) return;
    std::error_code ec;
    // И брошенное недописанным
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == L".part" && fs::file_time_type::clock::now() - it->last_write_time(ec) > std::chrono::hours(1)) old.push_back(it->path());
    for (const fs::path &p : old) fs::remove(p, ec);
}

// ---------------------------------------------------------------- чтение клипа

bool ClipFile::open(const core::Media &m, const core::Clip &c, std::shared_ptr<const EditStore> store, bool live) {
    m_store = std::move(store);
    m_media = m;
    m_edits = c.edits;
    m_live = live;
    m_need = inside(core::heardOf(c), lengthOf(m));
    if (m_edits.empty()) {
        m_stream = c.stream;
        m_center = c.channels == core::Channels::Center;
        return source();
    }
    m_stream = m_edits[0].stream;
    m_center = m_edits[0].channels == core::Channels::Center;
    m_key = core::editsKey(m, m_edits);
    if (core::coveredBySplit(c, lengthOf(m)) && SplitReader::have({c.edits.back()})) return m_direct = true;
    refresh();
    // Исходный файл мог пропасть: пока готового хватает, он и не нужен
    return (m_ready && m_ready->from <= m_need.from && m_ready->to >= m_need.to) || source() || m_ready;
}

bool ClipFile::source() {
    if (!m_tried) {
        m_tried = true;
        m_good = m_file.open(core::realPath(m_media.path), m_stream, m_center) == media::Fail::None;
        if (m_good && m_live && !m_edits.empty())
            m_chain = std::make_unique<core::EditChain>(m_edits, lengthOf(m_media), [this](std::int64_t at, float *o, int n) { return m_file.read(at, o, n); }, m_split.files());
    }
    return m_good;
}

bool ClipFile::refresh() {
    if (m_edits.empty() || !m_store || m_direct) return false;
    if (m_ready && m_ready->from <= m_need.from && m_ready->to >= m_need.to) return false;
    auto r = m_store->find(m_key, m_need);
    if (r == m_ready) return false;
    m_ready = std::move(r);
    return true;
}

void ClipFile::read(std::int64_t from, float *out, int count) {
    if (m_edits.empty()) { m_file.read(from, out, count); return; }
    const core::EditStep &last = m_edits.back();
    const bool silent = std::any_of(m_edits.begin(), m_edits.end(), [](const core::EditStep &e) { return e.voice; });
    for (const std::int64_t to = from + count; from < to;) {
        const ReadyEdit *r = m_ready.get();
        int n = int(to - from);
        if (m_direct && from >= last.from && from < last.to) {
            n = int(std::min(to, last.to) - from);
            if (!m_split.read(last.file, from - last.from, out, n)) std::fill_n(out, n * 2, 0.f);
        } else if (r && from >= r->from && from < r->to) {
            n = int(std::min(to, r->to) - from);
            if (!r->file->read(from - r->from, out, n)) std::fill_n(out, n * 2, 0.f);
        } else {
            if (r && from < r->from && to > r->from) n = int(r->from - from);
            if (m_direct && from < last.from && to > last.from) n = int(last.from - from);
            if (from < 0 && !m_chain) n = int(std::min<std::int64_t>(n, -from));
            if ((from < 0 && !m_chain) || !source() || (silent && !m_chain)) std::fill_n(out, n * 2, 0.f);
            else if (m_chain) m_chain->read(from, out, n);
            else {
                m_file.read(from, out, n);
                for (const core::EditStep &e : m_edits) core::takeChannels(e.channels, out, n);
            }
        }
        out += n * 2;
        from += n;
    }
}

// ---------------------------------------------------------------- применить

EditRead readEdits(const core::Media &m, const core::Edits &e, core::Channels channels, int stream, std::stop_token stop) {
    if (e.empty()) {
        auto f = std::make_shared<media::Sound>();
        if (f->open(core::realPath(m.path), stream, channels == core::Channels::Center) != media::Fail::None) return {};
        return [f, channels, stop](std::int64_t from, float *out, int n) { if (!f->read(from, out, n, stop)) return false; core::takeChannels(channels, out, n); return true; };
    }
    auto c = std::make_shared<Counting>(m, e, stop);
    if (!c->good) return {};
    return [c, channels, stop](std::int64_t from, float *out, int n) { if (stop.stop_requested() || !c->chain->read(from, out, n)) return false; core::takeChannels(channels, out, n); return true; };
}

bool editLevels(const core::Media &m, const core::Clip &c, const core::EditStep &e, core::EditLevels &out, std::stop_token stop, const EditStore::Progress &progress) {
    core::Edits all = c.edits;
    all.push_back(e);
    Counting count(m, all, stop);
    return count.good && core::levelsBefore(*count.chain, e, out, [&](double v) { if (progress) progress(v); return !stop.stop_requested(); });
}

EditMade makeEdit(const core::Media &m, const core::Clip &c, core::EditStep e, EditStore &store, std::stop_token stop, const EditStore::Progress &progress) {
    using R = EditMade::Result;
    using core::SoundEdit;
    const bool measure = e.type == SoundEdit::Normalize || e.type == SoundEdit::Clipping, look = e.type == SoundEdit::Clicks || e.type == SoundEdit::Clipping;
    const double parts = 1 + measure + look;
    double done = 0;
    const auto tell = [&](double v) { if (progress) progress((done + v) / parts); };
    core::Edits all = c.edits;
    all.push_back(e);
    if (measure) {
        core::EditLevels l;
        if (!editLevels(m, c, e, l, stop, tell)) return {stop.stop_requested() ? R::Stopped : R::NoSource, e};
        if (e.type == SoundEdit::Normalize && core::decibels(e.v[core::ed::Center] != 0 ? l.centered() : l.peak()) < -100) return {R::Silent, e};
        core::measured(e, l);
        all.back() = e;
        ++done;
    }
    if (look) {                                    // изменится ли хоть один отсчёт
        Counting count(m, all, stop);
        if (!count.good) return {R::NoSource, e};
        std::vector<float> a(std::size_t(kPart) * 2), b(a.size());
        bool same = true;
        for (std::int64_t at = e.from; same && at < e.to;) {
            const int n = int(std::min<std::int64_t>(kPart, e.to - at));
            if (stop.stop_requested() || !count.chain->read(at, a.data(), n) || !count.chain->before(at, b.data(), n)) return {stop.stop_requested() ? R::Stopped : R::NoSource, e};
            same = std::equal(a.begin(), a.begin() + n * 2, b.begin());
            at += n;
            tell(double(at - e.from) / double(e.to - e.from));
        }
        if (same) return {R::Nothing, e};
        ++done;
    }
    const core::Span h = core::heardOf(c);
    switch (store.bake(m, all, {h.from - EditStore::kSpare, h.to + EditStore::kSpare}, stop, tell)) {
    case Baked::Done: break;
    case Baked::Stopped: return {R::Stopped, e};
    case Baked::NoSource: return {R::NoSource, e};
    case Baked::NoSpace: return {R::NoSpace, e};
    case Baked::Failed: return {R::Failed, e};
    }
    return {R::Done, e};
}

}  // namespace sound
