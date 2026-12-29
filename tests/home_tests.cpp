// Папка «Данные»: где её искать, переезд с прежних мест, обрыв на каждом шаге, удаление и установка поверх
#include "home.h"
#include "json.h"
#include "recovery.h"
#include "session.h"
#include "storage.h"
#include <cstdio>
#include <cstring>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

using namespace core;
static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
static fs::path root;
static void put(const fs::path &p, const std::string &s) { std::error_code ec; fs::create_directories(p.parent_path(), ec); CHECK(writeFile(p, s) == Error::None); }
static std::string get(const fs::path &p) { std::string s; return readFile(p, s) == Error::None ? s : "?"; }
static fs::path ru(const char *s) { return fromUtf8(s); }
struct Stand { fs::path base; HomeWays w; fs::path own; };
static Stand place(const char *name) {
    const fs::path b = root / ru(name);
    fs::remove_all(b);
    put(b / "prog" / "Update.exe", "u");
    put(b / "prog" / "current" / "LasSubbik2Start.exe", "s");
    return {b, {b / "prog", b / "roaming" / "LasSubbik 2", b / "local" / "LasSubbik 2 Data", {}}, homeIn(b / "prog")};
}
static Id oldLife(const Stand &p) {           // человек поработал в 2.0.2 и не сохранил проект
    put(p.w.oldSettings / "settings.json", "{\"a\":1}");
    put(p.w.oldSettings / ru("шрифты") / "1.txt", "1");
    put(p.w.oldData / "log" / "2026-12-28.txt", "журнал");
    put(p.w.oldData / "update.json", "{\"seen\":\"2.0.2\"}");
    put(p.w.oldData / "update" / "P-full.nupkg", "много");
    Session s(p.w.oldData, "2.0.2", 100, [](std::function<void()>) {});
    s.doc.commit(withFps(s.doc.project(), 48, 1), "fps", 5);
    CHECK(s.drain(10000));
    put(p.w.oldData / s.id().text() / "audio" / "voice.wav", "голос");
    return s.id();
}
static bool whole(const Home &h, const Id &id) {
    if (get(h.settings / "settings.json") != "{\"a\":1}" || get(h.settings / ru("шрифты") / "1.txt") != "1" || get(h.data / "log" / "2026-12-28.txt") != "журнал") return false;
    healPending(h.data);
    const auto l = findPending(h.data);
    if (l.size() != 1 || l[0].id != id || !insideOf(l[0].journal, h.data)) return false;
    const Recovered r = recover(l[0], 100);
    return r.error == Error::None && r.state.project.settings()->fpsNum == 48 && get(h.data / id.text() / "audio" / "voice.wav") == "голос";
}

int main() {
#ifdef _WIN32
    const auto pid = GetCurrentProcessId();
#else
    const auto pid = getpid();
#endif
    root = fs::temp_directory_path() / ("lassubbik-home-" + std::to_string(pid));
    fs::create_directories(root);
    {   // Первый запуск: ничего не было
        Stand p = place("новый");
        Home h = findHome(p.w);
        CHECK(h.state == HomeState::Fresh && h.settings == p.own && h.data == p.own / "Data" && dropOld(p.w));
        put(h.settings / "settings.json", "{}");
        CHECK(findHome(p.w).state == HomeState::Ready);
        HomeWays dev = p.w;                   // из сборки — по-прежнему
        dev.root.clear();
        CHECK(findHome(dev).settings == p.w.oldSettings && findHome(dev).data == p.w.oldData);
    }
    {   // Переезд
        const Stand p = place("переезд");
        const Id id = oldLife(p);
        CHECK(findHome(p.w).state == HomeState::Old && findHome(p.w).settings == p.w.oldSettings);
        CHECK(adoptOld(p.w) == Error::None);
        const Home h = findHome(p.w);
        CHECK(h.state == HomeState::Ready && h.settings == p.own && fs::exists(p.w.oldSettings) && fs::exists(p.w.oldData));
        CHECK(dropOld(p.w) && !fs::exists(p.w.oldSettings) && !fs::exists(p.w.oldData) && whole(h, id));
        CHECK(!fs::exists(h.data / "update") && get(h.data / "update.json") == "{\"seen\":\"2.0.2\"}" && !fs::exists(h.settings / "moved.json"));
        // Прежние папки появились снова (поставили старую версию) — это уже не наше дело
        put(p.w.oldSettings / "settings.json", "{\"b\":2}");
        CHECK(dropOld(p.w) && get(p.w.oldSettings / "settings.json") == "{\"b\":2}" && findHome(p.w).settings == p.own);
    }
    // Обрыв на каждом шаге: ничего не потеряно, следующий запуск доводит до конца
    for (const char *at : {"settings", "data", "ready", "moved"}) {
        const Stand p = place("обрыв");
        const Id id = oldLife(p);
        struct Cut {};
        try { adoptOld(p.w, [&](const char *s) { if (!std::strcmp(s, at)) throw Cut(); }); CHECK(false); } catch (const Cut &) {}
        const bool moved = !std::strcmp(at, "moved");
        CHECK(findHome(p.w).state == (moved ? HomeState::Ready : HomeState::Old));
        if (!moved) CHECK(whole(findHome(p.w), id) && adoptOld(p.w) == Error::None);
        CHECK(dropOld(p.w) && !fs::exists(p.w.oldData) && whole(findHome(p.w), id) && !fs::exists(p.w.root / ru("Данные.new")));
    }
    {   // Чужое на месте «Данных» — остаёмся, где были
        const Stand p = place("занято");
        const Id id = oldLife(p);
        put(p.own / ru("чужое.txt"), "!");
        CHECK(adoptOld(p.w) != Error::None && findHome(p.w).state == HomeState::Old && whole(findHome(p.w), id) && get(p.own / ru("чужое.txt")) == "!");
    }
#ifdef _WIN32
    {   // Прежний файл держит чужая программа: переехали, уборка — в следующий раз
        const Stand p = place("держат");
        const Id id = oldLife(p);
        const HANDLE f = CreateFileW((p.w.oldData / "log" / "2026-12-28.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(adoptOld(p.w) == Error::None && !dropOld(p.w) && whole(findHome(p.w), id));
        CloseHandle(f);
        CHECK(dropOld(p.w) && !fs::exists(p.w.oldData) && whole(findHome(p.w), id));
    }
#endif
    {   // Удаление и установка поверх: папку программы стирают целиком
        Stand p = place("удаление");
        const Id id = oldLife(p);
        CHECK(adoptOld(p.w) == Error::None && dropOld(p.w));
        put(p.own / ru(kHomeModels) / "lama" / "package.json", "{}");
        const auto note = [&](const fs::path &x) { p.w.noted = x; };
        const Aside a = homeAside(p.w.root, kHomeAside, note, 0);
        CHECK(a.ok && !fs::exists(p.own) && p.w.noted == a.at && whole(findHome(p.w), id));
        fs::remove_all(p.w.root);
        CHECK(findHome(p.w).settings == a.at && homeBack(p.w.root, a.at, note, 0) && p.w.noted == p.own && !fs::exists(a.at) && whole(findHome(p.w), id));
        CHECK(fs::exists(p.own / ru(kHomeModels) / "lama" / "package.json") && onlyHome(p.w.root));
        put(p.w.root / "1.txt", "x");
        CHECK(!onlyHome(p.w.root) && !onlyHome(p.base));
        CHECK(movedAside(a.at) && movedAside(p.base / ru(kHomeLeft)) && !movedAside(p.base / ru(kHomeOut)) && !movedAside(p.own) && !movedAside({}));
        // Записали новое место, а переименовать не успели; и наоборот
        p.w.noted = a.at;
        CHECK(findHome(p.w).settings == p.own && whole(findHome(p.w), id));
        // Рядом уже лежит такая папка — её не трогаем
        put(p.base / ru(kHomeAside) / "1.txt", "чужая");
        const Aside b = homeAside(p.w.root, kHomeAside, note, 0);
        CHECK(b.ok && b.at != a.at && get(p.base / ru(kHomeAside) / "1.txt") == "чужая" && whole(findHome(p.w), id) && homeBack(p.w.root, b.at, note, 0));
        CHECK(homeAside(p.base / "нет", kHomeAside, note, 0).at.empty() && homeBack(p.w.root, {}, note, 0));
#ifdef _WIN32
        // Файл заняли: вынесли, сколько дали, и вернули как было
        const HANDLE f = CreateFileW((p.own / "settings.json").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        const Aside c = homeAside(p.w.root, kHomeAside, note, 0);
        CHECK(!c.ok && fs::exists(p.own / "settings.json") && homeBack(p.w.root, c.at, note, 0));
        CloseHandle(f);
        CHECK(findHome(p.w).settings == p.own && whole(findHome(p.w), id));
#endif
    }
    {   // Проекты, сохранённые прямо в папку программы: выносятся рядом и возвращаются
        Stand p = place("чужое");
        put(p.w.root / "current" / "a.dll", "x");
        put(p.w.root / "Update.exe", "x");
        put(p.w.root / "LasSubbik 2.exe", "x");
        put(p.own / "settings.json", "{}");
        CHECK(othersAside(p.w.root).at.empty());
        put(p.w.root / ru("Мой ролик.lsub"), "проект");
        put(p.w.root / ru("Видео") / "1.mp4", "кино");
        const Aside a = othersAside(p.w.root);
        CHECK(a.ok && a.at == p.base / ru(kHomeOthers) && get(a.at / ru("Мой ролик.lsub")) == "проект" && get(a.at / ru("Видео") / "1.mp4") == "кино");
        CHECK(!fs::exists(p.w.root / ru("Мой ролик.lsub")) && fs::exists(p.w.root / "Update.exe") && fs::exists(p.w.root / "LasSubbik 2.exe") && fs::exists(p.own / "settings.json"));
        CHECK(othersBack(p.w.root, a.at) && !fs::exists(a.at) && get(p.w.root / ru("Мой ролик.lsub")) == "проект" && get(p.w.root / ru("Видео") / "1.mp4") == "кино");
    }
    {   // Модели лежали внутри прежней папки данных: в настройках — новое место
        const Stand p = place("внутри");
        oldLife(p);
        Json j{Json::Object()};
        j.set("modelsFolder", toUtf8(p.w.oldData / "M"));
        j.set("serviceFolder", toUtf8(p.base / ru("Отдельно")));
        put(p.w.oldSettings / "settings.json", j.dump());
        put(p.w.oldData / "M" / "1.txt", "модель");
        CHECK(adoptOld(p.w) == Error::None && dropOld(p.w));
        Json now;
        CHECK(Json::parse(get(p.own / "settings.json"), now) && get(fromUtf8(now["modelsFolder"].toString()) / "1.txt") == "модель" && fromUtf8(now["serviceFolder"].toString()) == p.base / ru("Отдельно"));
    }
    {   // Вернулось не всё: следующий запуск сливает половины, новое не затирается
        Stand p = place("половины");
        const auto note = [&](const fs::path &x) { p.w.noted = x; };
        const fs::path at = p.base / ru(kHomeAside);
        put(at / "Data" / "1.txt", "осталось");
        put(at / "settings.json", "старые");
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        put(p.own / "settings.json", "новые");
        CHECK(homeBack(p.w.root, at, note, 0) && !fs::exists(at) && get(p.own / "settings.json") == "новые" && get(p.own / "Data" / "1.txt") == "осталось");
    }
    {   // Выбранное место: диск на месте, папку стёрли, диска нет
        Stand p = place("место");
        oldLife(p);
        p.w.noted = p.base / ru(kHomeOut);
        CHECK(findHome(p.w).state == HomeState::Old);
        put(p.w.noted / "settings.json", "{}");
        CHECK(findHome(p.w).state == HomeState::Ready && findHome(p.w).settings == p.w.noted);
#ifdef _WIN32
        wchar_t letter = 0;
        for (wchar_t c = L'Z'; c > L'C' && !letter; --c) if (!(GetLogicalDrives() >> (c - L'A') & 1)) letter = c;
        p.w.noted = fs::path(std::wstring{letter, L':', L'\\'}) / ru(kHomeOut);
        CHECK(findHome(p.w).state == HomeState::Lost && findHome(p.w).settings == p.w.noted);
        const wchar_t id[] = L"LasSubbik2HomeTest";
        CHECK(notedHome(id).empty() && noteHome(id, p.own) && notedHome(id) == p.own && noteHome(id, {}) && notedHome(id).empty());
        CHECK(installRoot(p.w.root / "current" / "LasSubbik2.exe") == p.w.root && installRoot(p.w.root / "LasSubbik2.exe").empty());
#endif
    }
    std::error_code ec;
    fs::remove_all(root, ec);
    CHECK(!fs::exists(root, ec));
    std::printf("Папка «Данные»: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
