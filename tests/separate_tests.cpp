// Файлы голоса и фона: сумма равна исходному звуку до бита, громкое — в WAV, остановка, перенос; как это звучит в просмотре и рендере.
#include "files.h"
#include "fit.h"
#include "mixer.h"
#include "separate.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace sound;
using core::kFlicks;
using Wave = std::vector<float>;
static fs::path dir;
static constexpr std::int64_t kHz = 48000;

static Wave noise(double seconds, unsigned seed, float loud) { std::mt19937 g(seed); std::uniform_real_distribution<float> d(-loud, loud); Wave w(std::size_t(seconds * double(kHz)) * 2); for (float &x : w) x = d(g); return w; }
static fs::path wav(const char *name, const Wave &w) { const fs::path p = dir / core::fromUtf8(name); WavWriter f; f.create(p, 48000, 2); f.add(w.data(), std::int64_t(w.size() / 2)); f.close(); return p; }
static Wave read(const fs::path &p, std::int64_t frames) { media::Sound s; Wave w(std::size_t(frames) * 2); if (s.open(p) != media::Fail::None || !s.read(0, w.data(), int(frames))) return {}; return w; }
static core::Project film(const fs::path &file, double seconds, double in, double length) {
    core::Project p;
    core::Track t; t.id = {1, 1}; t.type = 1; t.main = true; p.put(t);
    core::Media m; m.id = {2, 1}; m.type = 1; m.path = core::toUtf8(file); m.duration = std::int64_t(seconds * double(kFlicks)); p.put(m);
    core::Clip c; c.id = {3, 1}; c.track = t.id; c.media = m.id; c.in = std::int64_t(in * double(kFlicks)); c.length = std::int64_t(length * double(kFlicks)); p.put(c);
    return p;
}
// «Голос» — треть звука
static const VoiceOf third = [](std::int64_t length, const SplitRead &get, const SplitWrite &put, const EditStore::Progress &say) {
    Wave s(9000 * 2);
    for (std::int64_t at = 0; at < length;) { const int n = int(std::min<std::int64_t>(9000, length - at)); if (!get(at, s.data(), n)) return false; for (float &x : s) x /= 3; if (!put(s.data(), n)) return false; at += n; say(double(at) / double(length)); }
    return true;
};
static Wave mixed(const core::Project &p, double from, double seconds, bool film_, std::shared_ptr<const EditStore> store = {}) {
    Mixer m(film_);
    m.edits = std::move(store);
    m.setProject(p);
    Wave s(std::size_t(seconds * double(kHz)) * 2);
    for (std::size_t i = 0; i < s.size(); i += 960) m.mix(std::int64_t(from * double(kHz)) + std::int64_t(i / 2), s.data() + i, int(std::min<std::size_t>(480, (s.size() - i) / 2)));
    return s;
}
static double differ(const Wave &a, const Wave &b, std::size_t shift = 0) { double r = 0; for (std::size_t i = 0; i < a.size() && i + shift < b.size(); ++i) r = std::max(r, double(std::abs(a[i] - b[i + shift]))); return r; }
static int count(const fs::path &d) { int n = 0; std::error_code ec; for (fs::directory_iterator it(d, ec), end; !ec && it != end; ++it) ++n; return n; }

int main() {
    std::system("chcp 65001 >nul");
    dir = fs::temp_directory_path() / core::fromUtf8("lassubbik-голос-" + core::Id::make().text());
    fs::create_directories(dir);
    core::setDataFolder(dir / "data");
    const fs::path folder = dir / "data" / "audio" / "separated";
    const Wave quiet = noise(40, 1, .9f);
    const fs::path file = wav("ролик.wav", quiet);
    const core::Project p = film(file, 40, 14, 6);
    const auto job = core::splitJob(p, {3, 1});
    CHECK(job && job->part == core::Span{4 * kHz, 30 * kHz});
    if (!job) return 1;
    double last = 0;
    bool grows = true;
    int marked = 0;
    const Separated s = separate(*job, folder, third, {}, [&](double v) { grows = grows && v >= last; last = v; }, [&] { ++marked; });
    CHECK(s.result == Baked::Done && !s.wide && grows && last == 1 && marked == 1 && count(folder) == 2 && s.files.voice.ends_with(" голос.flac") && s.files.back.ends_with(" фон.flac"));
    const Wave voice = read(core::realPath(s.files.voice), 26 * kHz), back = read(core::realPath(s.files.back), 26 * kHz);
    CHECK(!voice.empty() && !back.empty());
    // Голос и фон вместе — исходный звук, округлённый до 24 бит
    int wrong = 0;
    for (std::size_t i = 0; i < voice.size(); ++i) {
        const auto bits = [](float x) { return std::llround(double(x) * 8388608); };
        wrong += bits(voice[i]) + bits(back[i]) != bits(quiet[i + std::size_t(4 * kHz) * 2]) || std::abs(voice[i] - quiet[i + std::size_t(4 * kHz) * 2] / 3) > 2e-7;
    }
    CHECK(wrong == 0);

    // На таймлайне: на месте звука — фон, дорожка голоса молчит
    core::Project q = p;
    core::Id track;
    CHECK(core::placeSplit(q, *job, s.files, track, "Голос (оригинал)"));
    core::Project loud = q;
    { core::Track t = *q.get<core::Track>(track); t.muted = false; loud.put(t); }
    for (const bool ready : {false, true}) {
        CHECK(differ(mixed(q, 0, 6, ready), back, std::size_t(10 * kHz) * 2) < 1e-6);
        CHECK(differ(mixed(loud, 0, 6, ready), quiet, std::size_t(14 * kHz) * 2) < 1e-6);
    }
    // Готово сразу: досчитывать нечего
    auto store = std::make_shared<EditStore>();
    store->setFolder(dir / "data" / "audio" / "edits", {});
    CHECK(store->state(*q.get<core::Clip>({3, 1}), *q.get<core::Media>({2, 1})) == EditStore::State::Ready);
    // Край вытянут дальше разделённого: там прежний звук клипа, у голоса — тишина, стык 10 мс
    core::Project wide = loud;
    std::vector<core::Id> ids;
    wide.each<core::Clip>([&](const core::Clip &c) { ids.push_back(c.id); });
    for (const core::Id &id : ids) { core::Clip c = *wide.get<core::Clip>(id); c.in = 2 * kFlicks; c.length = 18 * kFlicks; wide.put(c); }
    core::Id lone;
    for (const core::Id &id : ids) if (core::splitOf(wide.get<core::Clip>(id)->edits)->voice) lone = id;
    CHECK(store->state(*wide.get<core::Clip>(lone), *wide.get<core::Media>({2, 1})) != EditStore::State::Ready);
    const Wave both = mixed(wide, 0, 18, true), single = mixed(core::alone(wide, *wide.get<core::Clip>(lone)), 0, 18, true);
    CHECK(std::all_of(single.begin(), single.begin() + std::ptrdiff_t(2 * kHz * 2), [](float v) { return v == 0; }));
    CHECK(differ(Wave(single.begin() + std::ptrdiff_t((2 * kHz + 480) * 2), single.end()), voice, 480 * 2) < 1e-6);
    CHECK(differ(Wave(both.begin(), both.begin() + std::ptrdiff_t(2 * kHz * 2)), quiet, std::size_t(2 * kHz) * 2) < 1e-6);
    CHECK(differ(Wave(both.begin() + std::ptrdiff_t((2 * kHz + 480) * 2), both.end()), quiet, std::size_t(4 * kHz + 480) * 2) < 1e-6);
    // В просмотре, пока не досчитано, у голоса тишина, а не весь звук ролика
    const Wave now = mixed(core::alone(wide, *wide.get<core::Clip>(lone)), 0, 1, false);
    CHECK(std::all_of(now.begin(), now.end(), [](float v) { return v == 0; }));
    // Досчитанное заранее звучит так же
    const auto c = *wide.get<core::Clip>(lone);
    CHECK(store->bake(*wide.get<core::Media>({2, 1}), c.edits, {0, 40 * kHz}) == Baked::Done);
    CHECK(differ(mixed(core::alone(wide, c), 0, 18, false, store), single) < 1e-6);

    // Повторно: звук до разделения, а не фон
    const auto again = core::splitJob(q, {3, 1});
    CHECK(again && again->was.size() == 2);
    const Separated twice = separate(*again, folder, third);
    CHECK(twice.result == Baked::Done && differ(read(core::realPath(twice.files.voice), 26 * kHz), voice) == 0);

    // После разового эффекта и с каналами — обработанный
    core::Project fx = p;
    core::EditStep louder = core::newEdit(*p.get<core::Clip>({3, 1}), core::SoundEdit::Amplify);
    louder.gain = .5;
    louder.v[0] = -6;
    fx.put(*core::withEdit(*p.get<core::Clip>({3, 1}), *p.get<core::Clip>({3, 1}), louder));
    { core::Clip x = *fx.get<core::Clip>({3, 1}); x.channels = core::Channels::Left; fx.put(x); }
    const auto j2 = core::splitJob(fx, {3, 1});
    const Separated soft = separate(*j2, folder, third);
    CHECK(soft.result == Baked::Done);
    core::Project fxDone = fx;
    core::Id t2;
    CHECK(core::placeSplit(fxDone, *j2, soft.files, t2, "Г"));
    { core::Track t = *fxDone.get<core::Track>(t2); t.muted = false; fxDone.put(t); }
    CHECK(differ(mixed(fxDone, 0, 6, true), mixed(fx, 0, 6, true)) < 1e-6);

    // Громче 0 дБ — WAV, и сумма та же
    const Wave hot = noise(5, 3, 1.6f);
    const core::Project h = film(wav("громкий.wav", hot), 5, 0, 5);
    const Separated big = separate(*core::splitJob(h, {3, 1}), folder, third);
    CHECK(big.result == Baked::Done && big.wide && big.files.voice.ends_with(".wav"));
    const Wave hv = read(core::realPath(big.files.voice), 5 * kHz), hb = read(core::realPath(big.files.back), 5 * kHz);
    double most = 0;
    for (std::size_t i = 0; i < hv.size(); ++i) most = std::max(most, double(std::abs(hv[i] + hb[i] - hot[i])));
    CHECK(!hv.empty() && most < 1e-6);

    // Остановили, не вышло, файла нет — лишнего не остаётся
    const int before = count(folder);
    std::stop_source stop;
    CHECK(separate(*job, folder, [&](std::int64_t l, const SplitRead &r, const SplitWrite &w, const EditStore::Progress &say) { stop.request_stop(); return third(l, r, w, say); }, stop.get_token()).result == Baked::Stopped);
    bool thrown = false;
    try { separate(*job, folder, [](std::int64_t, const SplitRead &, const SplitWrite &, const EditStore::Progress &) -> bool { throw 5; }); } catch (int) { thrown = true; }
    auto none = *job;
    none.media.path = core::toUtf8(dir / "нет.wav");
    CHECK(thrown && separate(none, folder, third).result == Baked::NoSource && count(folder) == before);

    // Рядом с видео; занятое имя — с номером; писать нельзя — в запасную папку
    wav("ролик — голос.flac", {0, 0});
    const MovedOut out = moveOut(s.files, file, dir / "Видео", "голос", "фон");
    CHECK(out.voice == dir / core::fromUtf8("ролик — голос (2).flac") && out.back == dir / core::fromUtf8("ролик — фон.flac") && fs::exists(out.voice) && fs::exists(out.back) && !fs::exists(core::realPath(s.files.voice)));
    const MovedOut far = moveOut(twice.files, dir / core::fromUtf8("ролик.wav") / "x.mp4", dir / core::fromUtf8("Видео"), "голос", "фон");
    CHECK(far.voice.parent_path() == dir / core::fromUtf8("Видео") && fs::exists(far.back));
    store.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Файлы голоса и фона: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
