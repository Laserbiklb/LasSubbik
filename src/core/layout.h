#pragma once
// Раскладка главного окна: размеры в точках, без Qt и Windows.

namespace core {

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool operator==(const Rect &) const = default;
};

struct LayoutIn {
    int width = 0, height = 0;
    bool left = true, right = true, preview = true, timeline = true;  // стоит ли панель в главном окне
    int timelineHeight = 0;  // высота, заданная мышью; 0 — видео 16:9 во всю ширину
};

struct LayoutOut {
    Rect top, left, right, preview, timeline, hint;
    Rect empty;     // и просмотр, и таймлайн в отдельных окнах
    Rect splitter;  // граница между видео и таймлайном
};

inline constexpr int kTop = 40, kHint = 22, kStrip = 40;
inline constexpr int kMinWidth = 1200, kMinHeight = 700;
inline constexpr int kTimelineMin = kStrip + 160, kPreviewMin = 160;

int sideWidth(int windowWidth);
LayoutOut layout(const LayoutIn &in);

// Кадр вписан в место целиком, по центру
Rect fitFrame(int w, int h, int frameW, int frameH);

}  // namespace core
