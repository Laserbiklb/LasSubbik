#pragma once
// Рисунки карандашом: штрихи, фигуры, ластик, перенос и размер. Глава «Рисунки, картинки, оформление».
#include "arrange.h"

namespace core {

struct Canvas {                                    // кадр проекта
    int w = 1920, h = 1080;
    explicit Canvas(const Project &p) : w(p.settings()->width), h(p.settings()->height) {}
    Canvas(int width, int height) : w(width), h(height) {}
    double least() const { return std::min(w, h); }
    double dots(double units) const { return units * least() / 1080; }     // единицы → точки кадра
    double high(double units) const { return dots(units) / h; }            // единицы → доля высоты
    double aspect() const { return double(w) / h; }
};
double inkWidth(double width, double press, double least);  // толщина в точке штриха, в точках кадра с этой меньшей стороной

// ---- штрих и фигуры
enum class Pen { Free, Rect, Oval, Line, Arrow };
struct PenStyle { std::string color = "#101010"; double width = 10; bool fill = false; };
Stroke strokeOf(const PenStyle &s, const Dot &first);
bool addDot(Stroke &s, Dot d);                     // ложь — ближе 0,0008 к прежней, не добавлена
Strokes figure(Pen pen, const Dot &from, const Dot &to, bool even, const PenStyle &s, const Canvas &c);    // even — Shift; пусто — случайный щелчок

// ---- ластик
double eraserRadius(double penWidth);              // единицы
bool erase(Strokes &s, double x, double y, double radius, const Canvas &c);       // радиус — в единицах; ложь — ничего не задето

// ---- место
struct InkBox { double left = 0, top = 0, right = 0, bottom = 0; bool holds(double x, double y, double more = 0) const { return x >= left - more && x <= right + more && y >= top - more && y <= bottom + more; } };
InkBox inkBox(const Strokes &s, const Canvas &c);  // точки кадра
void shift(Strokes &s, double dx, double dy);      // доли кадра
void grow(Strokes &s, double x, double y, double k);       // вокруг неподвижной точки, доли кадра
void settle(Strokes &s);                           // после правки мышью: до 5 знаков
Strokes reframed(Strokes s, const Canvas &from, const Canvas &to);         // другой размер кадра: от центра по меньшей стороне

// ---- на таймлайне
bool drawingSeen(const Project &p, const Drawing &d, std::int64_t time);   // виден: дорожка включена, сверху нет видео
bool drawingOpen(const Project &p, const Drawing &d, std::int64_t time);   // виден и не заперт: мышь и ластик его берут
std::vector<std::shared_ptr<const Drawing>> drawingsAt(const Project &p, std::int64_t time);       // видимые, верхние впереди
Id currentDrawing(const Project &p, const Id &main, std::int64_t time);    // куда лягут штрихи; пусто — создастся новый
struct Inked { Id drawing; bool made = false; };
Inked addStrokes(Project &p, const Strokes &s, const Id &main, std::int64_t time, const Names &names = {}, const std::string &name = "Рисунок");
bool eraseAt(Project &p, double x, double y, double radius, std::int64_t time);            // у всех видимых и незапертых; пустые рисунки убираются
bool anyDrawing(const Project &p);
// Начало и длина числом. Место занято — рисунок уходит на другую дорожку. Ложь — ничего не изменилось
bool timeDrawing(Project &p, const Id &id, std::int64_t start, std::int64_t length, const Names &names = {});
void changeStrokes(Project &p, const Id &id, const std::function<void(Strokes &)> &f);
// Кого взяла мышь: главный выделенный, другие выделенные, потом верхний. x, y — точки кадра
struct InkHit { Id drawing; int corner = -1; };    // угол выделенного: 0 левый верхний, 1 правый верхний, 2 левый нижний, 3 правый нижний
// Перенос и размер мышью: точки кадра, где это видно; у едущих за маской — в их собственных координатах. moveDrawings — все из picked, что видны и не заперты
bool moveDrawings(Project &p, const Picked &picked, const Id &main, std::int64_t time, double x, double y, double dx, double dy);
InkBox shownInk(const Project &p, const Drawing &d, std::int64_t time);        // рамка вокруг того, что видно на кадре
bool growDrawings(Project &p, const Picked &picked, const Id &id, int corner, std::int64_t time, double x, double y, double toX, double toY);
InkHit hitDrawing(const Project &p, const Picked &picked, const Id &main, std::int64_t time, double x, double y, double grab);
Dot cornerOf(const InkBox &b, int corner);

}  // namespace core
