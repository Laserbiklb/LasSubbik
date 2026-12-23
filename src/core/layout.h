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

// Приближение кадра: во сколько раз и какая точка кадра (доли) посередине окна
struct Zoom {
    static constexpr double kMax = 12, kWhole = 1.05;   // меньше 1,05 — весь кадр
    double k = 1, x = .5, y = .5;
    bool operator==(const Zoom &) const = default;
};
// Где весь кадр при таком приближении: выходит за края окна
Rect zoomedFrame(int w, int h, int frameW, int frameH, const Zoom &z);
// Кадр не отрывается от краёв окна
Zoom boundZoom(int w, int h, int frameW, int frameH, Zoom z);
// Приблизить так, чтобы точка окна px, py осталась на том же месте кадра
Zoom zoomAt(int w, int h, int frameW, int frameH, const Zoom &z, double k, double px, double py);
// Карта кадра в правом нижнем углу; scale — точек экрана в точке
Rect zoomMap(int w, int h, int frameW, int frameH, double scale);

}  // namespace core
