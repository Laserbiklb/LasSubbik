#pragma once
// Сборка кадра на видеокарте: кадр файла → рабочий цвет → размер, поворот и место в кадре проекта.
// Холст — 16-битные числа с плавающей запятой, цвет умножен на прозрачность.
#include "effects.h"
#include <d3d11_1.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace engine {

enum class YuvMatrix { Rgb, Bt601, Bt709, Bt2020 };
enum class Light { Sdr, Pq, Hlg };

// Кадр файла в памяти видеокарты, как его отдал декодер
struct Source {
    using View = Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>;
    std::array<View, 4> plane;             // Y, UV либо Y, U, V, прозрачность; у RGB — R, G, B
    bool semi = false;                     // цвет в одной плоскости парами
    bool alpha = false, premultiplied = false;
    int width = 0, height = 0;             // видимых точек
    int subX = 1, subY = 1;                // во сколько раз цвет мельче
    double siteX = 0, siteY = .5;          // место первой точки цвета в точках яркости
    double unit = 1, alphaUnit = 1;        // отсчёт текстуры → доля от наибольшего кода
    int bits = 8;
    YuvMatrix matrix = YuvMatrix::Bt709;
    Light light = Light::Sdr;
    bool wide = false, full = false;
    double nits = 1000;                    // самое яркое место HDR-ролика
    int turn = 0;                          // по часовой: 0, 90, 180, 270
    bool mirror = false;
    int showWidth = 0, showHeight = 0;     // как видно, с поворотом и неквадратными точками
    std::shared_ptr<const void> hold;      // держит память кадра
    // Чересстрочное: соседние кадры; нет соседа — сам кадр
    bool interlaced = false, topFirst = true;
    std::shared_ptr<const Source> before, after;
};

// Место клипа, вкладка «Профи»
struct Place {
    double size = 1;                       // 1 — «Целиком»
    double turn = 0;                       // градусы, по часовой
    double x = 0, y = 0;                   // сдвиг от середины, меньшая сторона кадра — 1080
    double opacity = 1;
    double left = 0, right = 0, top = 0, bottom = 0;   // обрезка, доли сторон
};
// Размер, при котором нет пустых краёв («Заполнить»)
double fillSize(int showW, int showH, int frameW, int frameH);

class Composer {
public:
    using Texture = Microsoft::WRL::ComPtr<ID3D11Texture2D>;
    static constexpr UINT kArgs = 1152;
    // Все вызовы — из потока, который владеет контекстом
    Composer(ID3D11Device *device, ID3D11DeviceContext *context);

    struct Image {                         // картинка в рабочем цвете
        Texture texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> write;   // только у холстов для размытия
        int width = 0, height = 0;
        int showWidth = 0, showHeight = 0;
        int padX = 0, padY = 0;            // поля холста за краем кадра: место считается от самого кадра
        bool solid = false;                // прозрачного нет нигде: под ней ничего не видно
        explicit operator bool() const { return bool(texture); }
    };
    // Перевод цвета, поворот по метке, чересстрочное — в обычное
    // less — черновое качество: картинка мельче в 1, 2 или 4 раза; на холст ложится того же размера
    Image convert(const Source &s, int less = 1);
    Image canvas(int w, int h, bool transparent = false);
    void add(const Image &canvas, const Image &picture, const Place &place = {});
    // Эффекты сверху вниз; картинка остаётся своего размера. Без эффектов — она же
    Image effects(const Image &picture, std::span<const Effect> list);
    // Почти гауссово; радиус — в единицах, где меньшая сторона картинки 1080
    Image blur(const Image &picture, double radius);
    // Переход: оба клипа ставятся на свои места, part — доля от 0 до 1
    void join(const Image &canvas, const Image &from, const Place &a, const Image &to, const Place &b, Join kind, double part, int side = 0);
    // Холст на экран или в 8 бит: вписан в прямоугольник
    void show(const Image &canvas, ID3D11RenderTargetView *target, const D3D11_RECT &r);
    // Готовый кадр для кэша: 10 бит на цвет, 32 бита на точку. Ждёт видеокарту — звать не из потока просмотра
    bool save(const Image &canvas, const std::function<bool(const void *data, std::size_t pitch)> &to);
    Image load(const void *data, std::size_t pitch, int w, int h);           // и обратно
    // Для кодировщика: яркость, цвет парами и прозрачность, по 8 бит. pack не ждёт, unpack ждёт этот кадр
    // ten — 10 бит, отсчёты по два байта; grain — шум против полос на градиентах
    struct Packed { std::array<Texture, 3> plane; int width = 0, height = 0; bool ten = false; };
    // chroma — во сколько раз цвет мельче; straight — цвет без умножения на прозрачность
    enum class Chroma { Half, Wide, Full };                // 4:2:0, 4:2:2, 4:4:4
    bool pack(const Image &canvas, bool alpha, Packed &to, bool ten = false, bool grain = false, Chroma chroma = Chroma::Half, bool straight = false);
    // То же, но сразу в кадр кодировщика (NV12 или P010): из видеокарты не выходит. Кадр шире холста — край повторяется
    bool film(const Image &canvas, ID3D11Texture2D *to, UINT slice, bool ten);
    bool unpack(const Packed &p, const std::function<void(const std::uint8_t *y, std::size_t yPitch, const std::uint8_t *uv, std::size_t uvPitch, const std::uint8_t *a, std::size_t aPitch)> &to);
    // Только для проверок: ждёт видеокарту. Четыре числа на точку
    std::vector<float> read(const Image &image);
    // Сколько работает видеокарта между begin и end, мс. Ответ приходит позже и никого не держит; −1 — ещё не знаем
    void begin();
    void end();
    double spent();
    void finish();                         // дождаться видеокарты — для замеров
    HRESULT error() const { return m_error; }
    bool shortage() { const bool r = m_error == E_OUTOFMEMORY; if (r) m_error = S_OK; return r; }   // не хватило видеопамяти с прошлого раза
    void trim() { std::erase_if(m_free, [](auto &e) { e.second->AddRef(); return e.second->Release() == 1; }); m_in = {}; }   // свободные холсты — отдать

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    Image make(int w, int h, DXGI_FORMAT format = DXGI_FORMAT_R16G16B16A16_FLOAT, bool write = false);
    void prepareEffects();
    bool put(const void *args, UINT size);
    void pass(ID3D11PixelShader *ps, ID3D11RenderTargetView *target, const D3D11_RECT &view, const D3D11_RECT &clip,
              const void *args, UINT size, ID3D11ShaderResourceView *const *in, UINT count, bool blend);
    Image shrink(const Image &p, const double crop[4], double sx, double sy);
    void straight(ID3D11RenderTargetView *target, const D3D11_RECT &clip, const Image &p, const double crop[4],
                  double x0, double y0, double sx, double sy, double opacity, bool blend, bool dither, bool edge = true);
    bool ok(HRESULT hr) { if (FAILED(hr) && SUCCEEDED(m_error)) m_error = hr; return SUCCEEDED(hr); }

    Com<ID3D11Device> m_device;
    Com<ID3D11DeviceContext> m_context;
    Com<ID3D11VertexShader> m_full;
    Com<ID3D11PixelShader> m_convert, m_drafted, m_weave, m_resize, m_copied, m_turned, m_luma, m_paired, m_veil, m_effects, m_joined;
    Com<ID3D11ComputeShader> m_blur;
    Com<ID3D11Buffer> m_args;
    Texture m_out;                         // для save
    std::array<Texture, 4> m_in;                           // через них кадр кэша едет в видеокарту
    std::size_t m_turn = 0;
    std::optional<bool> m_shared;                          // у видеокарты общая память с компьютером
    Com<ID3D11BlendState> m_over;
    Com<ID3D11RasterizerState> m_raster;
    Com<ID3D11SamplerState> m_exact;
    std::multimap<std::array<int, 4>, Texture> m_free;   // запас холстов: берём те, что больше никто не держит
    struct Clock { Com<ID3D11Query> whole, from, to; bool busy = false; };
    std::array<Clock, 6> m_clocks;
    int m_clock = -1;                      // какие часы идут
    std::size_t m_nextClock = 0, m_oldClock = 0;
    double m_spent = -1;
    HRESULT m_error = S_OK;
};

}  // namespace engine
