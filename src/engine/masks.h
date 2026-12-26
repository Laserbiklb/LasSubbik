#pragma once
// Маски «Чистки кадра» на холсте: размытие, цвет, «прячет то, что ниже». Один код для просмотра и ролика.
#include "bank.h"
#include "compose.h"
#include "mask.h"
#include <list>

namespace engine {

class Masks {
public:
    // Все вызовы — из потока, который владеет контекстом
    Masks(ID3D11Device *device, ID3D11DeviceContext *context);
    struct Cut { core::MaskLook look; core::MaskBox box; bool operator==(const Cut &) const = default; };     // маска на этом кадре
    // Дорисованное место под маской «Стереть»: 10 бит на цвет. x, y — где кусок на кадре размером w × h
    struct Patch { core::PixelsPtr dots; int x = 0, y = 0, w = 0, h = 0; bool operator==(const Patch &) const = default; };
    // canvas — всё, что ниже маски; video — оно же без надписей, картинок, рисунков и цвета; пустое — кроме видео ничего и не было.
    // blind — на кадре нет видео: вместо размытия серое
    bool draw(Composer &composer, const Composer::Image &canvas, const Composer::Image &video, const core::MaskLook &look, const core::MaskBox &box, bool blind = false, const Patch &patch = {});
    HRESULT error() const { return m_error; }
    int made() const { return m_made; }            // сколько раз форма считалась заново

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Args { float origin[2], turn[2], softSize[2], step; int plain; int hardAt[2], regionAt[2]; float color[4]; };
    struct Ready { std::vector<double> key; core::MaskCover cover; Com<ID3D11ShaderResourceView> view; };
    const Ready *cover(const core::MaskLook &l, const core::MaskBox &b, int w, int h, bool soft);
    void pass(ID3D11RenderTargetView *to, ID3D11PixelShader *ps, int w, int h, const D3D11_RECT &clip, const Args &a, std::array<ID3D11ShaderResourceView *, 4> in);
    bool ok(HRESULT hr) { if (FAILED(hr) && SUCCEEDED(m_error)) m_error = hr; return SUCCEEDED(hr); }

    Com<ID3D11Device> m_device;
    Com<ID3D11DeviceContext> m_context;
    Com<ID3D11VertexShader> m_whole;
    Com<ID3D11PixelShader> m_tinted, m_hazed, m_bared, m_cleaned, m_patched;
    Com<ID3D11BlendState> m_mix;
    Com<ID3D11RasterizerState> m_raster;
    Com<ID3D11SamplerState> m_smooth;
    std::list<std::pair<core::PixelsPtr, Com<ID3D11ShaderResourceView>>> m_patches;    // куски, уже переданные видеокарте
    Com<ID3D11Buffer> m_args;
    std::list<Ready> m_ready;                      // свежие впереди
    int m_made = 0;
    HRESULT m_error = S_OK;
};

}  // namespace engine
