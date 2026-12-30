#pragma once
// Свой вид выделенных букв: поверх вида реплики — только то, что у них другое. Глава «Решения для 2.0.4».
// Буквам не бывает своего места, анимации, изгиба, расстояний, фона и потёртости: это — у всей надписи.
#include "cuestyle.h"
#include "richtext.h"

namespace core {

CueStyle letterStyle(const CueStyle &line, const WordLook &k);                         // как буквы выглядят на самом деле
void setLetterStyle(WordLook &k, const CueStyle &line, const CueStyle &to);            // записать отличия
bool ownGradient(const WordLook &k);                                                   // градиент — свой, а не строки
// Правка букв from…to, байты: f видит их вид целиком. Ложь — ничего не изменилось
bool restyleLetters(Project &p, const Id &cue, std::size_t from, std::size_t to, const CueStyle &line, const Restyle &f);
bool relook(Project &p, const Id &cue, std::size_t from, std::size_t to, const std::function<void(WordLook &)> &f);      // черта, маркер
void plainLetters(Project &p, const Id &cue, std::size_t from, std::size_t to);        // вид — снова как у строки
RichText richOf(const Cue &c);

}  // namespace core
