#pragma once
// Раскладка главного окна: размеры в точках, без Qt и Windows.

#include <optional>

namespace core {

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool operator==(const Rect &) const = default;
};

// Где стоят блоки в главном окне: боковые — слева или справа, в одном столбце — друг над другом; таймлайн — внизу или сверху
struct Arrangement {
    int left = 0, right = 1;                // столбец списка и столбец настроек: 0 — слева, 1 — справа
    bool leftBelow = false;                 // в одном столбце: список под настройками
    bool timelineTop = false;
    int wide[2]{};                          // ширина столбцов, заданная мышью; 0 — обычная
    double share = .5;                      // доля верхнего блока в общем столбце
    bool operator==(const Arrangement &) const = default;
};

struct LayoutIn {
    int width = 0, height = 0;
    bool left = true, right = true, preview = true, timeline = true;  // стоит ли панель в главном окне
    int timelineHeight = 0;  // высота, заданная мышью; 0 — видео 16:9 во всю ширину
    Arrangement at{};
};

struct LayoutOut {
    Rect top, left, right, preview, timeline, hint;
    Rect empty;     // и просмотр, и таймлайн в отдельных окнах
    Rect splitter;  // граница между видео и таймлайном
    Rect side[2];   // границы столбцов: за них меняют ширину; пусто — столбца нет
    Rect stack;     // граница между блоками одного столбца
};

inline constexpr int kTop = 40, kHint = 22, kStrip = 40;
inline constexpr int kMinWidth = 1200, kMinHeight = 700;
inline constexpr int kTimelineMin = kStrip + 160, kPreviewMin = 160;

inline constexpr int kSideMin = 240, kSideMost = 640, kMiddleMin = 320, kBlockMin = 120;
int sideWidth(int windowWidth);
LayoutOut layout(const LayoutIn &in);
// Куда встанет блок, если отпустить его здесь: точка окна. Пусто — ни к чему не прицепится
enum class DockPart { List, Look, Timeline };
struct Docked { Arrangement at; Rect place; };
std::optional<Docked> dockAt(LayoutIn in, DockPart what, int x, int y);

// Кадр вписан в место целиком, по центру
Rect fitFrame(int w, int h, int frameW, int frameH);

// Приближение кадра: во сколько раз и какая точка кадра (доли) посередине окна
struct Zoom {
    static constexpr double kMax = 12, kMin = .25, kWhole = 1.05;   // рядом с единицей — весь кадр; меньше — кадр посередине, вокруг пусто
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
