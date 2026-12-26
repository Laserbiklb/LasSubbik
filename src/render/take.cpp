#include "take.h"
#include "compound.h"
#include "decor.h"
#include "engine.h"
#include "files.h"
#include "fitmark.h"
#include <algorithm>
#include <atomic>

namespace render {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
namespace {
bool there(const fs::path &p) { std::error_code ec; return fs::exists(p, ec); }
bool lies(const core::Media &m) { return there(core::realPath(m.path)); }
fs::path numbered(const fs::path &p, int n) { return p.parent_path() / fs::path(p.stem().wstring() + L" (" + std::to_wstring(n) + L")" + p.extension().wstring()); }

// Что стереть, если программа упадёт. Пометка открыта, пока идёт рендер: по этому видно, что он жив
class Mark {
public:
    Mark(const fs::path &temp, const std::vector<fs::path> &files) {
        static std::atomic<int> count{0};
        const std::wstring own = std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++count);
        m_path = temp / (L"render-" + own + L".todo");
        m_h = CreateFileW(m_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (m_h == INVALID_HANDLE_VALUE) return;
        std::string s;
        for (const fs::path &f : files) s += core::toUtf8(f) + "\n";
        DWORD n = 0;
        WriteFile(m_h, s.data(), DWORD(s.size()), &n, nullptr);
        FlushFileBuffers(m_h);
    }
    ~Mark() {
        if (m_h == INVALID_HANDLE_VALUE) return;
        CloseHandle(m_h);
        std::error_code ec;
        fs::remove(m_path, ec);
    }
    Mark(const Mark &) = delete;
    Mark &operator=(const Mark &) = delete;

private:
    fs::path m_path;
    HANDLE m_h = INVALID_HANDLE_VALUE;
};

// Пока идёт рендер, компьютер не засыпает; экран гаснуть может
struct Awake {
    Awake() { SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED); }
    ~Awake() { SetThreadExecutionState(ES_CONTINUOUS); }
    Awake(const Awake &) = delete;
    Awake &operator=(const Awake &) = delete;
};

bool oldDisk(const fs::path &file) {                       // FAT32 не хранит файлы от 4 ГБ
    wchar_t root[MAX_PATH]{}, kind[32]{};
    return GetVolumePathNameW(file.c_str(), root, MAX_PATH) && GetVolumeInformationW(root, nullptr, 0, nullptr, nullptr, nullptr, kind, 32) && !wcsncmp(kind, L"FAT", 3);
}
}  // namespace

bool soundsIn(const core::Project &p) {
    bool any = false;
    p.each<core::Clip>([&](const core::Clip &c) { const auto t = p.get<core::Track>(c.track); any = any || (t && t->type == int(core::TrackType::Audio)) || (core::isCompound(p, c) && core::soundInside(p, c.media)); });
    return any;
}

void sweepTemps(const fs::path &temp) {
    std::error_code ec;
    std::vector<fs::path> marks;
    for (fs::directory_iterator i(temp, ec), end; !ec && i != end; i.increment(ec)) {
        const std::wstring n = i->path().filename().wstring();
        if (n.starts_with(L"render-") && n.ends_with(L".todo")) marks.push_back(i->path());
    }
    for (const fs::path &m : marks) {
        // Чужой рендер ещё идёт — пометка открыта, и на запись её не дают
        const HANDLE h = CreateFileW(m.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        CloseHandle(h);
        std::string s;
        if (core::readFile(m, s) != core::Error::None) continue;
        bool clean = true;
        for (std::size_t at = 0, end; (end = s.find('\n', at)) != std::string::npos; at = end + 1) {
            const fs::path f = core::fromUtf8(std::string_view(s).substr(at, end - at));
            const std::wstring n = f.filename().wstring();
            // Стирается только то, что создаёт рендер
            if (!n.ends_with(L".part") && !(f.parent_path() == temp && n.starts_with(L"render-"))) continue;
            fs::remove(f, ec);
            clean = clean && !there(f);
        }
        if (clean) fs::remove(m, ec);
    }
}

fs::path settle(const fs::path &part, const fs::path &to, bool replace, const std::function<bool(const fs::path &)> &used, Renamed &why) {
    why = Renamed::No;
    const auto move = [&](const fs::path &where, DWORD how) { return MoveFileExW(part.c_str(), where.c_str(), how | MOVEFILE_WRITE_THROUGH) != 0; };
    for (int tries = 0; tries < 10; ++tries) {
        if (tries) std::this_thread::sleep_for(std::chrono::milliseconds(200));    // новый файл на миг открывает антивирус
        const bool inside = used && there(to) && used(to);
        if (!inside && move(to, 0)) { why = Renamed::No; return to; }
        if (!inside && replace && there(to) && move(to, MOVEFILE_REPLACE_EXISTING)) { why = Renamed::No; return to; }
        if (!there(to)) continue;                          // занят не прежний файл, а новый
        why = inside ? Renamed::Used : replace ? Renamed::Busy : Renamed::Appeared;
        if (replace && !inside && tries < 3) continue;     // прежний мог быть занят на миг
        for (int n = 2; n < 100; ++n) if (const fs::path p = numbered(to, n); move(p, 0)) return p;
    }
    return {};
}

TakeResult takeAll(const TakeJob &job, std::stop_token stop) {
    const Awake awake;
    const double begun = engine::nowMs();
    TakeResult r;
    r.file = job.to;
    const auto set = job.project.settings();
    FilmJob film;
    film.project = job.project;
    film.setup = job.setup;
    film.frame = core::renderFrame(job.setup.size, set->width, set->height);
    film.clock = core::renderClock(job.project, job.setup, job.span);
    film.indexes = job.indexes;
    film.wait = job.wait;
    film.coder = job.coder;
    if (const core::Cover c = core::coverOf(job.project); c.on && !job.span.part) {
        const auto m = job.project.get<core::Media>(c.media);
        if (m && lies(*m)) film.cover = core::realPath(m->path);
        else r.noCover = true;
    }
    // Рядом с готовым файлом. Чужой .part не трогаем: это может быть готовый ролик, который не получил имени
    film.to = job.to;
    film.to += L".part";
    for (int n = 2; there(film.to); ++n) { film.to = job.to; film.to += L"." + std::to_wstring(n) + L".part"; }
    static std::atomic<int> count{0};
    const fs::path voice = job.temp / (L"render-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++count) + L".f32");
    std::error_code ec;
    fs::create_directories(job.temp, ec);
    const Mark mark(job.temp, {film.to, voice, fs::path(voice) += L".raw"});

    // Какие исходники были на месте: пропавший раньше — чёрное и тишина, на это уже согласились
    std::map<core::Id, core::Media> had;
    const core::Project whole = core::everythingOf(job.project);
    whole.each<core::Clip>([&](const core::Clip &c) {
        const auto m = whole.get<core::Media>(c.media);
        if (m && !m->path.empty() && !had.contains(m->id) && lies(*m)) had.emplace(m->id, *m);
    });
    const auto gone = [&](const core::Media &m) { if (lies(m)) return false; r.source = m.path; return true; };
    const auto anyGone = [&] { return std::any_of(had.begin(), had.end(), [&](const auto &m) { return gone(m.second); }); };
    film.lost = [&](const core::Id &id) { const auto i = had.find(id); return i != had.end() && gone(i->second); };

    core::RenderPace pace;
    TakeNow now;
    now.all = film.all();
    const auto tell = [&](TakeStep step) { now.step = step; if (job.progress) job.progress(now); };
    const auto done = [&](TakeFail f) {
        std::error_code e;
        fs::remove(voice, e);
        if (f != TakeFail::None && f != TakeFail::Name) fs::remove(film.to, e);
        r.fail = stop.stop_requested() && f != TakeFail::None && f != TakeFail::Name ? TakeFail::Stopped : f;
        r.seconds = (engine::nowMs() - begun) / 1000;
        return r;
    };

    if (stop.stop_requested()) return done(TakeFail::Stopped);
    tell(TakeStep::Sound);
    if (r.sounded = soundsIn(job.project); r.sounded) {
        SoundJob s;
        s.project = job.project;
        // Добавленные файлы, которым ещё не поставлена громкость: в ролик она попадает сейчас
        const auto fits = job.fits ? job.fits : std::make_shared<sound::FitStore>();
        // и внутри составных тоже
        core::Project all = core::everythingOf(job.project);
        const core::FitWait wait = core::fitWaiting(all);
        for (const auto &[import, files] : wait.media) {
            std::map<core::Id, std::optional<core::FitSound>> ready;
            for (const core::Id &id : files) {
                const auto m = all.get<core::Media>(id);
                if (!m || !lies(*m)) continue;             // пропавший молчит
                now.sound = sound::Doing::Fit;
                tell(TakeStep::Sound);
                const sound::Fitted f = fits->of(*m, stop);
                using F = sound::Fitted::Result;
                if (f.result == F::Stopped) return done(TakeFail::Stopped);
                if (f.result == F::Broken) r.unfit.push_back(m->path);
                if (f.result == F::Done) { ready[id] = core::FitSound{f.clip.volume, f.clip.sounds}; r.fitted.insert(import); }
            }
            all = core::withFit(std::move(all), import, ready);
        }
        if (!r.fitted.empty()) s.project = core::viewOf(all, job.project.at);
        now.sound = sound::Doing::Mix;
        s.from = film.clock.from;
        s.samples = samplesOf(film.clock);
        s.norm = job.setup.norm;
        s.to = voice;
        s.have = job.have;
        s.have.doing = [&](sound::Doing d) { now.sound = d; tell(TakeStep::Sound); };
        r.sound = makeSound(s, stop);
        if (r.sound.fail != SoundFail::None && r.sound.fail != SoundFail::Stopped && anyGone()) return done(TakeFail::Source);
        switch (r.sound.fail) {
        case SoundFail::None: break;
        case SoundFail::Stopped: return done(TakeFail::Stopped);
        case SoundFail::Plugin: return done(TakeFail::Plugin);
        case SoundFail::Speech: return done(TakeFail::Speech);
        case SoundFail::Disk: r.file = voice; return done(TakeFail::Disk);
        case SoundFail::Full: r.file = voice; return done(TakeFail::Full);
        }
        if (!r.sound.without.empty() && job.agree && !job.agree(r.sound.without, stop)) return done(TakeFail::Stopped);
        if (anyGone()) return done(TakeFail::Source);      // вместо пропавшего файла в звук легла тишина
        film.sound = voice;
        film.samples = s.samples;
    }

    film.progress = [&](std::int64_t n) {
        now.done = n;
        pace.add(engine::nowMs() / 1000, double(n) / double(std::max<std::int64_t>(1, now.all)));
        now.percent = pace.percent();
        now.left = pace.left();
        tell(n < now.all ? TakeStep::Film : TakeStep::Finish);
    };
    now.done = 0;
    tell(TakeStep::Film);
    const double t0 = engine::nowMs();
    bool lostCard = false;
    if (const auto o = originalOf(job.project, job.setup, job.span, *job.indexes, stop)) {
        r.film = job.copy(film, *o, stop);
        r.copied = r.film.fail == FilmFail::None;
        if (r.film.fail == FilmFail::Encoder) {
            // Не сошлось — обычный рендер. Просили процессор, а ffmpeg.exe нет — сначала пробует видеокарта
            if (film.setup.cpu && !cpuCan(film.setup.codec) && film.coder.empty()) film.setup.cpu = false;
            ++r.restarts;
            pace.restart();
            now.done = 0;
            now.left.reset();
            tell(TakeStep::Film);
        }
    }
    const bool closed = r.copied || (r.film.fail != FilmFail::None && r.film.fail != FilmFail::Encoder);      // место кончилось или остановили: заново незачем
    while (!closed) {
        if (stop.stop_requested()) { r.film.fail = FilmFail::Stopped; break; }
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        if (!job.device || !job.device(device, context) || !device) return done(TakeFail::Device);
        film.device = device.Get();
        film.context = context.Get();
        r.film = job.film(film, stop);
        if (r.film.noCover) { r.noCover = true; film.cover.clear(); now.all = film.all(); }
        FilmFail f = r.film.fail;
        if (f == FilmFail::None || f == FilmFail::Stopped) break;
        if (device->GetDeviceRemovedReason() != S_OK) f = FilmFail::Device;
        bool again = false;
        if (f == FilmFail::Device && !lostCard) again = lostCard = true;       // видеодрайвер перезапустился: один раз сначала
        const bool coder = f == FilmFail::NoMaker || f == FilmFail::Encoder;
        if (coder && !film.setup.cpu && !core::renderCpuOnly(film.setup.codec)) {
            if (!cpuCan(film.setup.codec) && film.coder.empty() && job.fetch) {
                const auto got = job.fetch(stop);
                if (!got) return done(TakeFail::Stopped);
                film.coder = *got;
            }
            if (cpuCan(film.setup.codec) || !film.coder.empty()) { again = film.setup.cpu = true; r.cpuInstead = !job.setup.cpu; }
            else r.cpuCould = true;
        }
        if (!again || stop.stop_requested()) { r.film.fail = f; break; }
        ++r.restarts;
        pace.restart();
        now.done = 0;
        now.left.reset();
        tell(TakeStep::Film);
    }
    r.cardInstead = job.setup.cpu && !film.setup.cpu;
    r.filmed = (engine::nowMs() - t0) / 1000;
    for (const auto &[id, n] : r.film.damaged) if (const auto m = whole.get<core::Media>(id)) r.damaged.emplace_back(m->path, n);
    switch (r.film.fail) {
    case FilmFail::None: break;
    case FilmFail::Stopped: return done(TakeFail::Stopped);
    case FilmFail::NoMaker: case FilmFail::Encoder: return done(TakeFail::Encoder);
    case FilmFail::Disk: case FilmFail::Full:
        if (r.film.bytes >= (4ull << 30) - (32ull << 20) && oldDisk(job.to)) return done(TakeFail::TooBig);
        return done(r.film.fail == FilmFail::Full ? TakeFail::Full : TakeFail::Disk);
    case FilmFail::Device: return done(TakeFail::Device);
    case FilmFail::Erase: return done(TakeFail::Erase);
    case FilmFail::Source: return done(TakeFail::Source);
    case FilmFail::Stuck: return done(anyGone() ? TakeFail::Source : TakeFail::Stuck);
    }
    tell(TakeStep::Finish);
    // Кадры готовы — дальше остановка уже не действует: это доли секунды
    r.file = settle(film.to, job.to, job.replace, job.used, r.renamed);
    if (r.file.empty()) { r.file = film.to; return done(TakeFail::Name); }
    now.percent = 100;
    now.left = 0;
    tell(TakeStep::Finish);
    return done(TakeFail::None);
}

}  // namespace render
