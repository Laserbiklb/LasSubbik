#pragma once
// Текст реплики с оформлением слов. Буквы хранятся как видны, без разметки; оформление — отдельно, местами.
#include "json.h"
#include <string>
#include <string_view>
#include <vector>

namespace core {

struct WordLook {
    bool bold = false, italic = false, under = false, strike = false;
    std::string color, back, face;                 // «#rrggbb» или «#rrggbbaa»; back — маркер; пусто — как у строки
    int size = 0;                                  // проценты от размера строки; 0 — как у строки
    bool thin = false, upright = false;            // строка жирная или наклонная, а эти буквы — нет
    std::string style;                             // остальное, что у букв своё: обводки, тень, сияние… — запись, см. letterlook.h
    bool plain() const { return *this == WordLook{}; }
    bool operator==(const WordLook &) const = default;
};
struct WordSpan { std::size_t from = 0, to = 0; WordLook look; bool operator==(const WordSpan &) const = default; };     // байты UTF-8
struct RichText {
    std::string text;
    std::vector<WordSpan> words;                       // по порядку, не пересекаются, только оформленные
    void add(std::string_view s, const WordLook &look);
    WordLook at(std::size_t byte) const;
    bool operator==(const RichText &) const = default;
};
Json toJson(const std::vector<WordSpan> &words);
std::vector<WordSpan> wordsFrom(const Json &j, std::size_t length);    // лишнее и испорченное отбрасывается

// Знаки Юникода
std::u32string decode(std::string_view utf8);      // битое — «�»
void append(std::string &to, char32_t c);
bool isSpace(char32_t c);                          // White_Space

}  // namespace core
