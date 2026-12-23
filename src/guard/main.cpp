// Сторож. Живёт рядом с программой: снимает дамп при падении, замечает зависание,
// сразу складывает копию для отчёта и открывает окно. Окна рисует сама программа в отдельном запуске.
#include "block.h"
#include "crash.h"
#include "json.h"
#include "secret.h"
#include "handler/handler_main.h"
#include "minidump/minidump_file_writer.h"
#include "snapshot/win/process_snapshot_win.h"
#include "tools/tool_support.h"
#include "util/file/file_writer.h"
#include "util/win/scoped_process_suspend.h"
#include <algorithm>
#include <cwchar>
#include <thread>
#include <vector>

namespace fs = core::fs;

namespace {
std::wstring g_block;
fs::path g_dumps;

std::vector<std::string> secrets(const fs::path &settings) {
    // Дамп хранит переменные среды программы, а в них бывают чужие ключи. У сторожа они те же
    std::vector<std::string> r;
    wchar_t *all = GetEnvironmentStringsW();
    for (const wchar_t *p = all; p && *p; p += std::wcslen(p) + 1)
        if (const wchar_t *eq = std::wcschr(p + 1, L'='); eq && eq[1]) r.push_back(core::toUtf8(fs::path(eq + 1)));
    FreeEnvironmentStringsW(all);
    // Ключи сервисов: в памяти программы они бывают открытым текстом
    std::string text, key;
    core::Json j;
    if (core::readFile(settings, text) == core::Error::None && core::Json::parse(text, j) && j[core::kSecretsField].isObject())
        for (const auto &[name, v] : j[core::kSecretsField].object())
            if (v.isString() && core::openSecret(v.toString(), key)) r.push_back(key);
    // Длинные вперёд: короткое бывает частью длинного
    std::sort(r.begin(), r.end(), [](const auto &a, const auto &b) { return a.size() > b.size(); });
    return r;
}

HANDLE start(const GuardBlock *b, const std::wstring &args) {
    std::wstring line = L"\"" + std::wstring(b->program) + L"\" " + args;
    if (*b->arguments) line += L" " + std::wstring(b->arguments);
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    // Без окна терминала: у LasSubbik 2 его и так нет, а у проверки оно вылезало на экран
    if (!CreateProcessW(b->program, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

core::CrashWhere where(const GuardBlock *b, const char *kind, DWORD code) {
    core::CrashWhere w;
    w.kind = kind;
    w.app = b->app;
    w.action = b->action;
    w.display = b->display;
    w.code = code;
    w.time = core::nowMs();
    w.data = b->data;
    w.settings = b->settings;
    w.project = b->project;
    w.id = b->id;
    return w;
}

fs::path newestDump() {
    fs::path best;
    fs::file_time_type at{};
    std::error_code ec;
    for (fs::recursive_directory_iterator it(g_dumps, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".dmp" || it->path().filename() == "hang.dmp" || !it->file_size(ec)) continue;
        const auto t = it->last_write_time(ec);
        if (best.empty() || t > at) { best = it->path(); at = t; }
    }
    return best;
}

fs::path collect(const GuardBlock *b, const char *kind, DWORD code, const fs::path &dump) {
    const core::CrashWhere w = where(b, kind, code);
    std::error_code ec;
    fs::create_directories(w.data / "log", ec);
    {   // Строки, которые программа не успела записать, и сама причина — в журнал
        const std::string lost = b->tail.lost(), day = core::Log::day(w.time);
        core::AppendFile f;
        if (!lost.empty() && f.openEnd(w.data / "log" / (day + ".txt")) == core::Error::None) f.append(lost);
        f.close();
        core::Log l(w.data / "log");
        char s[64];
        std::snprintf(s, sizeof s, "%s 0x%08lX", kind, code);
        l.foreign(core::LogLevel::Error, "guard", s);
    }
    const fs::path folder = core::reportsFolder(w.data) / ("case-" + std::to_string(w.time));
    core::collectCase(folder, w, dump, secrets(w.settings));
    return folder;
}

fs::path dumpAlive(HANDLE process) {
    const fs::path p = g_dumps / "hang.dmp";
    std::error_code ec;
    fs::create_directories(g_dumps, ec);
    crashpad::ScopedProcessSuspend stop(process);
    crashpad::ProcessSnapshotWin shot;
    if (!shot.Initialize(process, crashpad::ProcessSuspensionState::kSuspended, 0, 0)) return {};
    crashpad::FileWriter f;
    if (!f.Open(base::FilePath(p.wstring()), crashpad::FileWriteMode::kTruncateOrCreate, crashpad::FilePermissions::kOwnerOnly)) return {};
    crashpad::MinidumpFileWriter w;
    w.InitializeFromSnapshot(&shot);
    return w.WriteEverything(&f) ? p : fs::path();
}

std::wstring quoted(const fs::path &p) { return L"\"" + p.wstring() + L"\""; }

void watch() {
    GuardMap map(g_block, false);
    GuardBlock *b = map.get();
    if (!b) return;
    const HANDLE process = OpenProcess(PROCESS_ALL_ACCESS, FALSE, b->pid);
    if (!process) return;
    core::HangWatch hang;
    HANDLE window = nullptr;                             // окно «Не отвечает»
    int polls = 0;
    // Обычный шаг — секунда; автотест просит чаще, чтобы не ждать полминуты
    wchar_t fast[16];
    const int speed = GetEnvironmentVariableW(L"LASSUBBIK_GUARD_SPEED", fast, 16) ? std::clamp(_wtoi(fast), 1, 50) : 1;
    while (WaitForSingleObject(process, DWORD(1000 / speed)) == WAIT_TIMEOUT) {
        ++polls;
        if (window && WaitForSingleObject(window, 0) == WAIT_OBJECT_0) {
            DWORD code = 0;
            GetExitCodeProcess(window, &code);
            CloseHandle(window);
            window = nullptr;
            if (code == kHangWait) hang.wait();
        }
        BOOL debugged = FALSE;
        CheckRemoteDebuggerPresent(process, &debugged);
        // Пока программа не показала окно, счётчик стоит: запуск — не зависание
        const bool quiet = debugged || b->state == GuardBlock::Closing || !b->beat || window;
        const auto e = hang.tick(std::int64_t(GetTickCount64()) * speed, quiet ? std::uint64_t(polls) << 32 : b->beat.load());
        if (e != core::HangWatch::Event::Hung) continue;
        const fs::path folder = collect(b, "hang", 0, dumpAlive(process));
        window = start(b, L"--hang " + quoted(folder) + L" --block " + g_block);
    }
    DWORD code = 0;
    GetExitCodeProcess(process, &code);
    CloseHandle(process);
    if (window) CloseHandle(window);
    const fs::path dump = newestDump();
    const bool byItself = b->state == GuardBlock::Closing && !core::isCrash(code, !dump.empty());
    // Зависшую перезапустили или закрыли из окна — копия уже снята
    if (!byItself && code != core::kExitRestart && core::isCrash(code, !dump.empty()) && !GetSystemMetrics(SM_SHUTTINGDOWN))
        if (const HANDLE h = start(b, L"--crash " + quoted(collect(b, "crash", code, dump)))) CloseHandle(h);
}

int handler(int argc, char **argv) { return crashpad::HandlerMain(argc, argv, nullptr); }
}  // namespace

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, wchar_t *, int) {
    std::vector<wchar_t *> args;
    for (int i = 0; i < __argc; ++i) {
        const std::wstring_view a = __wargv[i];
        if (a.starts_with(L"--las-block=")) { g_block = a.substr(12); continue; }
        if (a.starts_with(L"--database=")) g_dumps = fs::path(std::wstring(a.substr(11)));
        args.push_back(__wargv[i]);
    }
    if (g_block.empty()) return 1;
    std::thread w(watch);
    args.push_back(nullptr);
    const int r = crashpad::ToolSupport::Wmain(int(args.size()) - 1, args.data(), handler);
    w.join();
    std::error_code ec;
    if (!g_dumps.empty() && g_dumps.parent_path().filename() == "dumps") fs::remove_all(g_dumps, ec);
    return r;
}
