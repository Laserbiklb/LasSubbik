#pragma once
// Персонажи: кто говорит. Имя, цвет, свой стиль; у реплики — номер персонажа. Глава «Автосубтитры и перевод».
#include "arrange.h"
#include <map>

namespace core {

inline constexpr int kPersonName = 40;             // знаков в имени
// По порядку первого появления; без реплик — в конце, по имени
std::vector<std::shared_ptr<const Person>> persons(const Project &p);
std::map<Id, int> cueCounts(const Project &p);      // у кого сколько реплик, за один проход
int cuesOf(const Project &p, const Id &person);    // сколько реплик, вместе с теми, что в составных клипах
std::shared_ptr<const Person> speakerOf(const Project &p, const Cue &c);
// Имя «Персонаж N» с наименьшим свободным номером, первый незанятый цвет
Id newPerson(Project &p, const std::string &word = "Персонаж");
// Реплики на запертых дорожках не меняются. Пустой person — «Никто»; ложь — менять нечего
bool setSpeaker(Project &p, const Picked &cues, const Id &person);
bool rename(Project &p, const Id &person, const std::string &name);        // пустое не принимается, длинное обрезается
// Правка всего проекта, не вида: реплики есть и внутри составных
void mergePersons(Project &all, const Id &from, const Id &into);           // имя, цвет и стиль — у into
void erasePerson(Project &all, const Id &person);  // реплики остаются без персонажа, вид — прежний

// Цвета на тёмном: клип — 45 % цвета и фон, полоса и точка — 70 % цвета и белый
int personFill(int color);
int personEdge(int color);

}  // namespace core
