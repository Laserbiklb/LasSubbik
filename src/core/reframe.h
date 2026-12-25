#pragma once
// Другой размер кадра проекта: что стояло на видео, остаётся на своём месте. Главы «Проект и файлы», «Настройки проекта»;
// «Субтитры», «Точные правила»; «Уточнения», «Смена размера кадра у видео».
// Меньшая сторона кадра — 1080 единиц, поэтому толщина, кегль и отступ от края сохраняются сами; меняется место по ширине.
#include "cuestyle.h"
#include "richtext.h"
#include "sequence.h"

namespace core {

struct FrameTools {
    std::function<double(const Id &media)> shape;          // ширина к высоте; 0 — неизвестна: как кадр
    std::function<double(const RichText &, const CueStyle &, int width, int height)> wide;     // ширина надписи в точках кадра; нет — не меняется
};
// Точка в левой трети держится левого края, в правой — правого, в средней — середины. Всё — в единицах, от середины кадра.
// was, now — ширина кадра; w, z — ширина предмета до и после
double keptSide(double side, double was, double now, double w = 0, double z = 0);
Project withFrame(Project p, int width, int height, const FrameTools &tools = {});

}  // namespace core
