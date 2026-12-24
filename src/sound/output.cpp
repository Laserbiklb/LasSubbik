#include "output.h"
#include <windows.h>
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace sound {
namespace {
using Microsoft::WRL::ComPtr;
constexpr int kRate = 48000;

double seconds() {
    static const double f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return double(x.QuadPart); }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return double(t.QuadPart) / f;
}

class Common : public Output {
public:
    ~Common() override { CloseHandle(m_wake); }
    void start(Fill f) override {
        stop();
        begin(std::move(f));
        ResetEvent(m_wake);
        m_thread = std::thread([this] { run(); });
    }
    void stop() override {
        if (!m_thread.joinable()) return;
        hold();
        SetEvent(m_wake);
        m_thread.join();
    }
    double position() const override {
        std::lock_guard g(m_lock);
        const double now = m_since ? std::min(m_top, m_base + (seconds() - m_since) * kRate) : m_base;
        return m_shown = std::max(m_shown, now);   // назад часы не идут
    }
    double positionAt(double t) const override {
        std::lock_guard g(m_lock);
        return m_since ? std::min(m_top, m_base + (t - m_since) * kRate) : -1;         // ещё ничего не прозвучало
    }
    bool settled() const override { std::lock_guard g(m_lock); return m_since && (m_since - m_steady > .15 || m_since - m_woke > 1); }

protected:
    virtual void run() = 0;
    void begin(Fill f) {
        m_fill = std::move(f);
        std::lock_guard g(m_lock);
        m_base = m_top = m_since = m_shown = m_woke = 0;
        m_quit = false;
    }
    void hold() {                                  // часы стоят там, где остановились
        const double p = position();
        std::lock_guard g(m_lock);
        m_quit = true;
        m_base = m_top = p;
        m_since = 0;
    }
    void clock(double base, double since, double top) {   // место base было в миг since; дальше top ещё ничего нет
        std::lock_guard g(m_lock);
        if (m_quit) return;
        m_base = base;                             // как есть: карта чуть медленнее часов компьютера — отставание не копится
        m_since = since;
        const double skew = base - since * kRate;
        if (!m_woke) m_woke = since;
        if (m_woke == since || std::abs(skew - m_skew) > kRate / 1000) { m_skew = skew; m_steady = since; }     // скачок больше 1 мс
        m_top = std::max(top, base);
    }
    // Без устройства: отдаём звук в никуда по системным часам
    void silent(double &sent, const std::function<bool()> &back) {
        std::vector<float> trash(480 * 2);
        const double from = seconds(), first = sent;
        while (!m_quit) {
            const double now = seconds(), played = first + (now - from) * kRate;
            while (sent < played + 960) { m_fill(trash.data(), 480); sent += 480; }
            clock(played, now, sent);
            if (back && back()) return;
            WaitForSingleObject(m_wake, 5);
        }
    }

    HANDLE m_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::atomic<bool> m_quit{false};
    Fill m_fill;
    std::thread m_thread;
    mutable std::mutex m_lock;
    double m_base = 0, m_since = 0, m_top = 0;
    mutable double m_shown = 0;
    double m_woke = 0, m_steady = 0, m_skew = 0;   // первый ответ карты; с какого мига она отвечает ровно
};

class Silent final : public Common {
public:
    ~Silent() override { stop(); }
    std::string text() const override { return "без звука"; }

private:
    void run() override { double sent = 0; silent(sent, {}); }
};

// Устройство открыто всё время, на паузе только стоит: иначе пуск ждал бы, пока карта проснётся
class Device final : public Common {
public:
    Device() { m_quit = true; m_thread = std::thread([this] { run(); }); }
    ~Device() override {
        stop();
        m_end = true;
        SetEvent(m_wake);
        m_thread.join();
        CloseHandle(m_done);
    }
    void start(Fill f) override {
        stop();
        begin(std::move(f));
        m_busy = true;
        m_go = true;
        SetEvent(m_wake);
    }
    void stop() override {
        if (!m_busy) return;
        hold();
        SetEvent(m_wake);
        WaitForSingleObject(m_done, INFINITE);     // fill больше не зовётся
        m_busy = false;
    }
    void setDevice(const std::wstring &id) override {
        { std::lock_guard g(m_names); if (m_id == id) return; m_id = id; }
        m_change = true;
        SetEvent(m_wake);
    }
    std::string text() const override { std::lock_guard g(m_names); return m_text; }
    bool alive() const override { return m_alive; }

private:
    void say(const std::string &s) { std::lock_guard g(m_names); m_text = s; }
    void run() override {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        DWORD task = 0;
        const HANDLE boost = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
        open();
        while (!m_end) {
            if (m_change.exchange(false) && !m_go) open();
            if (!m_go.exchange(false)) { WaitForSingleObject(m_wake, INFINITE); continue; }
            double sent = 0;                       // отдано отсчётов с начала
            while (!m_quit) {
                m_change = false;
                UINT32 q;
                const auto d = device();
                if (!m_client || !d || idOf(d.Get()) != m_now || FAILED(m_client->GetCurrentPadding(&q))) open();
                if (m_client) play(sent);
                else {
                    double next = seconds() + 1;   // раз в секунду — не появилось ли устройство
                    silent(sent, [&] { if (m_change) return true; if (seconds() < next) return false; next = seconds() + 1; return bool(device()); });
                }
            }
            SetEvent(m_done);
        }
        close();
        if (boost) AvRevertMmThreadCharacteristics(boost);
        if (SUCCEEDED(com)) CoUninitialize();
    }
    ComPtr<IMMDevice> device() const {
        ComPtr<IMMDeviceEnumerator> e;
        ComPtr<IMMDevice> d;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e)))) return d;
        std::wstring id;
        { std::lock_guard g(m_names); id = m_id; }
        DWORD state = 0;
        if (!id.empty() && SUCCEEDED(e->GetDevice(id.c_str(), &d)) && SUCCEEDED(d->GetState(&state)) && state == DEVICE_STATE_ACTIVE) return d;
        d.Reset();                                 // выбранного нет — как в Windows
        e->GetDefaultAudioEndpoint(eRender, eConsole, &d);
        return d;
    }
    std::wstring idOf(IMMDevice *d) const {
        LPWSTR s = nullptr;
        std::wstring r;
        if (SUCCEEDED(d->GetId(&s))) { r = s; CoTaskMemFree(s); }
        return r;
    }

    void close() { m_render.Reset(); m_clock.Reset(); m_client.Reset(); m_now.clear(); }
    void open() {
        close();
        m_alive = false;
        const auto d = device();
        ComPtr<IAudioClient> c;
        if (!d || FAILED(d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &c))) return say("нет устройства");
        WAVEFORMATEXTENSIBLE f{};
        f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        f.Format.nChannels = 2;
        f.Format.nSamplesPerSec = kRate;
        f.Format.wBitsPerSample = 32;
        f.Format.nBlockAlign = 8;
        f.Format.nAvgBytesPerSec = kRate * 8;
        f.Format.cbSize = sizeof f - sizeof f.Format;
        f.Samples.wValidBitsPerSample = 32;
        f.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        f.SubFormat = {3, 0, 0x10, {0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71}};   // числа с плавающей запятой
        HRESULT hr = c->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                   400000, 0, &f.Format, nullptr);         // запас 40 мс
        if (SUCCEEDED(hr)) hr = c->SetEventHandle(m_wake);
        if (SUCCEEDED(hr)) hr = c->GetBufferSize(&m_size);
        if (SUCCEEDED(hr)) hr = c->GetService(IID_PPV_ARGS(&m_render));
        if (SUCCEEDED(hr)) hr = c->GetService(IID_PPV_ARGS(&m_clock));
        if (SUCCEEDED(hr)) hr = m_clock->GetFrequency(&m_frequency);
        if (FAILED(hr) || !m_frequency) {
            close();
            char s[80];
            std::snprintf(s, sizeof s, "не открылось: 0x%08lX", static_cast<unsigned long>(hr));
            return say(s);
        }
        m_client = c;
        m_alive = true;
        m_now = idOf(d.Get());
        say("звуковая карта");
    }

    // Играет, пока не остановили или устройство не сменилось
    void play(double &sent) {
        const double first = sent;                 // место, с которого играет это устройство
        double look = seconds() + 1;
        bool running = false, broken = false;
        m_client->Reset();                         // часы карты — с нуля
        while (!m_quit && !m_change && !broken) {
            UINT32 queued = 0;
            if (FAILED(m_client->GetCurrentPadding(&queued))) { broken = true; break; }   // отключили
            if (const UINT32 n = m_size - queued) {
                BYTE *p = nullptr;
                if (FAILED(m_render->GetBuffer(n, &p))) { broken = true; break; }
                m_fill(reinterpret_cast<float *>(p), int(n));
                m_render->ReleaseBuffer(n, 0);
                sent += n;
            }
            if (!running) { if (FAILED(m_client->Start())) { broken = true; break; } running = true; }
            UINT64 at = 0, qpc = 0;                // qpc — в сотнях наносекунд
            if (SUCCEEDED(m_clock->GetPosition(&at, &qpc)) && at) clock(first + double(at) / double(m_frequency) * kRate, double(qpc) / 1e7, sent);
            if (seconds() > look) {                // в Windows выбрали другое устройство
                look = seconds() + 1;
                if (const auto other = device(); !other || idOf(other.Get()) != m_now) break;
            }
            WaitForSingleObject(m_wake, 200);
        }
        m_client->Stop();
        if (broken) { close(); m_alive = false; }
        if (!m_quit) { const double p = position(); clock(p, seconds(), p); }
    }

    mutable std::mutex m_names;
    std::wstring m_id;
    std::string m_text;
    std::atomic<bool> m_change{false}, m_go{false}, m_end{false}, m_alive{false};
    bool m_busy = false;                           // только для того, кто зовёт start и stop
    HANDLE m_done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    // Только для своего потока
    ComPtr<IAudioClient> m_client;
    ComPtr<IAudioRenderClient> m_render;
    ComPtr<IAudioClock> m_clock;
    UINT32 m_size = 0;
    UINT64 m_frequency = 0;
    std::wstring m_now;
};
}  // namespace

std::unique_ptr<Output> deviceOutput() { return std::make_unique<Device>(); }
std::unique_ptr<Output> silentOutput() { return std::make_unique<Silent>(); }

}  // namespace sound
