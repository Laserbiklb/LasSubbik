#include "whospeaks.h"
#include "fbank.h"
#include "shelf.h"
#include <algorithm>
#include <cmath>

namespace neuro {
namespace {
using namespace shelf;
namespace fs = std::filesystem;
constexpr const char *kName = "pyannote community-1";
constexpr std::int64_t kGap = sound::kHeardRate;   // тишина между клипами
constexpr std::size_t kBlock = std::size_t(kVoiceWindows), kMost = std::size_t(kVoicePrints);        // окон за заход; отпечатков из окна за раз
constexpr std::size_t kSeen = 998, kFrames = 589;  // столбцов полос в окне; кадров в ответе
constexpr std::uint8_t kWho[7] = {0, 1, 2, 4, 3, 5, 6};            // ответ нейросети: никто, один из трёх, двое

struct Known { std::vector<double> sum; std::vector<bool> heard; };
}  // namespace

VoiceNet realVoices(std::shared_ptr<Bench> bench, const fs::path &folder) {
    return [bench, folder](const VoiceSound &sound, const std::vector<VoiceSpans> &ask, std::stop_token stop, const std::function<void(double)> &progress) {
        VoiceAnswer r;
        r.known.resize(ask.size());
        const hear::Plda plda = hear::readPlda(folder / "plda_xvec_transform.npz", folder / "plda_plda.npz");
        const std::size_t count = std::size_t(hear::windowsOf(sound.samples));
        std::vector<hear::VoiceWindow> all;        // сделанное остаётся, если видеокарта не справится
        std::vector<Known> known(ask.size());
        r.how = bench->work(stop, [&](Room &room) {
            const auto parts = room.load(folder / "segmentation_model.onnx"), prints = room.load(folder / "embedding_model.onnx");
            while (all.size() < count) {
                room.check();
                if (progress) progress(double(all.size()) / double(count));
                const std::size_t first = all.size(), n = std::min(kBlock, count - first);
                const std::int64_t from = std::int64_t(first) * hear::kVoiceStep, long_ = std::int64_t(n - 1) * hear::kVoiceStep + hear::kVoiceWindow;
                std::vector<float> x = sound.read(from, std::min(sound.samples, from + long_));
                room.check();
                x.resize(std::size_t(long_));      // за концом — тишина
                std::vector<hear::VoiceWindow> block(n);
                // Нейросеть всегда получает поровну: новое число окон заставляет видеокарту готовиться заново
                {
                    std::vector<float> in(kBlock * std::size_t(hear::kVoiceWindow));
                    for (std::size_t i = 0; i < n; ++i) std::copy_n(x.begin() + std::ptrdiff_t(i * std::size_t(hear::kVoiceStep)), hear::kVoiceWindow, in.begin() + std::ptrdiff_t(i * std::size_t(hear::kVoiceWindow)));
                    const Tensor t({std::int64_t(kBlock), 1, hear::kVoiceWindow}, in);
                    const Tensor y = std::move(parts->run({{"input_values", t}}, {{"logits"}}).at(0).value);
                    if (y.type != Type::Float || y.dims.size() != 3 || y.dims[0] != std::int64_t(kBlock) || y.dims[1] != std::int64_t(kFrames) || y.dims[2] != 7) throw std::runtime_error("участки речи ответили не той таблицей");
                    for (std::size_t i = 0; i < n; ++i) for (std::size_t f = 0; f < kFrames; ++f) { const float *p = y.as<float>() + (i * kFrames + f) * 7; block[i].who.push_back(kWho[std::max_element(p, p + 7) - p]); }
                }
                const std::vector<float> bank = hear::fbankOf(x.data(), x.size());
                struct Job { std::size_t window; std::vector<float> frames; int voice; std::size_t person; double weight; };
                std::vector<Job> jobs;
                auto next = known;
                for (std::size_t i = 0; i < n; ++i) {
                    const hear::VoiceWindow &w = block[i];
                    for (int v = 0; v < 3; ++v) if (auto f = hear::clearFrames(w, v); !f.empty()) jobs.push_back({i, std::move(f), v, 0, 0});
                    // Прежние персонажи: там, где звучат их реплики и говорит кто-то один. Соседние окна почти одинаковы, хватает каждого третьего
                    if ((first + i) % 3) continue;
                    const double start = double(from) + double(i) * double(hear::kVoiceStep);
                    for (std::size_t p = 0; p < ask.size(); ++p) {
                        VoiceSpans here;
                        for (const hear::Part &s : ask[p]) if (double(s.to) > start && double(s.from) < start + double(hear::kVoiceWindow)) here.push_back(s);
                        if (here.empty()) continue;
                        std::vector<float> f(w.who.size());
                        double sum = 0;
                        for (std::size_t k = 0; k < f.size(); ++k) if (w.who[k] == 1 || w.who[k] == 2 || w.who[k] == 4) {
                            const double at = start + double(k) * hear::kFrameStep + hear::kFrameLook / 2;
                            if (std::none_of(here.begin(), here.end(), [&](const hear::Part &s) { return at >= double(s.from) && at < double(s.to); })) continue;
                            f[k] = 1;
                            ++sum;
                            auto &heard = next[p].heard;
                            const std::size_t frame = std::size_t(at / hear::kFrameStep);
                            if (heard.size() <= frame) heard.resize(frame + 1);
                            heard[frame] = true;
                        }
                        if (sum >= .1 * double(f.size())) jobs.push_back({i, std::move(f), -1, p, sum});
                    }
                }
                for (std::size_t at = 0, now = 0; at < jobs.size(); at += now) {
                    room.check();
                    for (now = 1; now < kMost && at + now < jobs.size() && jobs[at + now].window == jobs[at].window;) ++now;
                    std::vector<float> look(kSeen * hear::kVoiceBands), weight(kMost * kFrames, 1.f);
                    {
                        const float *b = bank.data() + jobs[at].window * std::size_t(hear::kVoiceStep / hear::kVoiceHop) * hear::kVoiceBands;
                        for (std::size_t k = 0; k < hear::kVoiceBands; ++k) {
                            double mean = 0;
                            for (std::size_t f = 0; f < kSeen; ++f) mean += double(b[f * hear::kVoiceBands + k]);
                            mean /= double(kSeen);
                            for (std::size_t f = 0; f < kSeen; ++f) look[f * hear::kVoiceBands + k] = float(double(b[f * hear::kVoiceBands + k]) - mean);
                        }
                    }
                    for (std::size_t i = 0; i < now; ++i) std::copy(jobs[at + i].frames.begin(), jobs[at + i].frames.end(), weight.begin() + std::ptrdiff_t(i * kFrames));
                    const Tensor a({1, std::int64_t(kSeen), hear::kVoiceBands}, look), b({std::int64_t(kMost), std::int64_t(kFrames)}, weight);
                    const Tensor y = std::move(prints->run({{"input_features", a}, {"weights", b}}, {{"embeddings"}}).at(0).value);
                    if (y.type != Type::Float || y.count() != kMost * plda.in()) throw std::runtime_error("отпечаток голоса ответил не той таблицей");
                    for (std::size_t i = 0; i < now; ++i) {
                        const Job &j = jobs[at + i];
                        const float *p = y.as<float>() + i * plda.in();
                        if (j.voice >= 0) { block[j.window].print[std::size_t(j.voice)].assign(p, p + plda.in()); continue; }
                        auto &sum = next[j.person].sum;
                        sum.resize(plda.in());
                        for (std::size_t k = 0; k < sum.size(); ++k) sum[k] += double(p[k]) * j.weight;
                    }
                }
                known = std::move(next);
                for (auto &w : block) all.push_back(std::move(w));
            }
        });
        r.voices = hear::voicesOf(all, plda, sound.samples, [&] { if (stop.stop_requested()) throw Stopped(); });
        for (std::size_t p = 0; p < known.size(); ++p) {
            if (double(std::count(known[p].heard.begin(), known[p].heard.end(), true)) * hear::kFrameStep < 3. * double(sound::kHeardRate)) continue;
            for (const double v : known[p].sum) r.known[p].push_back(float(v));
        }
        if (progress) progress(1);
        return r;
    };
}

std::vector<core::Turn> WhoHeard::all() const {
    std::vector<core::Turn> r;
    for (const auto &t : turns) r.insert(r.end(), t.begin(), t.end());
    std::sort(r.begin(), r.end(), [](const core::Turn &a, const core::Turn &b) { return std::tie(a.from, a.to, a.who) < std::tie(b.from, b.to, b.who); });
    return r;
}

VoiceAsk voicesToKnow(const core::Project &p) {
    VoiceAsk r;
    p.each<core::Cue>([&](const core::Cue &c) { if (const auto who = core::speakerOf(p, c)) if (core::printsOf(*who).empty()) r[who->id].push_back({c.start, c.end}); });
    for (auto &[id, spans] : r) std::sort(spans.begin(), spans.end());
    return r;
}

WhoHeard hearVoices(const VoiceNet &net, const std::vector<core::HeardClip> &clips, const VoiceAsk &ask, const Keep &keep, std::stop_token stop, const std::function<void(double)> &progress) {
    WhoHeard r;
    r.turns.resize(clips.size());
    // Клипы друг за другом, между ними секунда тишины
    struct Part { const core::HeardClip *clip; std::int64_t from, to, at; };           // отсчёты файла; at — место в общем звуке
    std::vector<Part> parts;
    std::int64_t samples = 0;
    std::string key = kName;
    for (const core::HeardClip &c : clips) {
        const std::int64_t from = std::max<std::int64_t>(0, c.inFile(c.from) / kUnit);
        std::int64_t to = c.inFile(c.to) / kUnit;
        if (c.media.duration > 0) to = std::min(to, c.media.duration / kUnit);
        to = std::max(from, to);
        if (samples) samples += kGap;
        parts.push_back({&c, from, to, samples});
        samples += to - from;
        key += '\n' + fileKey(c.media, "") + ' ' + std::to_string(from) + ' ' + std::to_string(to);
    }
    std::vector<core::Id> people;
    std::vector<VoiceSpans> spans;
    for (const auto &[id, times] : ask) {
        VoiceSpans s;
        for (const auto &[a, b] : times) for (const Part &p : parts) {
            const std::int64_t from = std::max(a, p.clip->from), to = std::min(b, p.clip->to);
            if (from >= to) continue;
            const hear::Part x{p.at + std::clamp(p.clip->inFile(from) / kUnit, p.from, p.to) - p.from, p.at + std::clamp(p.clip->inFile(to) / kUnit, p.from, p.to) - p.from};
            if (x.to > x.from) s.push_back(x);
        }
        std::int64_t sum = 0;
        for (const hear::Part &x : s) sum += x.to - x.from;
        if (sum < 3 * sound::kHeardRate) continue;
        key += "\nреплики";
        for (const hear::Part &x : s) key += ' ' + std::to_string(x.from) + ' ' + std::to_string(x.to);
        people.push_back(id);
        spans.push_back(std::move(s));
    }
    const std::string name = core::quickHash(key) + ".json";
    const auto path = [&] { const fs::path d = keep.folder ? keep.folder() : fs::path(); return d.empty() ? d : d / "speech" / ("who-" + name); };

    VoiceAnswer got;
    bool ready = false;
    std::string text;
    core::Json all;
    if (const fs::path f = path(); !f.empty() && core::readFile(f, text) == core::Error::None && core::Json::parse(text, all)) {
        const auto prints = [](const core::Json &j) { std::vector<std::vector<float>> l; for (const core::Json &one : j.array()) { l.emplace_back(); for (const core::Json &v : one.array()) l.back().push_back(float(v.toDouble())); } return l; };
        got.voices.prints = prints(all["prints"]);
        got.known = prints(all["known"]);
        ready = got.known.size() == spans.size() && all["parts"].isArray();
        for (const core::Json &j : all["parts"].array()) {
            const auto &a = j.array();
            if (a.size() != 3 || a[2].toInt() < 0 || std::size_t(a[2].toInt()) >= got.voices.prints.size()) { ready = false; break; }
            got.voices.parts.push_back({a[0].toInt(), a[1].toInt(), int(a[2].toInt())});
        }
    }
    if (!ready) try {
        got = {};
        std::vector<std::unique_ptr<sound::FileSpeech>> files(parts.size());
        std::size_t lost = 0;
        for (std::size_t i = 0; i < parts.size(); ++i) { files[i] = std::make_unique<sound::FileSpeech>(); if (!files[i]->open(parts[i].clip->media)) { files[i].reset(); ++lost; } }
        if (lost == parts.size()) throw Trouble(Trouble::Lost, "файлы не найдены");
        VoiceSound s{samples, [&](std::int64_t from, std::int64_t to) {
            std::vector<float> x(std::size_t(std::max<std::int64_t>(0, to - from)));
            for (std::size_t i = 0; i < parts.size(); ++i) {
                const Part &p = parts[i];
                const std::int64_t a = std::max(from, p.at), b = std::min(to, p.at + p.to - p.from);
                if (a >= b || !files[i]) continue;
                const auto y = files[i]->read(p.from + a - p.at, p.from + b - p.at, stop);
                std::copy_n(y.begin(), std::min<std::ptrdiff_t>(std::ptrdiff_t(y.size()), std::ptrdiff_t(b - a)), x.begin() + std::ptrdiff_t(a - from));
            }
            return x;
        }};
        got = net(s, spans, stop, progress);
        if (stop.stop_requested()) throw Stopped();
        (got.how.gpu ? r.gpu : r.cpu) = true;
        r.fellBack = got.how.fellBack;
        if (const fs::path f = path(); !f.empty() && !lost) {
            const auto prints = [](const std::vector<std::vector<float>> &l) { core::Json::Array a; for (const auto &one : l) { core::Json::Array b; for (const float v : one) b.push_back(double(v)); a.push_back(std::move(b)); } return a; };
            core::Json::Array list;
            for (const hear::VoicePart &p : got.voices.parts) list.push_back(core::Json::Array{p.from, p.to, std::int64_t(p.who)});
            if (keep.ready) keep.ready();
            std::error_code ec;
            fs::create_directories(f.parent_path(), ec);
            core::writeFile(f, core::Json(core::Json::Object{{"parts", std::move(list)}, {"prints", prints(got.voices.prints)}, {"known", prints(got.known)}}).dump());
        }
    } catch (const Stopped &) {
        r.stopped = true;
        return r;
    } catch (const Trouble &t) {
        r.trouble = t.what();
        r.kind = t.kind;
        return r;
    } catch (const std::exception &e) {
        r.trouble = e.what();
        r.kind = Trouble::Failed;
        return r;
    }
    for (std::size_t i = 0; i < parts.size(); ++i) for (const hear::VoicePart &v : got.voices.parts) {
        const Part &p = parts[i];
        const std::int64_t a = std::max(v.from, p.at), b = std::min(v.to, p.at + p.to - p.from);
        if (a < b) r.turns[i].push_back({p.clip->outside((p.from + a - p.at) * kUnit), p.clip->outside((p.from + b - p.at) * kUnit), v.who});
    }
    for (std::size_t i = 0; i < got.voices.prints.size(); ++i) if (!got.voices.prints[i].empty()) r.prints[int(i)] = got.voices.prints[i];
    for (std::size_t i = 0; i < people.size() && i < got.known.size(); ++i) if (!got.known[i].empty()) r.known[people[i]] = got.known[i];
    return r;
}

}  // namespace neuro
