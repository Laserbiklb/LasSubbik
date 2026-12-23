// Обновления без сети и окна: номера версий, «Что нового», подпись и подмена, отличия, решение «ставить или нет», счёт падений.
#include "json.h"
#include "sha256.h"
#include "sign.h"
#include "update.h"
#include <cstdio>

using namespace core;
static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
static Version ver(const char *s) { return Version::parse(s).value_or(Version{-1, 0, 0}); }

static void versions() {
    CHECK(ver("2.0.1") == (Version{2, 0, 1}) && ver("v2.10.0") == (Version{2, 10, 0}) && ver("2.0.1").text() == "2.0.1");
    for (const char *bad : {"", "2", "2.0", "2.0.", "2.0.1.4", "2.0.1b", " 2.0.1", "2.-1.0", "-2.0.1", "v", "2.0.99999999999", "2,0,1"}) CHECK(!Version::parse(bad));
    CHECK(ver("2.0.9") < ver("2.0.10") && ver("2.9.9") < ver("2.10.0") && ver("2.1.0") > ver("2.0.99") && ver("3.0.0") > ver("2.99.99"));
}

static void notes() {
    const auto n = parseNotes("\xEF\xBB\xBF" "Вступление\r\n- мимо\r\n# 2.0.0 — 2027-01-01\r\n\r\n- Первая.\r\n- Вторая строка\r\n  с продолжением.\r\n# 2.1.0\n- Новая.\n# не версия\n- мимо\n# 2.0.1 — скоро\n- Без даты.\n");
    CHECK(n.size() == 3 && n[0].version == ver("2.1.0") && n[1].version == ver("2.0.1") && n[2].version == ver("2.0.0"));   // новые сверху
    if (n.size() != 3) return;
    CHECK(n[0].date.empty() && n[1].date.empty() && n[2].date == "2027-01-01" && n[0].lines.size() == 1);
    CHECK(n[2].lines.size() == 2 && n[2].lines[1] == "Вторая строка с продолжением.");
    CHECK(parseNotes("").empty() && parseNotes("# ").empty());
}

static Json file(const char *v, const char *from, std::int64_t size, std::string name = {}) {
    if (name.empty()) name = std::string("P-") + v + (from ? "-delta.nupkg" : "-full.nupkg");
    Json::Object o{{"version", v}, {"name", name}, {"size", size}, {"sha256", std::string(64, 'a')}};
    if (from) o.emplace_back("from", from);
    return o;
}
static std::string body(const char *program, const char *version, Json::Array files) {
    return Json(Json::Object{{"program", program}, {"version", version}, {"notes", "# 2.0.3\n- Раз."}, {"files", std::move(files)}}).dump();
}

static void lists() {
    const SignKeys k = makeSignKeys(), other = makeSignKeys();
#ifdef _WIN32
    CHECK(k.open.size() == 128 && k.secret.size() == 192 && k.secret.starts_with(k.open) && k.open != other.open);
    const std::string s = signText("текст", k.secret);
    CHECK(s.size() == 128 && checkSign("текст", s, k.open) && !checkSign("текст.", s, k.open) && !checkSign("текст", s, other.open));
    CHECK(!checkSign("текст", "", k.open) && !checkSign("текст", s, "") && !checkSign("текст", s.substr(1), k.open) && signText("текст", "чепуха").empty());
    const Json::Array files{file("2.0.3", nullptr, 1000), file("2.0.3", "2.0.2", 50), file("2.0.2", "2.0.1", 60), file("2.0.1", "2.0.0", 700)};
    const std::string b = body("P", "2.0.3", files), good = signedList(b, k.secret);
    UpdateList l;
    CHECK(readUpdateList(good, k.open, "P", "https://x/", l) && l.version == ver("2.0.3") && l.files.size() == 4 && l.notes == "# 2.0.3\n- Раз.");
    CHECK(l.full() && l.full()->file.urls[0] == "https://x/download/v2.0.3/P-2.0.3-full.nupkg" && l.full()->file.size == 1000);
    // Отличия: по цепочке; длиннее 70 % целого — целиком; версии нет в цепочке — целиком
    const auto two = l.path(ver("2.0.1"));
    CHECK(two.size() == 2 && two[0]->version == ver("2.0.2") && two[1]->version == ver("2.0.3") && two[0]->file.urls[0].find("/v2.0.2/") != std::string::npos);
    CHECK(l.path(ver("2.0.2")).size() == 1 && l.path(ver("2.0.0")).empty() && l.path(ver("1.9.0")).empty() && l.path(ver("2.0.3")).empty());
    // Подмена: другой текст, чужой ключ, чужая программа, без подписи, обрывок
    UpdateList no;
    std::string bad = good;
    bad[bad.size() - 5] ^= 1;
    CHECK(!readUpdateList(bad, k.open, "P", "", no) && !readUpdateList(good, other.open, "P", "", no) && !readUpdateList(good, k.open, "Q", "", no));
    CHECK(!readUpdateList(b, k.open, "P", "", no) && !readUpdateList("", k.open, "P", "", no) && !readUpdateList(good.substr(0, good.size() / 2), k.open, "P", "", no));
    CHECK(!readUpdateList(good, "000", "P", "", no) && no.files.empty());
    // Подписано, но чепуха: путь вместо имени, нет целого файла, нулевой размер, кривая версия
    const auto refuse = [&](const char *v, Json::Array f) { return !readUpdateList(signedList(body("P", v, std::move(f)), k.secret), k.open, "P", "", no); };
    CHECK(refuse("2.0.3", {file("2.0.3", nullptr, 10, "../x.nupkg")}) && refuse("2.0.3", {file("2.0.3", nullptr, 10, "a\\b")}) && refuse("2.0.3", {file("2.0.3", nullptr, 10, ".x")}));
    CHECK(refuse("2.0.3", {}) && refuse("2.0.3", {file("2.0.2", nullptr, 10)}) && refuse("2.0.3", {file("2.0.3", nullptr, 0)}) && refuse("2.0", {file("2.0.3", nullptr, 10)}));
#else
    CHECK(k.open.empty() && other.open.empty());
#endif
}

static void decide(const fs::path &root) {
    const fs::path d = root / fromUtf8("данные");
    CHECK(UpdateState::load(d).ready.empty());
    UpdateState s;
    CHECK(shouldInstall(s, ver("2.0.0")) == Install::No);
    s.ready = "2.0.1";
    s.package = "п/P.nupkg";
    s.sha256 = "ab";
    s.seen = "2.0.0";
    CHECK(s.save(d) == Error::None);
    s = UpdateState::load(d);
    CHECK(s.ready == "2.0.1" && s.package == "п/P.nupkg" && s.sha256 == "ab" && s.seen == "2.0.0" && s.attempt.empty());
    CHECK(shouldInstall(s, ver("2.0.0")) == Install::Yes);
    // Попробовали — версия прежняя: раз пропускаем и говорим, потом снова
    s.attempt = "2.0.1";
    CHECK(shouldInstall(s, ver("2.0.0")) == Install::Failed && s.failed == "2.0.1" && s.attempt.empty() && s.ready == "2.0.1");
    CHECK(shouldInstall(s, ver("2.0.0")) == Install::Yes);
    // Встала
    s.attempt = "2.0.1";
    CHECK(shouldInstall(s, ver("2.0.1")) == Install::No && s.ready.empty() && s.attempt.empty());
    s.ready = "2.0.1";
    CHECK(shouldInstall(s, ver("2.1.0")) == Install::No);            // на старую не меняем
    s.ready = "чепуха";
    CHECK(shouldInstall(s, ver("2.0.0")) == Install::No);
    writeFile(UpdateState::path(d), "{\"ready\": \"2.0");
    CHECK(UpdateState::load(d).ready.empty());

    CHECK(installTrouble("x (os error 32)\nCommand: Apply\nнет (os error 112)") == "update.why.space" && installTrouble("Command: Apply\nThe process (os error 32)") == "update.why.busy");
    CHECK(installTrouble("Command: Apply\nAccess is denied. (os error 5)") == "update.why.busy" && installTrouble("os error 32\nCommand: Apply\nok") == "update.why.log" && installTrouble("") == "update.why.log");

    CHECK(!StartCount::load(d).trouble());
    StartCount c{1, 0};
    c.save(d);
    CHECK(StartCount::load(d).starts == 1 && !StartCount::load(d).trouble());
    c.starts = 2;
    c.save(d);
    CHECK(StartCount::load(d).trouble());
    StartCount{0, 2}.save(d);
    CHECK(StartCount::load(d).trouble());
    StartCount{}.save(d);
    CHECK(!fs::exists(d / "start.json") && !StartCount::load(d).trouble());
}

int main() {
#ifdef _WIN32
    std::setvbuf(stdout, nullptr, _IONBF, 0);
#endif
    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / ("LasSubbik2-update-" + std::to_string(nowMs()));
    fs::create_directories(root, ec);
    versions();
    notes();
    lists();
    decide(root);
    fs::remove_all(root, ec);
    std::printf("Обновления: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
