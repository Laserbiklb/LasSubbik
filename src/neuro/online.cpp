#include "online.h"
#include "flac.h"
#include "shelf.h"

namespace neuro {
using namespace shelf;

namespace { constexpr const char *kAssemblyName = "assemblyai-stt-3-7 en"; }

bool needVoices(const std::vector<core::HeardClip> &clips, const Keep &keep) {
    if (clips.size() != 1) return true;
    const core::HeardClip &c = clips[0];
    Piece p;
    p.from = std::max<std::int64_t>(0, c.inFile(c.from) / kUnit);
    p.to = c.inFile(c.to) / kUnit;
    if (c.media.duration > 0) p.to = std::min(p.to, c.media.duration / kUnit);
    Shelf(keep, fileKey(c.media, kAssemblyName)).take(p);
    return p.timed && !p.times.empty() && p.who.empty();
}

OnlineHeard dictateOnline(const Online &way, const std::vector<core::HeardClip> &clips, const Keep &keep, std::stop_token stop, const std::function<void(const OnlineHearing &)> &progress) {
    using D = OnlineHearing;
    const bool groq = way.service == hear::Service::Groq, refine = way.bench && way.ears && way.ears->times;
    const std::string name = groq ? "groq whisper-large-v3 en" : kAssemblyName, exact = name + " + " + (refine ? way.ears->name : std::string());
    const double most = refine ? .8 : 1;           // доля сервиса, остальное — уточнение
    OnlineHeard r;
    r.words.resize(clips.size());
    for (const core::HeardClip &c : clips) r.all += c.to - c.from;
    const auto tell = [&](OnlineHearing h) { if (progress) progress(h); };
    const auto share = [&](double done) { return most * (.02 + .96 * done / double(std::max<std::int64_t>(1, r.all))); };

    std::vector<Work> all;
    std::map<std::string, std::shared_ptr<Shelf>> shelves;
    const auto shelfOf = [&](const core::Media &m, const std::string &model) { auto &s = shelves[fileKey(m, model)]; if (!s) s = std::make_shared<Shelf>(keep, fileKey(m, model)); return s; };
    std::set<const Piece *> done;                  // время уже уточнено
    std::size_t lost = 0;
    double before = 0;
    int number = 0;
    for (const core::HeardClip &c : clips) {
        ++number;
        const int now = groq ? 0 : number, of = groq ? 0 : int(clips.size());
        if (stop.stop_requested()) break;
        Work w;
        w.clip = &c;
        w.from = std::max<std::int64_t>(0, c.inFile(c.from) / kUnit);
        w.to = c.inFile(c.to) / kUnit;
        if (c.media.duration > 0) w.to = std::min(w.to, c.media.duration / kUnit);
        if (w.to - w.from >= sound::kHeardRate / 4) try {
            tell({D::Reading, now, of, 0, 0, false, share(before)});
            sound::FileSpeech file;
            if (!file.open(c.media)) { ++lost; before += double(c.to - c.from); all.push_back(std::move(w)); continue; }
            const auto read = [&](std::int64_t a, std::int64_t b) { return file.read(w.from + a, w.from + b, stop); };
            const std::vector<hear::Part> cut = groq ? hear::groqPieces(w.to - w.from, read) : std::vector<hear::Part>{{0, w.to - w.from}};
            if (stop.stop_requested()) break;
            w.shelf = shelfOf(c.media, name);
            for (const hear::Part &p : cut) { Piece x; x.from = w.from + p.from; x.to = w.from + p.to; w.pieces.push_back(std::move(x)); }
            w.read = true;
            all.push_back(std::move(w));
            Work &mine = all.back();
            int n = 0;
            for (Piece &p : mine.pieces) {
                ++n;
                Piece ready = p;
                if (refine) shelfOf(c.media, exact)->take(ready);
                if (ready.timed) { p = ready; done.insert(&p); }
                else mine.shelf->take(p);
                if (p.timed) continue;
                const double length = double(c.to - c.from), size = double(p.to - p.from) / sound::kHeardRate;
                const double lo = share(before + length * double(p.from - mine.from) / double(mine.to - mine.from)), hi = share(before + length * double(p.to - mine.from) / double(mine.to - mine.from));
                hear::Call call{way.wire, way.key, stop, way.secondMs};
                std::vector<hear::ServiceWord> words;
                if (groq) {
                    const OnlineHearing sending{D::Sending, n, int(cut.size()), 0, 0, false, lo};
                    tell(sending);
                    call.limit = [&](int left) { tell({D::Limit, n, int(cut.size()), left, 0, false, lo}); };
                    const auto x = file.read(p.from, p.to, stop);
                    if (stop.stop_requested()) throw hear::ServiceStopped();
                    words = hear::askGroq(call, hear::wavOf(x));
                } else {
                    tell({D::Packing, now, of, 0, 0, false, lo});
                    std::string body = media::flacOf(p.to - p.from, [&](std::int64_t a, std::int64_t b) { return file.read(p.from + a, p.from + b, stop); }, stop);
                    const bool flac = !body.empty();
                    if (!flac && !stop.stop_requested()) body = hear::wavOf(file.read(p.from, p.to, stop));
                    if (stop.stop_requested()) throw hear::ServiceStopped();
                    words = hear::askAssembly(call, body, size, [&](const hear::AssemblyStep &s) {
                        const D::Doing d = s.doing == hear::AssemblyStep::Sending ? D::Sending : s.doing == hear::AssemblyStep::Queued ? D::Queued : D::Working;
                        tell({d, now, of, s.seconds, body.size(), flac, d == D::Sending ? lo + (hi - lo) * .1 : lo + (hi - lo) * (.2 + .75 * s.part)});
                    }, way.speakers && clips.size() == 1);
                }
                p.text.clear();
                p.times.clear();
                p.who.clear();
                const bool marked = std::any_of(words.begin(), words.end(), [](const hear::ServiceWord &x) { return !x.who.empty(); });
                const double end = size * 1000;    // сервис иногда уводит последнее слово за конец звука
                for (const hear::ServiceWord &x : words) {
                    p.text += (p.text.empty() ? "" : " ") + x.text;
                    p.times.push_back({std::min(x.from, end), std::min(x.to, end)});
                    if (marked) p.who.push_back(x.who);
                }
                p.said = p.timed = true;
                r.asked = true;
                mine.shelf->put(p);
            }
        } catch (const hear::ServiceStopped &) {
            break;
        } catch (const hear::ServiceTrouble &t) {
            r.service = t;
            r.trouble = "сервис";                  // подробности — в service
            break;
        } else { w.read = true; all.push_back(std::move(w)); }
        before += double(c.to - c.from);
    }

    // Время слов — на этом компьютере. Не вышло — остаётся время от сервиса
    struct Task { Work *work; Piece *piece; std::vector<hear::ServiceWord> words; std::vector<hear::Sentence> parts; std::size_t next = 0; };
    std::vector<Task> tasks;
    int count = 0;
    if (refine && !stop.stop_requested()) for (Work &w : all) for (Piece &p : w.pieces) {
        if (!p.timed || p.times.empty() || done.contains(&p)) continue;
        Task t{&w, &p, {}, {}};
        const auto words = split(p.text);
        for (std::size_t i = 0; i < words.size(); ++i) t.words.push_back({p.times[i].from, p.times[i].to, words[i]});
        t.parts = hear::sentences(t.words);
        count += int(t.parts.size());
        tasks.push_back(std::move(t));
    }
    if (count) try {
        way.bench->work(stop, [&](Room &room) {
            int n = 0;
            bool first = true;
            for (const Task &t : tasks) n += int(t.next);
            for (Task &t : tasks) {
                sound::FileSpeech file;
                if (t.next < t.parts.size() && !file.open(t.work->clip->media)) { n += int(t.parts.size() - t.next); t.next = t.parts.size(); continue; }
                bool whole = true;
                for (; t.next < t.parts.size(); ++t.next) {
                    const hear::Sentence s = t.parts[t.next];
                    ++n;
                    tell({first ? D::LoadTimes : D::Refining, n, count, 0, 0, false, most + (1 - most) * double(n - 1) / count});
                    first = false;
                    constexpr double kSpare = 250;
                    const Piece &p = *t.piece;
                    const std::int64_t a = std::max(p.from, p.from + std::int64_t((t.words[s.from].from - kSpare) * 16)), b = std::min(p.to, p.from + std::int64_t((t.words[s.to - 1].to + kSpare) * 16));
                    std::vector<std::string> words;
                    for (std::size_t i = s.from; i < s.to; ++i) words.push_back(t.words[i].text);
                    const auto x = file.read(a, b, stop);
                    room.check();
                    try {
                        const auto got = way.ears->times(room, x, words);
                        if (got.size() != words.size()) throw std::runtime_error("не те числа");
                        const double shift = double(a - p.from) / 16;
                        for (std::size_t i = 0; i < got.size(); ++i) t.piece->times[s.from + i] = {got[i].from + shift, got[i].to + shift};
                        (room.card() >= 0 ? r.gpu : r.cpu) = true;
                        r.refined = true;
                    } catch (const Stopped &) { throw; } catch (const Trouble &) { throw; } catch (const std::exception &) { whole = false; }
                }
                if (whole) shelfOf(t.work->clip->media, exact)->put(*t.piece);
            }
        }, Bench::Use::Heavy);
    } catch (const Stopped &) {
    } catch (const std::exception &e) {
        r.card = e.what();                         // в журнал: слова остаются со временем от сервиса
    }
    r.stopped = stop.stop_requested();

    place(r, all);
    for (const auto &w : r.words) r.speech = r.speech || !w.empty();
    for (std::size_t i = 0; i < clips.size(); ++i) {
        if (i >= all.size() || !all[i].read) { if (i >= all.size()) r.left.push_back(clips[i]); continue; }
        const core::HeardClip &c = clips[i];
        for (const Piece &p : all[i].pieces) if (!p.timed) {
            core::HeardClip x = c;
            x.from = std::clamp(c.outside(p.from * kUnit), c.from, c.to);
            x.to = std::clamp(c.outside(p.to * kUnit), c.from, c.to);
            if (!r.left.empty() && r.left.back().clip.id == c.clip.id && r.left.back().way == c.way && r.left.back().to == x.from) r.left.back().to = x.to;
            else r.left.push_back(std::move(x));
        }
    }
    if (r.trouble.empty() && !clips.empty() && lost == clips.size()) { r.trouble = "файлы не найдены"; r.kind = Trouble::Lost; }
    return r;
}

}  // namespace neuro
