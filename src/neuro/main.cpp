// Помощник для нейросетей: ищет речь (Silero VAD) и считает любые модели (net.cpp).
// Отдельный процесс: упадёт — программа и проект целы. Экрана, сети и файлов, кроме модели, не касается.
//   LasSubbik2Neuro.exe --speech откуда куда
//   LasSubbik2Neuro.exe --net откуда куда стоп
// Вопрос: int32 n и n·512 отсчётов 16 кГц моно подряд; ответ — n чисел, вероятность речи в каждом куске.
// С каждым вопросом поиск начинается с чистого листа.
#include <windows.h>
#include <onnxruntime_cxx_api.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

int serveNet(HANDLE in, HANDLE out, HANDLE stop);

namespace {
constexpr int kPart = 512, kBefore = 64;               // кусок 32 мс и хвост прошлого

HANDLE handleOf(const wchar_t *s) { return reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(std::wcstoull(s, nullptr, 16))); }
bool all(HANDLE h, void *data, std::size_t size, bool write) {
    for (char *p = static_cast<char *>(data); size;) {
        DWORD n = 0;
        const DWORD want = DWORD(size > 65536 ? 65536 : size);
        if (!(write ? WriteFile(h, p, want, &n, nullptr) : ReadFile(h, p, want, &n, nullptr)) || !n) return false;
        p += n;
        size -= n;
    }
    return true;
}

int speech(HANDLE in, HANDLE out) {
    wchar_t self[32768];
    GetModuleFileNameW(nullptr, self, DWORD(std::size(self)));
    const std::wstring model = std::filesystem::path(self).replace_filename(L"silero_vad.onnx").wstring();
    Ort::Env env(ORT_LOGGING_LEVEL_FATAL, "speech");
    env.DisableTelemetryEvents();
    Ort::SessionOptions o;
    o.SetIntraOpNumThreads(1);                         // модель крошечная: вдвоём потоки только мешают друг другу
    o.SetInterOpNumThreads(1);
    o.SetGraphOptimizationLevel(ORT_ENABLE_ALL);
    Ort::Session session(env, model.c_str(), o);
    const auto memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    const char *names[] = {"input", "state", "sr"}, *results[] = {"output", "stateN"};
    const std::int64_t inputShape[] = {1, kBefore + kPart}, stateShape[] = {2, 1, 128};
    std::int64_t rate = 16000;
    std::array<float, kBefore + kPart> input;
    std::array<float, 2 * 128> state;
    std::vector<float> samples, answer;
    for (std::int32_t n; all(in, &n, sizeof n, false);) {
        if (n <= 0 || n > 1 << 16) return 3;
        samples.resize(std::size_t(n) * kPart);
        answer.resize(std::size_t(n));
        if (!all(in, samples.data(), samples.size() * sizeof(float), false)) return 0;
        input.fill(0);
        state.fill(0);
        for (int i = 0; i < n; ++i) {
            std::memcpy(input.data() + kBefore, samples.data() + std::size_t(i) * kPart, kPart * sizeof(float));
            Ort::Value v[] = {Ort::Value::CreateTensor<float>(memory, input.data(), input.size(), inputShape, 2),
                              Ort::Value::CreateTensor<float>(memory, state.data(), state.size(), stateShape, 3),
                              Ort::Value::CreateTensor<std::int64_t>(memory, &rate, 1, nullptr, 0)};
            const auto r = session.Run(Ort::RunOptions{nullptr}, names, v, 3, results, 2);
            answer[std::size_t(i)] = r[0].GetTensorData<float>()[0];
            std::memcpy(state.data(), r[1].GetTensorData<float>(), sizeof state);
            std::memmove(input.data(), input.data() + kPart, kBefore * sizeof(float));
        }
        if (!all(out, answer.data(), answer.size() * sizeof(float), true)) return 0;
    }
    return 0;
}
}  // namespace

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, wchar_t *, int) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    if (__argc == 5 && !std::wcscmp(__wargv[1], L"--net")) try { return serveNet(handleOf(__wargv[2]), handleOf(__wargv[3]), handleOf(__wargv[4])); } catch (...) { return 2; }
    if (__argc != 4 || std::wcscmp(__wargv[1], L"--speech")) return 1;
    try { return speech(handleOf(__wargv[2]), handleOf(__wargv[3])); } catch (...) { return 2; }
}
