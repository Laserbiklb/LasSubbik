#pragma once
// Громкость мышью прямо на звуковом клипе: где линия, точки и уголки, что под мышью и что меняет тяга. Глава «Звук».
#include "arrange.h"
#include "level.h"

namespace core {

struct ClipBox { double x = 0, y = 0, w = 0, h = 0; };    // клип на экране, точки
inline constexpr double kLineHeight = 32, kCornerWidth = 40;       // ниже — линии нет; уже — нет уголков

double levelY(double db, const ClipBox &b);               // −∞ — низ, +12 и выше — верх
double levelAt(double y, const ClipBox &b);
std::int64_t timeOfSample(const Clip &c, std::int64_t at);        // где отсчёт файла на таймлайне, флики; бывает и за краем клипа
std::int64_t sampleOfTime(const Clip &c, std::int64_t time);        // и обратно: отсчёт файла
double lineDb(const Clip &c, std::int64_t time);          // уровень линии в этом месте таймлайна

struct LevelDot { int index = 0; double x = 0, y = 0; };
std::vector<LevelDot> levelDots(const Clip &c, const ClipBox &b);  // видимые точки
double cornerX(const Clip &c, const ClipBox &b, bool out);         // середина уголка; не ближе 10 точек к краю
bool fadeSeen(const Clip &c, bool out);                            // переход есть: длиннее обычных 10 мс, что стоят от щелчка
void putFade(Clip &c, bool out, Fade shape);                       // переход этой формы; не было — в секунду, но не длиннее половины клипа
void dropFade(Clip &c, bool out);
double fadePart(const Clip &c, std::int64_t time);                 // вход и выход в этом месте, по их форме: 0…1
double seenY(const Clip &c, std::int64_t time, const ClipBox &b);  // линия вместе со входом и выходом: поднимается снизу и опускается вниз

struct LevelHit {
    enum What { None, Point, In, Out, Line } what = None;
    int index = -1;                                       // точка
};
// edge — на сколько точек внутрь клипа заходит край подрезки: он главнее линии, но не точек и уголков
// line — линия показана; переход хватают за внутренний край на любой высоте, и без неё
LevelHit levelHit(const Clip &c, const ClipBox &b, double x, double y, double edge, bool line = true);

// Одна тяга. Каждое движение считается заново от версии, с которой начали
class LevelDrag {
public:
    enum class Step { Volume, Curve, In, Out };           // «Громкость клипа», «Кривая громкости», «Вход клипа», «Выход клипа»
    // picked — выделенные сами по себе: вместе меняются громкость, вход и выход. time — где взялись, whole — держат Ctrl
    LevelDrag(const Project &p, const Id &clip, const LevelHit &hit, const Picked &picked, std::int64_t time, bool whole);
    struct Where {
        std::int64_t by = 0;                              // на сколько уехала мышь, флики
        double up = 0;                                    // и вверх, в долях высоты клипа
        bool hold = false;                                // Shift: время точки не меняется
        const Magnet *magnet = nullptr;
        std::int64_t reach = 0;
    };
    const Project &to(const Where &w);
    const Project &now() const { return m_now; }
    double db() const { return m_db; }                    // для подсказки: уровень линии под мышью или точки
    std::int64_t length() const { return m_length; }      // вход или выход
    std::optional<std::int64_t> caught() const { return m_caught; }
    Step step() const { return m_step; }

private:
    const Project m_base;
    const Id m_id;
    const LevelHit m_hit;
    std::vector<Id> m_all;                                // взятый — первый
    std::int64_t m_time;
    Step m_step = Step::Volume;
    int m_first = -1, m_last = -1;                        // точки, которые двигает тяга отрезка
    Project m_now;
    double m_db = 0;
    std::int64_t m_length = 0;
    std::optional<std::int64_t> m_caught;
};

}  // namespace core
