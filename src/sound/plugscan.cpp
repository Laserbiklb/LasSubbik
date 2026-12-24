#include "plugscan.h"
#include "plug.h"
#include <algorithm>
#include <cwctype>
#include <fstream>
#include <mutex>
#include <set>
#include <shlobj.h>
#include <thread>

namespace sound {
namespace fs = std::filesystem;
namespace {
bool vst3(const fs::path &p) { std::wstring e = p.extension().wstring(); for (wchar_t &c : e) c = wchar_t(std::towlower(c)); return e == L".vst3"; }
// Сама библиотека: у папки-плагина она внутри
fs::path library(const fs::path &p) {
    std::error_code ec;
    if (!fs::is_directory(p, ec)) return p;
    for (const wchar_t *kind : {L"x86_64-win", L"arm64x-win"}) if (const fs::path x = p / L"Contents" / kind / p.filename(); fs::exists(x, ec)) return x;
    return {};
}
bool is64(const fs::path &p) {
    std::ifstream f(p, std::ios::binary);
    char head[64]{}, pe[6]{};
    if (!f.read(head, sizeof head) || head[0] != 'M' || head[1] != 'Z') return true;       // не библиотека вовсе — скажет проверка
    std::uint32_t at;
    std::memcpy(&at, head + 60, 4);
    if (!f.seekg(at) || !f.read(pe, sizeof pe)) return true;
    std::uint16_t machine;
    std::memcpy(&machine, pe + 4, 2);
    return machine != IMAGE_FILE_MACHINE_I386;
}
}  // namespace

std::vector<fs::path> pluginFolders() {
    std::vector<fs::path> r;
    for (const auto &[id, tail] : {std::pair{&FOLDERID_ProgramFilesCommon, L"VST3"}, std::pair{&FOLDERID_UserProgramFilesCommon, L"VST3"}, std::pair{&FOLDERID_LocalAppData, L"Programs\\Common\\VST3"}}) {
        wchar_t *s = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*id, KF_FLAG_DONT_VERIFY, nullptr, &s)) && s) if (const fs::path p = fs::path(s) / tail; std::find(r.begin(), r.end(), p) == r.end()) r.push_back(p);
        CoTaskMemFree(s);
    }
    return r;
}

std::vector<fs::path> findPlugins(const std::vector<fs::path> &folders) {
    std::set<fs::path> r;
    for (const fs::path &root : folders) {
        std::error_code ec;
        for (fs::recursive_directory_iterator i(root, fs::directory_options::skip_permission_denied, ec), end; !ec && i != end; i.increment(ec)) {
            if (!vst3(i->path())) { if (i.depth() > 8) i.disable_recursion_pending(); continue; }
            r.insert(i->path());
            i.disable_recursion_pending();             // папка-плагин: внутри те же имена
        }
    }
    return {r.begin(), r.end()};
}

core::PluginList scanPlugins(const core::PluginList &known, const std::vector<fs::path> &folders, std::stop_token stop, const std::function<void(int, int, const core::PluginList &)> &progress, int wait) {
    struct Job { fs::path lib, whole; core::PluginFile file; };
    core::PluginList now;
    std::vector<Job> jobs;
    std::error_code ec;
    for (const fs::path &p : findPlugins(folders)) {
        const fs::path lib = library(p);
        core::PluginFile f;
        f.path = core::toUtf8(p);
        if (!lib.empty()) { f.size = std::int64_t(fs::file_size(lib, ec)); f.time = fs::last_write_time(lib, ec).time_since_epoch().count(); }
        const auto old = std::find_if(known.files.begin(), known.files.end(), [&](const core::PluginFile &x) { return x.path == f.path; });
        if (old != known.files.end() && old->size == f.size && old->time == f.time) { now.files.push_back(*old); continue; }
        if (lib.empty() || !is64(lib)) { f.why = "bits"; now.files.push_back(std::move(f)); continue; }
        jobs.push_back({lib, p, std::move(f)});
    }
    std::mutex lock;
    std::size_t next = 0;
    int done = 0;
    const int total = int(jobs.size());
    if (progress) progress(0, total, now);
    std::atomic<bool> halt{false};
    std::stop_callback onStop(stop, [&] { halt = true; });
    const auto work = [&] {
        for (;;) {
            Job *j;
            { std::lock_guard g(lock); if (halt || next == jobs.size()) return; j = &jobs[next++]; }
            const Checked c = checkPlugin(j->whole, halt, wait);
            if (halt) return;
            j->file.why = c.why;
            for (const core::Json &x : c.effects.array()) j->file.effects.push_back({x["cid"].toString(), x["name"].toString(), x["vendor"].toString(), x["version"].toString(), x["kind"].toString()});
            std::lock_guard g(lock);
            now.files.push_back(j->file);
            if (progress) progress(++done, total, now);
        }
    };
    std::vector<std::thread> pool;
    for (int i = 0; i < std::min(3, total); ++i) pool.emplace_back(work);
    for (auto &t : pool) t.join();
    // Не успели проверить, но знали раньше — пусть остаётся
    if (halt) for (const core::PluginFile &f : known.files) if (std::none_of(now.files.begin(), now.files.end(), [&](const auto &x) { return x.path == f.path; })) now.files.push_back(f);
    std::sort(now.files.begin(), now.files.end(), [](const auto &a, const auto &b) { return a.path < b.path; });
    return now;
}

}  // namespace sound
