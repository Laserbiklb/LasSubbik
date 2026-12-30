#pragma once
// Составной клип: несколько клипов как один. Содержимое лежит в том же проекте с пометкой inside, сам он — «файл» вида Compound.
// Таймлайн, просмотр и правки всегда видят одно: весь ролик или то, что внутри. Это «вид» — обычный проект.
#include "arrange.h"
#include <mutex>

namespace core {

// Всё целиком, на что смотрит вид. Содержимое составных раскладывается один раз и дальше берётся готовым
class Whole {
public:
    explicit Whole(Project p) : project(std::move(p)) {}
    const Project project;
    std::shared_ptr<const Project> content(const std::shared_ptr<const Whole> &me, const Id &media) const;

private:
    mutable std::mutex m_lock;
    mutable std::map<Id, std::shared_ptr<const Project>> m_ready;
};

bool isCompound(const Media &m);
bool isCompound(const Project &p, const Clip &c);
Project viewOf(const Project &all, const Id &at = {});     // at пусто — весь ролик
Project wholeOf(const Project &view);                      // и обратно: всё целиком вместе с правками вида
// Что внутри составного; пусто — такого нет или он глубже 16 уровней
std::shared_ptr<const Project> contentOf(const Project &view, const Id &media);
// Весь ролик вместе с содержимым составных как один плоский проект: только чтобы найти, какие файлы и эффекты нужны
Project everythingOf(const Project &view);
bool soundInside(const Project &view, const Id &media);     // есть ли внутри звук, на любой глубине
bool holds(const Project &view, const Id &media, const Id &inner);     // внутри media, на любой глубине, лежит inner — или это он сам

// Вид, который обновляется вслед за проектом: правка одного клипа не раскладывает всё заново
class Viewer {
public:
    const Project &look(const Project &all, const Id &at);

private:
    Project m_all, m_view;
    Id m_at;
    bool m_fresh = true;
};

struct Compounded {
    Project project;                                       // пустой clip — сворачивать нечего
    Id clip;
    std::vector<std::pair<std::string, std::string>> parted;       bool rides = false;      // «Ехать за маской» разорвано: маска и то, что едет, теперь в разных местах
    // parted: дорожка больше не тихнет под эту: они теперь в разных местах
};
// Alt+G. name — «Составной»: номер добавится сам
Compounded compound(const Project &view, const Picked &picked, const std::string &name, const Names &names = {});

struct Unpacked {
    enum class Result { Done, Nothing, Fast, Slow } result = Result::Nothing;      // у клипа внутри вышла бы скорость больше 10× или меньше 0,1×
    Project project;
    Picked pieces;
    bool plain = false;                                    // место в кадре, эффекты, ключи и переход самого составного тоже пропали
    bool lost = false;                                     // «Настройки звука составного клипа не перенесены.»
};
Unpacked unpack(const Project &view, const Id &clip, const Names &names = {});
bool renameCompound(Project &view, const Id &media, const std::string &name);      // пустое и то же самое — ложь

// Клип изнутри так, будто он лежит снаружи: время и скорость — внешние. Доли кадра не округляются
Clip carried(const Clip &inner, const Clip &outer);
// Какой кадр внутри виден в этот миг; дальше края содержимого стоит крайний
std::int64_t innerFrame(const Clip &c, const Project &content, const Grid &g, std::int64_t time);
std::int64_t outside(const Clip &outer, std::int64_t inner);           // миг внутри — когда он снаружи

}  // namespace core
