#pragma once
// «Стереть», «Хорошо»: ProPainter — движение, перенос фона из кадров, где он виден, и дорисовка остального
#include "bench.h"
#include "painting.h"

namespace neuro {

struct NoCard : std::runtime_error { using std::runtime_error::runtime_error; };       // видеокарта не справилась или её нет; процессором не считается

using PaintTime = std::map<std::string, std::vector<double>>;                            // секунды каждого счёта по частям, для замеров
// Кадры одного размера, стороны кратны 8, не меньше двух кадров; holes — дыры как есть, расширяются здесь.
// fill — «Быстро»: дорисовать то, что ни в одном кадре не открылось; без неё там пятно с сеткой. Своим помощником, не этим.
// Возвращает те же кадры с дорисованными дырами. progress — 0…1. Бросает Stopped, Trouble и NoCard
std::vector<core::Pixels> painted(Bench &bench, const std::filesystem::path &folder, const std::vector<core::Pixels> &frames, const std::vector<core::Hole> &holes,
                                  std::stop_token stop, const std::function<void(double)> &progress = {}, bool cpu = false, PaintTime *time = nullptr, const core::FillNet &fill = {});

}  // namespace neuro
