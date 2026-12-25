#pragma once
// Надпись на кадре: плашка, маркер, сияние, тень, обводка, буквы, эмодзи. Один код для просмотра и ролика.
#include "compose.h"
#include "cueanim.h"
#include "lay.h"
#include <d2d1_1.h>
#include <dwrite_3.h>
#include <list>
#include <optional>

namespace engine {

class Captions {
public:
    // Все вызовы — из потока, который владеет контекстом
    Captions(ID3D11Device *device, ID3D11DeviceContext *context, std::shared_ptr<letters::Fonts> fonts);
    // frameW × frameH — кадр проекта; холст бывает мельче (черновое качество). Ложь — не вышло
    bool draw(const Composer::Image &canvas, const core::RichText &t, const core::CueStyle &s, int frameW, int frameH, const core::Motion &m = {}, bool moves = false) {
        return draw(canvas.target.Get(), {0, 0, canvas.width, canvas.height}, canvas.width, canvas.height, t, s, frameW, frameH, m, moves);
    }
    // m — анимация в этот миг; moves — вид меняется каждый кадр: запас готовых надписей им не занимается
    // Сразу на экран, в его точках: ровно при любом масштабе. frame — где в окне весь кадр, бывает больше окна
    bool draw(ID3D11RenderTargetView *target, const D3D11_RECT &frame, int targetW, int targetH, const core::RichText &t, const core::CueStyle &s, int frameW, int frameH, const core::Motion &m = {}, bool moves = false);
    letters::Fonts &fonts() { return *m_fonts; }
    HRESULT error() const { return m_error; }
    int made() const { return m_made; }            // сколько надписей нарисовано заново; остальные взяты готовыми

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Segment { float a[2], b[2], box[4]; };
    struct Look;
    struct Plate { Com<ID3D11Texture2D> texture; Com<ID3D11ShaderResourceView> view; Com<ID3D11RenderTargetView> target; int w = 0, h = 0; DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN; };
    struct Ready { std::string key; Plate layer; int x = 0, y = 0; bool moves = false; };
    struct Turn;                                   // место в надписи → точка холста
    struct Moved;                                  // буквы анимации: что видно и куда сдвинуто
    bool plate(Plate &p, int w, int h, DXGI_FORMAT f);
    void segments(const letters::Contours &c, double k, double fine, std::vector<Segment> &to) const;
    bool load(const std::vector<Segment> &s);
    void begin(const Plate &to, ID3D11VertexShader *vs, ID3D11PixelShader *ps, ID3D11BlendState *blend, const Look &l, const D3D11_VIEWPORT *view = nullptr);
    void contour(const Plate &to, bool distance, const Look &l, UINT first, UINT count, double less = 1);
    void fill(const Plate &to, ID3D11PixelShader *ps, ID3D11BlendState *how, const Look &l, std::array<ID3D11ShaderResourceView *, 4> in);
    bool soft(const std::vector<Segment> &all, const letters::Bounds &ink, double k, double reach, double width, double shrink, double margin, int radius, double gain, double top, Look &l);
    bool emojis(const letters::Laid &l, const Moved &moved, const Look &look, const Plate &to, UINT rgb, float alpha, double k);
    bool haze(const Plate &layer, double sigma);
    bool make(Ready &r, const std::string &text, const letters::Laid &l, const core::CueStyle &s, const core::Motion &m, const D3D11_RECT &frame, const D3D11_RECT &seen, double k);
    bool ok(HRESULT hr) { if (FAILED(hr) && SUCCEEDED(m_error)) m_error = hr; return SUCCEEDED(hr); }

    Com<ID3D11Device> m_device;
    Com<ID3D11DeviceContext> m_context;
    std::shared_ptr<letters::Fonts> m_fonts;
    Com<ID3D11VertexShader> m_coverV, m_nearV, m_allV;
    Com<ID3D11PixelShader> m_covered, m_nearest, m_paint, m_silhouette, m_blurred, m_stamp, m_smaller, m_hazed, m_larger;
    Com<ID3D11BlendState> m_sum, m_least, m_over, m_keep;
    Com<ID3D11RasterizerState> m_raster;
    Com<ID3D11Buffer> m_args, m_pieces;
    Com<ID3D11ShaderResourceView> m_piecesView;
    UINT m_room = 0;                               // сколько отрезков помещается
    Plate m_cover, m_group, m_near, m_far, m_softs[2], m_smallCover, m_smallNear, m_colored, m_hazes[2];
    std::optional<D3D11_RECT> m_part;              // рисовать только здесь: у каждого цвета букв своё место
    Com<ID2D1DeviceContext> m_d2d;
    Com<IDWriteFactory> m_write;
    std::list<Ready> m_ready;                      // готовые, свежие впереди
    int m_made = 0;
    HRESULT m_error = S_OK;
};

}  // namespace engine
