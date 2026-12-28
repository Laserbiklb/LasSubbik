// Проекты прошлых версий открываются без потерь: tests/etalon/proekty. Глава «Устройство», «Проверки перед релизом».
// Перед каждым выпуском сюда кладётся проект этой версии: window_tests --walk с LAS_KEEP=файл (из папки без имени пользователя),
// рядом — итог этой проверки с ключом --write. Прежние файлы не меняются никогда.
#include "lsub.h"
#include "files.h"
#include "sequence.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#endif

using namespace core;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

// Всё содержимое словами: сколько чего, где кончается и сумма всех мест
static std::string summary(const State &s) {
    const Project &p = s.project;
    std::string r;
    for (int k = 0; k < kKinds; ++k) r += std::string(kindName(Kind(k))) + " " + std::to_string(p.table(Kind(k)).size()) + "\n";
    std::int64_t places = 0;
    std::size_t letters = 0;
    p.each<Clip>([&](const Clip &c) { places += c.start / 1000 + c.length / 1000 * 3 + c.in / 1000 * 7 + std::int64_t(c.keys.empty() ? 0 : 11); });
    p.each<Cue>([&](const Cue &c) { places += c.start / 1000 * 13 + c.end / 1000 * 17; letters += c.text.size(); });
    p.each<Mask>([&](const Mask &m) { places += m.start / 1000 * 19 + m.end / 1000 * 23; letters += m.shape.dump().size() + m.fill.dump().size(); });
    r += "end " + std::to_string(projectEnd(p)) + "\nplaces " + std::to_string(places) + "\nletters " + std::to_string(letters) + "\nsteps " + std::to_string(s.steps.size()) + " " + std::to_string(s.pos) + "\n";
    return r;
}

int main(int argc, char **argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    const bool write = argc > 1 && !std::strcmp(argv[1], "--write");
    const fs::path from = fromUtf8(LAS_SOURCE "/tests/etalon/proekty"), dir = fs::temp_directory_path() / "lassubbik-old-projects";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    int files = 0;
    for (const auto &e : fs::directory_iterator(from)) {
        if (e.path().extension() != ".lsub") continue;
        ++files;
        const fs::path copy = dir / e.path().filename();                   // эталон не трогаем: открытие может его дополнить
        fs::copy_file(e.path(), copy, ec);
        Loaded a = loadProject(copy);
        CHECK(a.error == Error::None);
        if (a.error != Error::None) { std::printf("    не открылся %s\n", toUtf8(e.path().filename()).c_str()); continue; }
        fs::path said = e.path();
        said.replace_extension(".txt");
        std::string was;
        if (write && !fs::exists(said)) writeFile(said, summary(a.state));
        CHECK(readFile(said, was) == Error::None);
        std::erase(was, '\r');
        CHECK(summary(a.state) == was);
        if (summary(a.state) != was) std::printf("    %s было:\n%s    стало:\n%s", toUtf8(e.path().filename()).c_str(), was.c_str(), summary(a.state).c_str());
        // Сохранили новой версией — ничего не пропало, и история ведёт туда же
        const fs::path again = dir / ("n-" + toUtf8(e.path().filename()));
        CHECK(writeProject(again, a.state, a.meta) == Error::None);
        const Loaded b = loadProject(again);
        CHECK(b.error == Error::None && same(b.state.project, a.state.project) && b.state.steps.size() == a.state.steps.size() && b.state.pos == a.state.pos);
        Document one, two;
        one.reset(a.state);
        two.reset(b.state);
        while (one.undo()) CHECK(two.undo());
        CHECK(!two.canUndo() && same(one.project(), two.project()));
        while (one.redo()) two.redo();
        CHECK(same(one.project(), two.project()));
    }
    CHECK(files >= 2);
    fs::remove_all(dir, ec);
    std::printf("Проекты прошлых версий: файлов %d, проверок %d, не прошло %d\n", files, total, failed);
    return failed ? 1 : 0;
}
