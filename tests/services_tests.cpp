// Groq и AssemblyAI без сети: что уходит на сервер, повторы, лимит, ошибки, разбор ответов.
#include "json.h"
#include "mel.h"
#include "services.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace hear;
using K = ServiceTrouble::Kind;

struct Server {
    std::vector<Answer> answers;                   // последний повторяется
    std::vector<Ask> asks;
    std::function<void()> on;
    Call call() {
        Call c;
        c.wire = [this](const Ask &a, std::stop_token) { asks.push_back(a); if (on) on(); return answers[std::min(asks.size(), answers.size()) - 1]; };
        c.key = "gsk_тест";
        c.secondMs = .01;
        return c;
    }
};
template <class F> static std::optional<ServiceTrouble> trouble(F f) { try { f(); } catch (const ServiceTrouble &t) { return t; } return {}; }
static const char *kSaid = R"({"text":" Hello, world. Thanks for watching!","segments":[
 {"start":0.0,"end":2.0,"text":" Hello, world. It's","no_speech_prob":0.01,"avg_logprob":-0.2},
 {"start":5.0,"end":9.0,"text":" Thanks for watching!","no_speech_prob":0.9,"avg_logprob":-1.5}],
 "words":[{"word":"hello","start":0.1,"end":0.5},{"word":"world","start":0.6,"end":0.61},{"word":"It’s","start":1.0,"end":1.5},{"word":"Thanks","start":5.2,"end":5.6}]})";

static void groq() {
    {
        Server s{{{200, kSaid}}};
        Call c = s.call();
        const std::string wav = wavOf(std::vector<float>(1600, .5f));
        const auto w = askGroq(c, wav);
        CHECK(w.size() == 3 && w[0].text == "Hello," && w[1].text == "world." && w[2].text == "It's");       // знаки — из текста, выдумка на тишине отброшена
        CHECK(std::abs(w[0].from - 100) < 1e-6 && std::abs(w[1].to - w[1].from - 60) < 1e-6);
        CHECK(s.asks.size() == 1 && s.asks[0].post && s.asks[0].waitMs == 180000 && s.asks[0].key == "Bearer gsk_тест" && s.asks[0].url == "https://api.groq.com/openai/v1/audio/transcriptions");
        const std::string &b = s.asks[0].body;
        for (const char *x : {"whisper-large-v3\r\n", "verbose_json", "name=\"language\"\r\n\r\nen", "name=\"temperature\"\r\n\r\n0", "\r\n\r\nword\r\n", "\r\n\r\nsegment\r\n", "filename=\"audio.wav\""}) CHECK(b.find(x) != std::string::npos);
        CHECK(b.find(wav) != std::string::npos && b.find("gsk_") == std::string::npos && s.asks[0].type.starts_with("multipart/form-data; boundary="));
    }
    {   // Лимит: попыток не тратит, видно, сколько осталось
        Server s;
        for (int i = 0; i < 12; ++i) s.answers.push_back({429, "", "", 2});
        s.answers.push_back({200, kSaid});
        Call c = s.call();
        std::vector<int> left;
        c.limit = [&](int n) { left.push_back(n); };
        CHECK(askGroq(c, "x").size() == 3 && s.asks.size() == 13 && left.size() == 24 && left[0] == 2 && left[1] == 1);
        Server far{{{429, "", "", 1801}}};
        const auto t = trouble([&] { askGroq(far.call(), "x"); });
        CHECK(t && t->kind == K::Limit && t->minutes == 31 && far.asks.size() == 1);
        Server shy{{{429, ""}, {200, kSaid}}};
        left.clear();
        c = shy.call();
        c.limit = [&](int n) { left.push_back(n); };
        CHECK(askGroq(c, "x").size() == 3 && left.size() == 30);
    }
    const auto one = [](std::vector<Answer> a, std::size_t *asks = nullptr) { Server s{std::move(a)}; const auto t = trouble([&] { askGroq(s.call(), "x"); }); if (asks) *asks = s.asks.size(); return t; };
    std::size_t n = 0;
    auto t = one({{401, "{}"}}, &n);
    CHECK(t && t->kind == K::Key && n == 1);
    t = one({{0}}, &n);
    CHECK(t && t->kind == K::NoLink && n == 4);
    t = one({{0, "", "сертификат просрочен"}}, &n);
    CHECK(t && t->kind == K::Refused && !t->code && t->what() == std::string("сертификат просрочен") && n == 1);
    t = one({{503, "{\"error\":{\"message\":\"занят\"}}"}}, &n);
    CHECK(t && t->kind == K::Refused && t->code == 503 && t->what() == std::string("занят") && n == 8);
    std::string rus;
    for (int i = 0; i < 500; ++i) rus += "ы";
    t = one({{413, rus}}, &n);
    CHECK(t && t->code == 413 && std::string(t->what()).size() == 600 && n == 1);        // 300 букв, а не байтов
    CHECK(one({{200, "не json"}})->kind == K::Refused);
    CHECK(!one({{0}, {500, ""}, {0}, {200, kSaid}}));
    {   // Остановка во время ожидания
        Server s{{{429, "", "", 600}}};
        std::stop_source stop;
        Call c = s.call();
        c.stop = stop.get_token();
        c.secondMs = 1000;
        c.limit = [&](int) { stop.request_stop(); };
        bool stopped = false;
        try { askGroq(c, "x"); } catch (const ServiceStopped &) { stopped = true; }
        CHECK(stopped);
    }
}

static void speakers() {
    Server s{{{200, R"({"upload_url":"https://x/1"})"}, {200, R"({"id":"1"})"}, {200, R"({"status":"completed","words":[{"text":"Hi there","start":0,"end":500,"speaker":"A"},{"text":"yes","start":600,"end":900,"speaker":"B"},{"text":"no","start":900,"end":999,"speaker":null}]})"}}};
    const auto w = askAssembly(s.call(), "x", 10, {}, true);
    core::Json j;
    CHECK(core::Json::parse(s.asks[1].body, j) && j["speaker_labels"].toBool());
    CHECK(w.size() == 4 && w[0].who == "A" && w[1].who == "A" && w[2].who == "B" && w[3].who.empty());
}

static void assembly() {
    const Answer up{200, R"({"upload_url":"https://cdn.assemblyai.com/upload/1"})"}, job{200, R"({"id":"ab-12_c","status":"queued"})"};
    const Answer queued{200, R"({"status":"queued"})"}, working{200, R"({"status":"processing"})"};
    const Answer ready{200, R"({"status":"completed","words":[{"text":"Hello,","start":100,"end":500},{"text":" ","start":1,"end":2},{"text":"New York.","start":1000,"end":2000},{"text":"x","start":null,"end":5}]})"};
    {
        Server s{{up, job, queued, working, ready}};
        std::vector<AssemblyStep> seen;
        const auto w = askAssembly(s.call(), "звук", 60, [&](const AssemblyStep &x) { seen.push_back(x); });
        CHECK(w.size() == 3 && w[0].text == "Hello," && w[1].text == "New" && w[2].text == "York." && std::abs(w[1].to - 1500) < 1e-6);
        CHECK(s.asks.size() == 5 && s.asks[0].url == "https://api.assemblyai.com/v2/upload" && s.asks[0].body == "звук" && s.asks[0].waitMs == 1800000 && s.asks[0].key == "gsk_тест");
        core::Json j;
        CHECK(core::Json::parse(s.asks[1].body, j) && j["audio_url"].toString() == "https://cdn.assemblyai.com/upload/1" && j["speech_models"].array().size() == 2 && j["speech_models"].array()[0].toString() == "assemblyai-stt-3-7" && j["language_code"].toString() == "en" && j.object().size() == 3);
        CHECK(!s.asks[2].post && s.asks[2].url == "https://api.assemblyai.com/v2/transcript/ab-12_c" && s.asks[2].body.empty());
        CHECK(seen.size() == 3 && seen[0].doing == AssemblyStep::Sending && seen[1].doing == AssemblyStep::Queued && seen[2].doing == AssemblyStep::Working && seen[2].part >= seen[1].part && seen[2].part <= .95);
    }
    const auto one = [](std::vector<Answer> a, std::size_t *asks = nullptr) { Server s{std::move(a)}; const auto t = trouble([&] { askAssembly(s.call(), "x", 10); }); if (asks) *asks = s.asks.size(); return t; };
    std::size_t n = 0;
    CHECK(one({{403, ""}})->kind == K::Key);
    CHECK(one({{402, ""}})->kind == K::Money && one({{400, R"({"error":"Your current account Balance is negative"})"}})->kind == K::Money);
    auto t = one({{500, "сбой"}}, &n);
    CHECK(t && t->kind == K::Refused && t->code == 500 && n == 2);          // звук отправляется до двух раз
    t = one({up, {500, "сбой"}}, &n);
    CHECK(t && t->code == 500 && n == 5);
    t = one({up, {0}}, &n);
    CHECK(t && t->kind == K::NoLink && n == 5);
    CHECK(one({{200, "{}"}})->kind == K::BadSound && one({up, {200, R"({"error":"нет"})"}})->kind == K::NoJob && one({up, {200, R"({"id":"../../чужое"})"}})->kind == K::NoJob);
    t = one({up, job, {200, R"({"status":"error","error":"тишина"})"}});
    CHECK(t && t->kind == K::BadJob && t->what() == std::string("тишина"));
    CHECK(one({up, job, working})->kind == K::Slow);                        // ждали дольше получаса
}

static void cutting() {
    CHECK(groqPieces(kRate / 5, {}).empty() && groqPieces(600 * std::int64_t(kRate), {}).size() == 1);
    std::vector<std::pair<std::int64_t, std::int64_t>> asked;
    const auto read = [&](std::int64_t a, std::int64_t b) {
        asked.push_back({a, b});
        std::vector<float> x(std::size_t(b - a), .3f);
        for (std::int64_t i = std::max(a, std::int64_t(590 * kRate)); i < std::min(b, std::int64_t(590.1 * kRate)); ++i) x[std::size_t(i - a)] = 0;
        return x;
    };
    const auto p = groqPieces(700 * std::int64_t(kRate), read);
    CHECK(p.size() == 2 && p[0].from == 0 && p[0].to == std::int64_t(590.05 * kRate) && p[1].from == p[0].to && p[1].to == 700 * std::int64_t(kRate));
    CHECK(asked.size() == 1 && asked[0].second - asked[0].first == 25 * kRate);
    const std::string w = wavOf({0, 1, -1, 2});
    CHECK(w.size() == 52 && w.starts_with("RIFF") && w.substr(8, 8) == "WAVEfmt " && static_cast<unsigned char>(w[46]) == 0xFF && static_cast<unsigned char>(w[47]) == 0x7F && static_cast<unsigned char>(w[48]) == 0x01 && static_cast<unsigned char>(w[49]) == 0x80);
    const auto s = sentences({{0, 100, "Привет."}, {200, 300, "Кто"}, {300, 400, "там?\""}, {500, 600, "Стой…"}, {700, 800, "а"}, {5000, 5100, "б"}});
    CHECK(s.size() == 5 && s[1].from == 1 && s[1].to == 3 && s[2].to == 4 && s[3].to == 5 && s[4].to == 6 && sentences({}).empty());
}

static void deepl() {
    const Answer good{200, R"({"translations":[{"detected_source_language":"EN","text":"<b>Раз</b>"},{"text":""}]})"};
    const auto ask = [](Server &s, const char *key = "k:fx", const char *around = "") { Call c = s.call(); c.key = key; return askDeepl(c, {"<b>One</b>", "Two \"q\""}, around); };
    {
        Server s{{good}};
        const auto r = ask(s);
        CHECK(r.size() == 2 && r[0] == "<b>Раз</b>" && r[1].empty() && s.asks[0].url == "https://api-free.deepl.com/v2/translate" && s.asks[0].key == "DeepL-Auth-Key k:fx" && s.asks[0].waitMs == 60000 && s.asks[0].post);
        const std::string &b = s.asks[0].body;
        CHECK(b.find("\"RU\"") != std::string::npos && b.find("html") != std::string::npos && b.find("context") == std::string::npos && b.find("k:fx") == std::string::npos);
        Server paid{{good}};
        ask(paid, "k", "Before");
        CHECK(paid.asks[0].url == "https://api.deepl.com/v2/translate" && paid.asks[0].body.find("Before") != std::string::npos);
    }
    const auto one = [&](std::vector<Answer> a, std::size_t *asks = nullptr) { Server s{std::move(a)}; const auto t = trouble([&] { ask(s); }); if (asks) *asks = s.asks.size(); return t; };
    std::size_t n = 0;
    CHECK(one({{403, ""}}, &n)->kind == K::Key && n == 1);
    CHECK(one({{456, ""}}, &n)->kind == K::Limit && n == 1);
    auto t = one({{503, ""}}, &n);
    CHECK(t && t->kind == K::Refused && t->code == 503 && n == 5);
    t = one({{400, R"({"message":"плохо"})"}}, &n);
    CHECK(t && t->code == 400 && t->what() == std::string("плохо") && n == 1);
    t = one({{0}}, &n);
    CHECK(t && t->kind == K::NoLink && n == 2);
    CHECK(one({{0, "", "часы"}})->kind == K::Refused && one({{200, "{}"}})->kind == K::Refused && !one({{0}, {429, ""}, {500, ""}, good}));
}

int main() {
    deepl();
    groq();
    assembly();
    speakers();
    cutting();
    std::printf("Сервисы распознавания: проверок %d, не прошло %d\n", total, failed);
    return failed != 0;
}
