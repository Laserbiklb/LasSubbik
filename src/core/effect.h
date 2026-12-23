#pragma once
// Эффекты видео: стопка на клипе, сверху вниз. Числа хранятся такими, какими их видит человек (проценты, градусы).
#include "anim.h"
#include "json.h"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace core {

enum class EffectType { Color, Cube, Sharpen, Blur, Grain, Edges, Key, Mirror };
inline constexpr int kEffectTypes = 8, kMostEffects = 16;

struct EffectSetting { const char *name; double usual, min, max; };
struct EffectKind {
    const char *name;                         // имя в файле проекта
    std::vector<EffectSetting> settings;      // color — цвет, см. Effect::color
    bool animated = true;                     // у «Отразить» ключей нет
};
const EffectKind &effectKind(EffectType t);

using Rgb = std::array<double, 3>;            // 0…255
inline constexpr Rgb kGreen{0x23, 0xb1, 0x4d};

struct Effect {
    int id = 0;                               // свой внутри клипа; на него ссылаются ключи
    EffectType type = EffectType::Color;
    bool on = true;
    std::uint32_t seed = 0;                   // случайное число шума: переживает разрез и копию
    std::string file;                         // .cube: номер файла проекта
    std::array<double, 6> v{};                // по порядку effectKind(type).settings
    Rgb color = kGreen;                       // «Убрать цвет фона»
    bool operator==(const Effect &) const = default;
};
Effect usualEffect(EffectType t);             // как только что добавленный, без номера
// Имя настройки для ключей: «fx3.contrast»
std::string effectRow(int id, const char *setting);
bool splitRow(const std::string &row, int &id, std::string &setting);

Json effectsJson(const std::vector<Effect> &e);
std::vector<Effect> parseEffects(const Json &j);

// Таблица цвета .cube
struct Cube {
    int line = 0, side = 0;                   // точек в 1D и по стороне 3D; 0 — нет
    std::array<float, 3> min{0, 0, 0}, max{1, 1, 1};
    std::vector<std::array<float, 4>> points; // сначала 1D, за ней 3D: быстрее всех меняется красный
};
bool parseCube(std::string_view text, Cube &out);   // ложь — «Этот файл цвета не читается.»

}  // namespace core
