// Окно установки: куда поставить, ход, «Открыть LasSubbik». Саму установку делает Velopack — его установщик лежит в конце
// этого же файла (упаковка — upakovat.ps1). Без Qt: файл должен открыться на любом Windows и сказать, чего не хватает.
//
// LasSubbik2-Setup.exe [--silent] [--installto папка] [--no-desktop]
//   --silent — без окна; код 0 — поставлено
// LasSubbik2Uninstall.exe --uninstall — этот же файл в папке программы, без установщика внутри: окно удаления.
//   Свою папку он удалить не может, поэтому сначала запускает свою копию из временной
#include "identity.h"
#include "setup.h"
#include "home.h"
#include "storage.h"
#include "update.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <intrin.h>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <dwmapi.h>
#include <dwrite_3.h>
#include <restartmanager.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace fs = core::fs;
template <class T> using Com = Microsoft::WRL::ComPtr<T>;

namespace {
constexpr wchar_t kTitle[] = L"Установка LasSubbik 2", kTitleOff[] = L"Удаление LasSubbik 2", kUninstall[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" LAS_WIDE(LAS_ID);
constexpr float kWide = 500, kHigh = 372, kEdge = 28;

fs::path self() { std::vector<wchar_t> b(32768); GetModuleFileNameW(nullptr, b.data(), DWORD(b.size())); return b.data(); }
fs::path known(REFKNOWNFOLDERID id) { wchar_t *p = nullptr; fs::path r; if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) r = p; CoTaskMemFree(p); return r; }
std::wstring reg(const wchar_t *name) {
    wchar_t b[2048];
    DWORD n = sizeof b;
    return RegGetValueW(HKEY_CURRENT_USER, kUninstall, name, RRF_RT_REG_SZ, nullptr, b, &n) ? std::wstring() : std::wstring(b);
}
std::wstring size(std::uint64_t n) {
    wchar_t b[64];
    if (n >= 1000ull << 20) { const double g = double(n) / (1 << 30); swprintf_s(b, g < 10 ? L"%.1f ГБ" : L"%.0f ГБ", g); }
    else swprintf_s(b, L"%.0f МБ", std::ceil(double(n) / (1 << 20)));
    for (wchar_t *c = b; *c; ++c) if (*c == L'.') *c = L',';
    return b;
}
const wchar_t *unfit() {
    OSVERSIONINFOW v{sizeof v};
    using Get = LONG(WINAPI *)(OSVERSIONINFOW *);
    if (const auto get = reinterpret_cast<Get>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))) get(&v);
    if (v.dwMajorVersion && (v.dwMajorVersion < 10 || (v.dwMajorVersion == 10 && v.dwBuildNumber < 18362))) return L"LasSubbik 2 работает на Windows 10 версии 1903 и новее, а здесь Windows старше.\n\nОбновите Windows и запустите установку снова.";
    int r[4];
    __cpuid(r, 0);
    bool avx2 = false;
    if (r[0] >= 7) {
        __cpuid(r, 1);
        const bool saved = (r[2] & (1 << 27)) && (r[2] & (1 << 28)) && (_xgetbv(0) & 6) == 6;
        __cpuidex(r, 7, 0);
        avx2 = saved && (r[1] & (1 << 5));
    }
    return avx2 ? nullptr : L"LasSubbik 2 на этом компьютере не запустится: процессор не умеет команды AVX2.";
}
bool running(const fs::path &root) {          // программа из этой папки открыта
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W e{sizeof e};
    bool r = false;
    for (BOOL ok = Process32FirstW(snap, &e); ok && !r; ok = Process32NextW(snap, &e)) {
        if (_wcsnicmp(e.szExeFile, L"LasSubbik2", 10)) continue;
        const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
        wchar_t path[1024];
        DWORD n = DWORD(std::size(path));
        if (p && QueryFullProcessImageNameW(p, 0, path, &n)) r = core::insideOf(path, root / "current");
        if (p) CloseHandle(p);
    }
    CloseHandle(snap);
    return r;
}
// Кто держит файлы программы: названия, как в «Диспетчере задач». Пусто — не нашлось
std::wstring holders(const fs::path &root) {
    std::vector<std::wstring> files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && files.size() < 3000; it.increment(ec)) { std::error_code e; if (it->is_regular_file(e)) files.push_back(it->path().wstring()); }
    if (files.empty()) return {};
    std::vector<const wchar_t *> names;
    for (const auto &f : files) names.push_back(f.c_str());
    DWORD session = 0;
    wchar_t key[CCH_RM_SESSION_KEY + 1]{};
    if (RmStartSession(&session, 0, key)) return {};
    std::wstring r;
    std::vector<std::wstring> seen;
    UINT need = 0, count = 16;
    RM_PROCESS_INFO all[16];
    DWORD why = 0;
    if (!RmRegisterResources(session, UINT(names.size()), names.data(), 0, nullptr, 0, nullptr)) {
        const DWORD e = RmGetList(session, &need, &count, all, &why);
        if (e == ERROR_SUCCESS || e == ERROR_MORE_DATA) for (UINT i = 0; i < std::min<UINT>(count, 16); ++i) {
            const std::wstring n = all[i].strAppName;
            if (n.empty() || all[i].Process.dwProcessId == GetCurrentProcessId() || std::find(seen.begin(), seen.end(), n) != seen.end()) continue;
            seen.push_back(n);
            if (seen.size() <= 2) r += (r.empty() ? L"" : L", ") + n;
        }
    }
    RmEndSession(session);
    return r;
}
bool start(std::wstring line, HANDLE &process) {
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, known(FOLDERID_Profile).c_str(), &si, &pi)) return false;
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread);
    process = pi.hProcess;
    return true;
}

// «Параметры» Windows открывают наше окно, а не молчаливое удаление Velopack
void ownUninstall(const fs::path &root) {
    std::error_code ec;
    const fs::path exe = root / "current" / "LasSubbik2Uninstall.exe";
    if (!fs::exists(exe, ec) || reg(L"UninstallString").empty()) return;
    const std::wstring line = L"\"" + exe.wstring() + L"\" --uninstall";
    RegSetKeyValueW(HKEY_CURRENT_USER, kUninstall, L"UninstallString", REG_SZ, line.c_str(), DWORD((line.size() + 1) * sizeof(wchar_t)));
}

// ---------------------------------------------------------------- установка

enum class End { Done, Stopped, NoSpace, Failed };
// «Данные» лежат в папке программы (или нигде). Выбрал человек другое место — его не меняем
bool inside(const fs::path &root) {
    const fs::path was = core::notedHome(LAS_WIDE(LAS_ID));
    std::error_code ec;
    return was.empty() || !fs::is_directory(was, ec) || core::insideOf(was, root);
}
core::Note noteIf(bool mine) { return [mine](const fs::path &p) { if (mine) core::noteHome(LAS_WIDE(LAS_ID), p); }; }

struct Work {
    core::SetupCargo cargo;
    fs::path root;
    bool desktop = true, again = false;       // again — поверх стоящей: прерывать нельзя
    bool undone = false;                      // звали удаление: папку программы ещё могут дочищать
    core::Aside aside, others;                // «Данные» и чужое на время установки: Velopack ставит в пустую папку
    std::atomic<double> part = 0;
    std::atomic<bool> stop = false;
    std::wstring why;                         // почему не вышло, словами

    End run() {
        why.clear();
        std::error_code ec;
        // Распаковать установщик: сначала во временную папку, нет места — рядом с будущей программой
        fs::path temp = fs::temp_directory_path(ec);
        if (ec || fs::space(temp, ec).available < cargo.size + (64u << 20)) temp = root.parent_path();
        fs::create_directories(temp, ec);
        const fs::path inner = temp / (L"lassubbik-setup-" + std::to_wstring(GetCurrentProcessId()) + L".exe");
        struct Clean { const fs::path &p; ~Clean() { std::error_code e; for (int i = 0; i < 40 && !fs::remove(p, e) && fs::exists(p, e); ++i) Sleep(50); } } clean{inner};
        if (!core::takeCargo(self(), cargo, inner, [&](double k) { part = k * .15; return !stop; })) return stop ? End::Stopped : fs::space(temp, ec).available < cargo.size ? End::NoSpace : (why = L"Не вышло распаковать установщик: скачайте его заново", End::Failed);
        const auto note = noteIf(inside(root));
        aside = core::homeAside(root, core::kHomeAside, note);
        struct Back { Work &w; core::Note n; ~Back() { if (!w.undone) { core::homeBack(w.root, w.aside.at, n); core::othersBack(w.root, w.others.at); } } } back{*this, note};
        if (!aside.ok) return why = busy(L"Папка «Данные» занята"), End::Failed;
        others = core::othersAside(root);
        if (!others.ok) return why = busy(L"Ваши файлы в папке программы заняты"), End::Failed;
        // Файлы часто заняты на секунды: их проверяет антивирус или ещё закрывается сама программа. Пробуем до трёх раз
        for (int go = 0; go < 3; ++go) {
            const End e = once(inner);
            if (e != End::Failed) return e;
            if (go < 2 && !stop) Sleep(2000);
        }
        return End::Failed;
    }
    std::wstring busy(const wchar_t *what) const { const std::wstring who = holders(root); return std::wstring(what) + (who.empty() ? L": закройте окна и программы, где она открыта" : L". Закройте: " + who); }
    End once(const fs::path &inner) {
        std::error_code ec;
        undone = false;
        HANDLE p = nullptr;
        if (!start(L"\"" + inner.wstring() + L"\" --silent --installto \"" + root.wstring() + L"\"", p)) {
            const DWORD e = GetLastError();
            why = e == ERROR_VIRUS_INFECTED || e == ERROR_VIRUS_DELETED || e == ERROR_ACCESS_DENIED || e == ERROR_FILE_NOT_FOUND ? L"Антивирус не дал запустить установку: разрешите в нём LasSubbik 2" : L"Windows не запустила установку, ошибка " + std::to_wstring(e);
            return End::Failed;
        }
        while (WaitForSingleObject(p, 100) == WAIT_TIMEOUT) {
            if (stop) { TerminateProcess(p, 1); WaitForSingleObject(p, 5000); break; }
            if (!again) part = std::max(part.load(), .15 + .83 * std::min(1., double(core::folderSize(root)) / double(std::max<std::uint64_t>(1, cargo.need))));
            else part = part + (.97 - part) * .03;          // папка уже полная: по ней ход не виден
        }
        DWORD code = 1;
        GetExitCodeProcess(p, &code);
        CloseHandle(p);
        if (stop || code || !core::isProgram(root)) {
            const bool full = fs::space(root.parent_path(), ec).available < (32u << 20);
            if (const std::wstring who = holders(root); !stop && !full) why = !who.empty() ? L"Файлы программы заняты. Закройте: " + who : again ? L"Не вышло заменить старую версию. Закройте окна с её папкой или перезагрузите компьютер и попробуйте ещё раз" : L"Не вышло поставить: возможно, мешает антивирус. Разрешите в нём LasSubbik 2 и попробуйте ещё раз";       // кто держит — пока не убрали
            if (!again) undo();
            return stop ? End::Stopped : full ? End::NoSpace : End::Failed;
        }
        ownUninstall(root);
        if (!desktop) fs::remove(known(FOLDERID_Desktop) / LAS_WIDE(LAS_NAME) L".lnk", ec);
        part = 1;
        return End::Done;
    }
    // Недоставленное убирается целиком: папка до установки была пустой
    void undo() {
        std::error_code ec;
        HANDLE p = nullptr;
        undone = true;
        if (fs::exists(root / "Update.exe", ec) && !reg(L"InstallLocation").empty() && start(L"\"" + (root / "Update.exe").wstring() + L"\" --uninstall --silent", p)) { WaitForSingleObject(p, 60000); CloseHandle(p); }
        for (int i = 0; i < 40; ++i) { fs::remove_all(root, ec); if (!fs::exists(root, ec)) return; Sleep(100); }
    }
};

// ---------------------------------------------------------------- удаление

struct Off {
    fs::path root;
    core::Leftover left, before;              // before — что осталось на местах, где всё лежало до 2.0.3
    bool models = false, settings = false;
    std::uint64_t stuck = 0;                  // сколько стереть не вышло
    std::atomic<double> part = 0;

    // Ложь — программа осталась на месте; rest — часть остального занята
    bool run(bool &rest) {
        HANDLE p = nullptr;
        part = .1;
        const bool mine = inside(root);
        const core::Aside others = core::othersAside(root);
        if (!others.ok) return false;                         // проекты в папке программы заняты: стирать её нельзя
        const auto stay = [&] { core::othersBack(root, others.at); return false; };        // программа осталась — и проекты её остаются на местах
        if (!start(L"\"" + (root / "Update.exe").wstring() + L"\" --uninstall --silent", p)) return stay();
        WaitForSingleObject(p, 120000);
        CloseHandle(p);
        std::error_code ec;
        for (int i = 0; i < 100 && fs::exists(root / "current", ec); ++i) Sleep(100);
        if (core::isProgram(root)) return stay();
        part = .5;
        rest = false;
        // Удаляя программу, запускающий файл вынес «Данные» из её папки
        const fs::path at = core::notedHome(LAS_WIDE(LAS_ID));
        if (mine && !at.empty()) left = core::findLeftover(at, at / "Data");
        if (models && !left.dropModels()) { rest = true; stuck = left.size(); }
        part = .9;
        if (settings && !(left.dropSettings() & before.dropSettings())) rest = true;
        if (!at.empty() && !fs::is_directory(core::notedHome(LAS_WIDE(LAS_ID)), ec) && fs::exists(at.root_path(), ec)) core::noteHome(LAS_WIDE(LAS_ID), {});
        part = 1;
        return true;
    }
};
void sweepCopies() {                          // прошлые копии окна удаления: сами себя они стереть не могли
    std::error_code ec;
    for (fs::directory_iterator it(fs::temp_directory_path(ec), ec), end; !ec && it != end; it.increment(ec))
        if (const std::wstring n = it->path().filename().wstring(); n.starts_with(L"lassubbik-uninstall-") && n.ends_with(L".exe")) { std::error_code e; fs::remove(it->path(), e); }
}

// ---------------------------------------------------------------- окно

enum Id { None, Close, Change, Tick, Tick2, Main, Second };
enum class Page { Choose, Busy, Done, Newer, Ask, Going, Gone };
struct Hot { Id id; D2D1_RECT_F at; bool on = true; };

struct Window {
    HWND hwnd = nullptr;
    float k = 1;
    Page page = Page::Choose;
    core::SetupCargo cargo;
    fs::path root;
    core::SetupPlace place;
    std::wstring trouble, version;            // version — что уже стоит
    bool again = false, desktop = true, keys = false;
    Id over = None, down = None, focus = Main;
    std::vector<Hot> hots;
    Work work;
    Off off;
    std::thread count;                        // место на диске считается в стороне
    std::atomic<std::uint64_t> mine = 0, theirs = 0;
    std::atomic<bool> counted = false;
    bool rest = false;
    std::thread thread;
    End end = End::Done;
    std::atomic<bool> ended = false;

    Com<ID2D1Factory> d2d;
    Com<ID2D1DCRenderTarget> to;              // рисуется в память: окно откроется и без видеокарты
    Com<IDWriteFactory5> write;
    Com<IDWriteFontCollection1> fonts;
    Com<IDWriteInMemoryFontFileLoader> loader;
    Com<ID2D1Bitmap> icon;
    Com<ID2D1SolidColorBrush> brush;

    static D2D1_COLOR_F c(UINT32 rgb, float a = 1) { return D2D1::ColorF(rgb, a); }

    bool prepare() {
        Com<IUnknown> any;
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf())) || FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5), any.GetAddressOf())) || FAILED(any.As(&write))) return false;
        Com<IDWriteFontSetBuilder1> set;
        Com<IDWriteFontSet> all;
        if (FAILED(write->CreateInMemoryFontFileLoader(&loader)) || FAILED(write->RegisterFontFileLoader(loader.Get())) || FAILED(write->CreateFontSetBuilder(&set))) return false;
        for (const int w : {400, 500, 600, 700}) {
            const HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(w), RT_RCDATA);
            const HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
            Com<IDWriteFontFile> f;
            if (!g || FAILED(loader->CreateInMemoryFontFileReference(write.Get(), LockResource(g), SizeofResource(nullptr, r), nullptr, &f)) || FAILED(set->AddFontFile(f.Get()))) return false;
        }
        return SUCCEEDED(set->CreateFontSet(&all)) && SUCCEEDED(write->CreateFontCollectionFromFontSet(all.Get(), &fonts));
    }
    Com<IDWriteTextLayout> layout(const std::wstring &s, float px, int weight, float wide, bool lines = false) {
        Com<IDWriteTextFormat> f;
        Com<IDWriteTextLayout> l;
        write->CreateTextFormat(L"Inter", fonts.Get(), DWRITE_FONT_WEIGHT(weight), DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, px, L"ru", &f);
        if (!f) return l;
        f->SetWordWrapping(lines ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        if (lines) f->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, 18, 14);
        write->CreateTextLayout(s.c_str(), UINT32(s.size()), f.Get(), wide, 400, &l);
        if (l && !lines) {
            DWRITE_TRIMMING t{DWRITE_TRIMMING_GRANULARITY_CHARACTER, L'\\', 1};       // длинный путь: видны начало и последняя папка
            Com<IDWriteInlineObject> dots;
            write->CreateEllipsisTrimmingSign(f.Get(), &dots);
            l->SetTrimming(&t, dots.Get());
        }
        return l;
    }
    static float width(IDWriteTextLayout *l) { DWRITE_TEXT_METRICS m{}; if (l) l->GetMetrics(&m); return m.widthIncludingTrailingWhitespace; }
    void text(const std::wstring &s, float x, float y, float px, int weight, UINT32 color, float wide = kWide - kEdge * 2, bool lines = false) {
        if (const auto l = layout(s, px, weight, wide, lines)) { brush->SetColor(c(color)); to->DrawTextLayout({x, y}, l.Get(), brush.Get()); }
    }
    void box(D2D1_RECT_F r, float round, UINT32 color, float a = 1) { brush->SetColor(c(color, a)); to->FillRoundedRectangle({r, round, round}, brush.Get()); }
    void line(D2D1_RECT_F r, float round, UINT32 color, float w) { brush->SetColor(c(color)); to->DrawRoundedRectangle({{r.left + w / 2, r.top + w / 2, r.right - w / 2, r.bottom - w / 2}, round - w / 2, round - w / 2}, brush.Get(), w); }
    void ring(D2D1_RECT_F r, float round, Id id) { if (keys && focus == id) line({r.left - 4, r.top - 4, r.right + 4, r.bottom + 4}, round + 4, 0x4d94ff, 2); }
    // Кнопка прижата правым краем к right; возвращает свой левый
    float button(Id id, const std::wstring &s, float right, float top, bool blue, bool on = true) {
        const auto l = layout(s, 13, blue ? 600 : 500, 300);
        const float w = std::ceil(width(l.Get())) + (blue ? 40 : 28);
        const D2D1_RECT_F r{right - w, top, right, top + 34};
        const bool hot = on && over == id, press = hot && down == id;
        box(r, 6, blue ? press ? 0x235bc2 : hot ? 0x3d7ef0 : 0x2b6fe8 : press ? 0x2d2d2d : hot ? 0x454545 : 0x383838, on ? 1.f : .4f);
        if (l) { brush->SetColor(c(blue ? 0xffffff : 0xececec, on ? 1.f : .4f)); to->DrawTextLayout({r.left + (blue ? 20 : 14), top + 9}, l.Get(), brush.Get()); }
        ring(r, 6, id);
        hots.push_back({id, r, on});
        return r.left;
    }

    void check(Id id, float y, bool on, const std::wstring &name, const std::wstring &more, const std::wstring &much) {
        const D2D1_RECT_F q{kEdge, y, kEdge + 18, y + 18};
        box(q, 5, on ? over == id ? 0x3d7ef0 : 0x2b6fe8 : over == id ? 0x454545 : 0x383838);
        if (on) { brush->SetColor(c(0xffffff)); to->DrawLine({q.left + 4.5f, y + 9.3f}, {q.left + 7.8f, y + 12.5f}, brush.Get(), 2); to->DrawLine({q.left + 7.8f, y + 12.5f}, {q.left + 13.5f, y + 5.8f}, brush.Get(), 2); }
        ring(q, 5, id);
        text(name, kEdge + 28, y, 13, 400, 0xececec);
        if (!more.empty()) text(more, kEdge + 28, y + 19, 13, 400, 0xa6a6a6, kWide - kEdge * 2 - 28);
        if (const auto l = much.empty() ? nullptr : layout(much, 13, 400, 120)) { brush->SetColor(c(0xa6a6a6)); to->DrawTextLayout({kWide - kEdge - width(l.Get()), y}, l.Get(), brush.Get()); }
        hots.push_back({id, {kEdge, y - 6, more.empty() ? kEdge + 200 : kWide - kEdge, y + (more.empty() ? 24 : 40)}});
    }
    std::uint64_t frees() const { return mine + (off.models ? theirs - std::min(theirs.load(), off.stuck) : 0); }

    std::wstring note(bool &red) const {
        const std::wstring disk = L"диске " + root.root_name().wstring().substr(0, 1);
        red = true;
        if (!trouble.empty()) return trouble;
        switch (place.bad) {
        case core::SetupBad::Network: return L"На сетевой диск нельзя: без сети программа не откроется";
        case core::SetupBad::Removable: return L"На флешку нельзя: без неё программа не откроется";
        case core::SetupBad::NoWrite: return L"Сюда нельзя записать. Выберите другую папку";
        case core::SetupBad::Foreign: return L"В этой папке уже есть чужие файлы. Выберите другую";
        case core::SetupBad::NoSpace: return L"На " + disk + L" не хватает места: нужно " + size(cargo.need) + L", свободно " + size(place.free);
        default: break;
        }
        red = false;
        if (again) return L"Уже стоит здесь. Чтобы перенести, сначала удалите программу";
        return L"Нужно " + size(cargo.need) + L", на " + disk + L" свободно " + size(place.free);
    }

    void paint(HDC out) {
        if (!to) {
            const auto how = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED}, 96 * k, 96 * k);
            if (FAILED(d2d->CreateDCRenderTarget(&how, to.ReleaseAndGetAddressOf()))) return;
            to->CreateSolidColorBrush(c(0), &brush);
            to->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
            Com<IWICImagingFactory> wic;
            Com<IWICBitmap> bmp;
            const int px = int(std::lround(56 * k));
            const HICON h = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 256, 256, 0));      // уменьшается из самого крупного: чётче, чем растянутый мелкий
            Com<IWICBitmapScaler> little;
            Com<IWICFormatConverter> same;
            if (h && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) && SUCCEEDED(wic->CreateBitmapFromHICON(h, &bmp)) && SUCCEEDED(wic->CreateFormatConverter(&same)) && SUCCEEDED(wic->CreateBitmapScaler(&little))
                && SUCCEEDED(same->Initialize(bmp.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) if (SUCCEEDED(little->Initialize(same.Get(), UINT(px), UINT(px), WICBitmapInterpolationModeFant))) to->CreateBitmapFromWicBitmap(little.Get(), nullptr, icon.ReleaseAndGetAddressOf());
            if (h) DestroyIcon(h);
        }
        hots.clear();
        RECT all;
        GetClientRect(hwnd, &all);
        const BITMAPINFO info{{sizeof(BITMAPINFOHEADER), all.right, -all.bottom, 1, 32, BI_RGB, 0, 0, 0, 0, 0}, {}};
        void *dots = nullptr;
        const HDC dc = CreateCompatibleDC(out);
        const HBITMAP map = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &dots, nullptr, 0);
        const HGDIOBJ was = SelectObject(dc, map);
        struct Free { HDC d; HBITMAP m; HGDIOBJ w; ~Free() { SelectObject(d, w); DeleteObject(m); DeleteDC(d); } } free{dc, map, was};
        if (!map || FAILED(to->BindDC(dc, &all))) return;
        to->BeginDraw();
        to->Clear(c(0x232323));
        if (icon) to->DrawBitmap(icon.Get(), D2D1_RECT_F{kEdge, 28, kEdge + 56, 84});
        text(L"LasSubbik 2", kEdge + 72, 30, 22, 700, 0xececec);
        text(L"Субтитры, перевод и чистка видео", kEdge + 72, 62, 13, 400, 0xa6a6a6);
        // Крестик
        const D2D1_RECT_F x{kWide - 44, 12, kWide - 14, 42};
        const bool closes = page != Page::Going && (page != Page::Busy || !work.again);
        if (closes && over == Close) box(x, 6, 0x383838);
        brush->SetColor(c(0xececec, closes ? 1.f : .4f));
        for (const float s : {1.f, -1.f}) to->DrawLine({kWide - 29 - 4.5f, 27 - 4.5f * s}, {kWide - 29 + 4.5f, 27 + 4.5f * s}, brush.Get(), 1.5f);
        ring(x, 6, Close);
        hots.push_back({Close, x, closes});

        const float right = kWide - kEdge, foot = kHigh - 24 - 34;
        if (page == Page::Choose) {
            text(L"Куда поставить", kEdge, 111, 13, 600, 0xececec);
            bool red;
            const std::wstring say = note(red);
            const float left = button(Change, L"Изменить…", right, 137, false, !again);
            const D2D1_RECT_F f{kEdge, 137, left - 8, 171};
            box(f, 6, 0x151515);
            if (red) line(f, 6, 0xf2555a, 1.5f);
            text(root.wstring(), f.left + 11, 146, 13, 400, 0xececec, f.right - f.left - 22);
            text(say, kEdge, 177, 13, 400, red ? 0xf2555a : 0xa6a6a6, right - kEdge, red);      // причина бывает длинной — в две строки
            check(Tick, 218, desktop, L"Ярлык на рабочем столе", L"", L"");
            text(L"Права администратора не нужны", kEdge, foot + 9, 13, 400, 0xa6a6a6);
            button(Main, L"Установить", right, foot, true, place.bad == core::SetupBad::None);
        } else if (page == Page::Busy) {
            const double p = work.part;
            text(work.stop ? L"Убираю лишнее…" : L"Устанавливаю…", kEdge, 111, 17, 600, 0xececec);
            box({kEdge, 151, right, 157}, 3, 0x484848);
            box({kEdge, 151, kEdge + std::max(6.f, float(p) * (right - kEdge)), 157}, 3, 0x4d94ff);
            const auto n = layout(std::to_wstring(int(p * 100)) + L" %", 13, 400, 80);
            text(root.wstring(), kEdge, 167, 13, 400, 0xa6a6a6, 360);
            if (n) { brush->SetColor(c(0xa6a6a6)); to->DrawTextLayout({right - width(n.Get()), 167}, n.Get(), brush.Get()); }
            if (!work.again) button(Second, L"Отмена", right, foot, false, !work.stop);
        } else if (page == Page::Ask) {
            text(L"Удалить LasSubbik 2?", kEdge, 111, 17, 600, 0xececec);
            check(Tick, 150, off.models, L"Удалить и модели с кэшем", L"Понадобятся снова — придётся скачать заново", counted ? size(theirs) : L"…");
            check(Tick2, 201, off.settings, L"Удалить и настройки", L"Стили, шрифты, клавиши, ключи и несохранённые правки", L"");
            text(L"Сохранённые проекты и видео останутся в любом случае.", kEdge, 253, 13, 400, 0xa6a6a6);
            text(!trouble.empty() ? trouble : counted ? L"Освободится " + size(frees()) : L"Считаю место…", kEdge, foot + 9, 13, 400, trouble.empty() ? 0xa6a6a6 : 0xf2555a, 270);
            button(Second, L"Удалить", button(Main, L"Отмена", right, foot, true) - 8, foot, false);
        } else if (page == Page::Going) {
            text(L"Удаляю…", kEdge, 111, 17, 600, 0xececec);
            box({kEdge, 151, right, 157}, 3, 0x484848);
            box({kEdge, 151, kEdge + std::max(6.f, float(off.part) * (right - kEdge)), 157}, 3, 0x4d94ff);
        } else if (page == Page::Gone) {
            text(L"LasSubbik 2 удалён", kEdge, 111, 17, 600, 0xececec);
            std::wstring s = L"Освободилось " + size(frees()) + L". ";
            if (rest) s += L"Часть файлов занята другой программой и осталась на диске.";
            else if (!off.settings) s += L"Настройки остались и вернутся, если поставите программу снова.";
            text(s, kEdge, 143, 13, 400, 0xa6a6a6, kWide - kEdge * 2, true);
            button(Main, L"Закрыть", right, foot, true);
        } else {
            text(page == Page::Done ? L"Готово, LasSubbik установлен" : L"У вас уже версия новее: " + version, kEdge, 111, 17, 600, 0xececec);
            text(page == Page::Newer ? L"Этот установщик старее, ставить его не нужно." : desktop ? L"Ярлыки — на рабочем столе и в «Пуске». Обновления программа ставит сама." : L"Ярлык — в «Пуске». Обновления программа ставит сама.", kEdge, 143, 13, 400, 0xa6a6a6, kWide - kEdge * 2, true);
            button(Second, L"Закрыть", button(Main, L"Открыть LasSubbik", right, foot, true) - 8, foot, false);
        }
        if (to->EndDraw() == D2DERR_RECREATE_TARGET) { to.Reset(); icon.Reset(); brush.Reset(); return void(InvalidateRect(hwnd, nullptr, FALSE)); }
        BitBlt(out, 0, 0, all.right, all.bottom, dc, 0, 0, SRCCOPY);
    }

    void look() { place = again ? core::SetupPlace{} : core::checkSetup(root, cargo.need); InvalidateRect(hwnd, nullptr, FALSE); }
    Id at(LPARAM l) const {
        const float x = float(GET_X_LPARAM(l)) / k, y = float(GET_Y_LPARAM(l)) / k;
        for (const Hot &h : hots) if (h.on && x >= h.at.left && x < h.at.right && y >= h.at.top && y < h.at.bottom) return h.id;
        return None;
    }
    void change() {
        Com<IFileOpenDialog> d;
        DWORD o = 0;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return;
        d->GetOptions(&o);
        d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        d->SetTitle(L"Куда поставить LasSubbik 2");
        Com<IShellItem> item, from;
        wchar_t *p = nullptr;
        // Открывается там, где предложено ставить, а не в «Документах»
        std::error_code ec;
        fs::path up = root.parent_path();
        while (!fs::is_directory(up, ec) && up != up.parent_path()) up = up.parent_path();
        if (SUCCEEDED(SHCreateItemFromParsingName(up.c_str(), nullptr, IID_PPV_ARGS(&from)))) d->SetFolder(from.Get());
        if (FAILED(d->Show(hwnd)) || FAILED(d->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) return;
        // Программа всегда в своей папке; выбрали её саму — она и есть
        root = core::isProgram(p) ? fs::path(p) : core::ownFolder(p, LAS_NAME);
        CoTaskMemFree(p);
        trouble.clear();
        look();
    }
    void install() {
        trouble.clear();
        look();
        if (place.bad != core::SetupBad::None) return;
        if (running(root)) { trouble = L"LasSubbik 2 открыт. Закройте его и нажмите ещё раз"; return void(InvalidateRect(hwnd, nullptr, FALSE)); }
        page = Page::Busy;
        focus = Second;
        work.cargo = cargo;
        work.root = root;
        work.desktop = desktop;
        work.again = again;
        work.part = 0;
        work.stop = false;
        ended = false;
        if (thread.joinable()) thread.join();
        thread = std::thread([this] { end = work.run(); ended = true; });
        SetTimer(hwnd, 1, 33, nullptr);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void tick() {
        InvalidateRect(hwnd, nullptr, FALSE);
        if (!ended) return;
        KillTimer(hwnd, 1);
        thread.join();
        focus = Main;
        if (page == Page::Going) {
            page = end == End::Done ? Page::Gone : Page::Ask;
            if (end != End::Done) trouble = L"Не вышло: файлы программы заняты";
            return void(InvalidateRect(hwnd, nullptr, FALSE));
        }
        page = end == End::Done ? Page::Done : Page::Choose;
        look();
        if (end == End::Failed) trouble = !work.why.empty() ? work.why : L"Не вышло поставить. Перезагрузите компьютер и попробуйте ещё раз";
        if (end == End::NoSpace && place.bad == core::SetupBad::None) trouble = L"Не хватило места на диске";
        if (GetForegroundWindow() != hwnd) FlashWindow(hwnd, TRUE);
    }
    void remove() {
        trouble.clear();
        if (running(off.root)) { trouble = L"Сначала закройте LasSubbik 2"; return void(InvalidateRect(hwnd, nullptr, FALSE)); }
        if (count.joinable()) count.join();   // считает доли секунды; без этого итог был бы неверным
        page = Page::Going;
        ended = false;
        if (thread.joinable()) thread.join();
        thread = std::thread([this] { bool r = false; end = off.run(r) ? End::Done : End::Failed; rest = r; ended = true; });
        SetTimer(hwnd, 1, 33, nullptr);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void press(Id id) {
        if (page == Page::Ask) {
            if (id == Tick || id == Tick2) { bool &b = id == Tick ? off.models : off.settings; b = !b; return void(InvalidateRect(hwnd, nullptr, FALSE)); }
            if (id == Second) return remove();
            if (id == Main || id == Close) DestroyWindow(hwnd);
            return;
        }
        if (page == Page::Going) return;
        if (page == Page::Gone) return void(DestroyWindow(hwnd));
        if (id == Change) return change();
        if (id == Tick) { desktop = !desktop; return void(InvalidateRect(hwnd, nullptr, FALSE)); }
        if (id == Main && page == Page::Choose) return install();
        if (id == Main) { HANDLE p = nullptr; if (start(L"\"" + (root / "current" / "LasSubbik2Start.exe").wstring() + L"\"", p)) CloseHandle(p); return void(DestroyWindow(hwnd)); }
        if (page == Page::Busy) { if (!work.again) work.stop = true; return; }        // «Отмена» и крестик: убрать недоставленное
        if (id == Close || id == Second) DestroyWindow(hwnd);
    }
    void key(WPARAM v) {
        if (v == VK_ESCAPE) return press(Close);
        if (v == VK_TAB) {
            std::vector<Id> can;
            for (const Id id : {Change, Tick, Tick2, Second, Main, Close}) for (const Hot &h : hots) if (h.id == id && h.on) can.push_back(id);
            if (can.empty()) return;
            const auto i = std::find(can.begin(), can.end(), focus);
            const std::size_t n = can.size(), was = i == can.end() ? n - 1 : std::size_t(i - can.begin());
            focus = !keys && i != can.end() ? focus : can[(was + (GetKeyState(VK_SHIFT) < 0 ? n - 1 : 1)) % n];
            keys = true;
            return void(InvalidateRect(hwnd, nullptr, FALSE));
        }
        if (v == VK_RETURN || v == VK_SPACE) for (const Hot &h : hots) if (h.id == focus && h.on) return press(focus);
    }

    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        auto *me = reinterpret_cast<Window *>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (m == WM_NCCREATE) { me = static_cast<Window *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams); me->hwnd = h; SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(me)); }
        if (!me) return DefWindowProcW(h, m, w, l);
        switch (m) {
        case WM_NCCALCSIZE: if (w) return 0; break;       // рамка Windows не нужна, а тень и круглые углы остаются
        case WM_NCACTIVATE: return DefWindowProcW(h, m, w, -1);
        case WM_NCHITTEST: { POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(h, &p); return me->at(MAKELPARAM(p.x, p.y)) == None && float(p.y) < 100 * me->k ? HTCAPTION : HTCLIENT; }
        case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); me->paint(ps.hdc); EndPaint(h, &ps); return 0; }
        case WM_PRINTCLIENT: me->paint(reinterpret_cast<HDC>(w)); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_TIMER: me->tick(); return 0;
        case WM_DPICHANGED: {
            const RECT r = *reinterpret_cast<RECT *>(l);
            me->k = float(LOWORD(w)) / 96;
            me->to.Reset(); me->icon.Reset(); me->brush.Reset();
            SetWindowPos(h, nullptr, r.left, r.top, int(std::lround(kWide * me->k)), int(std::lround(kHigh * me->k)), SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            if (const Id id = me->at(l); id != me->over) { me->over = id; InvalidateRect(h, nullptr, FALSE); }
            return 0;
        }
        case WM_MOUSELEAVE: me->over = None; InvalidateRect(h, nullptr, FALSE); return 0;
        case WM_LBUTTONDOWN: me->keys = false; me->over = me->down = me->at(l); SetCapture(h); InvalidateRect(h, nullptr, FALSE); return 0;
        case WM_LBUTTONUP: { const Id id = std::exchange(me->down, None); ReleaseCapture(); InvalidateRect(h, nullptr, FALSE); if (id != None && id == me->at(l)) me->press(id); return 0; }
        case WM_KEYDOWN: me->key(w); return 0;
        case WM_CLOSE: me->press(Close); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }
    int show() {
        WNDCLASSEXW wc{sizeof wc, 0, proc, 0, 0, GetModuleHandleW(nullptr), LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)), LoadCursorW(nullptr, IDC_ARROW), nullptr, nullptr, L"LasSubbikSetup", nullptr};
        RegisterClassExW(&wc);
        POINT p;
        GetCursorPos(&p);
        MONITORINFO mi{sizeof mi};
        const HMONITOR mon = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
        GetMonitorInfoW(mon, &mi);
        CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, page == Page::Ask ? kTitleOff : kTitle, WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, mi.rcWork.left, mi.rcWork.top, 100, 100, nullptr, nullptr, wc.hInstance, this);
        if (!hwnd) return 1;
        k = float(GetDpiForWindow(hwnd)) / 96;
        const int w = int(std::lround(kWide * k)), h = int(std::lround(kHigh * k));
        const MARGINS m{0, 0, 0, 1};
        DwmExtendFrameIntoClientArea(hwnd, &m);
        const DWORD corners = 2;                                 // круглые углы Windows 11
        DwmSetWindowAttribute(hwnd, 33, &corners, sizeof corners);
        const BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20, &dark, sizeof dark);
        SetWindowPos(hwnd, nullptr, (mi.rcWork.left + mi.rcWork.right - w) / 2, (mi.rcWork.top + mi.rcWork.bottom - h) / 2, w, h, SWP_NOZORDER | SWP_FRAMECHANGED);
        if (page != Page::Ask) look();
        else count = std::thread([this] { mine = core::folderSize(off.root) - core::folderSize(core::homeIn(off.root)); theirs = off.left.size(); counted = true; InvalidateRect(hwnd, nullptr, FALSE); });
        ShowWindow(hwnd, SW_SHOW);
        SetForegroundWindow(hwnd);
        for (MSG msg; GetMessageW(&msg, nullptr, 0, 0) > 0;) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (thread.joinable()) thread.join();
        if (count.joinable()) count.join();
        return 0;
    }
};
}  // namespace

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, wchar_t *, int) {
    const auto say = [](const wchar_t *t) { MessageBoxW(nullptr, t, kTitle, MB_OK | MB_ICONWARNING | MB_SETFOREGROUND); return 1; };
    int n = 0;
    wchar_t **raw = CommandLineToArgvW(GetCommandLineW(), &n);
    const std::vector<std::wstring> a(raw + 1, raw + n);
    LocalFree(raw);
    bool silent = false, bye = false;
    Window w;
    fs::path to, from;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] == L"--silent") silent = true;
        else if (a[i] == L"--no-desktop") w.desktop = false;
        else if (a[i] == L"--uninstall") bye = true;
        else if (a[i] == L"--from" && i + 1 < a.size()) from = a[++i];
        else if (a[i] == L"--installto" && i + 1 < a.size()) to = a[++i];
    }
    sweepCopies();
    if (bye) {
        const fs::path there = reg(L"InstallLocation");
        if (there.empty() || !core::isProgram(there)) { MessageBoxW(nullptr, L"LasSubbik 2 уже удалён.", kTitleOff, MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND); return 0; }
        if (from.empty()) {                   // из своей папки — в копию: иначе папку не стереть
            std::error_code ec;
            const fs::path copy = fs::temp_directory_path(ec) / (L"lassubbik-uninstall-" + std::to_wstring(GetCurrentProcessId()) + L".exe");
            HANDLE p = nullptr;
            if (!fs::copy_file(self(), copy, fs::copy_options::overwrite_existing, ec) || ec || !start(L"\"" + copy.wstring() + L"\" --uninstall --from \"" + there.wstring() + L"\"", p)) return say(L"Окно удаления не открылось: во временную папку Windows не удалось записать файл.");
            CloseHandle(p);
            return 0;
        }
        w.off.root = w.root = there;
        const core::HomeWays ways = core::homeWays(there / "current" / "LasSubbik2.exe", LAS_WIDE(LAS_ID), LAS_WIDE(LAS_NAME));
        const core::Home home = core::findHome(ways);
        w.off.left = core::findLeftover(home.settings, home.data);
        if (home.state != core::HomeState::Old) { w.off.before.settings = ways.oldSettings; w.off.before.data = ways.oldData; }
        w.page = Page::Ask;
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) || !w.prepare()) return say(L"Окно удаления не открылось: Windows не отдала шрифты.");
        return w.show();
    }
    if (const wchar_t *why = unfit()) return silent ? 1 : say(why);
    const auto cargo = core::findCargo(self());
    if (!cargo) return silent ? 1 : say(L"Файл установки скачан не до конца.\n\nСкачайте LasSubbik2-Setup.exe ещё раз.");
    w.cargo = *cargo;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;

    const fs::path there = reg(L"InstallLocation");
    w.again = !there.empty() && core::isProgram(there);
    if (w.again) {
        w.root = there;
        w.version = reg(L"DisplayVersion");
        const auto was = core::Version::parse(core::toUtf8(w.version)), now = core::Version::parse(LAS_VERSION);
        if (was && now && *was > *now) w.page = Page::Newer;
        std::error_code ec;
        w.desktop = fs::exists(known(FOLDERID_Desktop) / LAS_WIDE(LAS_NAME) L".lnk", ec);          // убирал ярлык — не навязывать
    } else w.root = !to.empty() ? to : core::setupPlace(known(FOLDERID_Windows), known(FOLDERID_LocalAppData) / LAS_WIDE(LAS_ID), core::defaultPlace({}), LAS_NAME);
    if (silent) {
        if (w.page == Page::Newer) return 0;
        if (running(w.root) || (!w.again && core::checkSetup(w.root, w.cargo.need).bad != core::SetupBad::None)) return 1;
        w.work.cargo = w.cargo;
        w.work.root = w.root;
        w.work.desktop = w.desktop;
        w.work.again = w.again;
        return w.work.run() == End::Done ? 0 : 1;
    }
    if (!w.prepare()) return say(L"Окно установки не открылось: Windows не отдала шрифты или видеокарту.");
    return w.show();
}
