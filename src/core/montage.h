#pragma once
// Разрез, удаление со сдвигом, подрезка со сдвигом, буфер обмена, «Соединить». Всё — новая версия проекта одним шагом.
#include "arrange.h"
#include <functional>

namespace core {

using TimeMap = std::function<std::int64_t(std::int64_t)>;     // куда уехал миг таймлайна: курсор едет вместе с содержимым

// ---------- Разрез. Видео режется вместе со своим звуком, соединённые «Соединить» — нет
enum class Cut { Done, Close, Nothing };           // Close — слишком близко к краю клипа
Cut cutPiece(Project &p, const Id &id, std::int64_t at, std::vector<Id> *right = nullptr);
// Ctrl+B: выделенные клипы под курсором; ничего не выделено — верхнее видимое видео
Cut cutAt(Project &p, const Picked &picked, std::int64_t at);

// ---------- Удаление
struct EraseRules { bool closeGaps = true, toStart = true; };      // «Закрывать дырки», «Сдвигать к началу»
struct Erased { Project project; std::int64_t shifted = 0; TimeMap moved; };    // shifted — сколько вырезано всего
Erased erase(const Project &p, const Picked &picked, const EraseRules &rules);
// Вырезать время целиком: всё правее съезжает влево, лежавшее внутри уходит, края подрезаются
void removeTime(Project &p, std::int64_t from, std::int64_t to);

// ---------- Подрезка с Shift: всё правее края едет вместе с ним
class Ripple {
public:
    Ripple(const Project &p, const Rows &rows, const Id &grabbed, bool left, std::int64_t cursor);
    const Arranged &to(std::int64_t by, std::int64_t reach);
    const Arranged &now() const { return m_now; }
    Project drop() const;
    bool changed() const { return m_by != 0; }
    std::int64_t moved(std::int64_t t) const;

private:
    const Project m_base;
    const Rows m_rows;
    const bool m_left;
    std::vector<Piece> m_pieces;                   // взятый — первый
    std::int64_t m_edge = 0, m_low = 0, m_high = 0, m_by = 0;
    Magnet m_magnet;
    Arranged m_now;
};

// ---------- Буфер обмена: кусок проекта со своими файлами и дорожками. Переживает открытие другого проекта
struct Clipboard {
    Project part;
    std::int64_t start = 0;                        // самое раннее начало
    bool empty() const;
};
Clipboard copyOut(const Project &p, const Picked &picked);
struct Pasted { Project project; Picked pieces; };
// Взаимное положение сохраняется; место занято на всех дорожках вида — появится новая
Pasted pasteIn(const Project &p, const Clipboard &c, std::int64_t at, const Names &names = {}, bool above = false);      // above — не ниже своей дорожки: копию не должно закрыть видео
Pasted duplicate(const Project &p, const Picked &picked, const Names &names = {});     // встык за выделенным

// ---------- «Соединить» и «Разъединить»
bool canGroup(const Project &p, const Picked &picked);             // есть что соединить
bool canUngroup(const Project &p, const Picked &picked);
void group(Project &p, const Picked &picked);
void ungroup(Project &p, const Picked &picked);                    // убирает и соединение, и сцепку со звуком
void settleLinks(Project &p);                      // и у пары видео со звуком: половины больше нет
// Начало и конец маски, рисунка, картинки или реплики числом. carry — кусок едет целиком вместе с ключами, иначе двигаются его края.
// Место на дорожке занято — кусок уходит на другую своего вида. Ложь — ничего не изменилось
bool timePiece(Project &p, const Id &id, std::int64_t start, std::int64_t end, bool carry, const Names &names = {});
bool wholeFilm(Project &p, const Id &id, const Names &names = {});         // от начала ролика до конца
void settleGroups(Project &p);                     // в группе остался один — метка снимается

}  // namespace core
