#pragma once
// Ключи надписи: какие настройки их имеют, вид на этом кадре и правка по правилам главы «Уточнения», «Ключи».
// Имена — как в записи стиля: size, turn, opacity, outline.width, gradient.dots…; place — вбок и от края вместе.
// Без ключей: край кадра, своя ширина и высота рамки, анимации
#include "cuestyle.h"

namespace core {

struct CueLeaf {                                   // одна настройка
    std::string name;
    Blend blend;
    Limits limits;
    std::function<Value()> get;
    std::function<void(const Value &)> set;
};
void eachLeaf(CueStyle &s, const std::function<void(const CueLeaf &)> &f);
Value cueValue(const CueStyle &s, const std::string &name);
void setCueValue(CueStyle &s, const std::string &name, const Value &v);
Blend cueBlend(const std::string &name);
Limits cueLimits(const std::string &name);
bool canKeyCue(const std::string &name);

CueStyle withKeys(CueStyle s, const Cue &c, std::int64_t time);            // ключи реплики поверх этого вида
CueStyle styleAt(const Project &p, const Cue &c, std::int64_t time);       // что реплика показывает сейчас
Edit editAt(const Project &p, const Cue &c, std::int64_t time, bool record = false);     // кадр конца входит

// Где курсор и включена ли запись ключей; whole — ключи, что уже есть, сдвинуть все, даже если стоим на ключе
struct KeyPlace { std::int64_t time = 0; bool record = false, whole = false; };
// Уходит ли эта настройка реплики в её ключи: они уже есть или сейчас пишутся
bool toKeys(const Project &p, const Cue &c, const std::string &name, const KeyPlace &at);
// Правка вида. У выбранных реплик настройка с ключами меняется в ключах, остальное — на уровне level.
// Уровень не меняется настройками, которые у всех выбранных ушли в ключи
bool restyleAt(Project &p, Level level, const Picked &cues, const KeyPlace &at, const Restyle &f);
// Градиент букв, обводки или второй обводки. Цвета, места, угол и масштаб — как любые настройки; новая или убранная точка,
// вид, «Обратный» и выключатель — сразу во всех ключах
enum class Paint { Letters, Outline, Second };      // дальше — третья обводка, четвёртая…
Gradient &gradientOf(CueStyle &s, Paint what);
bool repaint(Project &p, Level level, const Picked &cues, const KeyPlace &at, Paint what, const Gradient &to);

// Обводки в новом порядке: order — прежние номера от букв, кого нет — убрана; add — ещё одна, снаружи всех. Ключи едут со своей обводкой
Restyle strokesArranged(const std::vector<int> &order, const Outline *add = nullptr);
bool arrangeStrokes(Project &p, Level level, const Picked &cues, const std::vector<int> &order, const Outline *add = nullptr);

}  // namespace core
