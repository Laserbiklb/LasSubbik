#pragma once
// Движок: одно устройство Direct3D 11 и один поток, который отдаёт команды видеокарте.
// Окно только ставит задания и никогда не ждёт. Кадр рисуется, когда он изменился.
#include "layout.h"
#include "placing.h"
#include "sheet.h"
#include "timelineart.h"
#include <windows.h>
#include <d2d1_1.h>
#include <d3d11_4.h>
#include <dwrite_3.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace engine {

enum class Adapter { Auto, Nvidia, Intel, Warp };

// Кто рисует кадр проекта. Всё зовётся из потока видеокарты.
struct Painter {
    virtual ~Painter() = default;
    // frame — место всего кадра проекта в окне; при приближении выходит за края. at — когда рисунок появится на экране, мс (nowMs)
    virtual void paint(ID3D11Device *device, ID3D11DeviceContext *context, ID3D11RenderTargetView *target, const D3D11_RECT &frame, double at) = 0;
    virtual void again(ID3D11RenderTargetView *target, const D3D11_RECT &frame) = 0;   // то же ещё раз, в другом размере: карта кадра
    virtual void lost() = 0;       // видеокарта сбросилась: отпустить всё, что на ней
};

// Просмотр: кадр проекта, вписанный в окно
struct PreviewScene {
    int frameW = 1920, frameH = 1080;
    UINT back = 0x151515;
    std::shared_ptr<Painter> painter;
    core::Zoom zoom;
    double scale = 1;              // точек экрана в точке
    double corner = 0;             // скругление видимых углов кадра, в точках
    // Рамка выбранного видео с ручками, поверх кадра. Точки кадра проекта; линии — за что зацепилось
    struct Grips { core::FrameBox box; core::ProjectSettings frame; std::optional<double> lineX, lineY; bool handles = true; std::vector<core::FrameBox> more; bool corners = false; std::vector<std::vector<core::Spot>> lines; std::vector<core::Spot> pins; std::vector<char> knots; std::vector<core::FrameBox> squares; std::optional<std::array<double, 3>> ring;
        // Новая маска, пока её рисуют: оранжевый пунктир. closed — фигура целиком; dots — точки контура, next — куда ведёт мышь
        struct Draft { std::vector<core::Spot> line, dots; bool closed = false; std::optional<core::Spot> next; bool operator==(const Draft &) const = default; } draft;
        // Кисть карандаша маски: место и радиус в точках кадра, след начатого штриха
        struct Brush { core::Spot at; double radius = 0; bool cut = false, shown = true; std::vector<core::Spot> trail; };
        // Место поиска вшитых субтитров: левый верхний и правый нижний угол, точки кадра; dots — обведено мышью, за углы тянут
        struct Field { std::array<double, 4> at{}; bool dots = false; };
        std::optional<Field> field;
        struct Hint { core::Spot at; bool yes = true; };
        std::vector<Hint> hints;      // «это он» — зелёные, «это не он» — красные
        std::optional<Brush> brush;
        bool free = false; };      // free — стороны рамки идут за край окна вместе с надписью, внутри держатся только ручки      // handles — есть сама рамка; more — рамки без ручек; corners — тянут углы: ручки квадратные, поворота нет; lines, pins — сетка, точки кадра; squares — рамки рисунков с квадратами по углам; ring — круг ластика: место и радиус
    std::optional<Grips> grips;
    static constexpr double kGripInset = 8, kTurnFar = 22;     // сколько до края окна; от рамки до ручки поворота
};

using Scene = std::variant<PreviewScene, TimelineScene>;

struct FrameInfo {
    double time = 0;       // когда кадр отдан на экран, мс
    double presentMs = 0;  // сколько длился вызов Present
    // Последний кадр, который уже побывал на экране: его номер и номер обновления экрана. 0 — Windows не сообщает.
    UINT shown = 0, refresh = 0;
};

double nowMs();

class Engine {
public:
    explicit Engine(Adapter adapter = Adapter::Auto);
    ~Engine();
    Engine(const Engine &) = delete;

    // Шрифт надписей таймлайна: содержимое файлов .ttf, обычный и полужирный
    void setFont(std::vector<std::vector<std::byte>> ttf);

    // Эти вызовы не ждут: задание уходит в поток видеокарты.
    void attach(HWND hwnd, UINT w, UINT h);
    void setScene(HWND hwnd, Scene scene);
    void resize(HWND hwnd, UINT w, UINT h);
    void detach(HWND hwnd);
    // Ждёт, пока поток отпустит окно. Нужен только при закрытии.
    void detachAndWait(HWND hwnd);
    // Рисовать без остановки — для воспроизведения и замеров
    void setRunning(HWND hwnd, bool on);
    void refresh(HWND hwnd);        // нарисовать ещё раз ту же сцену
    // Сколько кадров держать готовыми, пока идёт воспроизведение. Видеокарту может занять другая программа,
    // и наш кадр ждёт, пока она досчитает свой. Действует на окна, подключённые после вызова.
    void setAhead(int frames);

    // Точки следующего кадра этого окна, 0xAARRGGBB: для проверок и снимков. Зовётся из потока видеокарты
    void capture(HWND hwnd, std::function<void(int width, int height, std::vector<UINT> dots)> to);

    std::vector<FrameInfo> frames(HWND hwnd, double from, double to) const;
    SIZE bufferSize(HWND hwnd) const;
    std::wstring adapterName() const;
    std::string error() const;  // пусто — всё работает
    int restarts() const { return m_restarts; }
    void loseDeviceForTest();   // ведёт себя так, будто видеокарта сбросилась

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct View {
        Scene scene;
        Com<IDXGISwapChain2> chain;
        Com<ID3D11RenderTargetView> target;
        Com<ID2D1Bitmap1> bitmap;
        HANDLE ready = nullptr;
        UINT w = 0, h = 0, wantW = 0, wantH = 0;
        int ahead = 1;             // кадров в очереди к экрану, не больше
        int held = 0;              // мест в очереди взято и придержано: на паузе очередь — один кадр
        bool dirty = true, running = false;
        std::function<void(int, int, std::vector<UINT>)> capture;
        double at = 0;             // когда рисуемый кадр появится на экране, мс
    };
    void post(std::function<void()> job);
    void run();
    void createDevice();
    void dropDevice();
    void createFont();
    void applySize(HWND hwnd, View &v);
    void draw(View &v, const PreviewScene &s);
    void draw(View &v, const TimelineScene &s);
    void renderView(HWND hwnd, View &v);
    void closeView(View &v);
    double showTime(View &v);
    void release(HWND hwnd);

    const Adapter m_adapter;
    int m_ahead = 4;               // только для потока видеокарты
    Com<IDXGIFactory6> m_factory;
    Com<ID3D11Device> m_device;
    Com<ID3D11DeviceContext1> m_context;
    void draft(const PreviewScene::Grips &g, const std::function<D2D1_POINT_2F(const core::Spot &)> &there, float k);
    void brush(const PreviewScene::Grips &g, const std::function<D2D1_POINT_2F(const core::Spot &)> &there, float scale, float k);
    Com<ID2D1StrokeStyle1> m_dash, m_dots, m_wide;
    Com<ID2D1Factory1> m_d2dFactory;
    Com<ID2D1Device> m_d2dDevice;
    Com<ID2D1DeviceContext> m_d2d;
    Com<ID2D1SolidColorBrush> m_brush;
    Com<IDWriteFactory5> m_write;
    Com<IDWriteInMemoryFontFileLoader> m_fontLoader;
    Com<IDWriteFontCollection1> m_fonts;
    std::unique_ptr<TimelineArt> m_art;
    std::vector<std::vector<std::byte>> m_ttf;
    std::map<HWND, View> m_views;  // только для потока видеокарты

    mutable std::mutex m_lock;  // очередь, замеры, имя и ошибка
    std::vector<std::function<void()>> m_jobs;
    std::map<HWND, std::vector<FrameInfo>> m_log;
    std::map<HWND, SIZE> m_sizes;
    std::wstring m_name;
    std::string m_error;
    HANDLE m_wake = nullptr;
    std::atomic<bool> m_stop{false}, m_lose{false};
    std::atomic<int> m_restarts{0};
    std::thread m_thread;
};

}  // namespace engine
