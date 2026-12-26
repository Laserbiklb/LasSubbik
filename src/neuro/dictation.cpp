#include "dictation.h"
#include "excerpts.h"
#include "files.h"
#include "log.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <sstream>

namespace neuro {
namespace {
namespace fs = std::filesystem;
constexpr std::int64_t kUnit = core::kFlicks / sound::kHeardRate, kMs = core::kFlicks / 1000;
constexpr double kReading = .04, kText = .8;       // доли хода: чтение, из остального — текст
constexpr double kLeastWord = 60;                  // мс

struct Piece {                                     // отрывок; место — отсчёты 16 кГц от нуля файла
    std::int64_t from = 0, to = 0;
    std::string text;
    std::vector<hear::Times> times;
    bool said = false, timed = false;
};
std::vector<std::string> split(const std::string &s) { std::istringstream in(s); return {std::istream_iterator<std::string>(in), {}}; }

// Распознанное одного файла
class Shelf {
public:
    Shelf(const Keep &keep, std::string file) : m_keep(keep), m_file(std::move(file)) {
        std::string s;
        core::Json all;
        if (const fs::path f = path(); f.empty() || core::readFile(f, s) != core::Error::None || !core::Json::parse(s, all)) return;
        for (const core::Json &j : all["pieces"].array()) {
            Piece p;
            p.from = j["from"].toInt();
            p.to = j["to"].toInt();
            p.text = j["text"].toString();
            p.said = true;
            for (const core::Json &t : j["times"].array()) if (t.array().size() == 2) p.times.push_back({t.array()[0].toDouble(), t.array()[1].toDouble()});
            p.timed = j["timed"].toBool() && p.times.size() == split(p.text).size();
            if (p.from >= 0 && p.to > p.from) m_all.push_back(std::move(p));
        }
    }
    void take(Piece &p) const { for (const Piece &x : m_all) if (x.from == p.from && x.to == p.to) { p = x; return; } }
    void put(const Piece &p) {
        std::erase_if(m_all, [&](const Piece &x) { return x.from == p.from && x.to == p.to; });
        m_all.push_back(p);
        const fs::path f = path();
        if (f.empty()) return;
        core::Json::Array list;
        for (const Piece &x : m_all) {
            core::Json::Array times;
            for (const hear::Times &t : x.times) times.push_back(core::Json::Array{t.from, t.to});
            list.push_back(core::Json::Object{{"from", x.from}, {"to", x.to}, {"text", x.text}, {"timed", x.timed}, {"times", std::move(times)}});
        }
        if (m_keep.ready) m_keep.ready();
        std::error_code ec;
        fs::create_directories(f.parent_path(), ec);
        core::writeFile(f, core::Json(core::Json::Object{{"pieces", std::move(list)}}).dump());        // не записалось — распознается снова
    }

private:
    fs::path path() const { const fs::path d = m_keep.folder ? m_keep.folder() : fs::path(); return d.empty() ? d : d / "speech" / (m_file + ".json"); }
    const Keep &m_keep;
    const std::string m_file;
    std::vector<Piece> m_all;
};

struct Work {                                      // клип и его отрывки
    const core::HeardClip *clip = nullptr;
    std::shared_ptr<Shelf> shelf;
    std::vector<Piece> pieces;
    std::int64_t from = 0, to = 0;                 // отсчёты файла
    bool read = false;
};
std::string fileKey(const core::Media &m, const std::string &model) { return core::quickHash((m.print.empty() ? m.path : m.print) + '\n' + std::to_string(m.size) + '\n' + model); }
}  // namespace

Ears realEars(const fs::path &asr, const fs::path &aligner) {
    const auto listener = std::make_shared<const Listener>(asr / "Qwen3-ASR-1.7B-Q8_0.gguf", asr / "mmproj-Qwen3-ASR-1.7B-Q8_0.gguf");
    const auto timer = std::make_shared<std::unique_ptr<const Timer>>();
    Ears e;
    e.name = "qwen3-asr-1.7b-q8_0 ultra";
    e.text = [listener](Room &r, const std::vector<float> &s, const Ears::Progress &p) { return listener->text(r, s, {}, p); };
    e.times = [timer, aligner](Room &r, const std::vector<float> &s, const std::vector<std::string> &words) {
        if (!*timer) *timer = std::make_unique<const Timer>(SpokenFiles{{aligner / "audio.onnx", aligner / "text.onnx"}, {aligner / "audio.onnx", aligner / "text.onnx"}, aligner / "words.onnx", aligner / "tokenizer.json", aligner / "head.onnx"});
        return (*timer)->times(r, (*timer)->hear(r, s), s, words);
    };
    e.loaded = [f = asr / "Qwen3-ASR-1.7B-Q8_0.gguf"](const Room &r) { return r.has(f); };
    e.together = [](const Room &r) { const Card *c = r.card() >= 0 ? bestCard(r.cards()) : nullptr; return c && levelOf(*c) == Level::Strong; };
    return e;
}

Heard dictate(Bench &bench, const Ears &ears, const std::vector<core::HeardClip> &clips, const Keep &keep, std::stop_token stop, const std::function<void(const Hearing &)> &progress) {
    Heard r;
    r.words.resize(clips.size());
    std::vector<Work> all;
    const auto tell = [&](Hearing::Doing d, int now, int of, double part) { if (progress) progress({d, now, of, part}); };
    for (const core::HeardClip &c : clips) r.all += c.to - c.from;

    // Звук и отрывки
    std::map<std::string, std::shared_ptr<Shelf>> shelves;
    std::vector<std::string> missing;
    std::int64_t before = 0, voice = 0;            // voice — сколько отсчётов речи всего
    for (const core::HeardClip &c : clips) {
        if (stop.stop_requested()) break;
        tell(Hearing::Reading, 0, 0, kReading * double(before) / double(std::max<std::int64_t>(1, r.all)));
        Work w;
        w.clip = &c;
        w.from = std::max<std::int64_t>(0, c.inFile(c.from) / kUnit);
        w.to = c.inFile(c.to) / kUnit;
        if (c.media.duration > 0) w.to = std::min(w.to, c.media.duration / kUnit);
        sound::FileSpeech file;
        if (w.to - w.from >= sound::kHeardRate / 4) {      // короче четверти секунды слов не бывает
            if (!file.open(c.media)) { missing.push_back(c.media.path); before += c.to - c.from; all.push_back(std::move(w)); continue; }
            const auto found = file.find(w.from, w.to, stop, [&](double v) { tell(Hearing::Reading, 0, 0, kReading * (double(before) + v * double(c.to - c.from)) / double(r.all)); });
            if (!found) {
                if (!stop.stop_requested()) { r.trouble = "поиск речи"; r.kind = Trouble::Crashed; }
                break;
            }
            std::vector<hear::Part> speech;
            for (const core::Span &s : *found) speech.push_back({s.from - w.from, s.to - w.from});
            const auto cut = hear::excerpts(speech, w.to - w.from, [&](std::int64_t a, std::int64_t b) { return file.read(w.from + a, w.from + b, stop); });
            if (stop.stop_requested()) break;
            auto &shelf = shelves[fileKey(c.media, ears.name)];
            if (!shelf) shelf = std::make_shared<Shelf>(keep, fileKey(c.media, ears.name));
            w.shelf = shelf;
            for (const hear::Part &p : cut) {
                Piece x;
                x.from = w.from + p.from;
                x.to = w.from + p.to;
                shelf->take(x);
                voice += x.to - x.from;
                w.pieces.push_back(std::move(x));
            }
        }
        w.read = true;
        before += c.to - c.from;
        all.push_back(std::move(w));
    }
    r.speech = voice > 0;
    int count = 0;
    for (const Work &w : all) count += int(w.pieces.size());
    const bool need = std::any_of(all.begin(), all.end(), [](const Work &w) { return std::any_of(w.pieces.begin(), w.pieces.end(), [](const Piece &p) { return !p.timed; }); });

    if (need && !stop.stop_requested() && r.trouble.empty()) try {
        const auto share = [&](double text, double times) { return kReading + (1 - kReading) * (kText * text + (1 - kText) * times) / double(voice); };
        const auto done = bench.work(stop, [&](Room &room) {
            // Видеокарта не справилась — сюда приходят ещё раз, сделанное остаётся
            double text = 0, times = 0;            // отсчётов речи позади
            for (const Work &w : all) for (const Piece &p : w.pieces) { if (p.said) text += double(p.to - p.from); if (p.timed) times += double(p.to - p.from); }
            const auto mark = [&] { (room.card() >= 0 ? r.gpu : r.cpu) = true; };
            const auto say = [&](Work &w, Piece &p, int n) {
                if (p.said) return;
                const double size = double(p.to - p.from);
                const bool ready = !ears.loaded || ears.loaded(room);
                tell(ready ? Hearing::Text : Hearing::LoadText, n, count, share(text, times));
                sound::FileSpeech file;
                if (!file.open(w.clip->media)) throw std::runtime_error("файл пропал: " + w.clip->media.path);
                const auto x = file.read(p.from, p.to, stop);
                room.check();
                p.text = ears.text(room, x, [&](double v) { if (v > 0 || ready) tell(Hearing::Text, n, count, share(text + size * v, times)); });
                p.said = true;
                p.timed = split(p.text).empty();   // шум вместо речи: времени искать не у чего
                mark();
                text += size;
                if (p.timed) times += size;
                w.shelf->put(p);
            };
            const auto time = [&](Work &w, Piece &p, int n, bool first) {
                if (p.timed) return;
                tell(first ? Hearing::LoadTimes : Hearing::Times, n, count, share(text, times));
                sound::FileSpeech file;
                if (!file.open(w.clip->media)) throw std::runtime_error("файл пропал: " + w.clip->media.path);
                const auto x = file.read(p.from, p.to, stop);
                room.check();
                const auto words = split(p.text);
                auto got = ears.times(room, x, words);
                if (got.size() != words.size()) throw std::runtime_error("нейросеть ответила не теми числами");
                p.times = std::move(got);
                p.timed = true;
                mark();
                times += double(p.to - p.from);
                w.shelf->put(p);
            };
            const bool together = ears.together && ears.together(room);
            int n = 0;
            for (Work &w : all) for (Piece &p : w.pieces) { ++n; say(w, p, n); if (together) time(w, p, n, false); }
            n = 0;
            bool first = true;
            for (Work &w : all) for (Piece &p : w.pieces) { ++n; if (!p.timed) { time(w, p, n, first); first = false; } }
        });
        r.fellBack = done.fellBack;
        r.card = done.why;
    } catch (const Stopped &) {
    } catch (const Trouble &t) {
        r.trouble = t.what();
        r.kind = t.kind;
    } catch (const std::exception &e) {
        r.trouble = e.what();
        r.kind = Trouble::Failed;
    }
    r.stopped = stop.stop_requested();

    // Слова законченных отрывков — на таймлайн
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Work &w = all[i];
        const core::HeardClip &c = *w.clip;
        bool whole = w.read;
        std::int64_t part = 0;
        for (const Piece &p : w.pieces) {
            if (!p.timed) { whole = false; continue; }
            part += c.outside(p.to * kUnit) - c.outside(p.from * kUnit);
            const auto words = split(p.text);
            for (std::size_t k = 0; k < words.size(); ++k) {
                const double a = p.times[k].from, b = std::max(p.times[k].to, a + kLeastWord);
                r.words[i].push_back({c.outside(p.from * kUnit + std::llround(a * double(kMs))), c.outside(p.from * kUnit + std::llround(b * double(kMs))), words[k]});
            }
        }
        r.done += whole ? c.to - c.from : std::min(part, c.to - c.from);
    }
    if (r.trouble.empty() && !clips.empty() && missing.size() == clips.size()) { r.trouble = "файлы не найдены"; r.kind = Trouble::Lost; }
    return r;
}

}  // namespace neuro
