#pragma once
// «Отделить голос от музыки»: что разделять и куда поставить. Фон остаётся на месте звука, голос — на новой дорожке под ним, выключенной.
// Разделённое — ещё один шаг в цепочке обработки клипа, см. edits.h; сам счёт — sound/split.
#include "arrange.h"
#include "edits.h"
#include "files.h"
#include "sequence.h"

namespace core {

const EditStep *splitOf(const Edits &e);           // пусто — не разделён
bool coveredBySplit(const Clip &c, std::int64_t length);          // всё видимое лежит в готовом файле целиком, и после него шагов нет
bool stretchedPast(const Project &was, const Project &now);       // край фона вытянули дальше разделённого: там голос не убран
std::set<std::string> splitsIn(const State &s);    // все файлы разделения проекта и его истории
void sweepSplits(const fs::path &data, const std::set<std::string> &keep, std::int64_t snapshot);
void newPairs(Project &p, const Picked &copies);   // у скопированных вместе фона и голоса — свой общий номер
std::string splitFolder();                         // как называется папка в путях: данные проекта/audio/separated/

enum class SplitCan { Yes, Locked, Compound, Nothing };           // Nothing — это не звук из файла
SplitCan canSplit(const Project &p, const Id &clip);

struct SplitJob {
    std::vector<Clip> was;                         // клип, а при повторном — и его пара
    Media media;
    Edits base;                                    // что было до первого разделения
    Channels channels = Channels::Both;
    int stream = 0;
    Span part;                                     // что разделить: видимое и до 10 с с каждой стороны
    std::string pair;
};
std::optional<SplitJob> splitJob(const Project &p, const Id &clip);

struct SplitFiles { std::string back, voice; };    // пути в папке данных
// Ложь — клип за это время изменили. track — дорожка для голосов: пусто — появится своя, имя — name.
// Громкость, линия, вход и выход, эффекты, «Заглушить клип» остаются у фона; у голоса всё обычное
bool placeSplit(Project &p, const SplitJob &job, const SplitFiles &files, Id &track, const std::string &name);

}  // namespace core
