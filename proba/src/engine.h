#pragma once
// Движок образца: одно устройство Direct3D 11 и один поток, который отдаёт команды видеокарте.
#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

enum class Adapter { Auto, Nvidia, Intel, Warp };
enum class Scene : UINT { Preview = 0, Timeline = 1 };

struct FrameInfo {
    double time = 0;       // когда кадр отдан на экран, мс
    double presentMs = 0;  // сколько длился вызов Present
};

struct Bench {
    double offscreenMs = 0;  // кадр без показа
    double presentMs = 0;    // кадр с показом, без ожидания экрана
    double latencyMs = 0;    // от Present до появления на экране
    int latencyCount = 0;
    UINT width = 0, height = 0;
};

double nowMs();

class Engine {
public:
    // queue — сколько кадров готовится заранее, interval — раз в сколько обновлений экрана рисовать
    explicit Engine(Adapter adapter, UINT queue = 1, UINT interval = 1);
    ~Engine();

    // Эти вызовы не ждут: задание уходит в поток видеокарты.
    void attach(HWND hwnd, Scene scene, UINT w, UINT h);
    void resize(HWND hwnd, UINT w, UINT h);
    void detach(HWND hwnd);
    // Ждёт, пока поток отпустит окно. Нужен только при закрытии.
    void detachAndWait(HWND hwnd);
    void bench(HWND hwnd, std::function<void(Bench)> done);

    std::vector<FrameInfo> frames(HWND hwnd, double from, double to) const;
    SIZE bufferSize(HWND hwnd) const;
    std::wstring adapterName() const { return m_name; }
    std::string error() const;
    UINT queue() const { return m_queue; }
    UINT interval() const { return m_interval; }

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct View {
        Scene scene{};
        Com<IDXGISwapChain2> chain;
        Com<ID3D11RenderTargetView> target;
        HANDLE ready = nullptr;
        UINT w = 0, h = 0, wantW = 0, wantH = 0;
    };
    void post(std::function<void()> job);
    void run();
    void createDevice(Adapter adapter);
    void createShaders();
    void applySize(HWND hwnd, View &v);
    void drawScene(ID3D11RenderTargetView *target, Scene scene, UINT w, UINT h);
    void renderView(HWND hwnd, View &v);
    void release(HWND hwnd);
    Bench runBench(HWND hwnd);

    Com<IDXGIFactory6> m_factory;
    Com<ID3D11Device> m_device;
    Com<ID3D11DeviceContext> m_context;
    Com<ID3D11VertexShader> m_vs;
    Com<ID3D11PixelShader> m_ps;
    Com<ID3D11Buffer> m_constants;
    std::wstring m_name;
    std::map<HWND, View> m_views;  // только для потока видеокарты
    UINT m_frame = 0;
    const UINT m_queue, m_interval;

    mutable std::mutex m_lock;  // очередь и замеры
    std::vector<std::function<void()>> m_jobs;
    std::map<HWND, std::vector<FrameInfo>> m_log;
    std::map<HWND, SIZE> m_sizes;
    std::string m_error;
    HANDLE m_wake = nullptr;
    std::atomic<bool> m_stop{false};
    std::thread m_thread;
};
