#pragma once
// Форма надписи: перспектива по углам и сетка деформации. Глава «Субтитры», «Эффекты» и «Правка на видео».
// Перспектива — восемь сдвигов углов (ЛВ, ПВ, ПН, ЛН) в единицах кадра 1080. Сетка — сдвиги точек в долях рамки надписи:
// 32 числа — один кусок 4×4; [−1, кусков вбок, кусков вниз, границы вбок, границы вниз, сдвиги] — с добавленными линиями.
#include "json.h"
#include <array>
#include <vector>

namespace core {

struct Spot { double x = 0, y = 0; bool operator==(const Spot &) const = default; };
struct Frame { double left = 0, top = 0, right = 0, bottom = 0; double wide() const { return right - left; } double high() const { return bottom - top; } };

// Преобразование плоскости с перспективой: X = (a·x + b·y + c) / w и так далее, по строкам
struct Plane {
    std::array<double, 9> m{1, 0, 0, 0, 1, 0, 0, 0, 1};
    bool operator==(const Plane &) const = default;
    double depth(double x, double y) const { return m[6] * x + m[7] * y + m[8]; }      // не больше нуля — за спиной
    Spot operator()(double x, double y) const { const double w = depth(x, y); return {(m[0] * x + m[1] * y + m[2]) / w, (m[3] * x + m[4] * y + m[5]) / w}; }
    Plane then(const Plane &next) const;           // сначала это, потом next
    Plane back() const;
    Plane zoomed(double k, double x, double y) const;      // та же, но для холста крупнее в k раз, сдвинутого на (x, y)
};
// Рамка → четырёхугольник. Ложь — сторона рамки меньше точки или углы не образуют выпуклую фигуру
bool planeTo(const Frame &from, const std::array<Spot, 4> &to, Plane &r);
std::array<Spot, 4> cornersOf(const Json &j);      // нет — нули
Json cornersJson(const std::array<Spot, 4> &c);    // до 0,01; все нули — пусто
bool perspective(const Frame &f, const Json &corners, double unit, Plane &r);              // ложь — ровная

class Mesh {
public:
    static constexpr int kMost = 8;                // кусков по стороне
    static constexpr double kGap = .04;            // линии не ближе этой доли
    Mesh() : off(16) {}
    bool operator==(const Mesh &) const = default;
    explicit Mesh(const Json &j);
    std::vector<double> us{0, 1}, vs{0, 1};        // границы кусков в долях рамки
    std::vector<Spot> off;                         // сдвиги точек от ровного места, по строкам
    int cols() const { return 3 * (int(us.size()) - 1) + 1; }
    int rows() const { return 3 * (int(vs.size()) - 1) + 1; }
    bool bent() const;
    Json json() const;                             // ровная без линий — пусто
    Spot flat(int index) const;                    // ровное место точки, доли рамки
    Spot point(int index) const { const Spot f = flat(index); return {f.x + off[std::size_t(index)].x, f.y + off[std::size_t(index)].y}; }
    Spot at(double u, double v) const;             // куда уходит место листа; за краем лист не гнётся, а продолжается ровно
    Spot beyond(double u, double v) const;         // то же, но за краем лист уходит по касательной: контуры без излома
    bool inverse(const Spot &to, double &u, double &v) const;                  // какое место листа здесь; ложь — мимо листа
    void pull(double u, double v, const Spot &by); // потянуть лист за это место
    std::vector<int> moved(int index) const;       // узел тянет и свои ручки
    bool split(double u, double v);                // новые линии через это место, форма та же
    bool knot(int index) const { return index / cols() % 3 == 0 && index % cols() % 3 == 0; }      // узел; остальные — ручки, они гнут линии
    bool extra(int index) const;                   // точка на добавленной линии
    bool drop(int index);                          // убрать эту линию
};
bool sameLines(const Mesh &a, const Mesh &b);

// Изгиб — та же сетка из одного куска: формы сняты с Photoshop и совпадают с ним. ratio — ширина рамки к высоте
enum class Bend { None, Arc, Arch, Bulge, Wave, Flag, Fisheye, Inflate, Squeeze, Twist, Rise };
constexpr int kBends = 11;
Mesh bendMesh(Bend shape, double power, bool upright, double ratio);       // power — −100…100

}  // namespace core
