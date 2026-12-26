#pragma once
// «Привязать к маске»: надпись, картинка, рисунок, другая маска или водяной знак едет за маской.
// Глава «Субтитры», «Прицепить к: точные правила»; глава «Чистка кадра», шаг 3; «Уточнения».
// Маска ведёт четырьмя углами своей рамки по своим ключам; сама она при этом тоже может быть привязана — на тех, кто
// едет за ней, это не влияет. Запомнены углы в миг привязки: насколько они с тех пор ушли, настолько ушёл и привязанный
#include "decor.h"
#include "mask.h"

namespace core {

struct Bind {
    Id mask;
    Corners was{};                                         // углы маски в миг привязки, доли кадра
    bool place = true, turn = true, size = true, lean = true;      // «Что повторять»; lean — перспектива
    int calm = 0;                                          // «Дрожание», сглаживание: 0, 25, 50, 100
    explicit operator bool() const { return bool(mask); }
    bool operator==(const Bind &) const = default;
};
Bind bindFrom(const Json &j);
Json toJson(const Bind &b);
Bind bindOf(const Project &p, const Id &id);               // kMark — водяной знак
bool canBind(const Project &p, const Id &id);              // надпись, картинка, рисунок, маска, знак; у видео и звука привязки нет

// Замедленное видео повторяет кадры, и маска над ним стоит, пока стоит кадр: какое время брать у маски с дорожки order
using Hold = std::function<std::int64_t(std::int64_t time, double order)>;

// Насколько привязанный ушёл, точки кадра размером w × h
struct Ride {
    Plane plane;
    Spot from, to;                                         // середина маски тогда и там, куда она привела
    double turn = 0, size = 1;
    bool level = true;                                     // без перспективы: только сдвиг, поворот и размер
    bool operator==(const Ride &) const = default;
    Plane simple() const;                                  // без перспективы
    Plane rest() const { return level ? Plane() : simple().back().then(plane); }       // что к этому добавляет перспектива
    bool still() const { return level && from == to && turn == 0 && size == 1; }
    bool flat() const { return size < .001; }              // сжато в точку: мышью не взять
    Spot back(const Spot &s) const;                        // точка кадра → собственные координаты
    Spot shift(const Spot &own, const Spot &by) const;     // на экране сдвинули на by — на сколько сдвинуть своё место own
};
std::optional<Ride> rideOf(const Project &p, const Bind &b, std::int64_t time, double w, double h, const Hold &hold = {});      // пусто — не привязан или маски нет
Ride rideNow(const Project &p, const Json &bind, std::int64_t time);      // для мыши: не привязан — стоит на месте
std::optional<Corners> leadCorners(const Project &p, const Id &mask, std::int64_t time, double w, double h, const Hold &hold = {});     // за краем маски — как на краю

MaskBox carried(const MaskBox &b, const Ride &d);
MaskBox shownBox(const MaskBox &b, const Ride &d);         // где рамку видно; угловой у неё не становится: углы тянут ту же рамку
FrameBox carried(FrameBox b, const Ride &d);
Placement carried(Placement at, const Ride &d, const Canvas &c);          // картинка; перспектива — отдельно, rest()
Strokes carried(Strokes s, const Ride &d, const Canvas &c);
Strokes brought(Strokes s, const Ride &d, const Canvas &c);       // обратно: со своими координатами и толщиной

// ---- кто за кем
std::vector<Id> ridersOf(const Project &p, const Id &mask);        // по времени; знак — последним
std::map<Id, int> riderCounts(const Project &p);
std::set<Id> led(const Project &p);                        // все, кто сейчас за кем-то едет: маска на месте
bool markRides(const Project &p, const WaterMark &m, std::int64_t time);   // там, где маски нет, знак стоит на своём обычном месте
std::vector<Id> leadsFor(const Project &p, const std::vector<Id> &ids);    // маски по времени: ни себя, ни тех, кто едет за ними
// ---- правка: у всех выбранных разом. Ложь — ничего не изменилось
bool bindTo(Project &p, const std::vector<Id> &ids, const Id &mask, std::int64_t time);       // за тем же — ничего не сбрасывает
bool unbind(Project &p, const std::vector<Id> &ids);
bool changeBind(Project &p, const std::vector<Id> &ids, const std::function<void(Bind &)> &f);      // только у привязанных
// Маску left разрезали, её правая половина — right: каждый едет за той, где больше его времени
void shareRiders(Project &p, const Id &left, const Id &right);
// Копии едут за копией маски, если её скопировали вместе с ними
void rebind(Json &bind, const std::map<Id, Id> &ids);
void rebind(Project &p, const std::map<Id, Id> &ids);      // у всех копий: прежний номер → новый
Json reframedBind(const Json &bind, const Canvas &from, const Canvas &to);

}  // namespace core
