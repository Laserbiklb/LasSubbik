#pragma once
// Подгонка по самой картинке: нейросеть говорит, куда предмет ушёл, с ошибкой в точку-другую, а здесь она убирается.
#include "reading.h"
#include "surface.h"

namespace core {

// Как предмет выглядел на первом кадре
class Likeness {
public:
    Likeness() = default;
    Likeness(const Dots &p, const MaskLook &shape, const Corners &at);          // точки картинки
    bool plain() const { return m_plain; }                 // однородный: сверять нечего
    // Похож ли тот же предмет на другом кадре: 1 — одинаков, около 0 — это не он. Яркость и контраст не важны
    double alike(const Dots &p, const Plane &moved) const;
    // Видны ли эти места первого кадра на другом: ложь — их что-то закрыло или они за краем
    std::vector<bool> open(const Dots &p, const Plane &moved, const std::vector<Spot> &places) const;
    double seen(const Dots &p, const Plane &moved) const;  // какая часть предмета видна и стоит точно на месте
    // Поправить движение от первого кадра. Ложь — не сошлось, moved прежнее
    bool settle(const Dots &p, Plane &moved, double reach, bool surface) const;

private:
    std::vector<Spot> m_at;                                // точки внутри формы, на первом кадре
    std::array<std::vector<float>, 3> m_was;               // их яркость: размытая, средняя, резкая
    std::vector<double> m_far;                             // шаг размытия у каждой
    Spot m_mid;
    double m_size = 1;
    double m_wide = 0;                                     // размах яркости
    bool m_plain = true;
};

}  // namespace core
