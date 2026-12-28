// Установка: куда можно, куда нельзя, что внутри установщика.
#include "setup.h"
#include "home.h"
#include "storage.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#endif

using namespace core;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static void put(const fs::path &p, const std::string &s) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << s; }

int main() {
    std::error_code ec_;
    const fs::path root = fs::temp_directory_path() / fromUtf8("lassubbik-установка");
    fs::remove_all(root);
    fs::create_directories(root);
    const auto much = [](const fs::path &) { return std::uint64_t(1) << 40; };
    const auto bad = [&](const fs::path &p, std::uint64_t need = 100) { return checkSetup(p, need, much).bad; };

    // Папки ещё нет, пустая, своя — можно; с чужими файлами — нет: удаление программы стёрло бы и их
    CHECK(bad(root / "LasSubbik 2") == SetupBad::None && bad(root / "a" / "b" / "LasSubbik 2") == SetupBad::None && !fs::exists(root / "a"));
    fs::create_directories(root / fromUtf8("пустая"));
    CHECK(bad(root / fromUtf8("пустая")) == SetupBad::None && fs::is_empty(root / fromUtf8("пустая")));
    put(root / fromUtf8("чужая") / "foto.jpg", "x");
    CHECK(bad(root / fromUtf8("чужая")) == SetupBad::Foreign);
    put(root / fromUtf8("файл"), "x");
    CHECK(bad(root / fromUtf8("файл")) == SetupBad::Foreign);
    put(root / "own" / "Update.exe", "x");
    CHECK(!isProgram(root / "own") && bad(root / "own") == SetupBad::Foreign);
    put(root / "own" / "current" / "LasSubbik2Start.exe", "x");
    CHECK(isProgram(root / "own") && bad(root / "own") == SetupBad::None);
    CHECK(bad(root.root_path()) == SetupBad::NoWrite);     // сам диск — не папка программы
    // Место
    const SetupPlace little = checkSetup(root / "LasSubbik 2", 300, [](const fs::path &) { return std::uint64_t(299); });
    CHECK(little.bad == SetupBad::NoSpace && little.free == 299 && checkSetup(root / "x", 1).bad == SetupBad::None && checkSetup(root / "x", 1).free > 1000);
#ifdef _WIN32
    CHECK(bad(L"\\\\server\\share\\LasSubbik 2") == SetupBad::Network);
    // Предложение: диск, где больше места; диск Windows — личная папка
    const fs::path mine = L"C:\\Users\\a\\AppData\\Local\\LasSubbik2";
    CHECK(setupPlace(L"C:\\Windows", mine, L"D:\\", "LasSubbik 2") == fs::path(L"D:\\LasSubbik 2"));
    CHECK(setupPlace(L"C:\\Windows", mine, L"C:\\", "LasSubbik 2") == mine && setupPlace(L"C:\\Windows", mine, {}, "LasSubbik 2") == mine);
#endif

#ifdef _WIN32
    // Как в корне диска у обычного человека: файл создать нельзя, папку — можно
    const fs::path strict = root / "strict", shut = root / "shut";
    fs::create_directories(strict);
    fs::create_directories(shut);
    const auto acl = [](const fs::path &p, const wchar_t *rule) { return _wsystem((L"icacls \"" + p.wstring() + L"\" /inheritance:r " + rule + L" >nul").c_str()) == 0; };
    CHECK(acl(strict, L"/grant *S-1-5-11:(RX,AD) /grant *S-1-3-0:(OI)(CI)(IO)F") && acl(shut, L"/grant *S-1-5-11:(RX)"));
    // Машины GitHub запрет на файлы не соблюдают: тогда проверяется обычная папка, а запрет — на ПК
    {
        AppendFile no;
        const bool denied = no.create(strict / "x.tmp") != Error::None;
        no.close();
        std::error_code e;
        fs::remove(strict / "x.tmp", e);
        std::printf("  запрет на файлы %s\n", denied ? "действует" : "не действует");
    }
    CHECK(canWrite(strict) && bad(strict / "LasSubbik 2") == SetupBad::None && fs::is_empty(strict));
    // Администратору без UAC Windows создаёт папку даже против запрета: тогда и отказывать не в чем
    std::error_code ec;
    const bool may = fs::create_directory(shut / "p", ec);
    CHECK(canWrite(shut) == may && bad(shut / "LasSubbik 2") == (may ? SetupBad::None : SetupBad::NoWrite));
    _wsystem((L"icacls \"" + root.wstring() + L"\" /reset /T /Q >nul 2>nul").c_str());
#endif

    // Удаление: своё стирается, чужое — никогда
    {
        const fs::path set = root / "set", data = root / "data", own = root / fromUtf8(kModelsName), cache = root / fromUtf8(kCacheName), alien = root / fromUtf8("чужое");
        const auto text = [](const fs::path &p) { std::string s = toUtf8(p); std::replace(s.begin(), s.end(), '\\', '/'); return s; };
        put(set / "settings.json", "{\"modelsFolder\":\"" + text(own) + "\",\"serviceFolder\":\"" + text(cache) + "\"}");
        put(data / "recovery" / "a.json", "{}");
        put(own / "lama" / "package.json", "{}");
        put(own / "lama" / "net.onnx", std::string(1000, 'x'));
        put(own / "sam3" / "net.onnx.part.json", "{}");
        put(own / "Fonts" / "a.ttf", "f");
        put(own / fromUtf8("мои фото") / "1.jpg", "p");
        put(alien / "important.txt", "!");
        Cache(cache).project("p1", "ролик", 5);
        put(cache / "p1" / "frame.bin", std::string(500, 'y'));
        put(cache / "note.txt", "n");
        fs::create_directory_symlink(alien, own / "lama" / "link", ec_);
        const Leftover l = findLeftover(set, data);
        CHECK(l.models == own && l.cache == cache && l.settings == set && l.data == data && l.size() >= 1500 && l.size() < 1700);
        CHECK(l.dropModels() && !fs::exists(own / "lama") && !fs::exists(own / "sam3") && !fs::exists(cache / "p1"));
        CHECK(fs::exists(own / "Fonts" / "a.ttf") && fs::exists(own / fromUtf8("мои фото") / "1.jpg") && fs::exists(cache / "note.txt") && fs::exists(alien / "important.txt") && fs::exists(set) && fs::exists(data));
        CHECK(l.dropSettings() && !fs::exists(set) && !fs::exists(data) && !fs::exists(own / "Fonts") && fs::exists(own / fromUtf8("мои фото") / "1.jpg") && fs::exists(alien / "important.txt"));
        // Имя папки не наше, настроек нет, путь пустой — стирать нечего
        put(set / "settings.json", "{\"modelsFolder\":\"" + text(alien) + "\",\"serviceFolder\":\"\"}");
        put(alien / "x" / "package.json", "{}");
        const Leftover odd = findLeftover(set, data);
        CHECK(odd.models.empty() && odd.cache.empty() && odd.data.empty() && !odd.size() && odd.dropModels() && fs::exists(alien / "x" / "package.json"));
        put(set / "settings.json", "{\"modelsFolder\":\"LasSubbik 2 Модели\"}");
        CHECK(findLeftover(set, data).models.empty() && findLeftover(root / "no", root / "no").settings.empty());
        // Та же папка, записанная через ссылку на её диск или короткое имя, — та же папка
        fs::create_directories(root / "real" / fromUtf8(kModelsName));
        fs::create_directory_symlink(root / "real", root / "door", ec_);
        if (!ec_) {
            put(set / "settings.json", "{\"modelsFolder\":\"" + text(root / "door" / fromUtf8(kModelsName)) + "\"}");
            put(root / "real" / fromUtf8(kModelsName) / "m" / "package.json", "{}");
            const Leftover door = findLeftover(set, data);
            CHECK(!door.models.empty() && door.dropModels() && !fs::exists(root / "real" / fromUtf8(kModelsName)) && fs::exists(root / "real"));
        }
        // Всё в «Данных»: каждая галочка стирает своё
        for (const bool models : {false, true}) {
            const fs::path home = root / fromUtf8(kHomeName), m = home / fromUtf8(kHomeModels), c = home / fromUtf8(kHomeCache);
            put(home / "settings.json", "{}");
            put(home / "Data" / "recovery" / "a.json", "{}");
            put(m / "lama" / "package.json", "{}");
            put(m / "Fonts" / "a.ttf", "f");
            Cache(c).project("p1", "ролик", 5);
            const Leftover in = findLeftover(home, home / "Data");
            CHECK(in.models == m && in.cache == c && in.size() > 0);
            if (models) CHECK(in.dropModels() && !fs::exists(m / "lama") && !fs::exists(c) && fs::exists(m / "Fonts" / "a.ttf") && fs::exists(home / "settings.json"));
            CHECK(in.dropSettings() && !fs::exists(home / "settings.json") && !fs::exists(home / "Data") && !fs::exists(m / "Fonts"));
            CHECK(models ? !fs::exists(home) : fs::exists(m / "lama" / "package.json") && in.dropModels() && in.dropSettings() && !fs::exists(home));
        }
        // Ставить туда, где от прошлой программы остались только «Данные», можно
        put(root / "again" / fromUtf8(kHomeName) / "settings.json", "{}");
        CHECK(checkSetup(root / "again", 1).bad == SetupBad::None);
        put(root / "again" / "1.txt", "x");
        CHECK(checkSetup(root / "again", 1).bad == SetupBad::Foreign);
        // Занятый файл: правду говорим, остальное стёрто
#ifdef _WIN32
        const HANDLE h = CreateFileW((set / "settings.json").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(!findLeftover(set, data).dropSettings() && fs::exists(set / "settings.json"));
        CloseHandle(h);
#endif
        CHECK(findLeftover(set, data).dropSettings() && !fs::exists(set));
    }

    // Груз: сколько положили, столько и вынули; обрезанный файл узнаётся
    std::string cargo(3'000'001, '\0');
    for (std::size_t i = 0; i < cargo.size(); ++i) cargo[i] = char(i * 31 >> 3);
    const std::string head(1234, 'h');
    const SetupCargo c{head.size(), cargo.size(), 777};
    put(root / "s.exe", head + cargo + cargoTail(c));
    const auto got = findCargo(root / "s.exe");
    CHECK(got && got->at == c.at && got->size == c.size && got->need == 777);
    double last = 0;
    CHECK(got && takeCargo(root / "s.exe", *got, root / "out.exe", [&](double k) { const bool up = k > last; last = k; return up; }) && last == 1);
    std::string back;
    CHECK(readFile(root / "out.exe", back) == Error::None && back == cargo);
    CHECK(got && !takeCargo(root / "s.exe", *got, root / "out.exe", [](double) { return false; }));
    put(root / "cut.exe", (head + cargo + cargoTail(c)).substr(0, 2'000'000));
    put(root / "tail.exe", head + cargo.substr(5) + cargoTail(c));
    put(root / "none.exe", "x");
    CHECK(!findCargo(root / "cut.exe") && !findCargo(root / "tail.exe") && !findCargo(root / "none.exe") && !findCargo(root / fromUtf8("нет.exe")));
    fs::remove_all(root);
    std::printf("Установка: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
