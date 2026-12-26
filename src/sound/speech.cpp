#include "speech.h"
#include "compound.h"
#include "helper.h"
#include "log.h"
#include "sequence.h"
#include "soundpick.h"
#include <algorithm>
#include <emmintrin.h>
#include <array>
#include <cmath>
#include <cstring>

namespace sound {
namespace {
namespace fs = std::filesystem;
constexpr int kPart = core::kVoicePart, kWarm = 94;            // разгон перед куском — 3 с
constexpr int kDown = 3, kTaps = 480;                          // 48 → 16 кГц: верх до 7,7 кГц цел, шипящие на нём и держатся
constexpr double kAnswer = 60000;                              // дольше помощник молчать не может
constexpr char kMark[8] = {'L', 'A', 'S', 'R', 'E', 'C', 'H', '1'};

std::mutex g_lock;
fs::path g_helper;
fs::path helper() {
    std::lock_guard g(g_lock);
    if (!g_helper.empty()) return g_helper;
    wchar_t s[32768];
    GetModuleFileNameW(nullptr, s, DWORD(std::size(s)));
    return fs::path(s).parent_path() / L"LasSubbik2Neuro.exe";
}

// Фильтр перед прореживанием: всё выше 8 кГц иначе завернулось бы вниз
const std::array<float, kTaps * 2 + 1> &filter() {
    static const auto h = [] {
        std::array<float, kTaps * 2 + 1> r;
        double sum = 0;
        for (int i = -kTaps; i <= kTaps; ++i) {
            const double x = i * 3.14159265358979 * 7870 / 24000, w = .42 + .5 * std::cos(3.14159265358979 * i / (kTaps + 1)) + .08 * std::cos(2 * 3.14159265358979 * i / (kTaps + 1));
            sum += r[std::size_t(i + kTaps)] = float((i ? std::sin(x) / x : 1) * w);
        }
        for (float &x : r) x = float(x / sum);
        return r;
    }();
    return h;
}

class Helper {
public:
    bool start() {
        Handle hisIn, hisOut;
        if (!CreatePipe(&hisIn.h, &m_to.h, nullptr, 1 << 20) || !CreatePipe(&m_from.h, &hisOut.h, nullptr, 1 << 16)) return false;
        m_process = launch(helper().wstring(), L"--speech " + hex(hisIn.h) + L" " + hex(hisOut.h), {hisIn.h, hisOut.h}, nullptr, BELOW_NORMAL_PRIORITY_CLASS);
        return m_process.h != nullptr;
    }
    ~Helper() { if (m_process.h) TerminateProcess(m_process.h, 0); }
    // n кусков по 512 отсчётов; ложь — упал, завис или остановлено
    template <class Stop> bool ask(const std::vector<float> &s, std::vector<float> &answer, Stop stopped) {
        const std::int32_t n = std::int32_t(s.size() / 512);
        answer.resize(std::size_t(n));
        DWORD done = 0;
        if (!WriteFile(m_to.h, &n, sizeof n, &done, nullptr)) return false;
        // Труба меньше вопроса: помощник вычитывает её сразу, ответ же приходит только целиком
        const char *p = reinterpret_cast<const char *>(s.data());
        for (std::size_t left = s.size() * sizeof(float); left; left -= done, p += done) if (!WriteFile(m_to.h, p, DWORD(std::min<std::size_t>(left, 1 << 16)), &done, nullptr) || !done) return false;
        char *to = reinterpret_cast<char *>(answer.data());
        const std::uint64_t limit = GetTickCount64() + std::uint64_t(kAnswer);
        for (std::size_t left = answer.size() * sizeof(float); left;) {
            DWORD there = 0;
            if (!PeekNamedPipe(m_from.h, nullptr, 0, nullptr, &there, nullptr)) return false;
            if (!there) { if (stopped() || GetTickCount64() > limit) return false; Sleep(1); continue; }
            if (!ReadFile(m_from.h, to, DWORD(std::min<std::size_t>(left, there)), &done, nullptr) || !done) return false;
            to += done;
            left -= done;
        }
        return true;
    }

private:
    Handle m_to, m_from, m_process;
};

// Моно, 16 кГц: count отсчётов, первый — на месте from файла (отсчёты 48 кГц)
std::vector<float> thin(ClipFile &f, core::Channels channels, std::int64_t from, int count) {
    const int n = count * kDown + kTaps * 2 + 1;
    std::vector<float> s(std::size_t(n) * 2), mono(static_cast<std::size_t>(n)), r(static_cast<std::size_t>(count));
    from -= kTaps;
    const int skip = int(std::clamp<std::int64_t>(-from, 0, n));           // до начала файла — тишина
    f.read(from + skip, s.data() + skip * 2, n - skip);
    core::takeChannels(channels, s.data(), n);
    for (int i = 0; i < n; ++i) mono[std::size_t(i)] = (s[std::size_t(i) * 2] + s[std::size_t(i) * 2 + 1]) / 2;
    const auto &h = filter();
    for (std::size_t k = 0; k < r.size(); ++k) {
        const float *x = mono.data() + k * kDown;
        __m128 sum = _mm_setzero_ps();
        for (std::size_t i = 0; i + 1 < h.size(); i += 4) sum = _mm_add_ps(sum, _mm_mul_ps(_mm_loadu_ps(x + i), _mm_loadu_ps(h.data() + i)));
        alignas(16) float four[4];
        _mm_store_ps(four, sum);
        r[k] = four[0] + four[1] + four[2] + four[3] + x[h.size() - 1] * h.back();
    }
    return r;
}
// Кусок звука для помощника, с разгоном
std::vector<float> listen(ClipFile &f, core::Channels channels, std::int64_t part) {
    return thin(f, channels, (part * kPart - kWarm) * core::kVoiceStep, (kPart + kWarm) * 512);
}
}  // namespace

SpeechStore::SpeechStore(std::shared_ptr<const EditStore> edits) : m_edits(std::move(edits)), m_thread([this](std::stop_token s) { run(s); }) {}
SpeechStore::~SpeechStore() { m_thread.request_stop(); m_wake.notify_all(); }
void SpeechStore::setHelper(fs::path exe) { std::lock_guard g(g_lock); g_helper = std::move(exe); }

void SpeechStore::setFolder(const fs::path &folder, std::function<void()> make) {
    {
        std::lock_guard g(m_lock);
        m_make = std::move(make);
        if (folder == m_folder) return;
        m_folder = folder;
        m_looked.clear();
        m_given.clear();
        ++m_turn;
    }
    m_wake.notify_all();
}

std::vector<SpeechStore::Job> SpeechStore::jobsOf(const core::Project &p, const core::Id &only) {
    std::vector<Job> r;
    // Составной на ведущей дорожке: речь — на всех звуковых дорожках внутри него
    const std::function<void(const core::Project &, const std::set<core::Id> &)> look = [&](const core::Project &q, const std::set<core::Id> &tracks) {
        if (tracks.empty()) return;
        q.each<core::Clip>([&](const core::Clip &c) {
            if (!tracks.contains(c.track) || c.off) return;
            const auto m = q.get<core::Media>(c.media);
            if (!m) return;
            if (const auto in = core::contentOf(q, m->id)) {
                std::set<core::Id> all;
                in->each<core::Track>([&](const core::Track &t) { if (t.type == int(core::TrackType::Audio) && !t.muted) all.insert(t.id); });
                return look(*in, all);
            }
            const core::Span parts = core::voiceParts(c, *m);
            if (parts.from < parts.to) r.push_back({core::voiceKey(*m, c), *m, c, parts});
        });
    };
    const auto leads = [&](const core::Project &q) { std::set<core::Id> s; q.each<core::Track>([&](const core::Track &t) { if (const auto l = core::leadOf(q, t); l && !l->muted) s.insert(l->id); }); look(q, s); };
    if (only) look(p, {only});
    else {
        leads(p);
        p.each<core::Media>([&](const core::Media &m) { if (const auto in = core::contentOf(p, m.id)) leads(*in); });      // приглушение внутри составных
    }
    std::sort(r.begin(), r.end(), [](const Job &a, const Job &b) { return a.clip.start < b.clip.start; });
    return r;
}

bool SpeechStore::ready(const Job &j) const {
    if (m_silent.contains(j.key + j.media.path)) return true;
    const auto v = m_voices.find(j.key);
    if (v == m_voices.end()) return false;
    for (std::int64_t i = j.parts.from; i < j.parts.to; ++i) if (!v->second->has(i)) return false;
    return true;
}

void SpeechStore::want(const core::Project &p) {
    auto jobs = jobsOf(p);
    // «Что в звуке» — после приглушения: оно слышно сразу
    std::vector<Job> more;
    for (const core::Unheard &u : core::unheard(p)) {
        const core::Clip c = core::opening(*u.media, u.stream);
        more.push_back({core::voiceKey(*u.media, c), *u.media, c, core::voiceParts(c, *u.media), true});
    }
    {
        std::lock_guard g(m_lock);
        for (Job &j : more) if (!m_given.contains(j.key) && !ready(j)) jobs.push_back(std::move(j));
        if (jobs.empty() && m_jobs.empty()) return;
        m_jobs = std::move(jobs);
        m_failed.clear();
        m_silent.clear();                          // вдруг файл вернули на место
        ++m_turn;
    }
    m_wake.notify_all();
}

std::shared_ptr<const core::Voice> SpeechStore::find(const core::Media &m, const core::Clip &c) const {
    const std::string key = core::voiceKey(m, c);
    std::lock_guard g(m_lock);
    const auto i = m_voices.find(key);
    if (i == m_voices.end()) return nullptr;
    // Пока не найдено всё, клип не приглушает: иначе музыка прыгала бы по мере поиска
    const core::Span need = core::voiceParts(c, m);
    for (std::int64_t k = need.from; k < need.to; ++k) if (!i->second->has(k)) return nullptr;
    return i->second;
}

std::optional<double> SpeechStore::share(const core::Media &m, int stream) const {
    const core::Clip c = core::opening(m, stream);
    const auto v = find(m, c);
    return v ? std::optional(core::speechShare(*v, c)) : std::nullopt;
}

SpeechStore::State SpeechStore::state(const core::Project &p, const core::Id &lead) const {
    const auto jobs = jobsOf(p, lead);
    std::lock_guard g(m_lock);
    bool lost = false;
    for (const Job &j : jobs) if (!ready(j)) { if (!m_failed.contains(j.key)) return State::Working; lost = true; }
    return lost ? State::Lost : State::Ready;
}

SpeechStore::Waited SpeechStore::finish(const core::Project &p, std::stop_token stop, const Progress &progress) {
    const auto jobs = jobsOf(p);
    double all = 0;
    for (const Job &j : jobs) all += double(j.parts.to - j.parts.from);
    if (jobs.empty()) return Waited::Done;
    {
        std::lock_guard g(m_lock);
        m_urgent.insert(m_urgent.end(), jobs.begin(), jobs.end());
        for (const Job &j : jobs) m_failed.erase(j.key);
        ++m_turn;
    }
    m_wake.notify_all();
    Waited r = Waited::Done;
    for (;; Sleep(5)) {
        double done = 0;
        bool whole = true, bad = false;
        {
            std::lock_guard g(m_lock);
            for (const Job &j : jobs) {
                if (ready(j)) { done += double(j.parts.to - j.parts.from); continue; }
                whole = false;
                bad = bad || m_failed.contains(j.key);
                if (const auto v = m_voices.find(j.key); v != m_voices.end()) for (std::int64_t i = j.parts.from; i < j.parts.to; ++i) done += v->second->has(i);
            }
        }
        if (progress) progress(done / all);
        if (whole) break;
        if (bad) { r = Waited::Failed; break; }
        if (stop.stop_requested()) { r = Waited::Stopped; break; }
    }
    std::lock_guard g(m_lock);
    for (const Job &j : jobs) if (const auto i = std::find_if(m_urgent.begin(), m_urgent.end(), [&](const Job &x) { return x.key == j.key && x.clip.id == j.clip.id; }); i != m_urgent.end()) m_urgent.erase(i);
    return r;
}

void SpeechStore::load(const Job &j) {
    fs::path file;
    {
        std::lock_guard g(m_lock);
        if (m_folder.empty() || !m_looked.insert(j.key).second) return;
        file = m_folder / (j.key + ".rech");
    }
    std::string s;
    if (core::readFile(file, s) != core::Error::None || s.size() < sizeof kMark || std::memcmp(s.data(), kMark, sizeof kMark)) return;
    // Номер куска и 960 чисел, и так до конца
    constexpr std::size_t one = 4 + kPart * 2;
    std::lock_guard g(m_lock);
    auto v = std::make_shared<core::Voice>();
    if (const auto i = m_voices.find(j.key); i != m_voices.end()) *v = *i->second;
    for (std::size_t at = sizeof kMark; at + one <= s.size(); at += one) {
        std::uint32_t n;
        std::memcpy(&n, s.data() + at, 4);
        if (n > 1 << 20) break;
        auto part = std::make_shared<std::vector<std::uint16_t>>(std::size_t(kPart));
        std::memcpy(part->data(), s.data() + at + 4, kPart * 2);
        if (v->parts.size() <= n) v->parts.resize(n + 1);
        v->parts[n] = std::move(part);
    }
    m_voices[j.key] = std::move(v);
}

void SpeechStore::store(const std::string &key) {
    fs::path folder;
    std::function<void()> make;
    std::shared_ptr<const core::Voice> v;
    {
        std::lock_guard g(m_lock);
        folder = m_folder;
        make = m_make;
        v = m_voices[key];
    }
    if (folder.empty() || !v) return;
    std::string s(kMark, sizeof kMark);
    for (std::uint32_t i = 0; i < v->parts.size(); ++i) if (v->parts[i]) {
        s.append(reinterpret_cast<const char *>(&i), 4);
        s.append(reinterpret_cast<const char *>(v->parts[i]->data()), kPart * 2);
    }
    if (make) make();
    std::error_code ec;
    if (fs::is_directory(folder, ec)) core::writeFile(folder / (key + ".rech"), s);
}

void SpeechStore::run(std::stop_token stop) {
    int seen = 0, falls = 0;
    std::unique_ptr<Helper> helper;
    std::unique_ptr<ClipFile> file;
    std::string opened;                            // чей файл открыт
    std::set<std::string> fresh;                   // найдено, но ещё не записано
    for (;;) {
        Job job;
        std::int64_t part = -1;
        std::vector<Job> all;
        {
            std::unique_lock g(m_lock);
            const auto idle = [&] { return m_turn == seen; };
            if (idle()) {
                if (!fresh.empty()) { g.unlock(); for (const auto &k : fresh) store(k); fresh.clear(); g.lock(); }
                // Работа кончилась: помощник не нужен, но правки часто идут подряд
                if (helper && !m_wake.wait_for(g, stop, std::chrono::seconds(5), [&] { return !idle(); })) { helper.reset(); file.reset(); opened.clear(); }
                if (!m_wake.wait(g, stop, [&] { return !idle(); })) break;
            }
            seen = m_turn;
            all = m_urgent;
            all.insert(all.end(), m_jobs.begin(), m_jobs.end());
        }
        for (const Job &j : all) load(j);
        for (;;) {                                 // по куску, пока список не сменился
            {
                std::lock_guard g(m_lock);
                if (m_turn != seen || stop.stop_requested()) break;
                part = -1;
                for (const Job &j : all) {
                    if (ready(j) || m_failed.contains(j.key)) continue;
                    const auto v = m_voices.find(j.key);
                    part = j.parts.from;
                    while (v != m_voices.end() && v->second->has(part)) ++part;
                    job = j;
                    break;
                }
            }
            if (part < 0) { if (onChange && !all.empty()) onChange(); break; }
            if (opened != job.key + job.media.path) {
                file = std::make_unique<ClipFile>();
                opened = job.key + job.media.path;
                if (!file->open(job.media, job.clip, m_edits, true)) {
                    std::lock_guard g(m_lock);
                    m_silent.insert(opened);
                    opened.clear();
                    continue;
                }
            }
            const auto samples = listen(*file, job.clip.channels, part);
            std::vector<float> answer;
            if (!helper) { helper = std::make_unique<Helper>(); if (!helper->start()) helper.reset(); }
            if (!helper || !helper->ask(samples, answer, [&] { return stop.stop_requested(); })) {
                helper.reset();
                if (stop.stop_requested()) break;
                if (++falls < 3) continue;         // вдруг случайность
                falls = 0;
                core::warn("speech.helper");
                std::lock_guard g(m_lock);
                m_failed.insert(job.key);
                if (job.only) m_given.insert(job.key);
                continue;
            }
            falls = 0;
            auto got = std::make_shared<std::vector<std::uint16_t>>(std::size_t(kPart));
            for (int i = 0; i < kPart; ++i) (*got)[std::size_t(i)] = std::uint16_t(std::lround(std::clamp(double(answer[std::size_t(i + kWarm)]), 0., 1.) * 65535));
            bool whole;
            {
                std::lock_guard g(m_lock);
                auto &slot = m_voices[job.key];
                auto v = slot ? std::make_shared<core::Voice>(*slot) : std::make_shared<core::Voice>();
                if (std::int64_t(v->parts.size()) <= part) v->parts.resize(std::size_t(part) + 1);
                v->parts[std::size_t(part)] = std::move(got);
                slot = std::move(v);
                fresh.insert(job.key);
                whole = ready(job);
            }
            if (whole) { store(job.key); fresh.erase(job.key); if (onChange) onChange(); }
        }
        if (stop.stop_requested()) break;
    }
    for (const auto &k : fresh) store(k);          // закрываемся: найденное не пропадёт
}

// ---------------------------------------------------------------- речь для распознавания

struct FileSpeech::Impl { core::Media media; core::Clip clip; ClipFile file; };
FileSpeech::FileSpeech() : d(std::make_unique<Impl>()) {}
FileSpeech::~FileSpeech() = default;

bool FileSpeech::open(const core::Media &m) {
    d = std::make_unique<Impl>();
    d->media = m;
    d->clip.stream = 1;                            // первая звуковая дорожка файла, без разовых эффектов
    d->clip.length = m.duration;
    return d->file.open(m, d->clip, {}, true);
}

std::vector<float> FileSpeech::read(std::int64_t from, std::int64_t to, std::stop_token stop) {
    constexpr std::int64_t kOnce = 10 * kHeardRate;
    std::vector<float> r;
    r.reserve(std::size_t(std::max<std::int64_t>(0, to - from)));
    for (std::int64_t a = from; a < to && !stop.stop_requested(); a += kOnce) {
        const auto x = thin(d->file, core::Channels::Both, a * kDown, int(std::min(kOnce, to - a)));
        r.insert(r.end(), x.begin(), x.end());
    }
    return r;
}

std::optional<core::Spans> FileSpeech::find(std::int64_t from, std::int64_t to, std::stop_token stop, const std::function<void(double)> &progress) {
    constexpr std::int64_t kUnit = core::kFlicks / kHeardRate, kShort = kHeardRate / 4;
    core::Clip c = d->clip;
    c.in = from * kUnit;
    c.length = (to - from) * kUnit;
    const core::Span parts = core::voiceParts(c, d->media);
    core::Voice v;
    v.parts.resize(std::size_t(std::max<std::int64_t>(0, parts.to)));
    std::unique_ptr<Helper> helper;
    int falls = 0;
    for (std::int64_t i = parts.from; i < parts.to;) {
        std::vector<float> answer;
        if (!helper) { helper = std::make_unique<Helper>(); if (!helper->start()) helper.reset(); }
        if (stop.stop_requested()) return {};
        if (!helper || !helper->ask(listen(d->file, core::Channels::Both, i), answer, [&] { return stop.stop_requested(); })) {
            helper.reset();
            if (stop.stop_requested() || ++falls == 3) return {};
            continue;
        }
        auto got = std::make_shared<std::vector<std::uint16_t>>(std::size_t(kPart));
        for (int k = 0; k < kPart; ++k) (*got)[std::size_t(k)] = std::uint16_t(std::lround(std::clamp(double(answer[std::size_t(k + kWarm)]), 0., 1.) * 65535));
        v.parts[std::size_t(i)] = std::move(got);
        ++i;
        falls = 0;
        if (progress) progress(double(i - parts.from) / double(parts.to - parts.from));
    }
    core::Spans r;
    // Короче четверти секунды — щелчок, а не слово: так у самой Silero
    for (const core::Span &s : core::spoken(v, c, 50)) if (const core::Span x{s.from / kDown, s.to / kDown}; x.to - x.from >= kShort) r.push_back(x);
    return r;
}

}  // namespace sound
