#pragma once
// Правка таймлайна мышью: перенос, копия и подрезка клипов, магнит. Каждое движение мыши считается заново от исходной
// версии проекта, поэтому ошибка не копится, а в историю потом ложится один шаг.
#include "tracks.h"
#include <map>
#include <optional>
#include <set>

namespace core {

using Picked = std::set<Id>;                       // выделенные клипы, реплики и маски

struct Piece {                                     // общее у клипа, реплики и маски
    Kind kind = Kind::Clip;
    Id id, track, link, group;
    std::int64_t start = 0, end = 0;
};
std::optional<Piece> pieceOf(const Project &p, const Id &id);
Picked prune(const Project &p, const Picked &s);   // без исчезнувших и тех, что на запертых дорожках
Picked everything(const Project &p);               // Ctrl+A: всё, кроме запертых дорожек
Picked inFrame(const Rows &r, int firstRow, int lastRow, std::int64_t from, std::int64_t to);   // рамка
Picked together(const Project &p, const Picked &s);        // вместе со сцеплёнными и соединёнными; на запертых дорожках остаются на месте

// Магнит: за что цепляются края. Места отсортированы, ближайшее ищется сразу
class Magnet {
public:
    Magnet() = default;
    Magnet(const Project &p, const Picked &except, std::optional<std::int64_t> cursor);
    std::optional<std::int64_t> near_(std::int64_t t, std::int64_t reach) const;
private:
    std::vector<std::int64_t> m_places;
};

struct Arranged {
    Project project;                               // как стало; по нему идёт просмотр
    Rows rows;                                     // что рисовать: пока место новой дорожки только показано, клип — на прежней
    std::optional<std::int64_t> caught;            // за что зацепилось: жёлтая линия
    int line = -1;                                 // новая дорожка встанет выше строки с этим номером; −1 — не нужна
    Picked pieces;                                 // что двигается; у копии — сами копии
    std::optional<std::int64_t> edge;              // подрезка: какой миг показать в просмотре
};

class Move {
public:
    Move(const Project &p, const Rows &rows, const Picked &picked, const Id &grabbed, std::int64_t cursor, Names names = {});
    struct Where {
        std::int64_t by = 0;                       // на сколько уехала мышь
        int row = 0;                               // над какой строкой; −1 — выше всех, число строк и больше — ниже всех
        bool lower = false;                        // в нижней половине строки
        bool copy = false;                         // держат Ctrl
        std::int64_t reach = 0;                    // магнит: с какого расстояния, 0 — выключен
        bool fine = false;                         // одиночный звук — до отсчёта, а не до кадра
    };
    // Место занято — мешающий кусок уходит на свою дорожку; звуку, что едет вместе с видео, тесно — на другую дорожку уходит он сам.
    // Туда совсем нельзя (заперто) — остаётся последнее место, где было можно
    const Arranged &to(const Where &w);
    const Arranged &now() const { return m_now; }
    // Отпустили: переходы без соседа убраны, пустые дорожки — тоже, если не появилась новая
    Project drop() const;
    bool changed() const { return m_changed; }

private:
    struct Try { std::int64_t by; int row; bool own; std::optional<std::int64_t> caught; bool push = false; };        // push — кто мешает, уходит на дорожку ниже
    bool attempt(const Try &t, const Where &w, Arranged &out);
    bool taken(const Id &track, std::int64_t from, std::int64_t to, const Picked &except) const;
    std::int64_t onGrid(std::int64_t by, bool fine) const;
    const Project m_base;
    const Rows m_rows;
    const Names m_names;
    Picked m_all;                                  // двигаются
    std::vector<Piece> m_pieces;                   // они же, взятый — первый
    bool m_copied = false;                         // прошлый раз держали Ctrl
    bool m_single = false, m_exact = false;        // тянут один клип; одиночный звук
    std::int64_t m_first = 0;                      // самое раннее начало
    std::map<Id, Id> m_copies, m_links, m_groups;            // копии получают номера один раз
    Magnet m_magnet, m_magnetCopy;
    Arranged m_now;
    bool m_changed = false, m_moved = false;       // moved — у последней попытки что-то сдвинулось
};

class Trim {
public:
    Trim(const Project &p, const Rows &rows, const Picked &picked, const Id &grabbed, bool left, std::int64_t cursor);
    const Arranged &to(std::int64_t by, std::int64_t reach, bool fine);
    const Arranged &now() const { return m_now; }
    Project drop() const;
    bool changed() const { return m_by != 0; }

private:
    const Project m_base;
    const Rows m_rows;
    const bool m_left;
    std::vector<Piece> m_pieces;                   // взятый — первый
    bool m_exact = false;
    std::int64_t m_low = 0, m_high = 0, m_by = 0;  // на сколько край можно сдвинуть
    Magnet m_magnet;
    Arranged m_now;
};
inline constexpr std::int64_t kShortest = kFlicks / 10;    // подрезка не делает клип короче
// Сдвинуть край: левый или правый. Ключи остаются на своих местах таймлайна, громкость и эффекты — на своих местах файла
void shiftEdge(Project &p, const Id &id, bool left, std::int64_t by);

// Опустевшие после правки дорожки убираются, кроме основных и звуковых с настройками
void tidy(Project &p, const Project &was);
// Видео и его звук разошлись: на сколько кадров звук отстаёт (меньше нуля — спешит). Только разошедшиеся, номер — у видео
std::map<Id, int> apart(const Project &p);

}  // namespace core
