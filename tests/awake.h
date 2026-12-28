#pragma once
// С погашенным экраном видеокарты между кадрами засыпают и просыпаются по полсекунды: стоит и движок, и вывод окон самой Windows.
// Замеры скорости это портит, поэтому на время замеров не даём заснуть ни одной.
// Только на время замеров и только из одной программы сразу: 28.12.2026 шесть тестов дёргали видеокарту экрана вшестером,
// и у Дмитрия картинка на экране сбилась до перезапуска видеодрайвера (причина вероятная, повтором не доказана).
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <stop_token>
#include <thread>
#include <vector>

class Awake {
public:
    Awake() : m_thread([](std::stop_token stop) {
        using Microsoft::WRL::ComPtr;
        const HANDLE one = CreateMutexW(nullptr, FALSE, L"Local\\LasSubbik2.test.awake");
        const DWORD got = one ? WaitForSingleObject(one, 0) : WAIT_FAILED;
        const struct Free { HANDLE h; bool mine; ~Free() { if (mine) ReleaseMutex(h); if (h) CloseHandle(h); } } free{one, got == WAIT_OBJECT_0 || got == WAIT_ABANDONED};
        if (!free.mine) return;
        struct Card { ComPtr<ID3D11DeviceContext> context; ComPtr<ID3D11RenderTargetView> target; };
        std::vector<Card> cards;
        ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
        ComPtr<IDXGIAdapter1> a;
        for (UINT i = 0; factory->EnumAdapters1(i, a.ReleaseAndGetAddressOf()) == S_OK; ++i) {
            DXGI_ADAPTER_DESC1 d{};
            a->GetDesc1(&d);
            ComPtr<ID3D11Device> device;
            Card c;
            if ((d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || FAILED(D3D11CreateDevice(a.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &c.context))) continue;
            const CD3D11_TEXTURE2D_DESC t(DXGI_FORMAT_B8G8R8A8_UNORM, 16, 16, 1, 1, D3D11_BIND_RENDER_TARGET);
            ComPtr<ID3D11Texture2D> texture;
            if (SUCCEEDED(device->CreateTexture2D(&t, nullptr, &texture)) && SUCCEEDED(device->CreateRenderTargetView(texture.Get(), nullptr, &c.target))) cards.push_back(c);
        }
        for (; !cards.empty() && !stop.stop_requested(); Sleep(8))
            for (const Card &c : cards) {
                const float black[4]{};
                c.context->ClearRenderTargetView(c.target.Get(), black);
                c.context->Flush();
            }
    }) {}

private:
    std::jthread m_thread;
};
