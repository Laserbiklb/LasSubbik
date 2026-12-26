// «Кто говорит»: клипы в один звук и обратно на таймлайн, отпечатки прежних персонажей, хранение, сбои — на подставной нейросети.
// С настоящей: who_tests <LasSubbik2Neuro.exe> <папка модели> <речь.wav> [--cpu]; рядом с речью — .etalon.txt (tools/etalon/golosa.py)
#include "whospeaks.h"
#include "wav.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace neuro;
using core::kFlicks;
static fs::path dir;
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * 1000)) * (kFlicks / 1000); }
static std::int64_t at16(double s) { return std::int64_t(std::llround(s * 16000)); }

static core::Media file(const char *name, double length, float level) {
    std::vector<float> x(std::size_t(length * 48000) * 2, level);
    sound::WavWriter w;
    CHECK(w.create(dir / core::fromUtf8(name), 48000, 2) == core::Error::None);
    w.add(x.data(), std::int64_t(x.size() / 2));
    w.close();
    core::Media m;
    m.id = core::Id::make();
    m.path = core::toUtf8(dir / core::fromUtf8(name));
    m.duration = sec(length);
    m.print = name;
    return m;
}
static core::HeardClip clip(const core::Media &m, double at, double in, double length, int speed = 1) {
    core::HeardClip h;
    h.media = m;
    h.clip.start = sec(at);
    h.clip.in = sec(in);
    h.clip.length = sec(length);
    h.clip.speedNum = speed;
    h.from = h.clip.start;
    h.to = h.from + h.clip.length;
    return h;
}

static void fake() {
    const core::Media a = file("а.wav", 20, .25f), b = file("б.wav", 30, .5f);
    const std::vector<core::HeardClip> clips{clip(a, 100, 5, 10), clip(b, 50, 0, 8, 2)};       // второй — вдвое быстрее: 16 с файла
    CHECK(clips.size() == 2);
    int calls = 0;
    std::vector<VoiceSpans> asked;
    std::int64_t samples = 0;
    const VoiceNet net = [&](const VoiceSound &s, const std::vector<VoiceSpans> &known, std::stop_token stop, const std::function<void(double)> &p) {
        ++calls;
        asked = known;
        samples = s.samples;
        const auto x = s.read(0, s.samples);
        CHECK(std::int64_t(x.size()) == s.samples);
        const auto close = [&](double t, float v) { return std::abs(x[std::size_t(at16(t))] - v) < .02f; };
        if (!stop.stop_requested()) CHECK(close(5, .25f) && close(10.5, 0) && close(11.5, .5f) && close(26, .5f));
        if (p) p(.5);
        VoiceAnswer r;
        r.voices.parts = {{at16(1), at16(4), 0}, {at16(9), at16(13), 1}, {at16(20), at16(24), 0}};
        r.voices.prints = {{1, 0}, {0, 1}};
        r.known.assign(known.size(), {.6f, .8f});
        return r;
    };
    fs::path folder = dir / "данные";
    int made = 0;
    const Keep keep{[&] { return folder; }, [&] { ++made; }};
    const core::Id who = core::Id::make(), brief = core::Id::make();
    const VoiceAsk ask{{who, {{sec(101), sec(106)}, {sec(52), sec(53)}, {sec(300), sec(310)}}}, {brief, {{sec(101), sec(102)}}}};
    double seen = 0;
    const WhoHeard h = hearVoices(net, clips, ask, keep, {}, [&](double v) { seen = std::max(seen, v); });
    CHECK(calls == 1 && samples == at16(27) && seen >= .5 && h.trouble.empty() && made == 1);
    CHECK(asked.size() == 1 && asked[0].size() == 2);          // про кого речи меньше трёх секунд, не спрашивают
    CHECK(asked[0][0] == hear::Part{at16(1), at16(6)} && asked[0][1] == hear::Part{at16(15), at16(17)});
    CHECK(h.turns.size() == 2 && h.turns[0].size() == 2 && h.turns[1].size() == 2);
    if (h.turns[0].size() == 2 && h.turns[1].size() == 2) {
        CHECK(h.turns[0][0].from == sec(101) && h.turns[0][0].to == sec(104) && h.turns[0][0].who == 0);
        CHECK(h.turns[0][1].from == sec(109) && h.turns[0][1].to == sec(110) && h.turns[0][1].who == 1);       // за край клипа не выходит
        CHECK(h.turns[1][0].from == sec(50) && h.turns[1][0].to == sec(51) && h.turns[1][0].who == 1);
        CHECK(h.turns[1][1].from == sec(54.5) && h.turns[1][1].to == sec(56.5) && h.turns[1][1].who == 0);
    }
    const auto line = h.all();
    CHECK(line.size() == 4 && line[0].from == sec(50) && line[3].from == sec(109));
    CHECK(h.prints.size() == 2 && h.known.size() == 1 && h.known.contains(who) && h.cpu && !h.gpu);

    const WhoHeard again = hearVoices(net, clips, ask, keep, {});
    CHECK(calls == 1 && again.all().size() == 4 && again.prints == h.prints && again.known == h.known && !again.cpu && !again.gpu);
    hearVoices(net, clips, {}, keep, {});
    CHECK(calls == 2);
    hearVoices(net, {clips[0], clip(b, 50, 1, 8, 2)}, {}, {}, {});             // другой список клипов; хранить негде
    CHECK(calls == 3);
    for (const auto &e : fs::directory_iterator(folder / "speech")) { std::ofstream(e.path()) << "{\"parts\":[[0,1,9]],\"prints\":[],\"known\":[]}"; }
    CHECK(hearVoices(net, clips, {}, keep, {}).all().size() == 4 && calls == 4);         // испорченное считается заново

    std::stop_source stop;
    stop.request_stop();
    const WhoHeard off = hearVoices(net, {clips[1], clips[0]}, {}, {}, stop.get_token());
    CHECK(off.stopped && off.all().empty() && off.trouble.empty());
    core::HeardClip gone = clips[0];
    gone.media.path += "x";
    gone.media.print = "нет";
    const WhoHeard none = hearVoices(net, {gone}, {}, keep, {});
    CHECK(none.kind == Trouble::Lost && none.all().empty());
    const WhoHeard bad = hearVoices([](const VoiceSound &, const std::vector<VoiceSpans> &, std::stop_token, const std::function<void(double)> &) -> VoiceAnswer { throw Trouble(Trouble::Memory, "мало"); }, clips, {}, {}, {});
    CHECK(bad.kind == Trouble::Memory && bad.trouble == "мало" && bad.turns.size() == 2);

    core::Project p;
    core::Track t;
    t.id = core::Id::make();
    t.type = 2;
    p.put(t);
    core::Person old, young;
    old.id = core::Id::make();
    young.id = core::Id::make();
    core::addPrint(old, {1, 0});
    p.put(old);
    p.put(young);
    for (const auto &[from, id] : {std::pair(3., young.id), std::pair(1., young.id), std::pair(5., old.id), std::pair(7., core::Id())}) {
        core::Cue c;
        c.id = core::Id::make();
        c.track = t.id;
        c.start = sec(from);
        c.end = sec(from + 1);
        c.speaker = id;
        p.put(c);
    }
    const VoiceAsk known = voicesToKnow(p);
    CHECK(known.size() == 1 && known.contains(young.id) && known.at(young.id).size() == 2 && known.at(young.id)[0].first == sec(1));
}

static int real(const char *helper, const fs::path &model, const fs::path &wav, bool cpu) {
    Bench::setHelper(helper);
    const auto bench = std::make_shared<Bench>();
    if (cpu) bench->setCpuOnly(true);
    core::Media m;
    m.path = core::toUtf8(wav);
    std::ifstream in(wav, std::ios::binary | std::ios::ate);
    m.duration = (std::int64_t(in.tellg()) - 44) / 2 * (kFlicks / 16000);
    core::HeardClip c;
    c.media = m;
    c.clip.length = c.to = m.duration;
    std::ifstream truth(fs::path(wav).replace_extension(".txt"));
    struct Line { double from, to; std::string who; };
    std::vector<Line> lines;
    for (Line l; truth >> l.from >> l.to >> l.who;) lines.push_back(l);
    // Первый говорящий — будто прежний персонаж без отпечатка
    VoiceAsk ask;
    const core::Id first{7, 7};
    for (const Line &l : lines) if (l.who == lines[0].who) ask[first].push_back({sec(l.from), sec(l.to)});
    for (int turn = 0; turn < 2; ++turn) {
        const auto t0 = std::chrono::steady_clock::now();
        const WhoHeard h = hearVoices(realVoices(bench, model), {c}, ask, {}, {});
        std::printf("%s, %.1f с на %.0f с звука, людей %zu, %s\n", h.gpu ? "видеокарта" : "процессор", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), double(m.duration) / double(kFlicks), h.prints.size(), h.trouble.c_str());
        if (!turn) continue;
        for (const Line &l : lines) std::printf("  %6.2f %6.2f %-7s %d\n", l.from, l.to, l.who.c_str(), core::whoSpeaks(h.turns[0], sec(l.from), sec(l.to)));
        for (const auto &[who, print] : h.prints) std::printf("  до первого говорящего от %d: %.2f\n", who, h.known.contains(first) ? core::apart(h.known.at(first), print) : -1.);
        std::ifstream f(fs::path(wav).replace_extension(".etalon.txt"));
        double off = 0, all = 0;
        for (std::string line, kind; std::getline(f, line);) {
            std::istringstream s(line);
            std::int64_t a = 0, b = 0;
            int who = 0;
            if (!(s >> kind) || kind != "part") continue;
            s >> a >> b >> who;
            std::int64_t same = 0;
            for (const core::Turn &t : h.turns[0]) if (t.who == who) same += std::max<std::int64_t>(0, std::min(t.to, b * (kFlicks / 16000)) - std::max(t.from, a * (kFlicks / 16000)));
            all += double(b - a) / 16000;
            off += double(b - a) / 16000 - double(same) / double(kFlicks);
        }
        std::printf("Против оригинала: не совпало %.2f с из %.1f\n", off, all);
    }
    return 0;
}

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 3) return real(argv[1], argv[2], argv[3], argc > 4);
    dir = fs::temp_directory_path() / ("las_who_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir);
    fake();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("«Кто говорит»: проверок %d, не прошло %d\n", total, failed);
    return failed != 0;
}
