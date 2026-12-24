#include "pick.h"
#include "baker.h"
#include "edits.h"
#include "stage.h"
#include <cmath>
#include <thread>

namespace player {

std::optional<core::Rgb> colorAt(Indexes &indexes, const LUID &card, const core::Project &p, const core::Id &clip, int effect, std::int64_t time, double x, double y) {
    const auto was = p.get<core::Clip>(clip);
    if (!was) return {};
    // Только этот клип, до этого эффекта и без обрезки: она режет уже после эффектов
    core::Clip c = *was;
    const auto at = std::find_if(c.effects.begin(), c.effects.end(), [&](const core::Effect &e) { return e.id == effect; });
    c.effects.erase(at, c.effects.end());
    for (const char *n : {"left", "right", "top", "bottom", "opacity"}) c.keys.set(n, {});
    c.left = c.right = c.top = c.bottom = 0;
    c.opacity = 1;
    c.joinTo = {};
    c.joinLength = 0;
    const core::Project q = core::alone(p, c);
    const int w = p.settings()->width, h = p.settings()->height, cx = int(std::floor(x)), cy = int(std::floor(y));
    if (cx < 0 || cy < 0 || cx >= w || cy >= h) return {};
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    if (!quietDevice(card, device, context)) return {};
    const CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_B8G8R8A8_UNORM, 16, 16, 1, 1, D3D11_BIND_RENDER_TARGET);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> t;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &t)) || FAILED(device->CreateRenderTargetView(t.Get(), nullptr, &target))) return {};
    Stage stage(indexes);
    stage.setProject(q);
    stage.show(time);
    for (int i = 0; i < 1000; ++i) {                       // до 5 секунд
        stage.paint(device.Get(), context.Get(), target.Get(), {0, 0, 16, 16}, engine::nowMs());
        context->Flush();
        if (stage.stats().exact) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!stage.stats().exact || !stage.composer()) return {};
    const engine::Composer::Image last = stage.last();
    const std::vector<float> all = stage.composer()->read(last);
    if (all.size() < std::size_t(last.width) * last.height * 4) return {};
    core::Rgb sum{};
    int n = 0;
    for (int j = -2; j <= 2; ++j) for (int i = -2; i <= 2; ++i) {
        const int a = cx * last.width / w + i, b = cy * last.height / h + j;
        if (a < 0 || b < 0 || a >= last.width || b >= last.height) continue;
        const float *o = &all[(std::size_t(b) * last.width + a) * 4];
        for (int k = 0; k < 3; ++k) sum[std::size_t(k)] += std::clamp(double(o[k]), 0., 1.) * 255;
        ++n;
    }
    for (double &k : sum) k = std::round(k / n);
    return sum;
}

}  // namespace player
