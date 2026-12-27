#pragma once
// «Стереть»: какое место кадра дорисовать, что показать нейросети и как сложить её ответ. Глава «Чистка кадра», «Быстро».
// Сама нейросеть здесь — функция: квадраты 512 × 512 туда, такие же обратно.
#include "bank.h"
#include "mask.h"
#include <functional>
#include <optional>

namespace core {

struct Erasing { Id mask; MaskLook look; MaskBox box; };   // маска на этом кадре, точки того кадра, который видит нейросеть
struct FillArea {                                          // место готового куска; x1 и y1 не входят
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int w() const { return x1 - x0; }
    int h() const { return y1 - y0; }
    explicit operator bool() const { return x1 > x0 && y1 > y0; }
    bool operator==(const FillArea &) const = default;
};
int fillLess(int w, int h);                                // во сколько раз мельче кадр показывают нейросети: от 1600 по высоте — вдвое
FillArea fillArea(const Erasing &e, int w, int h);         // пусто — маска за кадром
// Код готового куска: видео под маской (videoCode), сама маска и соседние, которые попадают в то же окно
std::string fillCode(const std::string &video, const std::vector<Erasing> &all, std::size_t which, int w, int h);

inline constexpr int kFillNet = 512;
struct FillSheet { std::vector<float> rgb, hole; };        // по плоскостям, 0…1; hole — 0 или 1
using FillNet = std::function<std::vector<std::vector<float>>(const std::vector<FillSheet> &)>;      // ответ — тоже по плоскостям, 0…1

class Fill {
public:
    // Кусок кадра под маской all[which]. similar — кадры идут подряд: почти та же картинка вокруг берёт прошлый кусок
    Pixels patch(const Pixels &frame, const std::vector<Erasing> &all, std::size_t which, const FillNet &net, bool similar = false);
    bool reused() const { return m_reused; }               // последний кусок — прошлый
    void forget() { m_last.clear(); }

private:
    struct Last { std::string shape; std::vector<float> around; Pixels patch; };
    std::map<Id, Last> m_last;
    bool m_reused = false;
};

// Сколько квадратов придётся посчитать за отрезок, вместе с составными клипами; 0 — стирать нечего
Pixels resized(const Pixels &p, int w, int h);             // уменьшается по средним, увеличивается плавно
std::string shapeCode(const Erasing &e);                   // форма, край и место маски
// Дописать в дыру r размером с area места, которые маска закрывает
void addHole(const Erasing &e, const FillArea &area, int w, int h, std::vector<std::uint8_t> &r);

enum class EraseWay { Any, Fast, Good, Best };            // «Хорошо» на куске короче трёх кадров считается как «Быстро»; Good — и то, что потом дорабатывает «Максимум», от 22 кадров
double eraseWork(const Project &p, std::int64_t from, std::int64_t to, EraseWay way = EraseWay::Any);

// Видео под маской, которую держит дорожка order: без надписей, картинок, рисунков, масок и всего, что выше
Project videoUnder(const Project &p, double order);

}  // namespace core
