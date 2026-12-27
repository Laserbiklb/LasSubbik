#pragma once
// «Стереть», «Максимум»: всё, что DiffuEraser считает не нейросетью, — окна, шум, шаги, края. Порядок — как у авторов;
// сами нейросети — в neuro/refiner. Основа — уже посчитанное «Хорошо».
#include "painting.h"

namespace core {

inline constexpr int kRefineFrames = 22;                   // столько кадров нейросеть видит за раз; меньше ей нельзя
// Окна по 22 кадра, соседние заходят друг на друга; на втором шаге они сдвинуты на половину
std::vector<PaintPart> refineWindows(int frames, bool shifted);
// Сколько от нового окна брать на его кадрах, если первые over кадров уже посчитаны прежними
std::vector<float> refineShare(int over, int frames = kRefineFrames);

// Куски «Максимума»: последний не короче 22 кадров — начинается раньше
std::vector<PaintPart> refinePieces(int frames);

// Шум: одно и то же зерно — те же числа на любом компьютере
class Draws {
public:
    explicit Draws(std::uint64_t seed) : m_state(seed) {}
    std::vector<float> operator()(std::size_t n);
private:
    double unit();
    std::uint64_t m_state;
};

// Как далеко шаг: 999, потом 499
inline constexpr int kRefineSteps[] = {999, 499};
inline constexpr double kRefineStart = 0.06826488673686981, kRefineNoise = 0.9976671934127808;      // сколько основы и шума в начале
void refineStep(std::vector<float> &x, const std::vector<float> &noise, int step);          // step — 0 или 1; x — на месте

Hole swollen(const Hole &h, int w, int hh, int by);        // шире на by точек, углы тоже
// Сколько дорисованного на каждой точке, 0…1: внутри — всё, вокруг плавно сходит на нет
std::vector<float> refineCover(const Hole &h, int w, int hh, int by);
// Нейросеть чуть сдвигает цвета всего кадра: сдвиг меряется рядом с дырой и вычитается
void untint(Pixels &made, const Pixels &frame, const Hole &wide);

}  // namespace core
