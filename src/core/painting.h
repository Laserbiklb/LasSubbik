#pragma once
// «Стереть», «Хорошо»: всё, что ProPainter считает не нейросетью, — куски, дыры, перенос фона по движению, окна внимания.
// Сами нейросети и порядок счёта — в neuro/painter. Правила — глава «Чистка кадра», «фоновый счёт».
#include "bank.h"
#include "erasing.h"
#include <cstdint>
#include <functional>
#include <vector>

namespace core {

inline constexpr int kPaintPiece = 80, kPaintLap = 10;     // кадров в куске и общих с соседним
struct PaintPart { int from = 0, to = 0; int size() const { return to - from; } bool operator==(const PaintPart &) const = default; };        // to не входит
// Куски от начала группы; следующий — только если за перекрытием ещё есть кадры
std::vector<PaintPart> paintPieces(int frames, int piece = kPaintPiece, int lap = kPaintLap);
// Доля куска k на кадре: на перекрытии один плавно сменяет другой, вместе всегда единица
double paintShare(const std::vector<PaintPart> &pieces, std::size_t k, int frame);

using Hole = std::vector<std::uint8_t>;                    // 0 или 1 на точку
Hole widened(const Hole &h, int w, int hh, int by = 4);    // шире на by шагов по сторонам

using Moves = std::vector<float>;                          // w × h × (x, y): куда уехала точка
struct Carried { std::vector<Pixels> frames; std::vector<Hole> left; };        // left — куда не перенеслось ничего
// fore[i] — движение от кадра i к i + 1, back[i] — от i + 1 к i. Точки дыры приходят из соседних кадров как есть, без смешивания
Carried carried(std::vector<Pixels> frames, std::vector<Hole> holes, const std::vector<Moves> &fore, const std::vector<Moves> &back, const std::function<void()> &check = {});

// Одну дыру на одном кадре дорисовывает «Быстро»: квадрат вокруг неё, за краем кадра — отражение. Не вышло — кадр как был
Pixels filledOnce(const Pixels &frame, const Hole &hole, const FillNet &net);
// То, что ни в одном кадре не открылось, взять неоткуда, и ProPainter рисует там пятно с сеткой. Поэтому: дорисовать на том кадре,
// где закрыто больше всего, и перенести на остальные. Не больше rounds раз; что осталось и после этого — в left
Carried carriedWhole(std::vector<Pixels> frames, std::vector<Hole> holes, const std::vector<Moves> &fore, const std::vector<Moves> &back, const FillNet &net, const std::function<void()> &check = {}, int rounds = 4);

// Места внимания: окна 5 × 9. near — окна, где есть дыра, со сдвинутыми вокруг (по 193 места), rest — остальные (по 45)
struct Seats {
    int wide = 0, high = 0;                                // мест вместе с добивкой до целых окон
    std::vector<std::int64_t> all, close, rest, order;
    std::int64_t closeCount = 0, restCount = 0;            // closeCount кратно четырём
};
// w и h — размер признаков, вчетверо мельче участка; holes — дыры соседних кадров того же размера
Seats seatsOf(int w, int h, const std::vector<Hole> &holes);
// Какую точку стороны видит каждая из семи точек каждого места: (мест × 7) × side, 0 или 1; за краем — нули
std::vector<float> seatCuts(int side);

// Заходы по кадрам, где ответ зависит от side соседей с каждой стороны: from…from + size подать, взять own.from…own.to.
// Все одной длины: на каждую новую видеокарта занимает память заново, старую не отдавая. Длина — сколько влезает при этих точках в кадре
struct Sweep { int from = 0, size = 0; PaintPart own; };
std::vector<Sweep> sweeps(int frames, std::int64_t dots, int side = 8);

// Какие кадры видит нейросеть за раз: соседние и опорные, каждый десятый. Вместе чётно, если выходит: тогда слои одного размера
struct Glance { std::vector<int> own, rare; };
std::vector<Glance> glances(int frames);

}  // namespace core
