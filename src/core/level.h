#pragma once
// Громкость клипа: линия с точками, вход и выход; баланс дорожки; децибелы. Глава «Звук» плана.
#include "anim.h"
#include "json.h"
#include <vector>

namespace core {

struct Clip;
struct Track;
class Project;

// В проекте громкость — усиление: 1 — как в файле, 0 — тишина (−∞). Ниже −100 дБ — тоже тишина
inline constexpr double kLoudest = 12, kFaintest = -100;
double decibels(double gain);                      // 0 и всё ниже −100 дБ — минус бесконечность
double gainOf(double db);
double sliderDb(double place);                     // место ползунка и линии, 0…1; 0 дБ — на трёх четвертях
double sliderPlace(double db);

struct LevelPoint {
    std::int64_t at = 0;                           // отсчёт файла при 48 кГц: сдвиг, подрезка и скорость точку не трогают
    double db = 0;                                 // добавка к громкости клипа; бывает −∞
    Ease ease = Ease::Linear;                      // до следующей точки
    bool operator==(const LevelPoint &) const = default;
};
using Levels = std::vector<LevelPoint>;            // по порядку, на одном отсчёте — одна
Json levelsJson(const Levels &v);
Levels parseLevels(const Json &j);

// «Плавно (по мощности)», «Ровно», «Быстрее в начале», «Медленнее в начале», «Мягко с двух сторон», «Глухо», «С эхом» (только в конце), «Остановка плёнки»
enum class Fade { Smooth, Even, Fast, Slow, Soft, Muffled, Echo, Tape };
double fadeGain(double t, Fade shape);             // t — доля пути от тишины к полному звуку
struct Fades { std::int64_t in = 0, out = 0; };
Fades fadesOf(const Clip &c);                      // не помещаются — оба короче в одной доле
void fitFades(Clip &c);                            // то же насовсем: после подрезки
void newFades(Clip &c, bool in = true, bool out = true);   // по 10 мс, у короткого — по половине длины

enum class Channels { Both, Left, Right, Center, Mono };

// Усиление клипа на каждый отсчёт таймлайна: линия, громкость, вход и выход
class ClipLevel {
public:
    explicit ClipLevel(const Clip &c);
    // from — отсчёт от начала клипа; stereo умножается на месте
    void apply(std::int64_t from, float *stereo, int count) const;
    double line(double place) const;               // уровень линии на этом отсчёте файла: усиление без входа и выхода

private:
    struct Part { double from, to, a, b, ga, gb; Ease ease; double jump; };
    double inside(const Part &p, double place) const;
    double m_volume, m_first = 0, m_last = 0, m_place, m_step, m_rate;
    std::vector<Part> m_parts;
    Fade m_inShape, m_outShape;
    double m_in, m_out;
    std::int64_t m_length;
};

// Правка линии. Уровень — громкость клипа вместе с добавкой, дБ
double raised(double db, double by);               // −∞ остаётся; ниже −100 — −∞, выше +12 — +12
void raiseClip(Clip &c, double by);                // вся линия
void raisePoints(Clip &c, int first, int last, double by);
int addPoint(Clip &c, std::int64_t at);            // на линию; номер, −1 — клип молчит
void movePoint(Clip &c, int i, std::int64_t at, double db);    // не дальше соседних точек и краёв клипа

void balanceGains(double balance, float &left, float &right);  // −100…+100, в центре звук не меняется
// Слышна ли дорожка: «без звука» сильнее «только эта». В готовом видео «только эта» не действует
class Audible {
public:
    Audible(const Project &p, bool film = false);
    bool operator()(const Track &t) const;
private:
    bool m_solo = false;
};

}  // namespace core
