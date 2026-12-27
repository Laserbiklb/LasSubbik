#include "shelf.h"
#include "excerpts.h"
#include <algorithm>
#include <cmath>

namespace neuro {
namespace {
using namespace shelf;
constexpr double kReading = .04, kText = .8;       // доли хода: чтение, из остального — текст
}  // namespace

Ears realEars(const std::filesystem::path &asr, const std::filesystem::path &aligner) {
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
        }, Bench::Use::Heavy);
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

    place(r, all);
    if (r.trouble.empty() && !clips.empty() && missing.size() == clips.size()) { r.trouble = "файлы не найдены"; r.kind = Trouble::Lost; }
    return r;
}

}  // namespace neuro
