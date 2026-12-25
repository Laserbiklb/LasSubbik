#pragma once
// На весь ролик: водяной знак и обложка. Глава «Рисунки, картинки, оформление» и «Вкладка «Оформление»».
#include "cuestyle.h"

namespace core {

struct WaterMark {
    bool on = false;
    std::string text;
    CueStyle style;                                // исходный — markStyle
    bool corners = false;                          // «Из угла в угол»
    int seconds = 10;                              // сколько стоит в одном углу
    bool operator==(const WaterMark &) const = default;
    bool seen() const;                             // включён, и текст не пустой
};
CueStyle markStyle();
WaterMark markOf(const Project &p);
void setMark(Project &p, const WaterMark &m);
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
void putCover(Project &p, const Media &file, bool own);     // поставить картинку и включить; прежний файл больше не нужен — уходит

}  // namespace core
