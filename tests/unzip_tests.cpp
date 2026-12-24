// Архивы: что записал «Собрать проект», то и читается; испорченный не роняет программу. --big папка — файл больше 4 ГБ.
#include "filetools.h"
#include "unzip.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string_view>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static std::string read(const fs::path &p) { std::string s; readFile(p, s); return s; }

static void big(const fs::path &dir) {
    const fs::path from = dir / "big.bin", zip = dir / "big.zip", to = dir / "out.bin";
    const std::uint64_t size = (std::uint64_t(4) << 30) + 12345;
    { AppendFile f; f.create(from); f.append("start"); f.close(); }
    fs::resize_file(from, size);
    { AppendFile f; CHECK(f.openEnd(from) == Error::None && f.append("finish") == Error::None); }
    const auto t = std::chrono::steady_clock::now();
    ZipWriter z;
    CHECK(z.create(zip) == Error::None && z.add("big.bin", from) == Error::None && z.addData("after.txt", "after") == Error::None && z.finish() == Error::None);
    int seen = 0;
    CHECK(unzip(zip, [&](const std::string &n) { ++seen; return n == "big.bin" ? to : dir / "after.txt"; }, {}) == Error::None);
    CHECK(seen == 2 && fs::file_size(to) == size + 6 && quickPrint(to) == quickPrint(from) && read(dir / "after.txt") == "after");
    std::printf("  файл 4 ГБ туда и обратно: %.1f с\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
}

// Собрали, стёрли исходное, открыли в другом месте: всё на месте
static void project(const fs::path &dir) {
    const auto at = [&](const char *s) { return dir / fromUtf8(s); };
    fs::create_directories(at("дом/проба — данные/audio/recordings"));
    fs::create_directories(at("дом/кадры"));
    writeFile(at("дом/клип.mp4"), "кино");
    writeFile(at("дом/проба — данные/audio/recordings/голос.wav"), "голос");
    writeFile(at("дом/проба — данные/lassubbik.id"), "чужой номер");
    writeFile(at("дом/проба — данные/project.lsub-recovery"), "журнал");
    for (int i = 1; i < 4; ++i) writeFile(at("дом/кадры") / ("f" + std::to_string(i) + ".png"), "кадр");
    State s;
    int n = 0;
    for (const char *f : {"дом/клип.mp4", "дом/кадры", "дом/нет.mp3"}) {
        Media m;
        m.id = {1, std::uint64_t(++n)};
        m.type = n == 3;
        m.path = toUtf8(at(f));
        if (const auto there = stampOf(at(f))) { m.size = std::int64_t(there->size); m.print = printOf(at(f)); }
        s.project.put(m);
    }
    const PackPlan plan = packPlan(s, "проба", at("дом/проба — данные"));
    CHECK(plan.video.count == 2 && plan.video.size == 8 + 24 && plan.sound.count == 0 && plan.rest.size == 10 && plan.missing.size() == 1 && plan.items.size() == 5);
    const fs::path zip = at("проба.zip");
    double last = 0;
    CHECK(packProject(plan, "проба", "2.0.0", zip, {}, [&](double p) { last = p; }) == Error::None && last == 1);
    CHECK(!fs::exists(at("проба.zip.part")) && !fs::exists(at("проба.zip.lsub.tmp")));
    std::stop_source stop;
    stop.request_stop();
    CHECK(packProject(plan, "проба", "2.0.0", at("стоп.zip"), stop.get_token()) != Error::None && !fs::exists(at("стоп.zip")) && !fs::exists(at("стоп.zip.part")));
    fs::remove_all(at("дом"));
    fs::create_directories(at("проба"));           // имя занято чужой папкой
    writeFile(at("проба/моё.txt"), "моё");
    const Unpacked u = unpackProject(zip, {});
    CHECK(u.error == Error::None && u.project == at("проба (2)/проба.lsub") && read(at("проба/моё.txt")) == "моё");
    Loaded l = loadProject(u.project);
    CHECK(l.error == Error::None && relink(l.state, u.project.parent_path()) == 2 && missingFiles(l.state.project).size() == 1);
    const fs::path data = findDataFolder(u.project, l.meta.project);
    CHECK(data == at("проба (2)/проба — данные") && read(data / fromUtf8("audio/recordings/голос.wav")) == "голос" && !fs::exists(data / "project.lsub-recovery"));
    // Места нет, остановили, проекта внутри нет, путь наружу: после отказа папок не остаётся
    CHECK(unpackProject(zip, {}, {}, [](const fs::path &) { return std::uint64_t(1000); }).error == Error::NoSpace);
    CHECK(unpackProject(zip, stop.get_token()).error != Error::None);
    for (const char *name : {"просто.txt", "../злой.lsub"}) {
        ZipWriter z;
        z.create(at("другой.zip"));
        z.addData(name, "x");
        if (name[0] == '.') z.addData("p.lsub", "x");
        z.finish();
        CHECK(unpackProject(at("другой.zip"), {}).error == (name[0] == '.' ? Error::Broken : Error::NotProject));
    }
    CHECK(!fs::exists(at("проба (3)")) && !fs::exists(at("другой")) && !fs::exists(dir.parent_path() / fromUtf8("злой.lsub")));
    // Поиск пропавших: переименованный файл и папка кадров — по содержимому
    std::vector<Media> lost;
    s.project.each<Media>([&](const Media &m) { lost.push_back(m); });
    fs::create_directories(at("поиск/глубже"));
    fs::rename(at("проба (2)/Файлы/клип.mp4"), at("поиск/глубже/другое имя.mp4"));
    fs::rename(at("проба (2)/Файлы/кадры"), at("поиск/кадры 2"));
    writeFile(at("поиск/НЕТ.mp3"), "музыка");
    const auto found = findMoved(lost, at("поиск"));
    CHECK(found.size() == 3 && fromUtf8(found.at(lost[0].path)) == at("поиск/глубже/другое имя.mp4") && fromUtf8(found.at(lost[1].path)) == at("поиск/кадры 2") && fromUtf8(found.at(lost[2].path)) == at("поиск/НЕТ.mp3"));
}

int main(int argc, char **argv) {
    std::system("chcp 65001 >nul");
    const bool large = argc > 2 && std::string_view(argv[1]) == "--big";
    const fs::path dir = (large ? fs::path(argv[2]) : fs::temp_directory_path()) / ("lassubbik-unzip-" + std::to_string(Id::make().a % 1000000));
    fs::create_directories(dir);
    if (large) big(dir);
    else {
        const fs::path zip = dir / "a.zip";
        ZipWriter z;
        const std::string name = "Файлы/клип (2).mp4", body(300000, 'k');
        CHECK(z.create(zip) == Error::None && z.addData(name, body) == Error::None && z.addData("empty", "") == Error::None && z.addData("проект.lsub", "x") == Error::None && z.finish() == Error::None);
        CHECK(unzip(zip, [&](const std::string &n) { return safeName(n) ? dir / "out" / fromUtf8(n) : fs::path(); }, {}) == Error::None);
        CHECK(read(dir / "out" / fromUtf8(name)) == body && read(dir / "out" / fromUtf8("проект.lsub")) == "x" && fs::exists(dir / "out/empty"));
        CHECK(unzip(zip, [](const std::string &) { return fs::path(); }, {}) == Error::NotFound);
        const std::string good = read(zip);
        std::mt19937 g(3);
        int fine = 0;
        for (int i = 0; i < 400; ++i) {
            std::string s = good;
            if (i % 2) s.resize(g() % s.size()); else for (int k = 0; k < 3; ++k) s[s.size() - 1 - g() % 420] = char(g());
            writeFile(zip, s);
            fine += unzip(zip, [&](const std::string &) { return dir / "bad"; }, {}) == Error::None;
        }
        std::printf("  испорчено 400 архивов: ни одного падения, %d открылись\n", fine);
        ++total;
        fs::create_directories(dir / "p");
        project(dir / "p");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Архивы: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
