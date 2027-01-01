#pragma once
// Маски «Чистки кадра»: форма, место, ключи, карандаш, мышь, прозрачность по точкам. Главы «Чистка кадра» и «Уточнения».
// Место — в долях кадра, форма и штрихи — в долях рамки. Ряды ключей: place (середина), size, turn; у маски с отдельными углами — только corners.
#include "arrange.h"
#include "drawing.h"
#include "placing.h"
#include "sheet.h"
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>

namespace core {

enum class MaskWay { Erase, Blur, Color, Lead };           // «Стереть», «Размытие», «Цвет», «Не закрывать, только вести»
enum class MaskForm { Rect, Oval, Poly };
using Corners = std::array<Spot, 4>;                       // левый верхний и дальше по часовой
struct MaskStroke { bool cut = false; double rx = 0, ry = 0; std::vector<Spot> dots; bool operator==(const MaskStroke &) const = default; };
// Точки «это он» и «это не он» для слежения «По форме»: один кадр, доли кадра. from и to — где была рамка, когда поставили первую
struct HintDot { double x = 0, y = 0; bool yes = true; bool operator==(const HintDot &) const = default; };
struct Hints { std::int64_t at = 0; Spot from, to; std::vector<HintDot> dots; bool operator==(const Hints &) const = default; };      // at — от начала маски
struct MaskLook {
    MaskForm form = MaskForm::Rect;
    std::vector<Spot> points;                              // у контура
    Spot middle{.5, .5}, size{.2, .2};
    double turn = 0;                                       // градусы, копится: к 180 не приводится
    std::optional<Corners> corners;                        // отдельные углы, доли кадра; есть у всей маски или нет совсем
    std::vector<MaskStroke> strokes;
    Mesh mesh;
    MaskWay way = MaskWay::Blur;
    double strength = 30, soft = 0;                        // единицы: меньшая сторона кадра — 1080
    std::string color = "#000000";                         // #RRGGBB или #RRGGBBAA
    int quality = 0;                                       // «Стереть»: 0 «Быстро», 1 «Хорошо», 2 «Максимум»
    bool on = true, hides = true;                          // hides — прячет то, что на дорожках ниже
    std::string text;                                      // какую надпись закрывает: она же имя
    int number = 0;                                        // у одинаковых имён; 0 — без номера
    std::optional<Hints> hints;
    bool tracked = false;                                  // ключи поставило слежение
    bool operator==(const MaskLook &) const = default;
};
MaskLook lookOf(const Mask &m);
MaskLook titleOf(const Mask &m);                           // только способ, имя, номер и «вкл»: без разбора формы и штрихов
void setLook(Mask &m, const MaskLook &l);
// Форма от нейросети — ряд ключей form: на каждом кадре свой контур. Между ключами — форма ближайшего
bool tracked(const Mask &m);                               // ведёт слежение: ключи его или контур от нейросети
bool formed(const Mask &m);
MaskLook lookAt(const Mask &m, std::int64_t time);         // с формой этого кадра
void formAt(const Mask &m, MaskLook &l, std::int64_t time);
MaskWay wayOf(const Mask &m);                              // только способ: без разбора формы и штрихов
std::map<Id, int> maskNumbers(const Project &p);           // номера без повторов, 0 — не показывать
Limits maskLimits(const std::string &name);
Value maskValue(const MaskLook &l, const std::string &name);
void setMaskValue(MaskLook &l, const std::string &name, const Value &v);
Edit editAt(const Project &p, const Mask &m, std::int64_t time, bool record = false);      // кадр конца входит

// ---- место на этом кадре, точки кадра размером w × h
struct MaskBox { Corners at; double cx = 0, cy = 0, w = 0, h = 0, turn = 0; bool free = false; bool operator==(const MaskBox &) const = default; };    // free — отдельные углы; w и h у них — средние стороны
MaskBox maskBox(const Mask &m, const MaskLook &l, std::int64_t time, double w, double h);
bool planeOf(const Corners &c, Plane &r);                  // доли рамки → точки кадра; ложь — рамка вырождена
FrameBox frameOf(const MaskBox &b);
Spot onMask(const MaskBox &b, const Mesh &mesh, double u, double v);
bool inMask(const MaskBox &b, const Mesh &mesh, const Spot &at, double &u, double &v);       // ложь — мимо сетки или рамка вырождена

// ---- прозрачность: сколько маска закрывает в каждой точке, 0…65535
struct MaskCover {
    int w = 0, h = 0;
    std::vector<std::uint16_t> a;
    double x = 0, y = 0, turn = 0, step = 1;               // где на кадре левый верхний угол картинки; поворот вокруг него; точек кадра в точке картинки
    bool straight() const { return turn == 0 && step == 1; }
    double at(double px, double py) const;                 // для проверок: в середине точки кадра
};
MaskCover coverOf(const MaskLook &l, const MaskBox &b, int w, int h, bool soft);        // w × h — кадр; за ним ничего не считается
double softDots(const MaskLook &l, double w, double h);
double blurDots(const MaskLook &l, double w, double h);

// ---- какие видны
struct MaskNow { std::shared_ptr<const Mask> mask; MaskLook look; double order = 0; };
std::vector<MaskNow> masksAt(const Project &p, std::int64_t time, bool off = false);       // снизу вверх; off — и выключенные, и «только вести»
bool covers(const MaskNow &m);                             // на картинке что-то меняет

// ---- новая маска и правка настроек
struct NewMask { MaskForm form = MaskForm::Rect; Spot from, to; std::vector<Spot> points; };       // доли кадра; у контура — точки
Id addMask(Project &p, const NewMask &n, std::int64_t time, const Names &names = {});     // пусто — слишком мала
void changeMask(Project &p, const Id &id, const std::function<void(MaskLook &)> &f);      // и у запертых не меняет ничего
void placeMask(Project &p, const Id &id, const std::string &name, const Value &v, std::int64_t time, bool record = false);
void turnMask(Project &p, const Id &id, double degrees, std::int64_t time, bool record = false);      // «Поворот»: у отдельных углов — вокруг их середины, по верхнему краю
void dropMaskKeys(Project &p, const Id &id, std::int64_t time);    // «Убрать все»: маска встаёт там, где она сейчас
void freeCorners(Project &p, const Id &id);                // отдельные углы — сразу во всех ключах
void straighten(Project &p, const Id &id);                 // «Вернуть ровную»: ни углов, ни сетки

// ---- карандаш и ластик: dots — точки кадра, radius — единицы. Карандаш за рамкой её расширяет
enum class Penned { No, Yes, Clipped, Led };               // за рамку не вышло: Clipped — у маски сетка, Led — за ней едут другие
// Пока в руках карандаш или ластик: «Стереть» и невидимую маску видно полупрозрачным цветом с чертой по краю, как «Быструю маску»
inline constexpr const char *kVeil = "#ff3d4d70";
void veilMask(Project &p, const Id &id);
Penned penMask(Project &p, const Id &id, std::int64_t time, const std::vector<Spot> &dots, double radius, bool cut);

// ---- мышь: точки кадра
struct MaskHit { enum What { None, Turn, Corner, Side, Body, Lean, Pin } what = None; int corner = -1; };      // Side: 0 верх, 1 право, 2 низ, 3 лево
struct MaskReach { double grab = 10, turnFar = 26, w = 0, h = 0; };        // сколько точек кадра в этих точках экрана; w × h — видимый кадр
MaskHit hitMask(const MaskBox &b, double x, double y, const MaskReach &r, bool free, bool grips);
int hitPin(const MaskBox &b, const Mesh &m, double x, double y, double reach);
Spot turnSpot(const MaskBox &b, double far_);

struct Ride;                                               // едет за другой маской, lead.h
class MaskDrag {
public:
    MaskDrag(const Project &p, const Picked &picked, const Id &mask, const MaskHit &hit, double x, double y, std::int64_t time, bool record = false);
    struct Where { double x = 0, y = 0; bool straight = false, magnet = true, even = false; };     // straight — Shift: одна ось, поворот по 15°; even — перспектива ровная
    const Project &to(const Where &w);
    const Project &now() const { return m_now; }
    std::optional<double> lineX() const { return m_lineX; }
    std::optional<double> lineY() const { return m_lineY; }

private:
    struct One { Id id; MaskBox box; std::shared_ptr<const Ride> ride; };      // рамка — своя, до привязки
    void put(const Id &id, const char *name, std::vector<double> v) { placeMask(m_now, id, name, {std::move(v), {}}, m_time, m_record); }
    const Project m_base;
    const MaskHit m_hit;
    const double m_x, m_y;
    const std::int64_t m_time;
    const bool m_record;
    double m_w, m_h;
    std::vector<One> m_all;                                // взятая — первой
    Project m_now;
    std::optional<double> m_lineX, m_lineY;
};
// Точку сетки тянут в долю рамки (u, v): сетка остаётся целой
void pullPin(Mesh &m, int index, double u, double v);       // точка сетки — в это место, доли рамки; за рамку можно, складывать лист нельзя
void pullLeaf(Mesh &m, double u, double v, const Spot &by); // то же за само место листа
// Настройки другой маски: чем закрыть, сила, цвет, край, качество. shape — ещё и форма: фигура, размер, поворот, карандаш и изгиб;
// место и движение остаются свои. Ложь — запертая или уже такая
bool dressMask(Project &p, const Id &id, const MaskLook &from, bool shape);
bool sameShape(const MaskLook &a, const MaskLook &b);
bool spills(const Mesh &m);                                 // лист вытянут за рамку
bool nudgeMasks(Project &p, const Picked &picked, std::int64_t time, double dx, double dy, bool record = false);     // единицы
void shiftHints(Mask &m, std::int64_t by);                 // начало маски сдвинули: точки остаются на своём кадре
void shareHints(Project &p, const Id &left, const Id &right);      // разрез: точки — той половине, где их кадр
Mask reframed(Mask m, const Canvas &from, const Canvas &to);

}  // namespace core
