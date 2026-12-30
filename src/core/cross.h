#pragma once
// Перекрёстное затухание: у двух кусков звука встык один стихает, пока другой нарастает. Записано у левого, как переход видео,
// и стоит посередине стыка; за своим краем кусок доигрывает то, что в файле дальше. Глава «Решения для 2.0.4».
#include "sequence.h"
#include <map>
#include <memory>
#include <optional>

namespace core {

inline constexpr int kHush = 1;                                           // joinType «Через тишину»: первый стихает до конца, потом начинается второй
struct Cross { Id left, right; std::int64_t at = 0, length = 0; bool hush = false; };         // at — стык, length — всё вместе, поровну в обе стороны
std::optional<Cross> crossOf(const Project &p, const Clip &left);          // пусто — нет или больше не годится
std::optional<Cross> crossAt(const Project &p, const Clip &c, bool out);   // у этого края куска, с какой бы стороны он ни стоял
std::shared_ptr<const Clip> touching(const Project &p, const Clip &c, bool out);       // звук встык с этой стороны
std::int64_t crossRoom(const Project &p, const Clip &left, const Clip &right, bool hush = false);         // самое длинное: столько звука в файлах за краями
bool setCross(Project &p, const Id &left, std::int64_t length, std::optional<bool> hush = {});            // длина подгоняется; ложь — нельзя
// Кусок положили краем на соседний: наложение становится перекрёстным затуханием. Ложь — один внутри другого или не касаются
bool crossOver(Project &p, const Id &a, const Id &b);
// Куски, что звучат вместе с соседями: длиннее на половину затухания с каждой стороны. Остальных здесь нет
std::map<Id, std::shared_ptr<const Clip>> heardWider(const Project &p);

}  // namespace core
