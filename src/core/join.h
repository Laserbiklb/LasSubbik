#pragma once
// Переход между двумя видео встык. Записан у левого клипа, стоит посередине стыка; длина ролика от него не меняется.
#include "sequence.h"
#include <optional>

namespace core {

// Растворение, Через чёрный, Сдвиг, Шторка, Через белый, Размытие, Приближение, Отдаление, Поворот, Круг, Часы, Жалюзи, Мозаика, Помехи, Рывок, Листание
enum class JoinType { Dissolve, Black, Slide, Wipe, White, Blur, ZoomIn, ZoomOut, Turn, Circle, Clock, Blinds, Mosaic, Glitch, Whip, Page };
inline constexpr int kJoins = 16;
enum class JoinSide { Right, Left, Down, Up };            // куда движется
bool sided(JoinType t);                                   // у каких есть сторона
JoinSide usualSide(JoinType t);

std::shared_ptr<const Clip> nextTo(const Project &p, const Clip &c);   // видео встык справа на той же дорожке
std::int64_t joinLimit(const Project &p, const Clip &left, const Clip &right);   // самый длинный; 0 — не помещается
// Кадры проекта, которые занимает переход; пусто — его нет или он больше не годится
struct JoinSpan { std::int64_t from = 0, count = 0; std::shared_ptr<const Clip> right; explicit operator bool() const { return count > 0; } };
JoinSpan joinSpan(const Project &p, const Clip &left);

// Сколько времени на экране стоит крайний кадр: у левого — в конце, у правого — в начале. В файле дальше ничего нет
struct JoinStill { std::int64_t left = 0, right = 0; };
JoinStill joinStill(const Project &p, const Clip &left, const JoinSpan &s);

// Поставить или поменять; длина подгоняется под пределы. Ложь — нельзя: нет соседа, заперта дорожка, клип короток
bool setJoin(Project &p, const Id &left, JoinType type, std::int64_t length = kFlicks / 2, std::optional<JoinSide> side = {});      // сторона не названа — прежняя, у другого вида — обычная
void dropJoin(Project &p, const Id &left);
// После правки таймлайна: соседа больше нет или появилась дырка — перехода нет, клип стал короче — укорачивается
void settleJoins(Project &p);

}  // namespace core
