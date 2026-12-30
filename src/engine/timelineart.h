#pragma once
// Рисование таймлайна: линейка, клипы, подписи, курсор. Живёт в потоке видеокарты, пока живо устройство.
#include "pictures.h"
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
    double mouse = -1;             // временный ползунок под мышью, точки от левого края; меньше нуля — нет
    double ruler = 24;             // высота линейки
    struct Stripe { double from = 0, to = 0; bool ready = false; bool operator==(const Stripe &) const = default; };
    std::vector<Stripe> stripes;   // кэш собранных кадров: серая полоска — ждёт счёта, голубая — готово
    std::shared_ptr<const core::Rows> rows;
    std::vector<core::Lane> lanes;
    int scroll = 0;                // на сколько дорожки прокручены вниз
    core::Id hover;                // клип под мышью
    std::shared_ptr<const std::set<core::Id>> lost;    // файлы, которых нет
    std::shared_ptr<const std::set<core::Id>> picked;  // выделены
    std::shared_ptr<const std::set<core::Id>> ghosts;  // копируются: на месте оригинала — пунктир
    std::shared_ptr<const std::map<core::Id, std::string>> apart;     // видео разошлось со звуком: «+3 кадра»
    double caught = -1;            // за что зацепился магнит, секунда; меньше нуля — ни за что
    int insert = -1;               // где встанет новая дорожка: точки от верха первой; меньше нуля — нигде
    struct Mark { double at = 0; bool picked = false; };
    std::vector<Mark> marks;       // маркеры на линейке, секунды
    double rangeFrom = -1, rangeTo = -1;       // отрезок для рендера; меньше нуля — не задан
    double cut = -1;               // инструмент «Обрезка»: где пройдёт разрез, секунда
    // Новые клипы плавно появляются, вернувшиеся после отмены коротко светлее, удалённые плавно исчезают
    struct Fade { double since = 0; bool flash = false; };
    struct Gone { core::Bar bar; int row = 0; double since = 0; };
    std::shared_ptr<const std::map<core::Id, Fade>> fades;
    std::shared_ptr<const std::vector<Gone>> gone;
    static constexpr double kAppear = 160, kFlash = 700;       // мс
    struct Box { double x = 0, y = 0, w = 0, h = 0; } frame;     // рамка выделения, точки от угла таймлайна; пустая — нет
    struct Segment { core::Id clip; double from = 0, to = 0; } segment;    // отрезок звука для эффекта, секунды; clip пуст — нет
    // Идёт запись: красный клип растёт до бегущей линии. peaks — громкость по порядку, каждая — за step секунд
    struct Take { int row = -1; double from = 0, step = 1; std::shared_ptr<const std::vector<float>> peaks; } take;
    struct Tip { std::string text; double x = 0, y = 0; } tip;     // число у мыши, пока тянут громкость: «−6,0 дБ»
    // Ромбики ключей рисуются по самим клипам; key — выбранный, at — от начала клипа
    struct Key { core::Id clip; std::int64_t at = -1; } key;
    struct Live { core::Id clip; std::vector<std::int64_t> at; } live;     // идёт слежение: где ромбики уже будут, от начала клипа по порядку
    // Переходы: секунды; still — сколько стоит крайний кадр, эта часть заштрихована
    struct Join { core::Id left; int row = 0; double from = 0, to = 0, edge = 0, stillLeft = 0, stillRight = 0; bool picked = false, place = false; std::string name = {}; };     // place — переход места у звука
    std::vector<Join> joins;
    std::shared_ptr<const std::map<core::Id, std::string>> placed;        // подпись на куске: «Робот · За стеной»
    struct Echo { int row = 0; double from = 0, lasts = 0; core::Look look = core::Look::Voice; };             // затухающий след после куска, секунды
    std::vector<Echo> echoes;
    int plusRow = -1;              // «+» на стыке: на какой дорожке; меньше нуля — нет
    double plus = 0;
    bool plusHot = false;
    // Полоска кривой под дорожкой. y — доля снизу вверх
    struct Curve {
        struct Line { UINT color = 0; std::vector<std::pair<double, float>> points; };
        struct Dot { double at = 0; float y = 0; bool picked = false; };
        int row = -1, height = 0, pad = 0;
        std::vector<Line> lines;
        std::vector<Dot> dots;
    } curve;
    std::string lostText;          // «: нет файла»
    using Paints = std::map<core::Id, std::vector<Stripe>>;
    std::shared_ptr<const Paints> paints;                 // «Стереть», «Хорошо»: какие отрезки маски уже посчитаны, секунды
    std::shared_ptr<const std::set<core::Id>> led;     // едут за маской: перед именем — прицел
    core::WayNames ways;           // слова на масках
    std::shared_ptr<Strips> strips;    // миниатюры и волна; пусто — клипы без них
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
    struct Shown { int bars = 0, tiles = 0, waves = 0; };
    Shown shown() const { return m_shown; }            // сколько чего в прошлый раз
    int drawn() const { return m_drawn; }              // прямоугольников в прошлый раз

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Quad { float rect[4], a[4], b[4], edge[4], radius, stripe, left, pad; };
    struct Text { Com<IDWriteTextLayout> layout; float width = 0, height = 0; };
    const Text &text(const Tools &t, const std::string &s, double px, bool bold);
    struct Tile { float rect[4], bar[4], uv[4], radius, alpha, slice, level; };
    struct Sound { float place[4], whole[4], ink[4]; std::int32_t start; float part, step; std::int32_t first, offset, count; float radius; std::int32_t single; float gain = 1, spare[3]{}; };
    struct Cell { std::shared_ptr<const Strips::Picture> picture; std::uint64_t used = 0; };
    struct Peaks { std::shared_ptr<const core::Wave> wave; Com<ID3D11Buffer> buffer; Com<ID3D11ShaderResourceView> view; std::uint64_t used = 0; };
    struct WaveJob { std::shared_ptr<const core::Wave> wave; Sound args; };
    template <class T> struct List { Com<ID3D11Buffer> buffer; Com<ID3D11ShaderResourceView> view; std::size_t room = 0; };
    template <class T> void fillList(const Tools &t, List<T> &l, const std::vector<T> &v);
    void setUp(const Tools &t, ID3D11RenderTargetView *target, int width, int height, int top);
    void flush(const Tools &t, ID3D11RenderTargetView *target, int width, int height, int top);
    int cellOf(const Tools &t, const Strips::PicturePtr &p);   // место в общей картинке; −1 — все заняты
    ID3D11ShaderResourceView *peaksOf(const Tools &t, const std::shared_ptr<const core::Wave> &w);
    void pictures(const Tools &t, Strips &s, const core::Bar &b, const float bar[4], double x, double end, double dots, float alpha, float radius, int width);
    void waves(Strips &s, const core::Bar &b, const float bar[4], double x, double end, double dots, UINT ink, float alpha, float radius, int width);
    static constexpr int kCellsX = 10, kCellsY = 10, kSlices = 6, kLevels = 3;
    std::vector<Tile> m_tiles;
    std::vector<WaveJob> m_waves;
    std::vector<Cell> m_cells;
    std::map<const Strips::Picture *, int> m_where;
    std::map<const core::Wave *, Peaks> m_peaks;
    std::uint64_t m_tick = 0;
    Com<ID3D11Texture2D> m_atlas;
    Com<ID3D11ShaderResourceView> m_atlasView;
    Com<ID3D11SamplerState> m_smooth;
    Com<ID3D11VertexShader> m_tileVs, m_waveVs;
    Com<ID3D11PixelShader> m_tilePs, m_wavePs;
    Com<ID3D11Buffer> m_sound;
    List<Tile> m_tileList;
    List<Quad> m_quadList;
    Shown m_shown;
    std::vector<Quad> m_quads;
    std::map<std::pair<int, std::string>, Text> m_text;
    std::map<int, Com<IDWriteTextFormat>> m_formats;
    Com<ID3D11VertexShader> m_vs;
    Com<ID3D11PixelShader> m_ps;
    Com<ID3D11Buffer> m_view;
    Com<ID3D11BlendState> m_blend;
    Com<ID3D11RasterizerState> m_raster;
    Com<ID2D1PathGeometry> m_lock, m_chain, m_layers, m_flag, m_head;
    Com<ID2D1StrokeStyle> m_round, m_dash;
    std::map<UINT, Com<ID2D1LinearGradientBrush>> m_echo;      // по цвету
    int m_drawn = 0;
};

}  // namespace engine
