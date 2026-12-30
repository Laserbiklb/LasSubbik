#include "setup.h"
#include "home.h"
#include "json.h"
#include "storage.h"
#include <thread>
#include <chrono>
#include <cstring>
#include <fstream>

namespace core {
namespace {
constexpr char kSign[] = "LasSubbik-setup1";                          // 16 знаков
constexpr std::size_t kTail = 16 + 3 * 8;
}  // namespace

bool isProgram(const fs::path &dir) {
    std::error_code ec;
    return fs::exists(dir / "Update.exe", ec) && fs::exists(dir / "current" / "LasSubbik2Start.exe", ec);
}

SetupPlace checkSetup(const fs::path &dir, std::uint64_t need, const std::function<std::uint64_t(const fs::path &)> &freeSpace) {
    SetupPlace r;
    const Drive d = driveOf(dir);
    if (d == Drive::Network) return {SetupBad::Network, 0};
    if (d == Drive::Removable) return {SetupBad::Removable, 0};
    if (d != Drive::Fixed || !dir.has_relative_path()) return {SetupBad::NoWrite, 0};
    std::error_code ec;
    if (fs::exists(dir, ec) && !isProgram(dir) && !(fs::is_directory(dir, ec) && fs::is_empty(dir, ec)) && !onlyHome(dir)) return {SetupBad::Foreign, 0};
    fs::path up = dir;                        // папки ещё нет — смотрим ту, в которой она появится
    while (!fs::is_directory(up, ec) && up != up.parent_path()) up = up.parent_path();
    if (freeSpace) r.free = freeSpace(up);
    else if (const auto s = fs::space(up, ec); !ec) r.free = s.available;
    if (r.free < need) r.bad = SetupBad::NoSpace;
    else if (!canWrite(up)) r.bad = SetupBad::NoWrite;
    return r;
}

fs::path setupPlace(const fs::path &windows, const fs::path &personal, const fs::path &roomiest, const char *name) {
    if (roomiest.empty() || roomiest.root_name() == windows.root_name()) return personal;
    return ownFolder(roomiest, name);
}

Leftover findLeftover(const fs::path &settings, const fs::path &data) {
    Leftover l;
    std::error_code ec;
    if (fs::is_directory(settings, ec)) l.settings = settings;
    if (fs::is_directory(data, ec)) l.data = data;
    // Обычное место — внутри самой папки настроек
    if (const fs::path p = settings / fromUtf8(kHomeModels); !isLink(p) && fs::is_directory(p, ec)) l.models = p;
    if (const fs::path p = settings / fromUtf8(kHomeCache); !isLink(p) && fs::is_directory(p, ec)) l.cache = p;
    std::string s;
    Json j;
    if (readFile(settings / "settings.json", s) != Error::None || !Json::parse(s, j)) return l;
    // Папка с другим именем — не та, что заводила программа: её не трогаем
    const auto own = [&](const char *key, const char *name) {
        const fs::path p = fromUtf8(j[key].toString());
        // Одну папку Windows пишет по-разному (короткие имена, перенаправления): сравниваются папки, а не строки
        return !p.empty() && p.is_absolute() && !isLink(p) && fs::is_directory(p, ec) && fs::equivalent(ownFolder(p, name), p, ec) && !ec ? p : fs::path();
    };
    if (!j["modelsFolder"].toString().empty()) l.models = own("modelsFolder", kModelsName);
    if (!j["serviceFolder"].toString().empty()) l.cache = own("serviceFolder", kCacheName);
    return l;
}
namespace {
// Скачанная модель — папка с package.json, недокачанная — с «….part.json»
std::vector<fs::path> modelFolders(const fs::path &models) {
    std::vector<fs::path> r;
    std::error_code ec;
    if (models.empty()) return r;
    for (fs::directory_iterator it(models, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path d = it->path();
        std::error_code e;
        if (isLink(d) || !fs::is_directory(d, e)) continue;
        bool ours = fs::exists(d / "package.json", e);
        for (fs::recursive_directory_iterator f(d, e), last; !ours && !e && f != last; f.increment(e)) ours = toUtf8(f->path().filename()).ends_with(".part.json");
        if (ours) r.push_back(d);
    }
    return r;
}
}  // namespace
std::uint64_t Leftover::size() const {
    std::uint64_t n = 0;
    for (const fs::path &p : modelFolders(models)) n += folderSize(p);
    if (!cache.empty()) for (const CacheItem &i : Cache(cache).list()) n += i.size;
    return n;
}
bool Leftover::dropModels() const {
    bool ok = true;
    std::error_code ec;
    for (const fs::path &p : modelFolders(models)) ok = removeTree(p) && ok;
    if (!models.empty()) fs::remove(models, ec);              // непустая не удалится
    if (!cache.empty()) ok = Cache(cache).clearAll() && ok;
    return ok;
}
namespace {
// Пустое дерево папок уходит целиком; где есть хоть один файл — остаётся
bool dropEmpty(const fs::path &p) {
    std::error_code ec;
    if (!fs::is_directory(p, ec) || isLink(p)) return false;
    std::vector<fs::path> all;
    for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) all.push_back(it->path());
    bool bare = true;
    for (const fs::path &x : all) bare = dropEmpty(x) && bare;
    return bare && fs::remove(p, ec);
}
bool bareTree(const fs::path &p) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) if (std::error_code e; isLink(it->path()) || !it->is_directory(e)) return false;
    return true;
}
}  // namespace
bool Leftover::dropSettings() const {
    bool ok = true;
    std::error_code ec;
    if (!models.empty() && !isLink(models / "Fonts")) { ok = removeTree(models / "Fonts"); fs::remove(models, ec); }
    if (!data.empty()) ok = removeTree(data) && ok;
    if (settings.empty()) return ok;
    // Модели и кэш лежат здесь же, а стирать их не просили — остаются
    std::vector<fs::path> all;
    for (fs::directory_iterator it(settings, ec), end; !ec && it != end; it.increment(ec)) all.push_back(it->path());
    for (const fs::path &p : all) {
        std::error_code e;
        const std::string n = toUtf8(p.filename());
        if (p == models || p == cache) fs::remove(p, e);      // пустая — не нужна
        // Стирается только своё, по именам: рядом человек мог сохранить что угодно
        else if (const bool own = p == data || n == kHomeTemp || n.starts_with("settings.") || n.starts_with("fonts.json") || n.starts_with("plugins.json") || n.starts_with("moved.json"); !own) dropEmpty(p);      // чужое цело, а пустые папки не нужны
        else ok = removeTree(p) && ok;
    }
    // Стёртое ещё может держать антивирус: папка тогда освобождается не сразу
    for (int i = 0; i < 60 && fs::is_directory(settings, ec) && !dropEmpty(settings) && bareTree(settings); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    return ok;
}

std::string cargoTail(const SetupCargo &c) {
    std::string s(kSign, 16);
    for (const std::uint64_t v : {c.at, c.size, c.need}) for (int i = 0; i < 8; ++i) s += char(v >> (i * 8) & 255);
    return s;
}

std::optional<SetupCargo> findCargo(const fs::path &exe) {
    std::error_code ec;
    const std::uint64_t all = fs::file_size(exe, ec);
    std::ifstream f(exe, std::ios::binary);
    char b[kTail];
    if (ec || all < kTail || !f.seekg(std::streamoff(all - kTail)) || !f.read(b, kTail) || std::memcmp(b, kSign, 16)) return {};
    std::uint64_t v[3]{};
    for (int k = 0; k < 3; ++k) for (int i = 0; i < 8; ++i) v[k] |= std::uint64_t(static_cast<unsigned char>(b[16 + k * 8 + i])) << (i * 8);
    if (!v[1] || v[0] > all || v[1] != all - kTail - v[0]) return {};
    return SetupCargo{v[0], v[1], v[2]};
}

bool takeCargo(const fs::path &exe, const SetupCargo &c, const fs::path &to, const std::function<bool(double)> &progress) {
    std::ifstream in(exe, std::ios::binary);
    std::ofstream out(to, std::ios::binary | std::ios::trunc);
    if (!in.seekg(std::streamoff(c.at)) || !out) return false;
    std::string b(1 << 20, '\0');
    for (std::uint64_t done = 0; done < c.size;) {
        const std::size_t n = std::size_t(std::min<std::uint64_t>(b.size(), c.size - done));
        if (!in.read(b.data(), std::streamsize(n)) || !out.write(b.data(), std::streamsize(n))) return false;
        done += n;
        if (progress && !progress(double(done) / double(c.size))) return false;
    }
    out.close();
    return bool(out);
}

}  // namespace core
