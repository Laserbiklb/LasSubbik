#include "audiodevices.h"
#include <atomic>
#include <functional>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace {
ComPtr<IMMDeviceEnumerator> enumerator() {
    ComPtr<IMMDeviceEnumerator> e;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e));
    return e;
}

QList<AudioDevice> readDevices(AudioDevices::Kind k) {
    QList<AudioDevice> r;
    const auto e = enumerator();
    ComPtr<IMMDeviceCollection> all;
    if (!e || FAILED(e->EnumAudioEndpoints(k == AudioDevices::Out ? eRender : eCapture, DEVICE_STATE_ACTIVE, &all))) return r;
    UINT n = 0;
    all->GetCount(&n);
    for (UINT i = 0; i < n; ++i) {
        ComPtr<IMMDevice> d;
        ComPtr<IPropertyStore> p;
        LPWSTR id = nullptr;
        if (FAILED(all->Item(i, &d)) || FAILED(d->GetId(&id))) continue;
        AudioDevice a{QString::fromWCharArray(id), {}};
        CoTaskMemFree(id);
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &p)) && SUCCEEDED(p->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) a.name = QString::fromWCharArray(v.pwszVal);
        PropVariantClear(&v);
        if (!a.name.isEmpty()) r << a;
    }
    return r;
}
}  // namespace

// Windows зовёт из своего потока: только просим перечитать
struct AudioDevices::Watch : IMMNotificationClient {
    explicit Watch(AudioDevices *o) : owner(o) {}
    AudioDevices *owner;
    ComPtr<IMMDeviceEnumerator> from;
    std::atomic<ULONG> refs{1};
    HRESULT tell() { QMetaObject::invokeMethod(owner, [o = owner] { o->refresh(); }, Qt::QueuedConnection); return S_OK; }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG n = --refs; if (!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
        if (id != __uuidof(IUnknown) && id != __uuidof(IMMNotificationClient)) { *out = nullptr; return E_NOINTERFACE; }
        *out = this;
        AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return tell(); }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return tell(); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return tell(); }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY key) override { return key == PKEY_Device_FriendlyName ? tell() : S_OK; }

protected:
    virtual ~Watch() = default;
};

AudioDevices::AudioDevices(QObject *parent) : QObject(parent), read(readDevices) {}

AudioDevices::~AudioDevices() {
    if (m_thread.joinable()) m_thread.join();
    if (m_watch) {
        m_watch->from->UnregisterEndpointNotificationCallback(m_watch);  // ждёт, пока идущий вызов закончится
        m_watch->from.Reset();
        m_watch->Release();
    }
}

void AudioDevices::refresh() {
    if (m_busy) { m_again = true; return; }
    m_busy = true;
    if (!m_watch) if (auto e = enumerator()) {
        m_watch = new Watch(this);
        m_watch->from = e;
        if (FAILED(e->RegisterEndpointNotificationCallback(m_watch))) { m_watch->from.Reset(); m_watch->Release(); m_watch = nullptr; }
    }
    if (m_thread.joinable()) m_thread.join();  // прежний уже отдал ответ
    m_thread = std::thread([this, get = read] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        QList<AudioDevice> out = get(Out), in = get(In);
        if (SUCCEEDED(com)) CoUninitialize();
        QMetaObject::invokeMethod(this, [this, out = std::move(out), in = std::move(in)] {
            m_list[Out] = out;
            m_list[In] = in;
            m_ready = true;
            m_busy = false;
            emit changed();
            if (std::exchange(m_again, false)) refresh();
        }, Qt::QueuedConnection);
    });
}
