// Проверка Windows ML: библиотеки лежат рядом с программой, прав администратора нет.
// Считает пробную модель на процессоре и на каждой видеокарте и сверяет с собственным расчётом.
#include <windows.h>
#include <psapi.h>
#include <WinMLEpCatalog.h>
#include <onnxruntime_cxx_api.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

namespace {
constexpr int N = 512, kSteps = 4;
int g_failed = 0;

void check(bool ok, const std::string &what) {
    if (!ok) ++g_failed;
    std::printf("%s %s\n", ok ? "[да] " : "[НЕТ]", what.c_str());
}

// Модель ONNX — это protobuf; такую маленькую проще записать самим.
std::string varint(uint64_t v) {
    std::string s;
    for (; v > 127; v >>= 7) s += char(v & 127 | 128);
    return s + char(v);
}
std::string num(int field, uint64_t v) { return varint(uint64_t(field) << 3) + varint(v); }
std::string msg(int field, const std::string &s) { return varint(uint64_t(field) << 3 | 2) + varint(s.size()) + s; }

std::string model() {
    auto value = [](const char *name) {
        const std::string dim = msg(1, num(1, N));
        return msg(1, name) + msg(2, msg(1, num(1, 1) + msg(2, dim + dim)));
    };
    std::string graph;
    for (int i = 0; i < kSteps; ++i) {
        const std::string in = i ? "t" + std::to_string(i) : "A";
        const std::string out = i + 1 < kSteps ? "t" + std::to_string(i + 1) : "Y";
        graph += msg(1, msg(1, in) + msg(1, "B") + msg(2, out) + msg(4, "MatMul"));
    }
    graph += msg(2, "proba") + msg(11, value("A")) + msg(11, value("B")) + msg(12, value("Y"));
    return num(1, 8) + msg(7, graph) + msg(8, num(2, 13));
}

std::string utf8(const std::wstring &w) {
    std::string s(size_t(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr);
    return s;
}

// Права смотрим двумя способами: действует ли группа администраторов и каков уровень доверия процесса.
bool admin() {
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD n = sizeof sid;
    BOOL member = TRUE;
    CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, sid, &n);
    CheckTokenMembership(nullptr, sid, &member);
    HANDLE t = nullptr;
    OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t);
    alignas(TOKEN_MANDATORY_LABEL) BYTE buf[128];
    GetTokenInformation(t, TokenIntegrityLevel, buf, sizeof buf, &n);
    CloseHandle(t);
    PSID label = reinterpret_cast<TOKEN_MANDATORY_LABEL *>(buf)->Label.Sid;
    const DWORD level = *GetSidSubAuthority(label, DWORD(*GetSidSubAuthorityCount(label) - 1));
    std::printf("      группа администраторов: %s, уровень доверия: 0x%lX\n", member ? "действует" : "нет", level);
    return member || level >= SECURITY_MANDATORY_HIGH_RID;
}

// Если UAC выключен, любая программа получает права администратора. Тогда запускаем себя
// заново обычным пользователем: без группы администраторов и со средним уровнем доверия.
int runAsUser() {
    HANDLE own = nullptr, user = nullptr;
    OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &own);
    if (!CreateRestrictedToken(own, LUA_TOKEN, 0, nullptr, 0, nullptr, 0, nullptr, &user)) return 3;
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD n = sizeof sid;
    CreateWellKnownSid(WinMediumLabelSid, nullptr, sid, &n);
    TOKEN_MANDATORY_LABEL label{{sid, SE_GROUP_INTEGRITY}};
    if (!SetTokenInformation(user, TokenIntegrityLevel, &label, sizeof label + n)) return 3;
    wchar_t exe[MAX_PATH], line[] = L"proba_winml --user";
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessAsUserW(user, exe, line, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) return 3;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 3;
    GetExitCodeProcess(pi.hProcess, &code);
    return int(code);
}

// Всё нужное взято из нашей папки, а не из Windows или общего Windows App Runtime
void checkModules() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir(exe);
    dir.resize(dir.rfind(L'\\') + 1);
    HMODULE m[1024];
    DWORD bytes = 0;
    K32EnumProcessModules(GetCurrentProcess(), m, sizeof m, &bytes);
    bool shared = false;
    for (DWORD i = 0; i < bytes / sizeof(HMODULE); ++i) {
        wchar_t p[MAX_PATH];
        GetModuleFileNameW(m[i], p, MAX_PATH);
        const std::wstring path(p), name = path.substr(path.rfind(L'\\') + 1);
        if (path.find(L"WindowsApps") != std::wstring::npos) { shared = true; std::printf("      %s\n", utf8(path).c_str()); }
        for (const wchar_t *own : {L"onnxruntime.dll", L"DirectML.dll", L"Microsoft.Windows.AI.MachineLearning.dll"})
            if (!_wcsicmp(name.c_str(), own))
                check(!_wcsnicmp(path.c_str(), dir.c_str(), dir.size()), utf8(name) + " загружена из папки программы");
    }
    check(!shared, "Общий Windows App Runtime не понадобился");
}
}  // namespace

int main(int argc, char **) {
    SetConsoleOutputCP(CP_UTF8);
    try {
        const bool isAdmin = admin();
        if (isAdmin && argc < 2) {
            std::printf("      перезапуск с правами обычного пользователя\n");
            std::fflush(stdout);
            const int code = runAsUser();
            if (code == 3) std::printf("[НЕТ] Не удалось перезапустить с обычными правами\n");
            return code;
        }
        check(!isAdmin, "Программа запущена без прав администратора");
        std::printf("      ONNX Runtime %s\n", Ort::GetVersionString().c_str());

        std::vector<float> a(N * N), b(N * N), want;
        std::mt19937 rnd(1);
        std::normal_distribution<float> d(0, 1);
        for (float &x : a) x = d(rnd);
        for (float &x : b) x = d(rnd) / std::sqrt(float(N));
        want = a;
        for (int s = 0; s < kSteps; ++s) {
            std::vector<float> r(N * N);
            for (int i = 0; i < N; ++i)
                for (int k = 0; k < N; ++k)
                    for (int j = 0; j < N; ++j) r[i * N + j] += want[i * N + k] * b[k * N + j];
            want.swap(r);
        }

        Ort::Env env(ORT_LOGGING_LEVEL_ERROR, "proba");
        const std::string bytes = model();
        const auto mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const int64_t shape[]{N, N};
        int gpus = 0;
        for (const auto &dev : env.GetEpDevices()) {
            const auto hw = dev.Device();
            const std::string name = std::string(dev.EpName()) + ", " +
                (hw.VendorId() == 0x10DE ? "NVIDIA" : hw.VendorId() == 0x8086 ? "Intel" : hw.VendorId() == 0x1002 ? "AMD" : hw.Vendor()) +
                (hw.Type() == OrtHardwareDeviceType_GPU ? ", видеокарта" : hw.Type() == OrtHardwareDeviceType_NPU ? ", NPU" : ", процессор");
            const bool cpu = std::string(dev.EpName()) == "CPUExecutionProvider";
            try {
                Ort::SessionOptions o;
                if (!cpu) {
                    o.DisableMemPattern();
                    o.SetExecutionMode(ORT_SEQUENTIAL);
                    // Не разрешаем молча посчитать на процессоре
                    o.AddConfigEntry("session.disable_cpu_ep_fallback", "1");
                }
                o.AppendExecutionProvider_V2(env, {dev}, std::unordered_map<std::string, std::string>{});
                Ort::Session session(env, bytes.data(), bytes.size(), o);
                Ort::Value in[]{Ort::Value::CreateTensor<float>(mem, a.data(), a.size(), shape, 2),
                                Ort::Value::CreateTensor<float>(mem, b.data(), b.size(), shape, 2)};
                const char *inNames[]{"A", "B"}, *outNames[]{"Y"};
                double best = 1e9, err = 0;
                for (int i = 0; i < 20; ++i) {
                    const auto t0 = std::chrono::steady_clock::now();
                    auto out = session.Run(Ort::RunOptions{}, inNames, in, 2, outNames, 1);
                    best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
                    const float *y = out[0].GetTensorData<float>();
                    for (int k = 0; k < N * N; ++k) err = std::max(err, double(std::abs(y[k] - want[k])));
                }
                if (!cpu) ++gpus;
                char s[200];
                std::snprintf(s, sizeof s, "%s: ответ верный, расхождение %.6f, %.2f мс", name.c_str(), err, best);
                check(err < 1e-3, s);
            } catch (const Ort::Exception &e) {
                check(false, name + ": " + e.what());
            }
        }
        check(gpus > 0, "Нашлась хотя бы одна видеокарта");

        // Ускорители производителей только перечисляем: их скачивает Windows, и это большие файлы.
        WinMLEpCatalogHandle catalog = nullptr;
        const HRESULT hr = WinMLEpCatalogCreate(&catalog);
        check(SUCCEEDED(hr), "Каталог ускорителей открывается");
        if (SUCCEEDED(hr)) {
            WinMLEpCatalogEnumProviders(catalog, [](WinMLEpHandle, const WinMLEpInfo *i, void *) -> BOOL {
                std::printf("      %s %s: %s\n", i->name, i->version ? i->version : "",
                            i->readyState == WinMLEpReadyState_NotPresent ? "подходит, не скачан" :
                            i->readyState == WinMLEpReadyState_NotReady ? "скачан, не подключён" : "готов");
                return TRUE;
            }, nullptr);
            WinMLEpCatalogRelease(catalog);
        }
        checkModules();
    } catch (const std::exception &e) {
        check(false, e.what());
    }
    std::printf("Итог: не прошло %d\n", g_failed);
    return g_failed ? 1 : 0;
}
