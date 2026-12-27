#pragma once
// «Стереть», «Хорошо» и «Максимум»: какие маски считаются вместе, какой участок кадра видит нейросеть, на какие куски делится время
// и по какому отпечатку находится готовый кусок. Правила — глава «Чистка кадра», «фоновый счёт».
#include "erasing.h"
#include "painting.h"
#include "picturecode.h"
#include "refining.h"

namespace core {

class PaintPlans;

// Маски над одним и тем же клипом, которые близко друг к другу и по времени пересекаются. Кадры — номера в сетке ролика
struct PaintGroup {
    struct One { std::shared_ptr<const Mask> mask; MaskLook look; std::int64_t from = 0, to = 0; bool moves = false; int back = 0; };     // back — видео повторяет кадры: маска могла остаться на столько кадров раньше
    std::vector<One> masks;
    double under = 0;                                      // берётся видео ниже этой дорожки
    bool best = false;                                     // «Максимум»: готовое «Хорошо» дорабатывается ещё раз
    std::int64_t from = 0, to = 0;
    FillArea area, kept;                                   // что видит нейросеть; что хранится — точки кадра
    int picW = 0, picH = 0, w = 0, h = 0;                  // участок для нейросети: сам и с добивкой до целых восьмёрок
    std::vector<PaintPart> parts;                          // куски, счёт кадров — от from
    std::int64_t start(std::size_t k) const { return from + parts[k].from; }
    std::int64_t end(std::size_t k) const { return from + parts[k].to; }
};

inline constexpr int kPaintLong = 1920, kPaintDots = 960 * 544;        // больше нейросеть за раз не видит: участок уменьшается

// Всё про один проект и одну сетку кадров. Группы — сразу, отпечатки — когда спросят; можно звать из разных потоков
class PaintPlan {
public:
    PaintPlan(const Project &p, const Grid &g, Stamp stamp, PaintPlans *all = nullptr);
    const Project &project() const { return m_project; }
    const Grid &grid() const { return m_grid; }
    int width() const { return m_w; }                      // кадр, точками которого всё меряется
    int height() const { return m_h; }
    const std::vector<PaintGroup> &groups() const { return m_groups; }
    // Чем закрыта маска на этом кадре; пусто — «Хорошо» здесь не считается: нет видео или кадров меньше трёх
    struct Where { int group = 0; struct Part { int part = 0; double share = 1; }; std::vector<Part> parts; };
    std::optional<Where> at(const Id &mask, std::int64_t frame) const;
    std::string code(int group, int part) const;           // пусто — файл пропал

    static std::string bestCode(const std::string &code) { return code.empty() ? code : quickHash(code + "максимум 1"); }      // тот же кусок, доработанный «Максимумом»; число меняется вместе с расчётом

    // ---- для счёта; frame — номер в сетке
    Pixels sheet(int group, const Pixels &frame) const;    // участок кадра для нейросети
    Hole hole(int group, std::int64_t frame) const;        // дыра на нём
    Pixels back(int group, std::int64_t frame, const Pixels &sheet) const;     // посчитанное — на место kept; вокруг дыры пусто

private:
    Hole cover(const PaintGroup &g, std::int64_t frame) const;     // дыра по участку area
    const Project m_project;
    const Grid m_grid;
    const Stamp m_stamp;
    PaintPlans *const m_all;
    int m_w = 0, m_h = 0;
    std::vector<PaintGroup> m_groups;
    std::map<Id, std::vector<int>> m_of;
    mutable std::mutex m_lock;
    mutable std::map<std::pair<int, int>, std::string> m_codes;
};

// Ролик вместе с содержимым составных клипов
class PaintPlans {
public:
    PaintPlans(const Grid &g, Stamp stamp) : m_grid(g), m_stamp(std::move(stamp)) {}
    PaintPlans(const PaintPlans &) = delete;
    std::shared_ptr<const PaintPlan> of(const Project &p); // p — сам ролик или содержимое составного из него же

private:
    const Grid m_grid;
    const Stamp m_stamp;
    std::mutex m_lock;
    std::map<Id, std::shared_ptr<const PaintPlan>> m_plans;
};

// Два куска на перекрытии: один плавно сменяет другой
Pixels mixed(const Pixels &a, const Pixels &b, double shareOfB);

}  // namespace core
