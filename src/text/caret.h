#pragma once
// Правка прямо в надписи: где стоит курсор ввода, какие места выделены и какая буква под мышью.
// Всё — в точках кадра, вместе с изгибом, сеткой, перспективой, поворотом и маской, за которой надпись едет.
#include "stack.h"
#include <array>

namespace letters {

class CaretMap {
public:
    CaretMap(const core::RichText &t, const Laid &l, const core::CueStyle &s, const core::Ride *ride = nullptr);
    struct Bar { Point top, bottom; };             // черта курсора
    // Курсор перед этим байтом. tail — пробелы и переносы, набранные в самом конце: в надписи их ещё не видно
    std::optional<Bar> caret(std::size_t byte, std::string_view tail = {}) const;
    std::vector<std::array<Point, 4>> marks(std::size_t from, std::size_t to) const;       // выделенное, по строкам
    std::size_t at(Point p) const;                 // ближайшее место между буквами
    bool empty() const { return m_rows.empty(); }

private:
    struct Row { std::size_t from = 0, to = 0; std::map<std::size_t, double> stops; double up = 0, down = 0, space = 0; };       // stops — байт → место
    double x(const Row &r, std::size_t byte) const;
    Point out(double x, double y) const;
    std::size_t rowOf(std::size_t byte) const;
    std::vector<Row> m_rows;
    std::string m_text;
    core::Frame m_frame;
    core::Plane m_ride;
    bool m_rides = false;
    double m_high = 0;
    std::shared_ptr<const class Form> m_form;
};

}  // namespace letters
