#pragma once
// Кто говорит: чьё слово, чья реплика, какой голос уже знаком. Сами участки речи и отпечатки голоса приходят от нейросети
// или от сервиса. Глава «Автосубтитры и перевод», раздел «Кто говорит».
#include "autosubs.h"
#include "person.h"
#include <map>

namespace core {

struct Turn { std::int64_t from = 0, to = 0; int who = -1; };              // время таймлайна; участки не перекрываются
using Print = std::vector<float>;                  // отпечаток голоса
inline constexpr double kSameVoice = .6;           // дальше этого — другой человек; то же число, что у группировки

int whoSpeaks(const std::vector<Turn> &turns, std::int64_t from, std::int64_t to);      // кто говорит здесь дольше всех; −1 — никто
// Слову — тот, чей участок дольше его перекрывает, иначе ближайший не дальше полсекунды
void giveTurns(std::vector<HeardWord> &words, const std::vector<Turn> &turns);

double apart(const Print &a, const Print &b);      // 0 — один голос, 2 — противоположные
std::vector<Print> printsOf(const Person &p);
void addPrint(Person &p, const Print &print);
// Какие голоса уже есть среди персонажей. Один отпечаток достаётся одному голосу — самому похожему
std::map<int, Id> sameVoices(const Project &p, const std::map<int, Print> &prints);
// То же без отпечатков: чьи прежние реплики дольше всего звучат в те же моменты
std::map<int, Id> sameTimes(const Project &p, const std::vector<HeardCue> &cues);
// Персонажам без отпечатка — посчитанный по звуку их реплик
void learnVoices(Project &p, const std::map<Id, Print> &known);
// Незнакомые становятся новыми персонажами по порядку появления; order — голоса по времени, −1 пропускается
std::map<int, Id> castFor(Project &p, const std::vector<int> &order, std::map<int, Id> known, const std::map<int, Print> &prints = {}, const std::string &word = "Персонаж");

// Готовые субтитры: текст и время не меняются. Запертые и назначенные вручную пропускаются
struct ReadyCue { Id id; std::int64_t from = 0, to = 0; };
std::vector<ReadyCue> readyCues(const Project &p);
struct GivenVoices { int cues = 0, people = 0, changed = 0; };     // у скольких реплик теперь известно, кто говорит, сколько их, говорящих, и у скольких реплик говорящий стал другим
// was — реплики, как были в начале: удалённые и сдвинутые с тех пор не трогаются
GivenVoices giveVoices(Project &p, const std::vector<ReadyCue> &was, const std::vector<Turn> &turns, const std::map<int, Print> &prints, const std::string &word = "Персонаж");

}  // namespace core
