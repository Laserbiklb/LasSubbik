#pragma once
// Место клипа в кадре: рамка с ручками, тяга мышью, «Целиком» и «Заполнить», «Заменить». Глава «Профи».
#include "arrange.h"
#include "edits.h"
#include "layout.h"
#include "sequence.h"
#include "speed.h"
#include <array>
#include <optional>

namespace core {

// Рамка картинки клипа в точках кадра проекта; углы — от левого верхнего по часовой, уже повёрнутые и обрезанные
struct FrameBox {
    double x[4]{}, y[4]{}, cx = 0, cy = 0;                 // cx, cy — середина картинки: вокруг неё размер и поворот
    double w = 0, h = 0, turn = 0;                         // без обрезки
};
// shape — ширина на высоту картинки, как её видно
FrameBox frameBox(const ProjectSettings &s, const Placement &p, double shape);
// Та же рамка в точках окна просмотра: view — где на экране кадр целиком (zoomedFrame). Ровная рамка не вылезает за окно:
// её ручки всегда под рукой, inset — сколько до края
FrameBox boxInView(FrameBox b, const ProjectSettings &s, const Rect &view, int w, int h, double inset);
constexpr double kFree = -1e9;                            // inset: рамка как есть, хоть вся за краем
double fillSize(const ProjectSettings &s, double shape);   // «Заполнить»; «Целиком» — всегда 1
enum class Fit { Whole, Fill, Own };                       // Own — стоит другой размер, поворот или сдвиг
Fit fitOf(const ProjectSettings &s, const Placement &p, double shape);

// Правка настройки места или эффекта («fx3.amount») с её ключами: см. core::change. record — «Запись ключей»
Edit editAt(const Project &p, const Clip &c, std::int64_t time, bool record = false);
void changePlace(Project &p, const Id &clip, const std::string &name, const Value &v, std::int64_t time, bool record = false);
void changeFit(Project &p, const Id &clip, Fit f, double shape, std::int64_t time, bool record = false);
// Куда смотрит угол рамки: между своими сторонами. От середины широкой рамки он почти сбоку, а тянут его наискосок
struct Way { double x = 0, y = 0; };
Way cornerWay(const std::array<double, 4> &x, const std::array<double, 4> &y, int corner);
struct GripHit { enum What { None, Corner, Turn, Body } what = None; int corner = -1; };
// Ручка поворота: над серединой верхней стороны, на far_ точек; там уже не видно (место — w × h) — внутри
void turnGrip(const FrameBox &b, double w, double h, double far_, double &x, double &y);
// reach — с какого расстояния ловится ручка
GripHit gripHit(const FrameBox &b, double w, double h, double x, double y, double reach, double far_);

struct Ride;                                               // едет за маской, lead.h
class PlaceDrag {
public:
    PlaceDrag(const Project &p, const Id &clip, const GripHit &hit, double shape, double x, double y, std::int64_t time, bool record = false, std::vector<Id> with = {});      // with — едут следом, когда переносят
    struct Where { double x = 0, y = 0; bool straight = false, magnet = true; };       // straight — Shift: по одной оси, поворот по 15°
    const Project &to(const Where &w);
    const Project &now() const { return m_now; }
    // За что зацепилось: линия на кадре, точки кадра
    std::optional<double> lineX() const { return m_lineX; }
    std::optional<double> lineY() const { return m_lineY; }
    GripHit::What what() const { return m_hit.what; }

private:
    const Project m_base;
    const Id m_id;
    const std::vector<Id> m_with;
    const GripHit m_hit;
    const double m_shape, m_x, m_y;
    const std::int64_t m_time;
    const bool m_record;
    Placement m_was;
    FrameBox m_box;                                        // своя, до привязки
    std::shared_ptr<const Ride> m_ride;
    Project m_now;
    std::optional<double> m_lineX, m_lineY;
};

// «Заменить»: начало, длина, место, ключи и эффекты остаются. Новый файл короче — клип укорачивается; звук берётся из него же,
// а если звука нет или его дорожка заперта — прежний остаётся сам по себе. Не вышло (файл не того вида) — ложь.
// redo — клипы, чьи разовые эффекты нужно посчитать по новому звуку: пока их у клипа нет
bool replaceFile(Project &p, const Id &clip, const NewFile &f, std::map<Id, Edits> *redo = nullptr);
// Прежний шаг для нового звука: отрезок — не дальше края, весь клип — по его нынешним краям
EditStep refit(const Clip &c, EditStep step);

// Правый край видео тянут с Ctrl: меняется скорость
class EdgePace {
public:
    EdgePace(const Project &p, const Id &clip, std::int64_t cursor);
    void to(std::int64_t end, std::int64_t reach);         // край — сюда; reach — магнит
    const Project &now() const { return m_now; }           // только сам клип и его звук: остальное сдвинется, когда отпустят
    Speed speed() const { return m_speed; }
    std::int64_t length() const { return m_length; }
    std::int64_t edge() const { return m_clip.start + m_length; }
    std::optional<std::int64_t> caught() const { return m_caught; }
    bool changed() const { return m_length != m_clip.length; }

private:
    const Project m_base;
    const Clip m_clip;
    Magnet m_magnet;
    Project m_now;
    Speed m_speed;
    std::int64_t m_length;
    std::optional<std::int64_t> m_caught;
};

}  // namespace core
