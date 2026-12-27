#pragma once
// Надпись на кадре: плашка, маркер, сияние, тень, обводка, буквы, эмодзи. Один код для просмотра и ролика.
#include "compose.h"
#include "cueanim.h"
#include "lay.h"
#include "lead.h"
#include <d2d1_1.h>
#include <dwrite_3.h>
#include <functional>
#include <list>
#include <optional>

namespace engine {

class Captions {
public:
    // Все вызовы — из потока, который владеет контекстом
    Captions(ID3D11Device *device, ID3D11DeviceContext *context, std::shared_ptr<letters::Fonts> fonts);
    // frameW × frameH — кадр проекта; холст бывает мельче (черновое качество). Ложь — не вышло
    bool draw(const Composer::Image &canvas, const core::RichText &t, const core::CueStyle &s, int frameW, int frameH, const core::Motion &m = {}, bool moves = false, const core::Ride *ride = nullptr) {
        return draw(canvas.target.Get(), {0, 0, canvas.width, canvas.height}, canvas.width, canvas.height, t, s, frameW, frameH, m, moves, ride);
    }
    // ride — куда привела маска, за которой надпись едет, точки кадра проекта
    // m — анимация в этот миг; moves — вид меняется каждый кадр: запас готовых надписей им не занимается
    // Сразу на экран, в его точках: ровно при любом масштабе. frame — где в окне весь кадр, бывает больше окна
    bool draw(ID3D11RenderTargetView *target, const D3D11_RECT &frame, int targetW, int targetH, const core::RichText &t, const core::CueStyle &s, int frameW, int frameH, const core::Motion &m = {}, bool moves = false, const core::Ride *ride = nullptr);
    // Картинка с оформлением. Контур — в долях картинки; key — чем этот контур отличается от других
    struct Figure { std::string key; std::shared_ptr<const letters::Contours> shape; letters::Bounds seen{0, 0, 1, 1}; bool glass = false; };
    // Обводка, тень, сияние, плашка и сама картинка: вместе прозрачные, вместе размытые, под одной шторкой.
    // place — уже с движением; его видимость действует на всё
    bool dress(Composer &composer, const Composer::Image &canvas, const Composer::Image &picture, const Place &place, const Figure &f, const core::CueStyle &s, const core::Motion &m,
               const std::string &stamp = {}, bool moves = false);         // stamp — что за картинка: по ней узнаётся готовое; moves — вид меняется каждый кадр
    // Готовый холст — на другой такой же, с наложением: 0 — обычное
    bool lay(const Composer::Image &canvas, const Composer::Image &layer, double opacity, int blend);
    // Холст с полями — на холст кадра, в перспективе; plane — в точках холста кадра
    bool tilt(const Composer::Image &canvas, const Composer::Image &layer, const core::Plane &plane);
    // Проигрывают или тянут мышью: у надписей на листе, что меняются каждый кадр, промежуточная картинка мельче
    void hurry(bool on) { m_hurry = on; }
    letters::Fonts &fonts() { return *m_fonts; }
    HRESULT error() const { return m_error; }
    int made() const { return m_made; }            // сколько надписей нарисовано заново; остальные взяты готовыми

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Segment { float a[2], b[2], box[4]; };
    struct Node { float uv[2], q[2], pos[4]; };    // узел листа
    struct Look;
    struct Plate { Com<ID3D11Texture2D> texture; Com<ID3D11ShaderResourceView> view; Com<ID3D11RenderTargetView> target; int w = 0, h = 0; DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN; };
    struct Ready { std::string key; Plate layer; int x = 0, y = 0; bool moves = false; };
    // Готовый слой — на холст: at — какая его часть; blend < 0 — вместо того, что там было
    bool press(ID3D11RenderTargetView *target, ID3D11ShaderResourceView *layer, int x, int y, const D3D11_RECT &at, double power, int blend);
    struct Turn;                                   // место в надписи → точка холста
    struct Moved;                                  // буквы анимации: что видно и куда сдвинуто
    bool plate(Plate &p, int w, int h, DXGI_FORMAT f, bool mips = false);
    using Bow = std::function<letters::Point(double, double)>;     // точка кадра → она же на изгибе
    void segments(const letters::Contours &c, double k, double fine, std::vector<Segment> &to, const Bow &bow = {}) const;
    bool load(const std::vector<Segment> &s);
    void begin(const Plate &to, ID3D11VertexShader *vs, ID3D11PixelShader *ps, ID3D11BlendState *blend, const Look &l, const D3D11_VIEWPORT *view = nullptr);
    void contour(const Plate &to, bool distance, const Look &l, UINT first, UINT count, double less = 1);
    void fill(const Plate &to, ID3D11PixelShader *ps, ID3D11BlendState *how, const Look &l, std::array<ID3D11ShaderResourceView *, 8> in);
    bool soft(UINT count, const letters::Bounds &ink, double k, double reach, double width, double shrink, double margin, int radius, double gain, double top, Look &l);
    bool melt(Plate &to, UINT count, const letters::Bounds &ink, double k, double sigma, double rise, Look &l, int slot);
    bool sheet(Ready &r, const std::vector<Node> &nodes, int across, int down, const Look &l, const D3D11_RECT &clip, int beyond);
    bool emojis(const letters::Laid &l, const Moved &moved, const Look &look, const Plate &to, UINT rgb, float alpha, double k);
    bool leaf(const Plate &to, const Plate &from, const std::vector<Node> &nodes, int across, int down, const Look &l, ID3D11SamplerState *how);       // узлы — уже в местах картинки
    bool haze(const Plate &layer, double sigma);
    bool make(Ready &r, const std::string &text, const letters::Laid &l, const core::CueStyle &s, const core::Motion &m, const D3D11_RECT &frame, const D3D11_RECT &seen, double k, const core::Ride *ride = nullptr);
    // Прямоугольник со скруглением, линиями: на изгибе гнётся и он
    static letters::Contours pill(const letters::Bounds &b, double rx, double ry);
    bool ok(HRESULT hr) { if (FAILED(hr) && SUCCEEDED(m_error)) m_error = hr; return SUCCEEDED(hr); }

    Com<ID3D11Device> m_device;
    Com<ID3D11DeviceContext> m_context;
    std::shared_ptr<letters::Fonts> m_fonts;
    Com<ID3D11VertexShader> m_coverV, m_nearV, m_allV, m_laidV;
    Com<ID3D11PixelShader> m_covered, m_nearest, m_paint, m_silhouette, m_blurred, m_stamp, m_smaller, m_hazed, m_larger, m_melted, m_risen, m_worn, m_sheet, m_blended;
    Com<ID3D11BlendState> m_sum, m_least, m_over, m_keep;
    Com<ID3D11RasterizerState> m_raster;
    Com<ID3D11SamplerState> m_fine, m_crisp;       // для перспективы и для сетки: старая программа рисовала их разной резкостью
    Com<ID3D11Buffer> m_args, m_pieces, m_nodes;
    Com<ID3D11ShaderResourceView> m_piecesView, m_nodesView;
    UINT m_room = 0, m_nodeRoom = 0;               // сколько отрезков и узлов помещается
    Plate m_cover, m_group, m_near, m_far, m_softs[2], m_smallCover, m_smallNear, m_colored, m_hazes[2], m_melts[2], m_glowed, m_shaded, m_height, m_flat, m_back, m_leaf;
    std::optional<D3D11_RECT> m_part;              // рисовать только здесь: у каждого цвета букв своё место
    Com<ID2D1DeviceContext> m_d2d;
    Com<IDWriteFactory> m_write;
    std::list<Ready> m_ready;                      // готовые, свежие впереди
    bool m_hurry = false;
    const Composer::Image *m_skin = nullptr;       // рисуются эффекты на самой картинке, вот она
    const Figure *m_figure = nullptr;              // рисуется картинка: вместо букв — её контур
    int m_made = 0;
    HRESULT m_error = S_OK;
};

}  // namespace engine
