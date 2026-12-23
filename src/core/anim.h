#pragma once
// Ключи: у каждой настройки свой ряд — время, значение и плавность до следующего ключа.
// Время ключа — от начала своего клипа, реплики или маски: перенос ничего не пересчитывает.
#include "json.h"
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace core {

enum class Ease { Linear, Smooth, In, Out, Hold, Custom };     // Ровно, Плавно, Разгон, Торможение, Скачком, своя кривая
using Curve = std::array<double, 4>;                           // две точки своей кривой: x1, y1, x2, y2; y бывает за 0…1
double easing(double k, Ease e, const Curve &c = {});          // доля времени → доля пути

struct Value {                                                 // числа (место — два, цвет — четыре) или слово, например шрифт
    std::vector<double> n;
    std::string word;
    bool operator==(const Value &) const = default;
};
struct AnimKey {
    std::int64_t at = 0;
    Value value;
    Ease ease = Ease::Linear;
    Curve curve{.25, .25, .75, .75};
    bool operator==(const AnimKey &) const = default;
};
enum class Blend { Number, Color, Step };                      // Step — переключатель или слово: держится до следующего ключа
struct Row {
    Blend blend = Blend::Number;
    std::vector<AnimKey> keys;                                 // по порядку времени, на одном месте — один
    bool operator==(const Row &) const = default;
};
Value valueAt(const Row &r, std::int64_t at);                  // до первого ключа — первый, после последнего — последний
int keyAt(const Row &r, std::int64_t at, std::int64_t half);   // ключ на этом кадре (half — полкадра) или −1
// Отрезок под курсором: номер ключа, с которого он начинается; на последнем ключе — предыдущий. Нет — −1
int segmentAt(const Row &r, std::int64_t at, std::int64_t half);

// Ряды одного клипа. Копия дешёвая: сами ряды общие, пока их не меняют
class Keys {
public:
    const Row *find(const std::string &name) const;
    void set(const std::string &name, Row r);                  // пустой ряд убирается
    bool empty() const { return m_rows.empty(); }
    std::vector<std::string> names() const;
    std::vector<std::int64_t> frames() const;                  // где стоит хоть один ключ
    // Правка каждого ряда
    void each(const std::function<void(Row &)> &f);
    Json json() const;
    static Keys parse(const Json &j);
    bool operator==(const Keys &o) const;

private:
    std::map<std::string, std::shared_ptr<const Row>> m_rows;
};

struct Limits { double min = -1e300, max = 1e300; };
// Где правят: место от начала клипа, полкадра, внутри ли клипа, включена ли запись ключей
struct Edit { std::int64_t at = 0, half = 0; bool inside = true, record = false; };

// Правка одной настройки. base — её значение без ключей.
// Стоим на ключе — правится он. Запись включена — новый ключ. Иначе числа сдвигаются во всех ключах на ту же разницу,
// цвета и переключатели ставятся во все, а без ключей меняется base
void change(Keys &k, const std::string &name, Blend b, Value &base, const Value &now, const Edit &e, const Limits &l = {});
bool putKey(Keys &k, const std::string &name, Blend b, const Value &base, const Edit &e);   // с нынешним значением; ложь — уже стоит или вне клипа
bool dropKey(Keys &k, const std::string &name, Value &base, const Edit &e);                 // последний убран — его значение остаётся
void moveKeys(Keys &k, std::int64_t from, std::int64_t to, std::int64_t half);              // все ключи кадра; у совпавших остаётся перенесённый
void easeAll(Keys &k, const std::string &name, Ease e, const Curve &c = {.25, .25, .75, .75});

}  // namespace core
