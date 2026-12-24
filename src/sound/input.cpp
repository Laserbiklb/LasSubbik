#include "input.h"
#include <windows.h>
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <future>
#include <limits>
#include <thread>
#include <vector>

namespace sound {
namespace {
using Microsoft::WRL::ComPtr;

class Device final : public Input {
public:
    explicit Device(bool loopback) : m_loop(loopback) {}
    ~Device() override { stop(); CloseHandle(m_wake); }
    Trouble start(const std::wstring &id, Take take, std::function<void(Trouble)> onLost, std::string &why) override {
        stop();
        m_quit = false;
        std::promise<Trouble> opened;
        auto answer = opened.get_future();
        m_thread = std::thread([this, id, take = std::move(take), onLost = std::move(onLost), &opened, &why] {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            DWORD task = 0;
            const HANDLE boost = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
            HRESULT hr = S_OK;
            const Trouble t = open(id, hr);
            if (t != Trouble::None) { char s[24]; std::snprintf(s, sizeof s, "0x%08lX", static_cast<unsigned long>(hr)); why = s; }
            opened.set_value(t);                   // дальше opened и why трогать нельзя
            if (t == Trouble::None) if (const Trouble end = listen(take); end != Trouble::None && onLost) onLost(end);
            m_capture.Reset();
            m_client.Reset();
            if (boost) AvRevertMmThreadCharacteristics(boost);
            if (SUCCEEDED(com)) CoUninitialize();
        });
        const Trouble t = answer.get();
        if (t != Trouble::None) stop();
        return t;
    }
    void stop() override {
        if (!m_thread.joinable()) return;
        m_quit = true;
        SetEvent(m_wake);
        m_thread.join();
    }
    int rate() const override { return m_rate; }
    int channels() const override { return m_channels; }

private:
    static Trouble of(HRESULT hr) {
        if (hr == E_ACCESSDENIED) return Trouble::Denied;
        if (hr == AUDCLNT_E_DEVICE_INVALIDATED || hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) return Trouble::NotFound;
        return Trouble::Broken;
    }
    Trouble open(const std::wstring &id, HRESULT &hr) {
        ComPtr<IMMDeviceEnumerator> e;
        ComPtr<IMMDevice> d;
        if (FAILED(hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e)))) return Trouble::Broken;
        DWORD state = 0;
        // Выбранного нет — как в Windows
        if (id.empty() || FAILED(e->GetDevice(id.c_str(), &d)) || FAILED(d->GetState(&state)) || state != DEVICE_STATE_ACTIVE) {
            d.Reset();
            if (FAILED(hr = e->GetDefaultAudioEndpoint(m_loop ? eRender : eCapture, eConsole, &d))) return Trouble::NotFound;
        }
        if (FAILED(hr = d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &m_client))) return of(hr);
        WAVEFORMATEX *mix = nullptr;
        if (FAILED(hr = m_client->GetMixFormat(&mix))) return of(hr);
        m_rate = int(mix->nSamplesPerSec);
        m_channels = std::clamp<int>(mix->nChannels, 1, 2);
        CoTaskMemFree(mix);
        WAVEFORMATEX f{WAVE_FORMAT_IEEE_FLOAT, WORD(m_channels), DWORD(m_rate), DWORD(m_rate * m_channels * 4), WORD(m_channels * 4), 32, 0};
        DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        if (m_loop) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
        // Запас 200 мс: занятый компьютер не должен съедать слова
        if (FAILED(hr = m_client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 2000000, 0, &f, nullptr)) || FAILED(hr = m_client->SetEventHandle(m_wake))
            || FAILED(hr = m_client->GetService(IID_PPV_ARGS(&m_capture))) || FAILED(hr = m_client->Start())) return of(hr);
        return Trouble::None;
    }
    Trouble listen(const Take &take) {
        std::vector<float> zero;
        std::int64_t next = -1;                    // какой отсчёт карты ждём
        Trouble r = Trouble::None;
        while (!m_quit) {
            WaitForSingleObject(m_wake, 100);
            for (UINT32 size = 0; !m_quit;) {
                HRESULT hr = m_capture->GetNextPacketSize(&size);
                if (SUCCEEDED(hr) && !size) break;
                BYTE *data = nullptr;
                UINT32 n = 0;
                DWORD flags = 0;
                UINT64 at = 0, qpc = 0;
                if (SUCCEEDED(hr)) hr = m_capture->GetBuffer(&data, &n, &flags, &at, &qpc);
                if (FAILED(hr)) { r = hr == AUDCLNT_E_DEVICE_INVALIDATED ? Trouble::Lost : Trouble::Broken; m_quit = true; break; }
                if (n) {
                    const bool badTime = flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR;
                    const std::int64_t missed = next >= 0 && (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) && !badTime ? std::max<std::int64_t>(0, std::int64_t(at) - next) : 0;
                    const float *s = reinterpret_cast<const float *>(data);
                    if (flags & AUDCLNT_BUFFERFLAGS_SILENT) { zero.assign(std::size_t(n) * std::size_t(m_channels), 0.f); s = zero.data(); }
                    take(s, int(n), badTime ? std::numeric_limits<double>::quiet_NaN() : double(qpc) / 1e7, missed);
                    next = std::int64_t(at) + n;
                }
                m_capture->ReleaseBuffer(n);
            }
        }
        m_client->Stop();
        return r;
    }

    const bool m_loop;
    const HANDLE m_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::atomic<bool> m_quit{false};
    std::thread m_thread;
    ComPtr<IAudioClient> m_client;                 // только для своего потока
    ComPtr<IAudioCaptureClient> m_capture;
    int m_rate = 48000, m_channels = 1;
};
}  // namespace

std::unique_ptr<Input> deviceInput(bool loopback) { return std::make_unique<Device>(loopback); }

}  // namespace sound
