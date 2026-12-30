#pragma once
// Ключи клипа и реплики для окна: ромб у числа, «Ключ на этом кадре», ромбики на таймлайне и их меню. Глава «Уточнения», «Ключи».
#include "cuekeys.h"
#include "mask.h"
#include "placing.h"

namespace core {

// Ромб: ключей нет; есть, но не на этом кадре; есть на этом
enum class KeyMark { None, Elsewhere, Here };
bool canKey(const Clip &c, const std::string &name);      // у «Отразить» и файла цвета ключей нет
Value valueNow(const Project &p, const Cue &c, const std::string &name, std::int64_t time);
Value valueNow(const Project &p, const Mask &c, const std::string &name, std::int64_t time);
Value valueNow(const Clip &c, const std::string &name, std::int64_t time);       // с ключами; вне клипа — у ближайшего края
KeyMark keyMark(const Project &p, const Clip &c, const std::string &name, std::int64_t time);
KeyMark keyMark(const Project &p, const Cue &c, const std::string &name, std::int64_t time);
KeyMark keyMark(const Project &p, const Mask &c, const std::string &name, std::int64_t time);
// Ниже id — клип, реплика или маска
// Щелчок по ромбу: поставить или убрать. Ложь — курсор не на клипе
bool toggleKey(Project &p, const Id &id, const std::string &name, std::int64_t time);
// «Ключ на этом кадре»: всем настройкам, у которых ключи уже есть, а если их нет — месту, размеру, повороту и видимости
bool keyHere(Project &p, const Id &id, std::int64_t time);
bool keyedHere(const Project &p, const Clip &c, std::int64_t time);        // на этом кадре уже есть хоть один
bool keyedHere(const Project &p, const Cue &c, std::int64_t time);
bool keyedHere(const Project &p, const Mask &c, std::int64_t time);
void dropKeysAt(Project &p, const Id &id, std::int64_t at, const std::string &only = {});      // at — от начала: ключи этого кадра, все или одной настройки
void dropAllKeys(Project &p, const Id &id, std::int64_t time);      // все точки сразу: остаётся то, что видно на этом кадре
// «Ключи у выбранного»: по порядку панели — место, обрезка, эффекты сверху вниз
struct KeyedSetting { std::string name; int count = 0; };
std::vector<KeyedSetting> keyedSettings(const Clip &c);
std::vector<KeyedSetting> keyedSettings(const Cue &c);       // тоже по порядку панели: шрифт, обводка, фон, место, эффекты
std::vector<KeyedSetting> keyedSettings(const Mask &c);
std::vector<std::int64_t> keyFrames(const Project &p, const Clip &c);      // где рисовать ромбики: на кадрах, от начала
std::vector<std::int64_t> keyFrames(const Project &p, const Cue &c);
std::vector<std::int64_t> keyFrames(const Project &p, const Mask &c);
// Ромбик тянут: не дальше краёв. Двигаются все ключи этого кадра
std::int64_t keyPlace(const Project &p, const Clip &c, std::int64_t at);   // ближайшее возможное место
std::int64_t keyPlace(const Project &p, const Cue &c, std::int64_t at);
std::int64_t keyPlace(const Project &p, const Mask &c, std::int64_t at);
void shiftKeys(Project &p, const Id &id, std::int64_t from, std::int64_t to);

// Ключ одной настройки: в полоске кривой его тянут и по времени, и по значению
void placeKey(Project &p, const Id &id, const std::string &name, std::int64_t from, std::int64_t to, const Value &v);

// Полоска кривой: линии по числам настройки и её ключи. Время — от начала клипа, y — доля от нижнего предела до верхнего
struct CurveLine { std::vector<std::pair<std::int64_t, double>> points; };
struct CurveDot { std::int64_t at = 0; int line = 0; double y = .5; };
struct CurveStrip { std::vector<CurveLine> lines; std::vector<CurveDot> dots; double low = 0, high = 1; };   // у цвета, слов, перспективы и сетки линий нет, ромбики посередине
// Пока ключ тянут, пределы прежние: range
CurveStrip curveStrip(const Clip &c, const std::string &name, std::optional<std::pair<double, double>> range = {});
CurveStrip curveStrip(const Cue &c, const std::string &name, std::optional<std::pair<double, double>> range = {});
CurveStrip curveStrip(const Mask &c, const std::string &name, std::optional<std::pair<double, double>> range = {});

// Плавность до следующего ключа. name пусто — у всех настроек с ключом на этом кадре
struct EaseNow { std::optional<Ease> ease; Curve curve{.25, .25, .75, .75}; };                 // пусто — разные
EaseNow easeAt(const Project &p, const Clip &c, std::int64_t at, const std::string &name = {});
EaseNow easeAt(const Project &p, const Cue &c, std::int64_t at, const std::string &name = {});
EaseNow easeAt(const Project &p, const Mask &c, std::int64_t at, const std::string &name = {});
void setEase(Project &p, const Id &id, std::int64_t at, Ease e, const Curve &curve, bool every, const std::string &name = {});    // every — «Так же у всех ключей»

}  // namespace core
