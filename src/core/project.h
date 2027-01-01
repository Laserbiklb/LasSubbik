#pragma once
// Данные проекта. Проект — неизменяемая версия: копия стоит как копия нескольких указателей,
// поэтому просмотр, рендер и сохранение берут себе версию и читают её без замков.
#include "anim.h"
#include "better.h"
#include "edits.h"
#include "effect.h"
#include "id.h"
#include "json.h"
#include "level.h"
#include "soundfx.h"
#include "soundplace.h"
#include <array>
#include <compare>
#include <functional>
#include <memory>

namespace core {

// Время — целое число «фликов»
inline constexpr std::int64_t kFlicks = 705'600'000;

// Поля объекта: одно описание и для записи, и для чтения. Нет поля в файле — остаётся обычное значение,
// поэтому новые поля добавляются без переделки старых проектов.
struct Stroke;
class Fields {
public:
    explicit Fields(Json &out) : m_out(&out) {}
    explicit Fields(const Json &in) : m_in(&in) {}
    void operator()(const char *name, std::string &v);
    void operator()(const char *name, std::int64_t &v);
    void operator()(const char *name, int &v);
    void operator()(const char *name, double &v);
    void operator()(const char *name, bool &v);
    void operator()(const char *name, Id &v);
    void operator()(const char *name, Json &v);
    void operator()(const char *name, Keys &v);
    void operator()(const char *name, std::vector<Effect> &v);
    void operator()(const char *name, Levels &v);
    void operator()(const char *name, SoundChain &v);
    void operator()(const char *name, Edits &v);
    void operator()(const char *name, PlaceUse &v);       // обычное в файл не пишется
    void operator()(const char *name, VoiceUse &v);
    void operator()(const char *name, BetterPtr &v);
    void operator()(const char *name, std::shared_ptr<const std::vector<Stroke>> &v);

private:
    Json *m_out = nullptr;
    const Json *m_in = nullptr;
};

enum class Kind { Settings, Media, Track, Clip, Cue, Mask, Marker, Person, Drawing };
inline constexpr int kKinds = 9;
const char *kindName(Kind k);                 // имя таблицы в файле
bool kindFromName(std::string_view s, Kind &k);

struct Object {
    Id id;
    virtual ~Object() = default;
    virtual Kind kind() const = 0;
    virtual void fields(Fields &f) = 0;
    Json json() const;
};
using ObjectPtr = std::shared_ptr<const Object>;
ObjectPtr readObject(Kind k, const Json &j);  // пусто — запись испорчена

// Настройки проекта: один объект с постоянным номером
struct ProjectSettings : Object {
    static constexpr Kind kKind = Kind::Settings;
    static constexpr Id kId{0, 1};
    int width = 1920, height = 1080;
    std::int64_t fpsNum = 30, fpsDen = 1;
    bool sized = false, rated = false;        // размер и частоту выбрал человек: первое видео их не меняет
    double volume = 1;                        // громкость общего выхода
    SoundChain sounds;                        // эффекты общего выхода
    Json subs;                                // общий вид субтитров, см. cuestyle.h; пусто — исходный
    Json mark, cover;                         // водяной знак и обложка, см. decor.h; пусто — ещё не трогали
    std::int64_t rangeIn = -1, rangeOut = -1; // отрезок для рендера; −1 — край не задан
    ProjectSettings() { id = kId; }
    Kind kind() const override { return kKind; }
    void fields(Fields &f) override;
};
struct Media : Object {  // файл: видео, звук, картинка
    static constexpr Kind kKind = Kind::Media;
    int type = 0;                             // 0 видео, 1 звук, 2 картинка, 3 .cube, 4 составной клип
    std::string name;                         // у составного; у файла имя — в пути
    std::string path, relative, print;        // print — короткий отпечаток
    std::int64_t size = 0, duration = 0;
    Id source;                                // картинка без фона: с какой вырезана, см. cutout.h
    std::string taken;                        // отпечаток той картинки, когда вырезали
    Kind kind() const override { return kKind; }
    void fields(Fields &f) override;
};
struct Ducking {            // «Тише под речь», см. duck.h
    Id under;                                 // под какую дорожку; пусто — нет
    double by = -12;                          // дБ
    int fall = 250, rise = 800, sense = 50, pause = 400;   // «Быстрота» и «Возврат», мс; «Чуткость», %; «Паузы до», мс
    bool operator==(const Ducking &) const = default;
};
struct Track : Object {
    static constexpr Kind kKind = Kind::Track;
    Id inside;                                // лежит внутри этого составного; пусто — в самом ролике, см. compound.h
    Id origin;                                // внутри составного: с какой дорожки ушли клипы
    int type = 0;                             // 0 видео, 1 звук, 2 субтитры, 3 картинки, 4 маски, 5 рисунки, 6 водяной знак
    std::string name, given;                  // given — имя от программы, если человек дал своё
    double order = 0, volume = 1;
    int height = 0;                           // 0 — обычная
    bool visible = true, locked = false, muted = false;
    bool solo = false;                        // «только эта»: лишь для прослушивания
    int balance = 0;                          // до 2.0.4; при открытии переходит кускам эффектом, сам не звучит
    SoundChain sounds;                        // эффекты звука дорожки
    Ducking duck;
    PlaceUse place;                           // «Где звучит», см. soundplace.h
    VoiceUse voice;                           // «Чей голос»
    bool main = false;                        // основная своего вида: сама не убирается
    Kind kind() const override { return kKind; }
    void fields(Fields &f) override;
};
// «Что в звуке»: от этого зависит только, какие кнопки видны во вкладке «Звук». Auto — человек не выбирал
enum class SoundKind { Auto, Voice, Music, Sounds, Mix };
struct Clip : Object {
    static constexpr Kind kKind = Kind::Clip;
    Id inside, track, media, link;                    // link — общий номер видео и его звука
    Id group;                                 // «Соединить»: общий номер соединённых клипов, реплик и масок
    std::int64_t start = 0, length = 0;
    // Кусок файла: от in до out. out = 0 — скорость не меняли, конец считается по длине. Подрезка меняет и in, и out:
    // у идущего назад левый край — это out
    std::int64_t in = 0, out = 0;
    std::int64_t speedNum = 1, speedDen = 1;  // точная скорость дробью
    bool reversed = false, keepPitch = true;  // keepPitch — «Не менять высоту голоса»
    // Звук, см. level.h
    double volume = 1;
    Levels levels;                            // точки линии громкости
    SoundChain sounds;                        // эффекты звука клипа
    std::int64_t fadeIn = 0, fadeOut = 0;     // вход и выход
    Fade fadeInShape = Fade::Smooth, fadeOutShape = Fade::Smooth;
    Channels channels = Channels::Both;
    Edits edits;                              // разовые эффекты, по порядку
    int stream = 0;                           // «В файле»: какая по счёту звуковая дорожка файла, с 1; 0 — главная
    bool off = false;                         // «Выключить клип»
    SoundKind content = SoundKind::Auto;      // «Что в звуке»
    PlaceUse place;                           // «Где звучит», см. soundplace.h
    VoiceUse voice;                           // «Чей голос»
    std::int64_t placeJoint = kUsualJoint;    // длина перехода места к клипу справа
    BetterPtr better;                         // «Улучшить голос», см. better.h; пусто — нет
    Json bind;                                // у картинки: привязка к маске, см. lead.h
    double fitted = 0;                        // эту громкость поставила программа при добавлении файла; 0 — нет
    Id fit;                                   // ждёт измерения: номер импорта, см. fitmark.h
    // Место в кадре. У каждой настройки могут быть ключи, см. placementAt
    double size = 1;                          // 1 — «Целиком»
    double turn = 0, x = 0, y = 0, opacity = 1;
    double left = 0, right = 0, top = 0, bottom = 0;   // обрезка, доли сторон
    std::vector<Effect> effects;              // сверху вниз
    Json look;                                // оформление картинки, см. picturelook.h; пусто — нет
    Id joinTo;                                // переход к клипу справа, см. join.h
    int joinSide = 0;                         // куда движется, JoinSide
    int joinType = 0;
    std::int64_t joinLength = 0;
    Keys keys;
    Kind kind() const override { return kKind; }
    void fields(Fields &f) override;
};
struct Cue : Object {  // реплика
    static constexpr Kind kKind = Kind::Cue;
    Id inside, track, group;
    std::int64_t start = 0, end = 0;
    std::string text, original;
    Id speaker;                               // персонаж, см. person.h
    bool byHand = false;                      // персонажа выбрал человек: программа его не меняет
    Json words;                               // оформление слов, см. richtext.h; text — буквы как видны, без разметки
    Json originalWords;                       // то же у оригинала: повторный перевод начинается с него
    Json style;                               // только своё, остальное — от общего вида
    Json bind;                                // привязка к маске, см. lead.h
    Keys keys;
    Kind kind() const override { return kKind; }
    void fields(Fields &f) override;
};
struct Block : Object {                      // общее у масок и рисунков: место на таймлайне
    Id inside, track, group;
    std::int64_t start = 0, end = 0;
    Keys keys;
    Json bind;                                // привязка к маске, см. lead.h
};
struct Mask : Block {
    static constexpr Kind kKind = Kind::Mask;
    Json shape, fill;
    Kind kind() const override { return kKind; }
    void fields(Fields &f) override;
};
// Штрих карандаша, см. drawing.h. Место — в долях кадра, толщина — для кадра с меньшей стороной 1080
struct Dot { double x = 0, y = 0, press = 1; bool operator==(const Dot &) const = default; };
struct Stroke {
    std::string color = "#101010";            // #RRGGBB или #RRGGBBAA
    double width = 10;
    bool fill = false, sharp = false;         // залита; острые углы
    int mark = 0;                             // части одной фигуры или одного штриха ложатся одним слоем; 0 — сам по себе
    std::vector<Dot> dots;
    bool operator==(const Stroke &) const = default;
};
using Strokes = std::vector<Stroke>;
struct Drawing : Block {                     // рисунок; ключей у него не бывает
    static constexpr Kind kKind = Kind::Drawing;
    std::string name;
    std::shared_ptr<const Strokes> strokes = std::make_shared<const Strokes>();
    Kind kind() const override { return kKind; }
    void fields(Fields &f) override;
};
struct Person : Object {  // персонаж: общий у ролика и всех составных клипов
    static constexpr Kind kKind = Kind::Person;
    std::string name;
    int color = 0xC2410C;
    Json style;                               // свой стиль; пусто — общий
    Json voice;                               // отпечатки голоса
    Kind kind() const override { return kKind; }
    void fields(Fields &f) override;
};
struct Marker : Object {
    static constexpr Kind kKind = Kind::Marker;
    Id inside;
    std::int64_t time = 0;
    std::string name;
    int color = 0;
    Kind kind() const override { return kKind; }
    void fields(Fields &f) override;
};

// Объекты одного вида. Правка копирует только одну корзинку из 256.
class Table {
public:
    ObjectPtr find(const Id &id) const;
    void put(ObjectPtr o);
    bool erase(const Id &id);
    std::size_t size() const { return m_size; }
    bool shared(const Table &o) const { return m_root == o.m_root; }      // та же самая таблица, сравнивать нечего
    void each(const std::function<void(const ObjectPtr &)> &f) const;
    // Чем вторая версия отличается от первой; одинаковые корзинки пропускаются сразу
    static void diff(const Table &from, const Table &to, const std::function<void(const ObjectPtr &, const ObjectPtr &)> &f);

private:
    using Bucket = std::vector<ObjectPtr>;    // по порядку номеров
    using Root = std::array<std::shared_ptr<const Bucket>, 256>;
    template <class T> static std::shared_ptr<T> own(std::shared_ptr<const T> &p);
    std::shared_ptr<const Root> m_root;
    std::size_t m_size = 0;
};

class Whole;
class Project {
public:
    // Если есть составные клипы, это вид: только ролик или только то, что внутри одного из них (at). whole — всё целиком
    std::shared_ptr<const Whole> whole;
    Id at;
    Project();                                // пустой, с обычными настройками
    const Table &table(Kind k) const { return m_tables[int(k)]; }
    template <class T> std::shared_ptr<const T> get(const Id &id) const { return std::static_pointer_cast<const T>(table(T::kKind).find(id)); }
    template <class T, class F> void each(F f) const { table(T::kKind).each([&](const ObjectPtr &o) { f(static_cast<const T &>(*o)); }); }
    std::shared_ptr<const ProjectSettings> settings() const { return get<ProjectSettings>(ProjectSettings::kId); }

    template <class T> void put(T v) { putObject(std::make_shared<const T>(std::move(v))); }
    template <class T> void erase(const Id &id) { m_tables[int(T::kKind)].erase(id); }
    void putObject(ObjectPtr o) { const int k = int(o->kind()); m_tables[k].put(std::move(o)); }
    void eraseObject(Kind k, const Id &id) { m_tables[int(k)].erase(id); }
    bool hasContent() const;                  // есть что-нибудь, кроме настроек

private:
    std::array<Table, kKinds> m_tables;
};

struct Change { Kind kind; ObjectPtr before, after; };
std::vector<Change> diff(const Project &from, const Project &to, bool pieces = true);      // pieces = false — куски сравнивать по указателю: быстрее, но записанное тем же попадает в список
void apply(Project &p, const std::vector<Change> &c, bool back);
// Другая частота кадров: клипы, реплики, маски, их ключи и маркеры встают на ближайший кадр новой сетки
Project withFps(Project p, std::int64_t num, std::int64_t den);
bool same(const Project &a, const Project &b);  // по содержанию

}  // namespace core
