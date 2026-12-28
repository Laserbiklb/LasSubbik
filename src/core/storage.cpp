#include "storage.h"
#include "download.h"
#include "json.h"
#include "log.h"
#include "sha256.h"
#include <algorithm>
#include <fstream>
#include <set>
#ifdef _WIN32
#include <windows.h>
#endif

namespace core {
// Ссылки на чужие папки не раскрываем
bool isLink(const fs::path &p) {
    std::error_code ec;
#ifdef _WIN32
    const DWORD a = GetFileAttributesW(p.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && a & FILE_ATTRIBUTE_REPARSE_POINT) return true;
#endif
    return fs::is_symlink(p, ec);
}

namespace {

constexpr const char *kMark = "project.json";

std::wstring lowered(const fs::path &p) {
    std::wstring s = p.wstring();
#ifdef _WIN32
    CharLowerBuffW(s.data(), DWORD(s.size()));
#endif
    return s;
}
fs::path clean(const fs::path &p) {
    std::error_code ec;
    fs::path r = fs::weakly_canonical(p, ec);
    if (ec) r = fs::absolute(p, ec).lexically_normal();
    return r.has_filename() ? r : r.has_relative_path() ? r.parent_path() : r;
}
bool sameFile(const fs::path &a, const fs::path &b) {
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
    if (fs::equivalent(a, b, ec)) return true;
    std::string x, y;
    return sha256File(a, x) == Error::None && sha256File(b, y) == Error::None && x == y;
}
bool readMark(const fs::path &dir, CacheItem &i) {
    std::string s;
    Json j;
    if (readFile(dir / kMark, s) != Error::None || !Json::parse(s, j) || !j["opened"].toInt()) return false;
    i.key = toUtf8(dir.filename());
    i.name = j["name"].toString();
    i.opened = j["opened"].toInt();
    return true;
}
void writeMark(const fs::path &dir, const std::string &name, std::int64_t now) { writeFile(dir / kMark, Json(Json::Object{{"name", name}, {"opened", now}}).dump()); }
bool goodKey(const std::string &k) { return !k.empty() && k.find_first_of("/\\:.") == std::string::npos; }

template <class F> void walk(const fs::path &dir, F &&f) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (isLink(it->path())) continue;
        std::error_code e;
        if (it->is_directory(e)) { walk(it->path(), f); continue; }
        if (!f(*it)) return;
    }
}
void removeEmpty(const fs::path &dir) {
    std::error_code ec;
    if (isLink(dir)) return;
    std::vector<fs::path> inner;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) if (it->is_directory(ec)) inner.push_back(it->path());
    for (const fs::path &p : inner) removeEmpty(p);
    fs::remove(dir, ec);                      // непустая не удалится
}

}  // namespace

Drive driveOf(const fs::path &p) {
#ifdef _WIN32
    std::error_code ec;
    const std::wstring root = fs::absolute(p, ec).root_path().wstring();
    if (root.starts_with(L"\\\\") && !root.starts_with(L"\\\\?\\")) return Drive::Network;
    switch (GetDriveTypeW(root.c_str())) {
    case DRIVE_FIXED: return Drive::Fixed;
    case DRIVE_REMOVABLE: return Drive::Removable;
    case DRIVE_REMOTE: return Drive::Network;
    default: return Drive::Other;
    }
#else
    (void)p;
    return Drive::Fixed;
#endif
}

bool insideOf(const fs::path &p, const fs::path &folder) {
    if (folder.empty()) return false;
    const fs::path a(lowered(clean(p))), b(lowered(clean(folder)));
    return std::mismatch(b.begin(), b.end(), a.begin(), a.end()).first == b.end();
}

fs::path ownFolder(const fs::path &chosen, const char *name) {
    const fs::path own = fromUtf8(name), c = clean(chosen);
    return lowered(c.filename()) == lowered(own) ? c : c / own;
}

bool canWrite(const fs::path &dir) {
    const std::string name = "lassubbik-" + std::to_string(nowMs());
    const auto file = [](const fs::path &p) {
        AppendFile f;
        if (f.create(p) != Error::None) return false;
        f.close();
        std::error_code e;
        fs::remove(p, e);
        return true;
    };
    if (file(dir / (name + ".tmp"))) return true;
    // В корне диска Windows часто не даёт без прав администратора создать файл, а папку — даёт. Нам нужна именно папка
    std::error_code ec;
    const fs::path own = dir / name;
    if (!fs::create_directory(own, ec) || ec) return false;
    const bool r = file(own / "1.tmp");
    fs::remove(own, ec);
    return r;
}

fs::path defaultPlace(const fs::path &spare) {
#ifdef _WIN32
    std::vector<std::pair<std::uint64_t, fs::path>> all;
    const DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask >> i & 1)) continue;
        const std::wstring root{wchar_t(L'A' + i), L':', L'\\'};
        if (GetDriveTypeW(root.c_str()) != DRIVE_FIXED) continue;
        std::error_code ec;
        const auto s = fs::space(root, ec);
        if (!ec) all.push_back({s.available, root});
    }
    std::sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    for (const auto &[n, root] : all) if (canWrite(root)) return root;
#endif
    return spare;
}

PlaceBad checkPlace(const fs::path &chosen, const std::vector<fs::path> &current, const fs::path &program) {
    const Drive d = driveOf(chosen);
    if (d == Drive::Network) return PlaceBad::Network;
    if (d == Drive::Removable) return PlaceBad::Removable;
    if (insideOf(chosen, program)) return PlaceBad::Program;
    for (const fs::path &c : current) if (!c.empty() && insideOf(chosen, c) && !insideOf(c, chosen)) return PlaceBad::Inside;
    return d == Drive::Fixed && canWrite(chosen) ? PlaceBad::None : PlaceBad::NoWrite;
}

bool removeTree(const fs::path &dir) {
    std::error_code ec;
    if (!isLink(dir) && fs::is_directory(dir, ec)) {
        std::vector<fs::path> all;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) all.push_back(it->path());
        bool ok = true;
        for (const fs::path &p : all) ok = removeTree(p) && ok;
        if (!ok) return false;
    }
#ifdef _WIN32
    if (const DWORD a = GetFileAttributesW(dir.c_str()); a != INVALID_FILE_ATTRIBUTES && a & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(dir.c_str(), a & ~DWORD(FILE_ATTRIBUTE_READONLY));
#endif
    fs::remove(dir, ec);
    return !fs::exists(fs::symlink_status(dir, ec));
}

std::uint64_t folderSize(const fs::path &p, std::stop_token stop) {
    std::uint64_t n = 0;
    walk(p, [&](const fs::directory_entry &e) { std::error_code ec; const auto s = e.file_size(ec); if (!ec) n += s; return !stop.stop_requested(); });
    return n;
}

// ---------------------------------------------------------------- служебные файлы

fs::path Cache::project(const std::string &key, const std::string &name, std::int64_t now) const {
    if (!goodKey(key)) return {};
    const fs::path d = m_folder / fromUtf8(key);
    std::error_code ec;
    fs::create_directories(d, ec);
    writeMark(d, name, now);
    return d;
}

void Cache::opened(const std::string &key, const std::string &name, std::int64_t now) const {
    std::error_code ec;
    if (goodKey(key) && fs::is_directory(m_folder / fromUtf8(key), ec)) writeMark(m_folder / fromUtf8(key), name, now);
}

std::vector<CacheItem> Cache::list(std::stop_token stop) const {
    std::vector<CacheItem> r;
    std::error_code ec;
    for (fs::directory_iterator it(m_folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (stop.stop_requested()) break;
        CacheItem i;
        if (isLink(it->path()) || !readMark(it->path(), i)) continue;
        i.size = folderSize(it->path(), stop);
        r.push_back(std::move(i));
    }
    std::sort(r.begin(), r.end(), [](const CacheItem &a, const CacheItem &b) { return a.opened > b.opened; });
    return r;
}

bool Cache::clear(const std::string &key) const {
    if (!goodKey(key)) return false;
    const fs::path d = m_folder / fromUtf8(key);
    CacheItem i;
    if (isLink(d) || !readMark(d, i)) return true;
    // Пометка — последней: не всё стёрлось — папка останется в списке
    bool ok = true;
    std::error_code ec;
    std::vector<fs::path> all;
    walk(d, [&](const fs::directory_entry &e) { all.push_back(e.path()); return true; });
    for (const fs::path &p : all) if (p != d / kMark && (!fs::remove(p, ec) || ec)) ok = false;
    if (ok) fs::remove(d / kMark, ec);
    removeEmpty(d);
    return ok;
}

bool Cache::clearAll() const {
    bool ok = true;
    for (const CacheItem &i : list()) ok = clear(i.key) && ok;
    std::error_code ec;
    if (!isLink(m_folder)) fs::remove(m_folder, ec);
    return ok;
}

int Cache::trim(std::uint64_t limit, const std::string &openKey, std::uint64_t reserve, const std::function<std::uint64_t()> &freeNow) const {
    auto all = list();
    std::uint64_t used = 0;
    for (const CacheItem &i : all) used += i.size;
    std::uint64_t free = freeNow ? freeNow() : freeSpace(m_folder);
    int n = 0;
    for (auto i = all.rbegin(); i != all.rend() && (used > limit || free < reserve); ++i) {
        if (i->key == openKey || !clear(i->key)) continue;
        used -= i->size;
        free += i->size;
        ++n;
    }
    return n;
}

// ---------------------------------------------------------------- перенос

// Дневник — строки JSON: {"from","to"}, {"made":файл}, {"swap":файл}, {"switch"}.
// До «switch» всё сделанное стирается, после — стирается прежняя папка.
namespace {
struct MoveLog {
    fs::path from, to;
    std::vector<std::string> made, swap, old;
    bool switched = false;
};
bool readLog(const fs::path &p, MoveLog &m) {
    std::string s;
    if (readFile(p, s) != Error::None) return false;
    for (std::size_t at = 0; at < s.size();) {
        const std::size_t e = s.find('\n', at);
        if (e == std::string::npos) break;    // последняя строка не дописана — её дела ещё не было
        Json j;
        if (Json::parse(std::string_view(s).substr(at, e - at), j)) {
            if (j["from"].isString()) { m.from = fromUtf8(j["from"].toString()); m.to = fromUtf8(j["to"].toString()); }
            if (j["made"].isString()) m.made.push_back(j["made"].toString());
            if (j["swap"].isString()) m.swap.push_back(j["swap"].toString());
            if (j["old"].isString()) m.old.push_back(j["old"].toString());
            if (j["switch"].toBool()) m.switched = true;
        }
        at = e + 1;
    }
    return !m.from.empty() && !m.to.empty();
}
constexpr const char *kNew = ".new";
fs::path plus(fs::path p, const char *t) { p += t; return p; }

void undo(const MoveLog &m) {
    std::error_code ec;
    for (const std::string &f : m.made) fs::remove(m.to / fromUtf8(f), ec);
    for (const std::string &f : m.swap) fs::remove(plus(m.to / fromUtf8(f), kNew), ec);
    removeEmpty(m.to);
}
// true — от прежней папки ничего не осталось
bool finish(const MoveLog &m) {
    bool ok = true;
    std::error_code ec;
    for (const std::string &f : m.swap) {
        const fs::path t = m.to / fromUtf8(f);
        if (fs::exists(plus(t, kNew), ec) && replaceFile(plus(t, kNew), t) != Error::None) ok = false;
    }
    if (!ok) return false;                    // без замены прежнюю не трогаем
    for (const std::string &f : m.old) { fs::remove(m.from / fromUtf8(f), ec); if (ec) ok = false; }
    removeEmpty(m.from);
    return ok;
}
}  // namespace

void FolderMove::recover(const fs::path &journal, const fs::path &current) {
    std::error_code ec;
    MoveLog m;
    if (!fs::exists(journal, ec)) return;
    if (!readLog(journal, m)) { fs::remove(journal, ec); return; }
    const bool now = m.switched && lowered(clean(current)) == lowered(clean(m.to));
    core::note("move.recover", {{"switched", int(now)}, {"files", std::int64_t(m.made.size())}});
    if (now) { if (!finish(m)) return; }      // занято — ещё раз при следующем запуске
    else undo(m);
    fs::remove(journal, ec);
}

FolderMove::Out FolderMove::run(const fs::path &from, const fs::path &to, const fs::path &journal, const std::function<bool()> &commit, const Options &o, std::stop_token stop,
                                const std::function<void(std::uint64_t, std::uint64_t)> &progress) {
    const auto step = [&](const char *s) { if (o.step) o.step(s); };
    // Что переносим; шрифты — последними
    struct Item { std::string rel; std::uint64_t size; bool font; };
    std::vector<Item> items;
    std::uint64_t all = 0, done = 0;
    walk(from, [&](const fs::directory_entry &e) {
        std::error_code ec;
        const std::string rel = toUtf8(e.path().lexically_relative(from).generic_u8string());
        items.push_back({rel, e.file_size(ec), rel.starts_with("Fonts/")});
        all += items.back().size;
        return true;
    });
    std::stable_sort(items.begin(), items.end(), [](const Item &a, const Item &b) { return a.font < b.font; });

    std::error_code ec;
    fs::create_directories(to, ec);
    if (ec) return {Result::Failed, 0, 0, Error::ReadOnly};
    AppendFile log;
    fs::create_directories(journal.parent_path(), ec);
    if (const Error e = log.create(journal); e != Error::None) return {Result::Failed, 0, 0, e};
    MoveLog m;
    m.from = from;
    m.to = to;
    const auto line = [&](Json::Object j) { Error e = log.append(Json(std::move(j)).dump() + "\n"); return e == Error::None ? log.flush() : e; };
    const auto fail = [&](Out out) { log.close(); undo(m); std::error_code x; fs::remove(journal, x); return out; };
    if (const Error e = line({{"from", toUtf8(from)}, {"to", toUtf8(to)}}); e != Error::None) return fail({Result::Failed, 0, 0, e});

    // Тот же диск и NTFS — вторые имена тех же файлов: сразу и без лишнего места
    bool link = o.links;
    if (link && !items.empty()) {
        const fs::path probe = to / ("lassubbik-" + std::to_string(nowMs()) + ".tmp");
        fs::create_hard_link(from / fromUtf8(items[0].rel), probe, ec);
        link = !ec;
        fs::remove(probe, ec);
    }
    if (!link) {
        const std::uint64_t free = o.freeSpace ? o.freeSpace(to) : freeSpace(to);
        if (free < all + o.reserve) return fail({Result::NoSpace, all + o.reserve, free});
    }

    for (const Item &i : items) {
        if (stop.stop_requested()) return fail({Result::Stopped});
        const fs::path src = from / fromUtf8(i.rel);
        std::string rel = i.rel;
        fs::path dst = to / fromUtf8(rel);
        bool swap = false;
        if (fs::exists(dst, ec)) {
            if (sameFile(src, dst)) { done += i.size; m.old.push_back(i.rel); if (progress) progress(done, all); continue; }
            if (i.font) {
                for (int n = 2; fs::exists(dst, ec) && !sameFile(src, dst); ++n) dst = (to / fromUtf8(i.rel)).replace_filename(fromUtf8(toUtf8(src.stem()) + " (" + std::to_string(n) + ")" + toUtf8(src.extension())));
                if (fs::exists(dst, ec)) { done += i.size; m.old.push_back(i.rel); continue; }
                rel = toUtf8(dst.lexically_relative(to).generic_u8string());
            } else swap = true;               // модель: прежняя заменится, только когда всё удалось
        }
        fs::create_directories(dst.parent_path(), ec);
        (swap ? m.swap : m.made).push_back(rel);
        if (const Error e = line({{swap ? "swap" : "made", rel}}); e != Error::None) return fail({e == Error::NoSpace ? Result::NoSpace : Result::Failed, 0, 0, e});
        step("logged");
        const fs::path put = swap ? plus(dst, kNew) : dst;
        if (link) {
            fs::create_hard_link(src, put, ec);
            if (ec) return fail({Result::Failed, 0, 0, Error::Io});
            done += i.size;
        } else {
            std::ifstream f(src, std::ios::binary);
            AppendFile w;
            Error e = f ? w.create(put) : Error::Busy;
            std::vector<char> buf(1 << 20);
            Sha256 h;
            while (e == Error::None && f) {
                f.read(buf.data(), std::streamsize(buf.size()));
                const auto n = std::size_t(f.gcount());
                if (!n) break;
                h.add(buf.data(), n);
                e = w.append({buf.data(), n});
                done += n;
                if (progress) progress(done, all);
                step("part");
                if (stop.stop_requested()) { w.close(); return fail({Result::Stopped}); }
            }
            if (e == Error::None && f.bad()) e = Error::Io;
            if (e == Error::None) e = w.flush();
            w.close();
            std::string sum;
            if (e == Error::None) e = sha256File(put, sum, [&](std::uint64_t) { return !stop.stop_requested(); });
            if (stop.stop_requested()) return fail({Result::Stopped});
            if (e == Error::None && sum != h.hex()) e = Error::Broken;
            if (e != Error::None) return fail({e == Error::NoSpace ? Result::NoSpace : Result::Failed, all + o.reserve, o.freeSpace ? o.freeSpace(to) : freeSpace(to), e});
        }
        m.old.push_back(i.rel);
        if (progress) progress(done, all);
        step("file");
    }
    std::string olds;
    for (const std::string &r : m.old) olds += Json(Json::Object{{"old", r}}).dump() + "\n";
    if (Error e = log.append(olds); e != Error::None || (e = line({{"switch", true}})) != Error::None) return fail({Result::Failed, 0, 0, e});
    step("switch");
    if (stop.stop_requested()) return fail({Result::Stopped});
    if (!commit()) return fail({Result::Failed, 0, 0, Error::Io});
    step("committed");
    log.close();
    if (finish(m)) fs::remove(journal, ec);
    return {};
}

}  // namespace core
