#pragma once
// Оформление надписи и три уровня: общий вид, вид персонажа, свой вид реплики. Главы «Субтитры», «Вкладка «Субтитры»», «Уточнения».
// Длины — для кадра с меньшей стороной 1080, цвета — #RRGGBB или #RRGGBBAA.
#include "person.h"
#include <set>

namespace core {

struct GradientDot { std::string color; double at = 0; bool operator==(const GradientDot &) const = default; };     // at — 0…1
struct Gradient {
    enum Kind { Linear, Radial, Mirror, Diamond, Angular };
    bool on = false, reversed = false;
    int kind = Linear;
    double angle = 90, scale = 100;                // градусы по часовой: 0 — слева направо; %
    std::vector<GradientDot> dots;                 // пусто — ещё ни разу не включали
    bool operator==(const Gradient &) const = default;
};
struct Outline { bool on = false; double width = 4; std::string color = "#ffffff"; Gradient gradient; int place = 0; bool kept = false; bool operator==(const Outline &) const = default; };

struct CueStyle {
    // Буквы
    std::string face = "Arial", color = "#ffffff";
    double size = 56;
    bool bold = true, italic = false, column = false;          // column — «Столбиком»
    double high = 100, wide = 100, letters = 0, lines = 100;   // высота и ширина букв, %; между буквами; между строками, %
    Gradient gradient;
    // Обводки, тень, фон, сияние
    Outline outline{true, 4, "#000000", {}}, second;     // kept — выключена, но в списке; place: 0 — снаружи, 1 — по центру края, 2 — внутри; у второй — всегда снаружи
    std::vector<Outline> rings;                    // третья обводка и дальше: каждая вокруг прежней
    std::set<std::string> kept;                    // остальное, что выключено, но осталось в списке: shadow, box, glow…
    bool shadow = true;
    double shadowShift = 3, shadowBlur = 0;
    double shadowAngle = 225, shadowSpread = 0;    // откуда светит, как light; размах, % — сколько размытия становится сплошным
    std::string shadowColor = "#000000bf";
    bool box = false;
    double boxOpacity = 60, boxPad = 20, boxRadius = 8;
    std::string boxColor = "#000000";
    bool glow = false;
    double glowPower = 60, glowWidth = 18, glowSpread = 0;
    std::string glowColor = "#ffffff";
    // Место. offset — от своего края до рамки строк
    enum Edge { Bottom, Center, Top };
    int edge = Bottom;
    double offset = 60, side = 0, turn = 0, opacity = 100, frameWide = 0, frameHigh = 0;       // рамка 0 — своей нет
    Json corners, mesh;                            // перспектива и сетка деформации; пусто — нет
    int bend = 0;                                  // форма изгиба; 0 — нет
    double bendPower = 50;
    bool bendUpright = false;
    // Эффекты
    int blend = 0;                                 // Обычное, Умножение, Перекрытие, Мягкий свет, Осветление
    double wear = 0;                               // потёртость, %
    int wearSeed = 0;
    bool innerGlow = false;
    double innerGlowPower = 75, innerGlowWidth = 8, innerGlowChoke = 0;
    bool innerGlowCenter = false;                  // из середины букв, а не от края
    std::string innerGlowColor = "#ffffff";
    bool innerShadow = false;
    double innerShadowShift = 5, innerShadowBlur = 5, innerShadowChoke = 0;
    bool innerShadowOwn = false;                   // угол свой, а не общий light
    double innerShadowAngle = 225;
    std::string innerShadowColor = "#000000bf";
    bool bevel = false;
    double bevelSize = 5, bevelDepth = 100, bevelSoft = 0, bevelHigh = 30;     // bevelHigh — высота света, градусы
    bool bevelDown = false;                        // вдавлено
    std::string bevelLight = "#ffffffbf", bevelDark = "#000000bf";
    bool volume = false;
    double volumeDepth = 12;
    std::string volumeColor = "#333333";
    double light = 225;                            // откуда свет
    // Появление, уход, цикл: номер вида, 0 — нет
    int in = 0, out = 0, loop = 0;
    double inMs = 400, outMs = 300, loopSpeed = 100;
    bool operator==(const CueStyle &o) const;
};
// Обводки по порядку от букв: outline, second, rings. Нет такой — появляется выключенной
inline constexpr int kMostStrokes = 32;
int strokeCount(const CueStyle &s);
Outline &strokeOf(CueStyle &s, int i);
const Outline *strokeAt(const CueStyle &s, int i);
bool drawn(const Outline &o);                      // включена и не нулевая
double strokesWide(const CueStyle &s);             // вместе, у включённых
std::string strokeName(int i);                     // имя среди настроек: outline, second, outline3…
int strokeOfName(const std::string &row);          // к какой обводке настройка; −1 — ни к какой
Json toJson(const CueStyle &s);
CueStyle styleFrom(const Json &j);                 // чего нет — исходное; испорченное — в пределах
void turnOn(Gradient &g, const std::string &from, const std::string &to);      // первое включение ставит две точки
void placeAt(CueStyle &s, CueStyle::Edge e);       // «Верх», «Центр», «Низ»
bool placedAt(const CueStyle &s, CueStyle::Edge e);            // кнопка нажата
// «Вставить оформление»: место, рамка, перспектива и сетка — прежние
CueStyle dressed(const CueStyle &was, const CueStyle &look);
// Другой размер букв: своя рамка и углы растут вместе с ними, иначе рамка по высоте не дала бы им вырасти
void resize(CueStyle &s, double size);
// Готовый стиль: цвет, обводки, тень, фон и сияние. Шрифт, размер, место, форма и появление остаются своими
CueStyle painted(const CueStyle &was, const CueStyle &look);
Json grownCorners(const Json &corners, double from, double to);        // размер букв другой — углы растут вместе с ними

// ---- уровни

enum class Level { All, Person, Cue };
CueStyle generalStyle(const Project &p);
CueStyle styleOf(const Project &p, const Cue &c);  // что реплика показывает
Level levelOf(const Project &p, const Cue &c);     // откуда она это берёт
// Реплики запертых дорожек свой вид сохраняют: получают копию прежнего. cues — выбранные; у «Все» не важны.
// Ложь — ничего не изменилось
using Restyle = std::function<void(CueStyle &)>;
bool restyle(Project &p, Level level, const Picked &cues, const Restyle &f);
bool restylePeople(Project &p, const std::set<Id> &who, const Restyle &f);      // вид самих персонажей
// «Вернуть вид персонажа» или «Вернуть общий вид»
bool canReturn(const Project &p, Level level, const Picked &cues);
bool giveBack(Project &p, Level level, const Picked &cues);

// ---- готовые и свои стили

struct NamedStyle { std::string name; CueStyle style; };
const std::vector<NamedStyle> &readyStyles();      // имя — код слова: plain, yellow, plate, neon
std::vector<NamedStyle> stylesFrom(const Json &j); // свои, из настроек программы; по кодам букв
Json toJson(const std::vector<NamedStyle> &own);
bool keepStyle(std::vector<NamedStyle> &own, const std::string &name, const CueStyle &s);      // то же имя — перезаписать; ложь — имя пустое
int indexOf(const std::vector<NamedStyle> &all, const CueStyle &s);        // совпал точь-в-точь; −1 — нет

}  // namespace core
