#pragma once
// На весь ролик: водяной знак и обложка. Глава «Рисунки, картинки, оформление» и «Вкладка «Оформление»».
#include "cuestyle.h"
#include "files.h"
#include "history.h"
#include <set>

namespace core {

struct WaterMark {
    bool on = false;
    std::string text;
    CueStyle style;                                // исходный — markStyle
    bool corners = false;                          // «Из угла в угол»
    Json bind;                                     // привязка к маске, см. lead.h
    int seconds = 10;                              // сколько стоит в одном углу
    bool hidden = false;                           // у его дорожки закрыт глаз
    bool operator==(const WaterMark &m) const { return on == m.on && text == m.text && style == m.style && bind.dump() == m.bind.dump() && corners == m.corners && seconds == m.seconds; }
    bool seen() const;                             // включён, виден, и текст не пустой
};
CueStyle markStyle();
WaterMark markOf(const Project &p);
void setMark(Project &p, const WaterMark &m);       // вместе с его дорожкой: включён — есть, выключен — нет
inline constexpr double kOnTop = -1e300;
double markLane(const Project &p);                         // место его дорожки: что выше неё, закрывает знак, что ниже — закрывает он; дорожки нет — поверх всего
// Первое включение ставит знак вправо, если его ещё не двигали
void turnMark(Project &p, bool on);

// Знак — та же надпись: проект из неё одной, чтобы мышь и панель работали с ней, как с репликой
inline constexpr Id kMark{0x6d61726b, 1};
Project markStage(const Project &p, const WaterMark &m);
WaterMark markFrom(const Project &stage, WaterMark m);      // и обратно: новое оформление

// Где стоит знак на этом кадре: который по счёту угол и сколько в нём пробыл, мс
struct MarkSlot { int corner = -1; double at = 0, length = 0; };           // угол: 0 правый нижний, 1 левый нижний, 2 левый верхний, 3 правый верхний; −1 — на своём месте
MarkSlot markSlot(const WaterMark &m, std::int64_t time, std::int64_t end);

struct Cover {
    bool on = false;
    Id media;                                      // файл картинки: лежит среди файлов проекта, пропал — ищется вместе с ними
    bool own = false;                              // «своя картинка», а не кадр из ролика
    bool operator==(const Cover &) const = default;
};
Cover coverOf(const Project &p);
void setCover(Project &p, const Cover &c);
// Файлы обложек в папке данных: какие нужны проекту или его истории, и уборка остальных
std::set<std::string> coversIn(const State &s);
void sweepCovers(const fs::path &data, const std::set<std::string> &keep, std::int64_t snapshot);
std::string freeCover(const fs::path &data, const std::string &name);        // cover_frame, cover_gpt → «cover_frame_3.png»
void putCover(Project &p, const Media &file, bool own);     // поставить картинку и включить; прежний файл больше не нужен — уходит

}  // namespace core
