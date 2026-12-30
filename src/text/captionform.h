#pragma once
// Лист надписи на кадре: сетка, перспектива, растяжение и поворот — от раскладки до точки кадра и обратно.
// Глава «Субтитры», «Правка на видео». Порядок тот же, что в рисовании: src/engine/caption.cpp.
#include "cuekeys.h"
#include "placing.h"
#include "sheet.h"
#include "stack.h"
#include <optional>

namespace letters {

// Во что согнута рамка этой надписи; изгиба нет — ровная
core::Mesh bendOf(const Laid &l, const core::CueStyle &s);
Bounds bentFrame(const Laid &l, const core::CueStyle &s);       // прямоугольник вокруг согнутой рамки

class Form {
public:
    Form(const Laid &l, const core::CueStyle &s);
    // Лист картинки: рамка без поворота, вокруг чего она крутится, и сколько точек кадра в единице углов
    Form(const core::Frame &f, const core::CueStyle &s, double unit, const core::Spot &pivot);
    bool leans() const { return m_leans; }
    bool bent() const { return m_mesh.bent(); }
    const core::Mesh &mesh() const { return m_mesh; }
    Point on(const core::Spot &q) const;                       // место в долях рамки, уже после сетки, — точка кадра
    core::Spot plain(double x, double y) const;                // точка кадра — она же до растяжения и поворота
    core::Spot under(double x, double y) const;                // точка кадра — в долях рамки, где стоят точки сетки
    bool at(double x, double y, double &u, double &v) const;   // какое место листа под этой точкой; ложь — мимо листа
    std::array<Point, 4> corners(double pad = 0) const;        // углы перспективы, раздвинутые наружу; у согнутой — углы самой формы
    std::array<core::Spot, 4> held() const;                    // те же углы до перспективы, точки раскладки
    std::vector<std::vector<Point>> edge() const;              // край согнутой по сторонам; пусто — край прямой, хватает углов
    std::array<core::Spot, 4> leant(double unit) const;        // насколько перспектива уже сдвинула эти углы, единицы кадра
    std::optional<core::Json> lean(const std::array<core::Spot, 4> &by, double unit) const;      // перспектива, при которой углы сдвинуты так; пусто — лист бы вывернулся
    core::FrameBox straight(double pad = 0) const;             // рамка без сетки и перспективы
    core::FrameBox box(double pad = 0) const;                  // рамка с ручками: углы перспективы или прямоугольник вокруг изогнутой
    std::vector<Point> pins() const;                           // точки сетки, по строкам
    std::vector<std::vector<Point>> lines() const;             // линии сетки: через ровные места точек

private:
    void settle(const core::CueStyle &s, double unit, const core::Spot &pivot);
    bool hugs(std::array<core::Spot, 4> &q) const;             // углы согнутой формы годятся в ручки: не сошлись и не вывернулись
    Point out(double x, double y) const;                       // растянуть и повернуть
    core::Frame m_frame;
    core::Mesh m_mesh;
    core::Plane m_lean, m_back;
    bool m_leans = false;
    double m_kx, m_ky, m_cx, m_cy, m_co, m_si, m_turn;
};

// Изгиб — в ту же форму сеткой: на всех кадрах и в каждом ключе. Ложь — изгиба нет
bool unbend(core::Project &p, const core::Id &cue, Fonts &fonts);
// Сетки больше нет, и в ключах тоже. Ложь — и не было
bool dropMesh(core::Project &p, core::Level level, const core::Picked &cues);
// Выбрать изгиб; первый — с силой 50. Правда в replaced — была сетка, её больше нет
bool chooseBend(core::Project &p, core::Level level, const core::Picked &cues, const core::KeyPlace &at, int shape, bool *replaced = nullptr);
// Перспектива и сетка (или изгиб) есть хоть на каком-то кадре
bool leansEver(const core::Project &p, const core::Id &cue);
bool bentEver(const core::Project &p, const core::Id &cue);
// Снова ровная: на всех кадрах и во всех ключах
bool straighten(core::Project &p, const core::Id &cue, bool mesh);
// Новые линии сетки через это место и «убрать линию» — сразу во всех ключах. Ложь — нельзя
bool splitMesh(core::Project &p, const core::Id &cue, std::int64_t time, double u, double v);
bool dropLine(core::Project &p, const core::Id &cue, std::int64_t time, int pin);

}  // namespace letters
