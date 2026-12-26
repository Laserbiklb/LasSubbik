#pragma once
// Слежение «За предметом» и «За поверхностью»: сетка точек под маской, движение по ним, путь в ключи. Глава «Чистка кадра».
// Здесь всё в точках кадра проекта, если не сказано иное
#include "follow.h"

namespace core {

struct Pair { Spot was, now; };
struct Moved {
    Plane plane;
    double turn = 0, size = 1;                             // только у «За предметом»; градусы
    std::vector<bool> good;                                // какие точки с ним согласны
    int count = 0;
};
// surface — с перспективой, иначе сдвиг, поворот и размер. Точки дальше reach от общего движения отбрасываются. Пусто — не сошлось
std::optional<Moved> movedAs(const std::vector<Pair> &all, double reach, bool surface);

// Маска на экране, как её видит слежение: середина — через привязку, размер и угол — без перспективы ведущей маски
MaskBox trackBox(const Project &p, const Mask &m, std::int64_t time);
std::vector<Spot> trackDots(const MaskLook &l, const MaskBox &b, double w, double h, int most = 64);      // внутри формы и кадра; рамка поджата на 4 %
double quadArea(const Corners &c);
bool quadGood(const Corners &c);                           // выпуклая, обход по часовой

struct PathAt { std::int64_t frame = 0; Plane plane; double turn = 0, size = 1; };         // насколько ушёл от кадра старта
// Путь одного прохода: сгладить, убрать лишние ключи, вставить. Прежние ключи меняются только на этом отрезке. Сколько вышло ключей
int putPath(Project &p, const Id &mask, std::vector<PathAt> path, std::int64_t begin, bool surface);

}  // namespace core
