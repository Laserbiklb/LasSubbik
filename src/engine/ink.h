#pragma once
// Рисунки карандашом на кадре. Один код для просмотра и ролика.
#include "compose.h"
#include "project.h"
#include <list>

namespace engine {

class Inks {
public:
    // Все вызовы — из потока, который владеет контекстом
    Inks(ID3D11Device *device, ID3D11DeviceContext *context);
    bool draw(const Composer::Image &canvas, const std::shared_ptr<const core::Strokes> &s);      // холст — весь кадр проекта, бывает мельче
    HRESULT error() const { return m_error; }
    int made() const { return m_made; }            // сколько рисунков нарисовано заново; остальные взяты готовыми

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Ink { float a[2], b[2], c[2], ra, rb, kind, unused[3]; };
    struct Args { float origin[2], size[2], color[4]; UINT first; float unused[3]; };
    struct Sheet { Com<ID3D11Texture2D> texture; Com<ID3D11ShaderResourceView> view; Com<ID3D11RenderTargetView> target; int w = 0, h = 0; };
    struct Ready { std::shared_ptr<const core::Strokes> strokes; int w = 0, h = 0; Sheet sheet; int x = 0, y = 0; };
    bool sheet(Sheet &s, int w, int h, DXGI_FORMAT f);
    bool load(const std::vector<Ink> &all);
    bool make(Ready &r);
    void pass(ID3D11RenderTargetView *to, ID3D11VertexShader *vs, ID3D11PixelShader *ps, ID3D11BlendState *how, const D3D11_VIEWPORT &view, const D3D11_RECT &clip, const Args &a, ID3D11ShaderResourceView *in, UINT count);
    bool ok(HRESULT hr) { if (FAILED(hr) && SUCCEEDED(m_error)) m_error = hr; return SUCCEEDED(hr); }

    Com<ID3D11Device> m_device;
    Com<ID3D11DeviceContext1> m_context;
    Com<ID3D11VertexShader> m_line, m_whole;
    Com<ID3D11PixelShader> m_lined, m_tinted, m_stamp;
    Com<ID3D11BlendState> m_most, m_over;
    Com<ID3D11RasterizerState> m_raster;
    Com<ID3D11Buffer> m_args, m_inks;
    Com<ID3D11ShaderResourceView> m_inksView;
    UINT m_room = 0;
    Sheet m_cover;
    std::list<Ready> m_ready;                      // свежие впереди
    int m_made = 0;
    HRESULT m_error = S_OK;
};

}  // namespace engine
