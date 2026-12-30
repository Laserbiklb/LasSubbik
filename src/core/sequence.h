#pragma once
// Что стоит на таймлайне: сетка кадров, длина ролика, что видно и слышно в этот миг, куда встают новые файлы.
#include "project.h"
#include <span>
#include <string>
#include <vector>

namespace core {

enum class MediaType { Video, Audio, Image, Cube, Compound };
enum class TrackType { Video, Audio, Subs, Image, Mask, Drawing, Mark };
inline constexpr int kMarkHeight = 18;                     // её высота сначала
inline constexpr Id kMarkTrack{0x6d61726b, 3};     // узкая дорожка водяного знака: одна на ролик и есть, пока он включён, см. decor.h
int rankOf(int type);                              // место группы сверху вниз: субтитры, водяной знак, картинки, рисунки, маски, видео, звук

// Сетка кадров проекта всегда начинается с нуля. Время кадра считается от его номера: ошибка не копится.
struct Grid {
    std::int64_t num = 30, den = 1, shift = 0;    // shift — когда начинается нулевой кадр: у отрезка с другой частотой он не на границе кадра
    explicit Grid(const Project &p) : num(p.settings()->fpsNum), den(p.settings()->fpsDen) {}
    Grid(std::int64_t n, std::int64_t d, std::int64_t from = 0) : num(n), den(d), shift(from) {}
    std::int64_t time(std::int64_t frame) const;
    std::int64_t frame(std::int64_t time) const;   // кадр, который виден в этот миг
    std::int64_t nearest(std::int64_t time) const; // номер ближайшего кадра
    std::int64_t snap(std::int64_t t) const { return time(nearest(t)); }
};

// 29,87 с телефона → 29,97: ближайшая из стандартных частот
void standardFps(std::int64_t num, std::int64_t den, std::int64_t &outNum, std::int64_t &outDen);

std::int64_t projectEnd(const Project &p);         // конец последнего клипа, реплики или маски

struct Layer {
    std::shared_ptr<const Clip> clip;
    std::shared_ptr<const Media> media;
    std::int64_t at = 0;                           // время внутри файла
    std::int64_t from = 0, to = 0;                 // когда клип виден: с переходами — дольше самого клипа
    int join = -1;                                 // идёт переход JoinType (+ 64 × сторона): этот клип и следующий в списке. У правого — −1
    double part = 0;                               // доля перехода
};
// Время внутри файла для этого мига таймлайна. У идущего назад виден последний кадр, чьё время строго раньше
std::int64_t insideFile(const Clip &c, std::int64_t time);
std::int64_t pieceEnd(const Clip &c);              // конец куска в файле

// Место клипа в кадре на этот миг, с ключами
struct Placement {
    double size = 1, turn = 0, x = 0, y = 0, opacity = 1, left = 0, right = 0, top = 0, bottom = 0;
    bool operator==(const Placement &) const = default;
};
Placement placementAt(const Clip &c, std::int64_t time);
// Настройки места: size, turn, place (вбок и вниз вместе), opacity, left, right, top, bottom
Value clipValue(const Clip &c, const std::string &name);        // без ключей
void setClipValue(Clip &c, const std::string &name, const Value &v);
Limits clipLimits(const std::string &name);
Limits clipLimits(const Clip &c, const std::string &name);      // и у настроек эффектов: «fx3.contrast», цвет — «fx3.color»

// Эффекты клипа. Правка места и настроек — теми же clipValue, setClipValue и ключами
Effect *effectOf(Clip &c, int id);
int addEffect(Clip &c, EffectType type, const Id &file = {});   // вниз стопки; номер или 0 — их уже 16
void dropEffect(Clip &c, int id);                                // вместе с ключами
void resetEffect(Clip &c, int id);                               // «Вернуть как было»: числа обычные, ключей нет
bool moveEffect(Clip &c, int id, int to);                        // на какое место, с нуля
struct EffectCopy { Effect effect; Keys keys; };                 // для буфера обмена
EffectCopy copyEffect(const Clip &c, int id);
int pasteEffect(Clip &c, const EffectCopy &from);
// Что считать в этот миг, с ключами. Выключенных и ничего не меняющих нет. frame — номер кадра от начала клипа, для шума
struct EffectNow { Effect effect; std::int64_t frame = 0; bool operator==(const EffectNow &) const = default; };
std::vector<EffectNow> effectsAt(const Clip &c, std::int64_t time, const Grid &g);
using ClipList = std::vector<std::shared_ptr<const Clip>>;
std::vector<Layer> layersAt(const Project &p, std::int64_t time, const ClipList *only = nullptr);  // видео и картинки, снизу вверх
std::vector<Layer> soundsIn(const Project &p, std::int64_t from, std::int64_t to, bool muted = false);  // звучащие клипы отрезка; muted — и с выключенных дорожек, для их индикаторов

// Файл, который добавляют. Сведения прочитаны заранее.
// Слой Photoshop: где он на своём листе. Все слои одного листа идут подряд, нижний — первый
struct Sheet {
    int number = 0;                                // который по счёту лист; 0 — это не слой
    std::string name;
    int width = 0, height = 0, left = 0, top = 0;  // лист и место слоя на нём
    double opacity = 1;
    bool hidden = false;
};
struct NewFile {
    Media media;                                   // без номера
    std::int64_t fpsNum = 0, fpsDen = 1;
    int width = 0, height = 0;                     // как видно
    bool sound = false;                            // у видео есть звук
    Sheet sheet;
    bool frames = false;                           // папка кадров: своей частоты нет, встаёт кадр в кадр проекта
};
struct Names { std::string video = "Видео", audio = "Аудио", image = "Картинки", subs = "Субтитры", masks = "Маски", drawings = "Рисунки"; const std::string &of(TrackType t) const;
    std::function<Project(Project, int width, int height)> frame;      // первое видео меняет размер кадра: что уже стоит, встаёт на место, см. reframe.h
};
// Новая дорожка: наверх своей группы, звуковая — вниз
Id addTrack(Project &p, TrackType type, const std::string &name, bool main = false);
struct Added {
    Project project;
    std::vector<Id> clips;                         // новые клипы, без сцеплённого звука
    std::int64_t start = 0;                        // начало первого
};
// Видео — подряд в конец нижней видеодорожки, звук — от курсора на свободную, картинка — от курсора на 5 секунд.
// Несколько звуков или картинок сразу встают друг за другом
Added addFiles(Project p, std::span<const NewFile> files, std::int64_t cursor, const Names &names = {});
// Бросили на таймлайн: подряд от этого места; первая подходящая — дорожка под мышью, занята — другая того же вида
struct DropAt { std::int64_t at = 0; Id track; };
Added addFilesAt(Project p, std::span<const NewFile> files, const DropAt &where, const Names &names = {});

}  // namespace core
