#pragma once
// Рисование таймлайна: линейка, клипы, подписи, курсор. Живёт в потоке видеокарты, пока живо устройство.
#include "tracks.h"
#include <d2d1_1.h>
#include <d3d11_1.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace engine {

// Таймлайн: линейка и дорожки. Размеры в точках, scale — точек экрана в точке. Время — секунды.
struct TimelineScene {
    double scale = 1;
    core::TimeView view;
    core::TimeView from;           // откуда вид плавно едет; since — с какого мига (nowMs), lasts — сколько мс, 0 — уже приехал
    double since = 0, lasts = 0;
    double cursor = 0;             // красный курсор
    bool bright = false;           // мышь у линии: её можно взять
    double ruler = 24;             // высота линейки
    struct Stripe { double from = 0, to = 0; bool ready = false; bool operator==(const Stripe &) const = default; };
    std::vector<Stripe> stripes;   // кэш собранных кадров: серая полоска — ждёт счёта, голубая — готово
    std::shared_ptr<const core::Rows> rows;
    std::vector<core::Lane> lanes;
    int scroll = 0;                // на сколько дорожки прокручены вниз
    core::Id hover;                // клип под мышью
    std::shared_ptr<const std::set<core::Id>> lost;    // файлы, которых нет
    std::string lostText;          // «: нет файла»
    // Воспроизведение: секунда, которую слышно сейчас, и скорость. Пусто — стоит
    std::function<double()> clock;
    double rate = 1;
    bool line = true;              // бегущая линия отдельно от красного курсора
    bool follow = true;            // таймлайн едет за линией
    bool open = false;             // идёт запись: линия уходит и за конец ролика

    double end() const { return rows ? double(rows->end) / double(core::kFlicks) : 0; }
    double place(double at) const;                     // секунда линии в этот миг, nowMs
    core::TimeView seen(double at, double width) const;   // что видно в этот миг; одно и то же для рисования и для мыши
    bool moving(double at) const { return clock || (lasts > 0 && at < since + lasts); }
};

class TimelineArt {
public:
    struct Tools {
        ID3D11Device *device;
        ID3D11DeviceContext *context;
        ID2D1Factory1 *shapes;
        ID2D1DeviceContext *d2d;
        ID2D1SolidColorBrush *brush;
        IDWriteFactory5 *write;
        IDWriteFontCollection *fonts;                  // нет — подписей нет
    };
    explicit TimelineArt(const Tools &t);
    // at — когда рисунок появится на экране, мс
    void draw(const Tools &t, ID3D11RenderTargetView *target, ID2D1Bitmap1 *bitmap, int width, int height, const TimelineScene &s, double at);
    void forgetText() { m_text.clear(); m_formats.clear(); }
    int drawn() const { return m_drawn; }              // прямоугольников в прошлый раз

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Quad { float rect[4], a[4], b[4], edge[4], radius, stripe, left, pad; };
    struct Text { Com<IDWriteTextLayout> layout; float width = 0, height = 0; };
    const Text &text(const Tools &t, const std::string &s, double px, bool bold);
    void flush(const Tools &t, ID3D11RenderTargetView *target, int width, int height, int top);
    std::vector<Quad> m_quads;
    std::map<std::pair<int, std::string>, Text> m_text;
    std::map<int, Com<IDWriteTextFormat>> m_formats;
    Com<ID3D11VertexShader> m_vs;
    Com<ID3D11PixelShader> m_ps;
    Com<ID3D11Buffer> m_buffer, m_view;
    Com<ID3D11ShaderResourceView> m_list;
    Com<ID3D11BlendState> m_blend;
    Com<ID3D11RasterizerState> m_raster;
    Com<ID2D1PathGeometry> m_lock;
    Com<ID2D1StrokeStyle> m_round;
    std::size_t m_room = 0;
    int m_drawn = 0;
};

}  // namespace engine
