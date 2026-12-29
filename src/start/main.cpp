// Запускающий файл: на него ведут ярлыки и файлы .lsub. Проверяет компьютер, передаёт файл открытой программе,
// ставит готовое обновление, после двух падений подряд открывает окно с выбором. Без Qt и без новых функций Windows:
// иначе на старом компьютере Windows показала бы свою непонятную ошибку раньше нашей.
//
// LasSubbik2Start.exe [файл.lsub] [--data папка] [--resume номер] [--project файл]
//   --wait номер — сначала дождаться конца этого процесса; --force — ставить обновление, даже если есть несохранённая работа
//   --clean — открыть без восстановления; --veloapp-… — зовёт установщик
#include "files.h"
#include "handoff.h"
#include "home.h"
#include "identity.h"
#include "log.h"
#include "recovery.h"
#include "sha256.h"
#include "storage.h"
#include "update.h"
#include <algorithm>
#include <intrin.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <vector>

namespace fs = core::fs;

namespace {
std::wstring env(const wchar_t *n) {
    wchar_t b[32768];
    const DWORD k = GetEnvironmentVariableW(n, b, DWORD(std::size(b)));
    return k && k < std::size(b) ? std::wstring(b, k) : std::wstring();
}
fs::path self() {
    std::vector<wchar_t> b(32768);
    GetModuleFileNameW(nullptr, b.data(), DWORD(b.size()));
    return b.data();
}
std::wstring quoted(const std::wstring &s) {
    std::wstring r = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t c : s) {
        if (c == L'"') r.append(slashes + 1, L'\\');
        slashes = c == L'\\' ? slashes + 1 : 0;
        r += c;
    }
    return r.append(slashes, L'\\') + L'"';
}
bool run(const fs::path &exe, const std::vector<std::wstring> &args, DWORD *pid = nullptr) {
    std::wstring line = quoted(exe.wstring());
    for (const auto &a : args) line += L' ' + quoted(a);
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    // Рабочая папка — не папка программы: иначе её нельзя было бы заменить
    const std::wstring home = env(L"USERPROFILE");
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, home.empty() ? nullptr : home.c_str(), &si, &pi)) return false;
    AllowSetForegroundWindow(pi.dwProcessId);
    if (pid) *pid = pi.dwProcessId;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}
int say(const wchar_t *text, UINT kind = MB_OK | MB_ICONINFORMATION) { return MessageBoxW(nullptr, text, L"LasSubbik 2", kind | MB_SETFOREGROUND); }

// ---------------------------------------------------------------- компьютер

const wchar_t *unfit() {
    OSVERSIONINFOW v{sizeof v};
    using Get = LONG(WINAPI *)(OSVERSIONINFOW *);
    if (const auto get = reinterpret_cast<Get>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))) get(&v);
    if (v.dwMajorVersion && (v.dwMajorVersion < 10 || (v.dwMajorVersion == 10 && v.dwBuildNumber < 18362)))
        return L"LasSubbik 2 работает на Windows 10 версии 1903 и новее, а здесь Windows старше.\n\nОбновите Windows и запустите программу снова.";
    int r[4];
    __cpuid(r, 0);
    bool avx2 = false;
    if (r[0] >= 7) {
        __cpuid(r, 1);
        const bool saved = (r[2] & (1 << 27)) && (r[2] & (1 << 28)) && (_xgetbv(0) & 6) == 6;
        __cpuidex(r, 7, 0);
        avx2 = saved && (r[1] & (1 << 5));
    }
    return avx2 ? nullptr : L"LasSubbik 2 на этом компьютере не запустится: процессор не умеет команды AVX2.\n\nОни есть у большинства процессоров Intel с 2013 года и AMD с 2015 года.";
}

// ---------------------------------------------------------------- файлы .lsub в Windows

constexpr wchar_t kClass[] = LAS_WIDE(LAS_ID) L".Project", kExtension[] = L"Software\\Classes\\.lsub";
void setText(const std::wstring &key, const wchar_t *name, const std::wstring &value) {
    RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(), DWORD((value.size() + 1) * sizeof(wchar_t)));
}
void bindFiles() {
    const std::wstring key = std::wstring(L"Software\\Classes\\") + kClass, exe = self().wstring();
    setText(key, nullptr, L"Проект LasSubbik 2");
    setText(key, L"AppUserModelID", LAS_AUMID);
    setText(key + L"\\DefaultIcon", nullptr, quoted(exe) + L",0");
    setText(key + L"\\shell\\open\\command", nullptr, quoted(exe) + L" \"%1\"");
    setText(kExtension, nullptr, kClass);
    setText(std::wstring(kExtension) + L"\\OpenWithProgids", kClass, L"");
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
void unbindFiles() {
    RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(L"Software\\Classes\\") + kClass).c_str());
    RegDeleteKeyValueW(HKEY_CURRENT_USER, (std::wstring(kExtension) + L"\\OpenWithProgids").c_str(), kClass);
    wchar_t now[256];
    DWORD n = sizeof now;
    // Чужую связь, сделанную после нас, не трогаем
    if (!RegGetValueW(HKEY_CURRENT_USER, kExtension, nullptr, RRF_RT_REG_SZ, nullptr, now, &n) && !wcscmp(now, kClass)) RegDeleteKeyValueW(HKEY_CURRENT_USER, kExtension, nullptr);
    RegDeleteKeyW(HKEY_CURRENT_USER, (std::wstring(kExtension) + L"\\OpenWithProgids").c_str());  // удалится, только если пуст
    HKEY k = nullptr;
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, kExtension, 0, KEY_READ, &k)) {
        DWORD keys = 0, values = 0;
        RegQueryInfoKeyW(k, nullptr, nullptr, nullptr, &keys, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr);
        RegCloseKey(k);
        if (!keys && !values) RegDeleteKeyW(HKEY_CURRENT_USER, kExtension);
    }
    // Запись, которую сторож оставил для отчётов о сбоях
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\Windows Error Reporting\\RuntimeExceptionHelperModules", (self().parent_path() / L"crashpad_wer.dll").c_str());
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

// «Удалить» в «Параметрах» Windows открывает наше окно. Velopack при установке и обновлении пишет туда себя, поэтому
// строка сверяется при каждом запуске; тихое удаление (QuietUninstallString) остаётся его
void bindUninstall() {
    constexpr wchar_t key[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" LAS_WIDE(LAS_ID);
    const fs::path exe = self().parent_path() / L"LasSubbik2Uninstall.exe";
    std::error_code ec;
    wchar_t now[2048];
    DWORD n = sizeof now;
    if (!fs::exists(exe, ec) || RegGetValueW(HKEY_CURRENT_USER, key, L"UninstallString", RRF_RT_REG_SZ, nullptr, now, &n)) return;
    if (const std::wstring line = quoted(exe.wstring()) + L" --uninstall"; line != now) setText(key, L"UninstallString", line);
}

// ---------------------------------------------------------------- обновление

enum class Others { None, Guard, Program };
Others others() {                             // кто ещё работает из этой папки
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return Others::None;
    const fs::path here = self().parent_path();
    PROCESSENTRY32W e{sizeof e};
    Others r = Others::None;
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
        if (e.th32ProcessID == GetCurrentProcessId() || _wcsnicmp(e.szExeFile, L"LasSubbik2", 10)) continue;
        const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
        wchar_t path[1024];
        DWORD n = DWORD(std::size(path));
        if (p && QueryFullProcessImageNameW(p, 0, path, &n) && !_wcsicmp(fs::path(path).parent_path().c_str(), here.c_str())) {
            if (_wcsicmp(e.szExeFile, L"LasSubbik2Guard.exe") && _wcsicmp(e.szExeFile, L"LasSubbik2Plug.exe") && _wcsicmp(e.szExeFile, L"LasSubbik2Neuro.exe")) r = Others::Program;
            else if (r == Others::None) r = Others::Guard;
        }
        if (p) CloseHandle(p);
    }
    CloseHandle(snap);
    return r;
}

// Файл программы держит чужая программа (антивирус, архиватор). Обновлятор в таком случае
// десять секунд повторял бы попытки без единого окна, поэтому узнаём заранее
bool held() {
    const fs::path me = self();
    std::error_code ec;
    for (fs::recursive_directory_iterator it(me.parent_path(), ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || !_wcsicmp(it->path().c_str(), me.c_str())) continue;
        const HANDLE h = CreateFileW(it->path().c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        else if (const DWORD e = GetLastError(); e == ERROR_SHARING_VIOLATION || e == ERROR_ACCESS_DENIED) return true;
    }
    return false;
}

core::HomeWays ways() { return core::homeWays(self(), LAS_WIDE(LAS_ID), LAS_WIDE(LAS_NAME)); }
// Файлы программы — на место: доделать прерванный перенос, переехать с прежних мест (до 2.0.3), вернуть «Данные»,
// если установка поверх оборвалась. Зовётся, пока программа закрыта
core::Home settle() {
    core::HomeWays w = ways();
    if (w.root.empty()) return core::findHome(w);
    const auto note = [&](const fs::path &p) { if (core::noteHome(LAS_WIDE(LAS_ID), p)) w.noted = p; };
    core::FolderMove::recover(w.root / core::kHomeMove, w.noted.empty() ? core::homeIn(w.root) : w.noted);
    if (core::movedAside(w.noted) && w.noted.root_path() == w.root.root_path()) core::homeBack(w.root, w.noted, note, 1000);
    if (core::findHome(w).state == core::HomeState::Old) core::adoptOld(w);
    core::dropOld(w);
    const core::Home h = core::findHome(w);
    if ((h.state == core::HomeState::Ready || h.state == core::HomeState::Fresh) && w.noted != h.settings) {
        std::error_code ec;
        fs::create_directories(h.settings, ec);
        if (!ec) note(h.settings);
    }
    core::healPending(h.data);
    return core::findHome(w);
}

// true — обновлятор запущен, он и откроет новую версию
bool install(const fs::path &root, const fs::path &data, bool force, const std::vector<std::wstring> &again) {
    auto s = core::UpdateState::load(data);
    if (s.ready.empty()) return false;
    const auto was = s.attempt;
    const core::Install what = core::shouldInstall(s, *core::Version::parse(LAS_VERSION));
    if (what == core::Install::Failed) {
        std::string log;
        core::readFile(data / "update" / "install.log", log);
        s.why = core::installTrouble(log);
        if (core::Log *l = core::theLog()) l->foreign(core::LogLevel::Error, "update", log.substr(log.size() > 1500 ? log.size() - 1500 : 0));
    }
    if (what != core::Install::Yes) { s.save(data); return false; }
    if (!force)                               // сначала человек решит, что делать с несохранённой работой
        for (const auto &p : core::findPending(data)) if (!p.otherVersion) return false;
    // Сторож закрывается чуть позже программы; окно отчёта о сбое ждать не будем
    for (int i = 0; i < 100 && others() == Others::Guard; ++i) Sleep(50);
    if (others() != Others::None) return false;
    const fs::path package = core::fromUtf8(s.package);
    std::string sum;
    if (core::sha256File(package, sum) != core::Error::None || sum != s.sha256) {
        s.ready.clear();                      // файл испорчен или стёрт: программа скачает заново
        s.save(data);
        return false;
    }
    for (int i = 0; held(); ++i) {            // на миг — подождём, надолго — в другой раз
        if (i < 20) { Sleep(50); continue; }
        s.failed = s.ready;
        s.why = "update.why.busy";
        core::warn("update.held");
        s.save(data);
        return false;
    }
    s.attempt = s.ready;
    if (s.save(data) != core::Error::None) return false;
    std::error_code ec;
    fs::remove(data / "update" / "install.log", ec);
    std::vector<std::wstring> a{L"--silent", L"--log", (data / "update" / "install.log").wstring(), L"apply", L"--waitPid", std::to_wstring(GetCurrentProcessId()), L"--package", package.wstring()};
    if (!again.empty()) { a.push_back(L"--"); a.insert(a.end(), again.begin(), again.end()); }
    core::note("update.install");
    if (run(root / L"Update.exe", a)) return true;
    s.attempt = was;
    s.save(data);
    return false;
}
}  // namespace

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, wchar_t *, int) {
    int n = 0;
    wchar_t **raw = CommandLineToArgvW(GetCommandLineW(), &n);
    std::vector<std::wstring> a(raw + 1, raw + n);
    LocalFree(raw);
    if (!a.empty() && a[0].starts_with(L"--veloapp-")) {   // установщик ждёт быстрого ответа и без окон
        if (a[0] == L"--veloapp-install" || a[0] == L"--veloapp-updated") { bindFiles(); bindUninstall(); }
        else if (a[0] == L"--veloapp-uninstall") {
            unbindFiles();
            const core::HomeWays w = ways();
            std::error_code ec;               // скачанные обновления без программы не нужны; проекты, модели и настройки остаются
            fs::remove_all(core::findHome(w).data / "update", ec);
            // Сейчас папку программы сотрут целиком: «Данные» — в сторону
            const bool here = w.noted.empty() || core::insideOf(w.noted, w.root);
            core::othersAside(w.root, true);        // и то, что человек сохранил прямо сюда
            core::homeAside(w.root, core::kHomeLeft, [&](const fs::path &p) { if (here) core::noteHome(LAS_WIDE(LAS_ID), p); });
        }
        return 0;
    }
    if (const wchar_t *why = unfit()) return say(why, MB_OK | MB_ICONWARNING), 1;

    std::wstring file, own, wait;
    bool force = false, clean = false;
    std::vector<std::wstring> pass;           // то, что пойдёт программе
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto next = [&] { return i + 1 < a.size() ? a[++i] : std::wstring(); };
        if (a[i] == L"--data") own = next();
        else if (a[i] == L"--wait") wait = next();
        else if (a[i] == L"--force") force = true;
        else if (a[i] == L"--clean") clean = true;
        else if (a[i] == L"--resume" || a[i] == L"--project") { const auto k = a[i]; const auto v = next(); if (!v.empty()) { pass.push_back(k); pass.push_back(v); } }
        else if (!a[i].starts_with(L"--") && file.empty()) { std::error_code ec; const fs::path p = fs::absolute(a[i], ec); file = ec ? a[i] : p.wstring(); }
    }
    core::Home home = own.empty() ? core::findHome(ways()) : core::Home{core::HomeState::Ready, own, fs::path(own) / "Data"};
    while (home.state == core::HomeState::Lost) {
        const int k = say((L"Не найдена папка с файлами LasSubbik 2:\n" + home.settings.wstring() + L"\n\nПодключите этот диск и нажмите «Да».\n«Нет» — начать с новой папкой: без прежних настроек и моделей.").c_str(), MB_YESNOCANCEL | MB_ICONWARNING);
        if (k == IDCANCEL) return 0;
        if (k == IDNO) core::noteHome(LAS_WIDE(LAS_ID), {});
        home = core::findHome(ways());
    }
    const fs::path here = self().parent_path(), program = here / L"LasSubbik2.exe", root = here.parent_path();
    std::error_code ec;
    const bool installed = fs::exists(root / L"Update.exe", ec) && !_wcsicmp(here.filename().c_str(), L"current");
    if (installed) { SetCurrentProcessExplicitAppUserModelID(LAS_AUMID); bindUninstall(); }

    // Двойной щелчок вторым разом: по одному. Первый мог как раз перевезти файлы — тогда имя уже другое
    std::wstring name = handoff::instanceName(home.settings.wstring());
    HANDLE turn = nullptr;
    for (;;) {
        turn = CreateMutexW(nullptr, FALSE, (L"Local\\" + name + L".start").c_str());
        if (turn) WaitForSingleObject(turn, 60000);
        if (!own.empty()) break;
        home = core::findHome(ways());
        const std::wstring now = handoff::instanceName(home.settings.wstring());
        if (now == name) break;
        if (turn) { ReleaseMutex(turn); CloseHandle(turn); }
        name = now;
    }

    if (!wait.empty()) {                      // «Перезапустить»: никому файл не передавать
        if (const HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, DWORD(_wtoi(wait.c_str())))) { WaitForSingleObject(p, 120000); CloseHandle(p); }
    } else if (handoff::running(name)) {
        const handoff::Reply r = handoff::call(name, file);
        if (r == handoff::Reply::Taken) return 0;
        if (r == handoff::Reply::Silent) {
            // Окно «не отвечает» показывает сторож; без него — скажем сами
            if (others() == Others::Program) say(L"LasSubbik 2 открыт, но не отвечает.\n\nПодождите немного. Если не поможет, закройте его в «Диспетчере задач» и запустите снова.", MB_OK | MB_ICONWARNING);
            return 2;
        }
    }

    // Программа закрыта: самое время навести порядок в её файлах
    if (own.empty() && !handoff::running(name) && others() != Others::Program) { home = settle(); name = handoff::instanceName(home.settings.wstring()); }
    else if (!own.empty()) core::healPending(home.data);
    const fs::path data = home.data;
    core::Log log(data / "log");
    core::setLog(&log);
    struct Off { ~Off() { core::setLog(nullptr); } } off;

    std::vector<std::wstring> again = pass;
    if (!own.empty()) { again.push_back(L"--data"); again.push_back(own); }
    if (clean) again.push_back(L"--clean");
    if (!file.empty()) again.push_back(file);
    if (installed && install(root, data, force, again)) return 0;

    std::vector<std::wstring> args{L"--started"};
    if (!own.empty()) { args.push_back(L"--data"); args.push_back(own); }
    if (clean) core::StartCount().save(data);
    else if (core::StartCount::load(data).trouble()) args.push_back(L"--trouble");
    if (!clean) args.insert(args.end(), pass.begin(), pass.end());
    if (!clean && !file.empty()) { args.push_back(L"--open"); args.push_back(file); }
    if (!run(program, args)) {
        const int k = say(L"LasSubbik 2 не запускается: файлы программы повреждены или их держит антивирус.\n\nОткрыть страницу, где можно скачать программу заново?", MB_YESNO | MB_ICONERROR);
        if (k == IDYES) ShellExecuteW(nullptr, L"open", LAS_WIDE(LAS_UPDATE_BASE) L"latest", nullptr, nullptr, SW_SHOWNORMAL);
        return 3;
    }
    if (std::find(args.begin(), args.end(), L"--trouble") != args.end()) return 0;
    // Ход отдаётся, когда программа уже заявила о себе: второй щелчок найдёт её
    for (int i = 0; i < 200 && !handoff::running(name); ++i) Sleep(25);
    return 0;
}
