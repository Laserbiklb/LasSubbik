#include "home.h"
#include "json.h"
#include "storage.h"
#include <chrono>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace core {
namespace {
constexpr const char *kMarkName = "moved.json", *kStage = "Данные.new";
fs::path in(const fs::path &dir, const char *name) { return dir / fromUtf8(name); }
bool dir(const fs::path &p) { std::error_code ec; return !p.empty() && fs::is_directory(p, ec); }

// Переименовать; кто-то держит файл — подождать, а потом перенести всё, что отдают
bool carry(const fs::path &from, const fs::path &to, int waitMs) {
    std::error_code ec;
    const bool twice = !dir(from) && fs::exists(to, ec);
    for (int t = 0; !twice || fs::last_write_time(from, ec) > fs::last_write_time(to, ec); t += 100) {
        fs::rename(from, to, ec);
        if (!ec) return true;
        if (t >= waitMs) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (!dir(from) && fs::exists(to, ec) && !dir(to)) {        // сливаются две половины: остаётся то, что новее
        const auto a = fs::last_write_time(from, ec), b = fs::last_write_time(to, ec);
        if (!ec && a <= b) return fs::remove(from, ec);
    }
    if (isLink(from) || !dir(from)) return false;
    fs::create_directories(to, ec);
    std::vector<fs::path> all;
    for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) all.push_back(it->path());
    bool ok = true;
    for (const fs::path &p : all) ok = carry(p, to / p.filename(), 0) && ok;
    fs::remove(from, ec);
    return ok && !fs::exists(from, ec);
}
Error copyInto(const fs::path &from, const fs::path &to, const fs::path &skip) {
    std::error_code ec;
    fs::create_directories(to, ec);
    if (ec) return Error::ReadOnly;
    for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().filename() == skip || isLink(it->path())) continue;
        const fs::path t = to / it->path().filename();
        std::error_code e;
        if (it->is_directory(e)) { if (const Error r = copyInto(it->path(), t, {}); r != Error::None) return r; continue; }
        // Второе имя того же файла — сразу и без лишнего места; другой диск — обычная копия
        fs::create_hard_link(it->path(), t, e);
        if (e) { e.clear(); fs::copy_file(it->path(), t, e); }
        if (e) return e == std::errc::no_space_on_device ? Error::NoSpace : Error::Io;
    }
    return ec ? Error::Io : Error::None;
}
}  // namespace

fs::path homeIn(const fs::path &root) { return in(root, kHomeName); }
bool isHome(const fs::path &d) { std::error_code ec; return dir(d) && (fs::exists(d / "settings.json", ec) || fs::exists(d / "settings.copy.json", ec) || dir(d / "Data")); }

Home findHome(const HomeWays &w) {
    const auto at = [](HomeState s, const fs::path &p) { return Home{s, p, p / "Data"}; };
    const Home old{HomeState::Old, w.oldSettings, w.oldData};
    if (w.root.empty()) return old;
    if (dir(w.noted)) return at(HomeState::Ready, w.noted);
    const fs::path own = homeIn(w.root);
    if (isHome(own)) return at(HomeState::Ready, own);
    std::error_code ec;
    if (!w.noted.empty() && !insideOf(w.noted, w.root) && !fs::exists(w.noted.root_path(), ec)) return at(HomeState::Lost, w.noted);
    if (dir(w.oldSettings) || dir(w.oldData)) return old;
    return at(HomeState::Fresh, own);
}

Error adoptOld(const HomeWays &w, const std::function<void(const char *)> &step) {
    const auto at = [&](const char *s) { if (step) step(s); };
    const fs::path own = homeIn(w.root), stage = in(w.root, kStage);
    std::error_code ec;
    if (!removeTree(stage)) return Error::Busy;
    const auto fail = [&](Error e) { removeTree(stage); return e; };
    fs::create_directories(stage, ec);
    if (ec) return Error::ReadOnly;
    if (dir(w.oldSettings)) if (const Error e = copyInto(w.oldSettings, stage, {}); e != Error::None) return fail(e);
    at("settings");
    // Скачанное обновление не нужно: оно уже стоит, а следующее скачается заново
    if (dir(w.oldData)) if (const Error e = copyInto(w.oldData, stage / "Data", "update"); e != Error::None) return fail(e);
    at("data");
    // Модели и кэш могли лежать внутри прежних папок: в настройках — уже новое место
    for (const char *name : {"settings.json", "settings.copy.json"}) {
        std::string s;
        Json set;
        if (readFile(stage / name, s) != Error::None || !Json::parse(s, set)) continue;
        bool any = false;
        for (const char *key : {"modelsFolder", "serviceFolder"}) {
            const fs::path p = fromUtf8(set[key].toString());
            if (p.empty()) continue;
            const bool data = !w.oldData.empty() && insideOf(p, w.oldData);
            if (!data && (w.oldSettings.empty() || !insideOf(p, w.oldSettings))) continue;
            set.set(key, toUtf8((data ? own / "Data" / p.lexically_relative(w.oldData) : own / p.lexically_relative(w.oldSettings)).lexically_normal().make_preferred()));
            any = true;
        }
        if (any) if (const Error e = writeFile(stage / name, set.dump()); e != Error::None) return fail(e);
    }
    Json j{Json::Object()};
    j.set("settings", toUtf8(w.oldSettings));
    j.set("data", toUtf8(w.oldData));
    if (const Error e = writeFile(stage / kMarkName, j.dump()); e != Error::None) return fail(e);
    fs::remove(own, ec);                      // пустая — не помеха, непустая не удалится
    if (fs::exists(own, ec)) return fail(Error::Busy);
    at("ready");
    fs::rename(stage, own, ec);
    if (ec) return fail(Error::Busy);
    at("moved");
    return Error::None;
}

bool dropOld(const HomeWays &w) {
    const Home h = findHome(w);
    if (h.state != HomeState::Ready) return true;
    const fs::path mark = h.settings / kMarkName;
    std::string s;
    Json j;
    if (readFile(mark, s) != Error::None || !Json::parse(s, j)) return true;
    bool ok = true;
    // Стирается только то, откуда переехали
    for (const auto &[key, p] : {std::pair{"settings", w.oldSettings}, std::pair{"data", w.oldData}})
        if (!p.empty() && j[key].toString() == toUtf8(p) && !insideOf(h.settings, p)) ok = removeTree(p) && ok;
    std::error_code ec;
    if (ok) fs::remove(mark, ec);
    return ok;
}

Aside homeAside(const fs::path &root, const char *name, const Note &note, int waitMs) {
    const fs::path own = homeIn(root);
    std::error_code ec;
    if (!dir(own)) return {};
    if (fs::is_empty(own, ec)) { fs::remove(own, ec); return {}; }
    fs::path to = in(root.parent_path(), name);
    for (int n = 2; fs::exists(to, ec); ++n) to = in(root.parent_path(), (std::string(name) + " (" + std::to_string(n) + ")").c_str());
    if (note) note(to);
    return {carry(own, to, waitMs), to};
}

bool homeBack(const fs::path &root, const fs::path &at, const Note &note, int waitMs) {
    if (at.empty() || !dir(at)) return true;
    const fs::path own = homeIn(root);
    std::error_code ec;
    fs::create_directories(root, ec);
    fs::remove(own, ec);
    const bool ok = carry(at, own, waitMs);
    if (ok && note) note(own);                // не всё вернулось — записано прежнее место, оно ещё есть
    return ok;
}

namespace {
bool programs(const fs::path &p) {
    std::string n = toUtf8(p.filename());
    for (char &c : n) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    const std::string e = n.size() > 4 ? n.substr(n.size() - 4) : std::string();
    return n == "current" || n == "packages" || n == "update.exe" || n == kHomeMove || n == "desktop.ini" || n.starts_with(".") || n.starts_with("velopack") || (n.starts_with("lassubbik") && e == ".exe") || p.filename() == fromUtf8(kHomeName) || p.filename() == fromUtf8(kStage);
}
}  // namespace

Aside othersAside(const fs::path &root, bool some) {
    std::error_code ec;
    std::vector<fs::path> all;
    if (dir(root)) for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) if (!programs(it->path())) all.push_back(it->path());
    if (all.empty()) return {};
    fs::path to = in(root.parent_path(), kHomeOthers);
    for (int n = 2; fs::exists(to, ec); ++n) to = in(root.parent_path(), (std::string(kHomeOthers) + " (" + std::to_string(n) + ")").c_str());
    fs::create_directories(to, ec);
    Aside r{!ec, to};
    for (const fs::path &p : all) if (r.ok || some) r.ok = carry(p, to / p.filename(), 1000) && r.ok;
    if (!r.ok && !some) othersBack(root, to);                       // заняты — ничего не трогаем
    return r;
}

bool othersBack(const fs::path &root, const fs::path &at) {
    if (at.empty() || !dir(at)) return true;
    std::error_code ec;
    fs::create_directories(root, ec);
    std::vector<fs::path> all;
    for (fs::directory_iterator it(at, ec), end; !ec && it != end; it.increment(ec)) all.push_back(it->path());
    bool ok = true;
    for (const fs::path &p : all) ok = carry(p, root / p.filename(), 1000) && ok;
    fs::remove(at, ec);
    return ok;
}

bool movedAside(const fs::path &noted) {
    const std::string n = toUtf8(noted.filename());
    return n.starts_with(kHomeAside) || n.starts_with(kHomeLeft);
}

bool onlyHome(const fs::path &d) {
    std::error_code ec;
    int n = 0;
    for (fs::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec), ++n) if (it->path().filename() != fromUtf8(kHomeName)) return false;
    return n == 1 && isHome(homeIn(d));
}

#ifdef _WIN32
fs::path installRoot(const fs::path &exe) {
    const fs::path here = exe.parent_path(), root = here.parent_path();
    std::error_code ec;
    return !_wcsicmp(here.filename().c_str(), L"current") && fs::exists(root / L"Update.exe", ec) ? root : fs::path();
}
fs::path notedHome(const wchar_t *id) {
    std::vector<wchar_t> b(32768);
    DWORD n = DWORD(b.size() * sizeof(wchar_t));
    if (RegGetValueW(HKEY_CURRENT_USER, (std::wstring(L"Software\\") + id).c_str(), L"Files", RRF_RT_REG_SZ, nullptr, b.data(), &n)) return {};
    const fs::path p(b.data());
    return p.is_absolute() ? p : fs::path();
}
bool noteHome(const wchar_t *id, const fs::path &p) {
    const std::wstring key = std::wstring(L"Software\\") + id, s = p.wstring();
    if (!s.empty()) return !RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), L"Files", REG_SZ, s.c_str(), DWORD((s.size() + 1) * sizeof(wchar_t)));
    RegDeleteKeyValueW(HKEY_CURRENT_USER, key.c_str(), L"Files");
    RegDeleteKeyW(HKEY_CURRENT_USER, key.c_str());
    return true;
}
HomeWays homeWays(const fs::path &exe, const wchar_t *id, const wchar_t *name) {
    const auto env = [](const wchar_t *n) { std::vector<wchar_t> b(32768); const DWORD k = GetEnvironmentVariableW(n, b.data(), DWORD(b.size())); return fs::path(k && k < b.size() ? std::wstring(b.data(), k) : std::wstring()); };
    return {installRoot(exe), env(L"APPDATA") / name, env(L"LOCALAPPDATA") / (std::wstring(name) + L" Data"), notedHome(id)};
}
#endif

}  // namespace core
