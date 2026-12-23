#include "crash.h"
#include "json.h"
#include "recovery.h"
#include <algorithm>
#include <cstring>

namespace core {

HangWatch::Event HangWatch::tick(std::int64_t now, std::uint64_t beat) {
    const std::int64_t dt = m_last < 0 ? 0 : std::clamp<std::int64_t>(now - m_last, 0, kStep);
    m_last = now;
    if (beat != m_beat) {
        m_beat = beat;
        m_still = 0;
        m_limit = kLimit;
        return std::exchange(m_hung, false) ? Event::Revived : Event::None;
    }
    m_still += dt;
    if (m_hung || m_still < m_limit) return Event::None;
    m_hung = true;
    return Event::Hung;
}

void HangWatch::wait() {
    m_hung = false;
    m_still = 0;
    m_limit = kAgain;
}

bool isCrash(std::uint32_t c, bool dump) {
    if (dump) return true;
    if (c == 0xC000013A) return false;        // закрыли консоль или Ctrl+C
    const std::uint32_t n = c >> 28;
    return n == 0x8 || n == 0xC || n == 0xE;  // код исключения, а не обычного выхода
}

fs::path reportsFolder(const fs::path &data) { return data / "reports"; }

namespace {
bool pathByte(unsigned char c) { return c >= 0x20 && c != 0x7F && !std::strchr("\"<>|?*", c); }
bool keepName(const std::string &n) {         // имена библиотек нужны, чтобы прочитать дамп
    const auto dot = n.rfind('.');
    if (dot == std::string::npos) return false;
    std::string e = n.substr(dot + 1);
    for (char &c : e) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    static const char *ok[] = {"dll", "exe", "pdb", "drv", "sys", "cpl", "ax", "ocx", "mui", "nls", "winmd", "tlb"};
    return std::any_of(std::begin(ok), std::end(ok), [&](const char *x) { return e == x; });
}
void eraseAll(std::string &b, const std::string &what) {
    if (what.empty()) return;
    for (std::size_t i = 0; (i = b.find(what, i)) != std::string::npos; i += what.size()) {
        // В UTF-16 меняем оба байта, в UTF-8 — каждый: длина прежняя
        std::fill(b.begin() + std::ptrdiff_t(i), b.begin() + std::ptrdiff_t(i + what.size()), '*');
    }
}
std::string utf16(const std::string &u8) {
    std::string r;
    for (const char16_t c : fromUtf8(u8).u16string()) { r += char(c & 0xFF); r += char(c >> 8); }
    return r;
}
}  // namespace

void scrubDump(std::string &b, const std::vector<std::string> &secrets) {
    const std::size_t n = b.size();
    const auto u = [&](std::size_t i) { return static_cast<unsigned char>(b[i]); };
    // Пути: «C:\…», «\\сервер\…» в UTF-16 и в обычных байтах
    for (std::size_t i = 0; i + 6 < n; ++i) {
        const auto letter = [](unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
        const auto slash = [](unsigned char c) { return c == '\\' || c == '/'; };
        std::size_t w = 0, from = 0;
        if (letter(u(i)) && !u(i + 1) && b[i + 2] == ':' && !u(i + 3) && slash(u(i + 4)) && !u(i + 5)) w = 2, from = i + 6;
        else if (b[i] == '\\' && !u(i + 1) && b[i + 2] == '\\' && !u(i + 3) && letter(u(i + 4)) && !u(i + 5)) w = 2, from = i + 4;
        else if (letter(u(i)) && b[i + 1] == ':' && slash(u(i + 2)) && pathByte(u(i + 3)) && pathByte(u(i + 4)) && (i == 0 || !letter(u(i - 1)))) w = 1, from = i + 3;
        else if (b[i] == '\\' && b[i + 1] == '\\' && letter(u(i + 2)) && pathByte(u(i + 3)) && (i == 0 || !pathByte(u(i - 1)))) w = 1, from = i + 2;
        else {
            // Обрывок пути без начала: «\\папка\\имя.mp4»
            const auto run = [&](std::size_t from, std::size_t step) { std::size_t k = 0; while (k < 5 && from + step <= n && pathByte(u(from)) && u(from) < 0x80 && (step == 1 || !u(from + 1))) ++k, from += step; return k == 5; };
            if (b[i] == '\\' && !u(i + 1) && run(i + 2, 2)) w = 2, from = i + 2;
            else if (b[i] == '\\' && run(i + 1, 1)) w = 1, from = i + 1;
        }
        if (!w) continue;
        std::size_t e = from, name = from;
        std::string tail;
        for (; e + w <= n; e += w) {
            const unsigned c = w == 1 ? u(e) : u(e) | u(e + 1) << 8;
            if (c < 0x20 || (c < 0x80 && !pathByte(static_cast<unsigned char>(c)))) break;
            if (c >= 0x2000 && w == 2) break;  // это уже не путь, а следующие данные
            if (slash(static_cast<unsigned char>(c)) && c < 0x80) { name = e + w; tail.clear(); }
            else tail += c < 0x80 ? char(c) : '#';
        }
        const std::size_t stop = keepName(tail) ? name : e;
        for (std::size_t k = from; k < stop; k += w) {
            const unsigned c = w == 1 ? u(k) : u(k) | u(k + 1) << 8;
            if (c < 0x80 && slash(static_cast<unsigned char>(c))) continue;
            b[k] = '*';
            if (w == 2) b[k + 1] = 0;
        }
        i = e > i ? e - 1 : i;
    }
    for (const std::string &s : secrets) {
        if (s.size() < 4) continue;
        eraseAll(b, s);
        const std::string wide = utf16(s);
        for (std::size_t i = 0; (i = b.find(wide, i)) != std::string::npos; i += wide.size())
            for (std::size_t k = 0; k < wide.size(); k += 2) { b[i + k] = '*'; b[i + k + 1] = 0; }
    }
    // Обрывок имени, у которого начало пути уже затёрто другими данными: «wedding.». По виду его не отличить
    // от любого другого слова, поэтому в UTF-16 из слов от четырёх букв остаются только имена библиотек
    for (std::size_t i = 0; i + 8 <= n; ++i) {
        const auto letter = [&](std::size_t k) { return k + 2 <= n && !u(k + 1) && u(k) < 0x80 && (pathByte(u(k)) || u(k) == '*'); };
        if (!letter(i)) continue;
        std::size_t e = i;
        std::string word;
        for (; letter(e); e += 2) word += char(u(e));
        // Меньше трёх букв — не имя: регистры процессора в снимке выглядят как «3++S++», без них его не прочитать
        const auto letters = std::count_if(word.begin(), word.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); });
        if (word.size() < 4 || letters < 3) { i = e - 1; continue; }
        if (const auto slash = word.find_last_of("\\/"); !keepName(slash == std::string::npos ? word : word.substr(slash + 1)))
            for (std::size_t k = i; k < e; k += 2) if (b[k] != '\\' && b[k] != '/' && b[k] != ':') b[k] = '*';
        i = e - 1;
    }
    // Русский текст: от трёх букв подряд, в обычных байтах — от четырёх
    for (std::size_t i = 0; i + 8 <= n;) {
        std::size_t e = i;
        while (e + 2 <= n && u(e + 1) == 4 && u(e) <= 0x5F) e += 2;
        if (e - i >= 6) { for (std::size_t k = i; k < e; k += 2) { b[k] = '*'; b[k + 1] = 0; } i = e; continue; }
        e = i;
        while (e + 2 <= n && (u(e) == 0xD0 || u(e) == 0xD1) && u(e + 1) >= 0x80 && u(e + 1) < 0xC0) e += 2;
        if (e - i >= 8) { std::fill(b.begin() + std::ptrdiff_t(i), b.begin() + std::ptrdiff_t(e), '*'); i = e; continue; }
        ++i;
    }
}

namespace {
bool plain(const std::string &s) {            // значение из списка вариантов: «ru», «fit.height», «0.5»
    return s.size() <= 24 && std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' || c == '#';
    });
}
bool personal(std::string k) {
    for (char &c : k) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    static const char *bad[] = {"key", "token", "secret", "password", "contact", "recent", "folder", "path", "place", "file", "name", "url"};
    return std::any_of(std::begin(bad), std::end(bad), [&](const char *b) { return k.find(b) != std::string::npos; });
}
Json cleaned(const Json &v) {
    if (v.isObject()) {
        Json r(Json::Object{});
        for (const auto &[k, x] : v.object()) {
            if (!plain(k)) continue;          // имя поля тоже бывает путём
            r.set(k, personal(k) ? Json("<hidden>") : cleaned(x));
        }
        return r;
    }
    if (v.isArray()) {
        Json::Array a;
        for (const Json &x : v.array()) a.push_back(cleaned(x));
        return Json(std::move(a));
    }
    return v.isString() && !plain(v.toString()) ? Json("<hidden>") : v;
}
}  // namespace

std::string settingsForReport(std::string_view text) {
    Json j;
    return Json::parse(text, j) && j.isObject() ? cleaned(j).dump() : std::string();
}

Error collectCase(const fs::path &folder, const CrashWhere &w, const fs::path &dump, const std::vector<std::string> &secrets) {
    std::error_code ec;
    const fs::path files = folder / "files";
    fs::create_directories(files / "project", ec);
    Error first = Error::None;
    const auto put = [&](const fs::path &p, std::string_view s) { if (const Error e = writeFile(p, s); e != Error::None && first == Error::None) first = e; };
    std::string s;
    for (const fs::path &p : Log::files(w.data / "log")) if (readFile(p, s) == Error::None) put(files / p.filename(), s);
    if (!dump.empty() && readFile(dump, s) == Error::None) {
        // Имя проекта и его папки сторож знает: в обычных байтах их обрывок тоже не остаётся
        std::vector<std::string> hide = secrets;
        for (const fs::path &p : w.project.parent_path().relative_path())
            if (const std::string name = toUtf8(p); !name.starts_with("LasSubbik")) hide.push_back(name);   // иначе сотрётся имя самой программы
        hide.push_back(toUtf8(w.project.stem()));
        std::sort(hide.begin(), hide.end(), [](const auto &a, const auto &b) { return a.size() > b.size(); });
        scrubDump(s, hide);
        put(files / "crash.dmp", s);
    }
    if (readFile(w.settings, s) == Error::None) if (const std::string t = settingsForReport(s); !t.empty()) put(files / "settings.json", t);
    // Проект лежит здесь, на этом компьютере; уйдёт, только если его приложат
    const auto copy = [&](const fs::path &from, const fs::path &name) { if (!from.empty() && fs::exists(from, ec)) fs::copy_file(from, files / "project" / name, fs::copy_options::overwrite_existing, ec); };
    if (!w.project.empty()) {
        copy(w.project, w.project.filename());
        copy(Journal::nearPath(w.project), Journal::nearPath(w.project).filename());
    }
    if (const Id id = Id::parse(w.id)) {
        const fs::path j = Journal::dataPath(w.data, id);
        copy(j, j.filename());
    }
    Json j(Json::Object{});
    j.set("kind", w.kind);
    j.set("app", w.app);
    j.set("action", w.action);
    j.set("display", w.display);
    j.set("code", std::int64_t(w.code));
    j.set("time", w.time);
    j.set("data", toUtf8(w.data));
    j.set("settings", toUtf8(w.settings));
    j.set("project", toUtf8(w.project));
    j.set("id", w.id);
    put(folder / "case.json", j.dump());      // последним: есть case.json — копия полная
    return first;
}

bool readCase(const fs::path &folder, CrashWhere &w) {
    std::string s;
    Json j;
    if (readFile(folder / "case.json", s) != Error::None || !Json::parse(s, j)) return false;
    w.kind = j["kind"].toString();
    w.app = j["app"].toString();
    w.action = j["action"].toString();
    w.display = j["display"].toString();
    w.code = std::uint32_t(j["code"].toInt());
    w.time = j["time"].toInt();
    w.data = fromUtf8(j["data"].toString());
    w.settings = fromUtf8(j["settings"].toString());
    w.project = fromUtf8(j["project"].toString());
    w.id = j["id"].toString();
    return !w.kind.empty();
}

}  // namespace core
