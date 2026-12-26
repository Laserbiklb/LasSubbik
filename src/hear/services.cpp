#include "services.h"
#include "json.h"
#include "mel.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <iterator>
#include <limits>
#include <mutex>
#include <sstream>

namespace hear {
namespace {
using core::Json;
constexpr const char *kGroq = "https://api.groq.com/openai/v1/audio/transcriptions";
constexpr const char *kAssembly = "https://api.assemblyai.com/v2";
constexpr double kLeast = 60;                      // мс, короче слов не бывает

void check(const Call &c) { if (c.stop.stop_requested()) throw ServiceStopped(); }
void rest(const Call &c, double seconds) {
    std::mutex m;
    std::condition_variable_any w;
    std::unique_lock l(m);
    w.wait_for(l, c.stop, std::chrono::duration<double, std::milli>(seconds * c.secondMs), [] { return false; });
    check(c);
}
// До 300 знаков, не разрезая букву
std::string brief(const std::string &s) {
    std::size_t i = 0;
    for (int n = 0; i < s.size() && n < 300; ++n) { ++i; while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) ++i; }
    return s.substr(0, i);
}
std::string message(const std::string &body) {
    Json j;
    if (Json::parse(body, j)) {
        const Json &e = j["error"];
        if (e.isString()) return e.toString();
        if (e["message"].isString()) return e["message"].toString();
    }
    return body;
}
std::vector<std::string> split(const std::string &s) { std::istringstream in(s); return {std::istream_iterator<std::string>(in), {}}; }

// Только буквы, цифры и апостроф, без регистра
std::string bare(const std::string &s) {
    std::string r;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '\'') r += char(c);
            else if (c >= 'A' && c <= 'Z') r += char(c + 32);
        } else if (c == 0xE2 && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0x80) {        // кавычки, тире, многоточие
            if (const auto k = static_cast<unsigned char>(s[i + 2]); k == 0x98 || k == 0x99) r += '\'';
            i += 2;
        } else r += char(c);
    }
    return r;
}
// Слово сервиса может прийти с пробелом внутри: время делится поровну
void put(std::vector<ServiceWord> &all, double from, double to, const std::string &text) {
    const auto parts = split(text);
    if (parts.empty() || !std::isfinite(from) || !std::isfinite(to)) return;
    from = std::max(0., from);
    to = std::max(to, from + kLeast);
    const double one = (to - from) / double(parts.size());
    for (std::size_t i = 0; i < parts.size(); ++i) all.push_back({from + one * double(i), from + one * double(i + 1), parts[i]});
}
bool lower(const std::string &s, const char *what) {
    std::string t = s;
    std::transform(t.begin(), t.end(), t.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; });
    return t.find(what) != std::string::npos;
}

// Один запрос к AssemblyAI: повторы при сбое сети и сервера
Json assembly(const Call &c, Ask a, int tries) {
    a.key = c.key;
    for (int n = 0;; ++n) {
        check(c);
        const Answer r = c.wire(a, c.stop);
        check(c);
        if (r.code >= 200 && r.code < 300) {
            Json j;
            if (Json::parse(r.body, j) && j.isObject()) return j;
            throw ServiceTrouble(ServiceTrouble::Refused, brief(r.body), r.code);
        }
        if (!r.code && !r.why.empty()) throw ServiceTrouble(ServiceTrouble::Refused, brief(r.why));
        if (!r.code) {
            if (n + 1 >= tries) throw ServiceTrouble(ServiceTrouble::NoLink);
            rest(c, 3 + 3 * n);
            continue;
        }
        const std::string m = message(r.body);
        if (r.code == 401 || r.code == 403) throw ServiceTrouble(ServiceTrouble::Key);
        if (r.code == 402 || lower(m, "balance") || lower(m, "credit")) throw ServiceTrouble(ServiceTrouble::Money);
        if ((r.code != 429 && r.code < 500) || n + 1 >= tries) throw ServiceTrouble(ServiceTrouble::Refused, brief(m), r.code);
        rest(c, 4 + 4 * n);
    }
}
}  // namespace

std::vector<Part> groqPieces(std::int64_t length, const std::function<std::vector<float>(std::int64_t, std::int64_t)> &read) {
    constexpr std::int64_t kLongest = 600 * kRate, kSearch = 25 * kRate, kWindow = kRate / 10;
    std::vector<Part> all;
    std::int64_t from = 0;
    while (length - from > kLongest) {
        const std::int64_t base = from + kLongest - kSearch;
        const auto x = read(base, from + kLongest);
        std::int64_t cut = from + kLongest;
        double least = std::numeric_limits<double>::max();
        for (std::int64_t a = 0; a + kWindow <= std::int64_t(x.size()); a += kWindow) {
            double sum = 0;
            for (std::int64_t i = a; i < a + kWindow; ++i) sum += double(x[std::size_t(i)]) * x[std::size_t(i)];
            if (sum < least) { least = sum; cut = base + a + kWindow / 2; }
        }
        all.push_back({from, cut});
        from = cut;
    }
    if (length - from >= kRate / 4) all.push_back({from, length});
    return all;
}

std::string wavOf(const std::vector<float> &sound) {
    std::string r;
    r.reserve(44 + sound.size() * 2);
    const auto put = [&](std::uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) r += char((v >> (8 * i)) & 255); };
    const auto size = std::uint32_t(sound.size() * 2);
    r += "RIFF";
    put(36 + size, 4);
    r += "WAVEfmt ";
    put(16, 4); put(1, 2); put(1, 2); put(kRate, 4); put(kRate * 2, 4); put(2, 2); put(16, 2);
    r += "data";
    put(size, 4);
    for (const float x : sound) put(std::uint32_t(std::int32_t(std::lround(std::clamp(double(x), -1., 1.) * 32767))), 2);
    return r;
}

std::vector<ServiceWord> groqWords(const std::string &json) {
    Json j;
    if (!Json::parse(json, j) || !j.isObject()) throw ServiceTrouble(ServiceTrouble::Refused, brief(json), 200);
    std::vector<std::pair<double, double>> bad;
    std::vector<std::string> text;
    for (const Json &s : j["segments"].array()) {
        if (s["no_speech_prob"].toDouble() > .6 && s["avg_logprob"].toDouble() < -1) { bad.push_back({s["start"].toDouble(), s["end"].toDouble()}); continue; }
        for (std::string &w : split(s["text"].toString())) text.push_back(std::move(w));
    }
    if (j["segments"].array().empty()) text = split(j["text"].toString());
    std::vector<ServiceWord> all;
    std::size_t at = 0;
    for (const Json &w : j["words"].array()) {
        const double from = w["start"].toDouble(), to = w["end"].toDouble(), middle = (from + to) / 2;
        if (std::any_of(bad.begin(), bad.end(), [&](const auto &b) { return middle >= b.first && middle <= b.second; })) continue;
        // Слова приходят без знаков препинания: они — в тексте, среди следующих четырёх слов
        std::string word = w["word"].toString();
        if (const std::string clean = bare(word); !clean.empty())
            for (std::size_t i = at; i < std::min(at + 4, text.size()); ++i) if (bare(text[i]) == clean) { word = text[i]; at = i + 1; break; }
        put(all, from * 1000, to * 1000, word);
    }
    return all;
}

std::vector<ServiceWord> askGroq(const Call &c, const std::string &wav) {
    // Граница не должна встретиться в звуке
    std::string border = "LasSubbik";
    while (wav.find(border) != std::string::npos) border += '7';
    Ask a;
    a.url = kGroq;
    a.key = "Bearer " + c.key;
    a.type = "multipart/form-data; boundary=" + border;
    a.waitMs = 180000;
    a.body.reserve(wav.size() + 2000);
    const auto field = [&](const char *name, const char *value) { a.body += "--" + border + "\r\nContent-Disposition: form-data; name=\"" + name + "\"\r\n\r\n" + value + "\r\n"; };
    field("model", "whisper-large-v3");
    field("response_format", "verbose_json");
    field("language", "en");
    field("temperature", "0");
    field("timestamp_granularities[]", "word");
    field("timestamp_granularities[]", "segment");
    a.body += "--" + border + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\nContent-Type: audio/wav\r\n\r\n";
    a.body += wav;
    a.body += "\r\n--" + border + "--\r\n";
    for (int tries = 0, lost = 0; tries < 8;) {
        check(c);
        const Answer r = c.wire(a, c.stop);
        check(c);
        if (r.code == 200) return groqWords(r.body);
        if (!r.code && !r.why.empty()) throw ServiceTrouble(ServiceTrouble::Refused, brief(r.why));
        if (!r.code) {
            if (++lost >= 4) throw ServiceTrouble(ServiceTrouble::NoLink);
            rest(c, 3);
            continue;
        }
        if (r.code == 401) throw ServiceTrouble(ServiceTrouble::Key);
        if (r.code == 429) {                       // ждать лимита — не неудача
            const double wait = r.retryAfter >= 0 ? std::max(1., std::ceil(r.retryAfter)) : 30;
            if (wait > 900) throw ServiceTrouble(ServiceTrouble::Limit, {}, 429, int(std::ceil(std::min(wait, 1e7) / 60)));
            for (int left = int(wait); left > 0; --left) { if (c.limit) c.limit(left); rest(c, 1); }
            continue;
        }
        if (r.code < 500 || tries == 7) throw ServiceTrouble(ServiceTrouble::Refused, brief(message(r.body)), r.code);
        rest(c, 3 + 2 * tries++);
    }
    throw ServiceTrouble(ServiceTrouble::Silent);
}

std::vector<ServiceWord> askAssembly(const Call &c, const std::string &sound, double seconds, const std::function<void(const AssemblyStep &)> &progress, bool speakers) {
    const auto tell = [&](const AssemblyStep &s) { if (progress) progress(s); };
    tell({AssemblyStep::Sending, 0, 0});
    const std::string base = kAssembly;
    const Json up = assembly(c, {base + "/upload", {}, "application/octet-stream", sound, true, 1800000}, 2);
    if (up["upload_url"].toString().empty()) throw ServiceTrouble(ServiceTrouble::BadSound);
    Json::Object order{{"audio_url", up["upload_url"].toString()}, {"speech_models", Json::Array{"assemblyai-stt-3-7", "universal-2"}}, {"language_code", "en"}};
    if (speakers) order.push_back({"speaker_labels", true});
    const Json job = assembly(c, {base + "/transcript", {}, "application/json", Json(order).dump(), true, 120000}, 4);
    const std::string id = job["id"].toString();
    // Номер идёт в адрес: ничего, кроме букв, цифр и чёрточек, в нём быть не должно
    if (id.empty() || id.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_") != std::string::npos) throw ServiceTrouble(ServiceTrouble::NoJob, brief(job["error"].isString() ? job["error"].toString() : job.dump()));
    const auto began = std::chrono::steady_clock::now();
    for (;;) {
        const Json state = assembly(c, {base + "/transcript/" + id, {}, {}, {}, false, 60000}, 4);
        const std::string &status = state["status"].toString();
        if (status == "completed") {
            std::vector<ServiceWord> all;
            for (const Json &w : state["words"].array()) if (!w["start"].isNull() && !w["end"].isNull()) {
                const std::size_t was = all.size();
                put(all, w["start"].toDouble(), w["end"].toDouble(), w["text"].toString());
                for (std::size_t i = was; i < all.size(); ++i) all[i].who = w["speaker"].toString();
            }
            return all;
        }
        if (status == "error") throw ServiceTrouble(ServiceTrouble::BadJob, brief(state["error"].toString()));
        const double waited = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count() / c.secondMs;
        if (waited > std::max(1800., 3 * seconds)) throw ServiceTrouble(ServiceTrouble::Slow);
        // Сколько осталось, сервис не говорит: доля идёт по времени
        tell({status == "queued" ? AssemblyStep::Queued : AssemblyStep::Working, int(waited), std::min(.95, waited / std::max(20., seconds / 12))});
        rest(c, 3);
    }
}

std::vector<Sentence> sentences(const std::vector<ServiceWord> &words) {
    constexpr double kPause = 2000, kLong = 30000;
    std::vector<Sentence> all;
    std::size_t from = 0;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string &t = words[i].text;
        const std::size_t n = t.find_last_not_of("\"')]");
        const bool end = n != std::string::npos && (t[n] == '.' || t[n] == '?' || t[n] == '!' || (n >= 2 && t.compare(n - 2, 3, "…") == 0));
        const bool last = i + 1 == words.size();
        if (end || last || words[i + 1].from - words[i].to >= kPause || words[i + 1].to - words[from].from > kLong) { all.push_back({from, i + 1}); from = i + 1; }
    }
    return all;
}

std::vector<std::string> askDeepl(const Call &c, const std::vector<std::string> &texts, const std::string &around) {
    Json::Array list;
    for (const std::string &t : texts) list.push_back(t);
    Json j(Json::Object{{"text", std::move(list)}, {"source_lang", "EN"}, {"target_lang", "RU"}, {"preserve_formatting", true}, {"model_type", "quality_optimized"}, {"tag_handling", "html"}});
    if (!around.empty()) j.set("context", around);
    Ask a;
    a.url = c.key.ends_with(":fx") ? "https://api-free.deepl.com/v2/translate" : "https://api.deepl.com/v2/translate";
    a.key = "DeepL-Auth-Key " + c.key;
    a.type = "application/json";
    a.body = j.dump();
    a.waitMs = 60000;
    int lost = 0;
    for (int n = 0;;) {
        check(c);
        const Answer r = c.wire(a, c.stop);
        check(c);
        if (r.code == 200) {
            Json got;
            if (!Json::parse(r.body, got) || got["translations"].array().size() != texts.size()) throw ServiceTrouble(ServiceTrouble::Refused, brief(r.body), r.code);
            std::vector<std::string> all;
            for (const Json &x : got["translations"].array()) all.push_back(x["text"].toString());
            return all;
        }
        if (!r.code && !r.why.empty()) throw ServiceTrouble(ServiceTrouble::Refused, brief(r.why));
        if (!r.code) {
            if (lost++) throw ServiceTrouble(ServiceTrouble::NoLink);
            rest(c, 1);
            continue;
        }
        if (r.code == 403) throw ServiceTrouble(ServiceTrouble::Key);
        if (r.code == 456) throw ServiceTrouble(ServiceTrouble::Limit);
        const bool again = r.code == 429 || r.code == 500 || (r.code >= 502 && r.code <= 504);
        if (!again || n == 4) {
            Json got;
            const bool said = Json::parse(r.body, got) && got["message"].isString();
            throw ServiceTrouble(ServiceTrouble::Refused, said ? brief(got["message"].toString()) : std::string(), r.code);
        }
        rest(c, double(1 << n++));                 // 1, 2, 4, 8 с
    }
}

}  // namespace hear
