#pragma once
// «Улучшить голос»: что нашлось в записи, что из этого исправить и каким сделать голос. Глава «Улучшить голос» плана.
// В проекте хранятся измерения и выбор человека; сам звук каждый раз считается по ним — sound/better.h
#include "edits.h"
#include "soundplace.h"

namespace core {

enum class Style { Clean, Announcer, Dub, Podcast, Narrator, Trailer };
inline constexpr int kStyles = 6;
enum class Breath { Softer, Cut, Keep };
enum class Cleaner { Light, Gentle, Strong };                  // «Чем чистить»: DPDFNet, MossFormer2, Voice Isolator
enum class Manner { Usual, Whisper, Shout };                   // как говорят: у «Дубляжа» от этого зависит громкость
const char *styleName(Style s);

struct Inhale { Span at; double db = 0; };                     // отсчёты файла; насколько он громче фона, дБ
struct BetterFound {
    bool speech = false;
    double noise = -90;                                        // фон в паузах относительно речи, дБ
    double hum = 0;                                            // 50 или 60 Гц; 1 — просто гудит низ; 0 — нет
    double echo = 0;                                           // за сколько затихает, с; 0 — сухо
    int clipped = 0, clicks = 0;                               // в скольких местах
    double hiss = 0;                                           // «с» и «ш» громче остальной речи, дБ
    double breath = -90;                                       // вдохи относительно речи, дБ
    double lufs = -70, pitch = 120;                            // громкость речи; высота голоса, Гц
    std::array<double, 8> tone{};                              // яркость по полосам kSceneBands, дБ
    Manner manner = Manner::Usual;
    std::shared_ptr<const NoiseProfile> profile;               // шум из пауз
    std::shared_ptr<const std::vector<Inhale>> inhales;
};
bool operator==(const BetterFound &a, const BetterFound &b);

// «Что исправить»
struct BetterFix {
    bool noise = false, echo = false, hum = false, clipped = false, hiss = false, clicks = false, loud = false, breath = false;
    Breath how = Breath::Softer;
    bool operator==(const BetterFix &) const = default;
};
struct BetterUse {
    Style style = Style::Clean;
    std::string own;                                           // имя своего набора; пусто — встроенный
    int strength = 70;                                         // «Сила», до 150
    int clean = 80, tone = 100, density = 100, ess = 100, loudness = 100;      // «Подробнее», %
    BetterFix fix;
    Cleaner cleaner = Cleaner::Light;
    bool cleaned = false;                                      // шум убрала нейросеть: её файл — шаг Clean в edits
    Manner manner = Manner::Usual;
    bool byHand = false;                                       // манеру поправил человек
    BetterFound found;
    double gain = 0;                                           // посчитано на самой записи, дБ
    double volume = 0;                                         // громкость, которую программа поставила до улучшения: вернётся, когда его уберут; 0 — не меняли
    SoundChain lift;                                           // и её эффекты
    bool operator==(const BetterUse &) const = default;
};
using BetterPtr = std::shared_ptr<const BetterUse>;

// Слова рядом с найденным: нет, слабый, заметный, сильный
enum class Amount { None, Weak, Clear, Strong };
Amount noiseAmount(const BetterFound &f);
Amount echoAmount(const BetterFound &f);
Amount loudAmount(const BetterFound &f, Style s, Manner m);     // от нормы для этого варианта
double loudGoal(Style s, Manner m);                            // −14; у «Дубляжа» шёпот −20, крик −11
bool breathy(const BetterFound &f);
bool hissing(const BetterFound &f);
bool clicking(const BetterFound &f, double seconds);
void markShouts(const std::vector<BetterFound *> &track);       // куски одной дорожки: кричат — заметно выше и ярче остальных
BetterFix usualFix(const BetterFound &f, Style s, double seconds);              // что отмечено сразу

struct StyleShape {                                            // числа варианта при «Силе» 100 %, голос около 120 Гц
    double cut = 0;                                            // срез снизу, Гц
    double warm = 0, box = 0, clear = 0, air = 0;              // 150 Гц, 350 Гц, 3,5 кГц, от 10 кГц, дБ
    double density = 0;                                        // дБ
    bool slow = false;
    Place place = Place::Plain;                                // своё помещение
    int room = 0;                                              // и его «Сила»
};
StyleShape styleShape(Style s);
// Поправка тембра по полосам: не больше 12 дБ, и только то, чего записи не хватает до обычной речи с этим характером
std::array<double, 8> styleTone(const BetterUse &u);
double styleDensity(const BetterUse &u);
PlaceUse stylePlace(const BetterUse &u);                       // Plain — нет

Json betterJson(const BetterUse &u);
BetterPtr parseBetter(const Json &j);                          // не разобрано — пусто
// Тот же клип в своих отсчётах: вдохи стоят по времени таймлайна от начала клипа, с его скоростью и направлением
BetterPtr betterOnClip(const Clip &c);
EditStep cleanStep(const Clip &c, const std::string &file, Span at, int amount);        // готовый чистый звук
void putBetter(Clip &c, BetterUse u);                          // поставить; громкость «к −14» от программы уступает место, своя — остаётся
Clip withoutBetter(const Clip &c);                             // запись, какой она была до улучшения
void dropBetter(Clip &c);                                      // «Убрать улучшение»

}  // namespace core
