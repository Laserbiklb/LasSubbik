#pragma once
// Проверка текста реплик: какие слова проверять, запрос к LanguageTool и его ответ, память проверенного.
// Глава «Субтитры», «Проверка орфографии на лету» и «Окно «Проверка текста»». Места — в байтах UTF-8.
#include "richtext.h"
#include <cstdint>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace core {

enum class Flaw { Spelling, Comma, Punctuation, Grammar, Style, Repeat, Spaces, Consistency, Other };
struct Slip {                                      // одна ошибка
    std::size_t from = 0, to = 0;                  // пусто — здесь чего-то не хватает
    Flaw kind = Flaw::Spelling;
    std::string category;                          // у Other: как называет сам LanguageTool
    std::string message;                           // пусто — «Возможно, ошибка в слове.»
    std::vector<std::string> options;              // до пяти, лучшая первая
    bool operator==(const Slip &) const = default;
};

bool russianText(std::string_view s);              // букв поровну — русский
std::string lowered(std::string_view s);           // русские и латинские буквы
struct WordAt { std::size_t from = 0, to = 0; };
// Что проверяется словарём: от трёх букв, не ЗАГЛАВНЫМИ и не имена — с большой буквы только самое первое
std::vector<WordAt> wordsToCheck(std::string_view s);

class Speller {                                    // словарь на компьютере
public:
    virtual ~Speller() = default;
    virtual bool knows(const std::string &word) = 0;
    virtual std::vector<std::string> options(const std::string &word) = 0;
};
std::vector<Slip> checkWords(const std::string &text, Speller &d);

// ---- LanguageTool: реплики одного языка склеены через пустую строку
struct SpellBatch { bool russian = true; std::string text; std::vector<std::size_t> lines, starts; };      // starts — в знаках UTF-16, как в ответе
constexpr std::size_t kSpellChunk = 15000;
std::vector<SpellBatch> spellBatches(std::span<const std::string> texts, std::size_t chunk = kSpellChunk);
std::string spellForm(const SpellBatch &b);
bool readAnswer(const SpellBatch &b, const std::string &json, std::span<const std::string> texts, std::vector<std::vector<Slip>> &out);      // ложь — ответ не тот

// Замена с сохранением оформления слова. Ложь — на этом месте уже не то, что было
bool mend(RichText &t, std::size_t from, std::size_t to, const std::string &was, const std::string &with);

// Каждый текст проверяется один раз. Проверенное только словарём раз в пять минут пробуется снова через LanguageTool
class SpellBook {
public:
    static constexpr double kRetry = 300;          // с
    void want(std::vector<std::string> texts);     // тексты, которые сейчас в проекте
    std::vector<std::string> todo(double now) const;
    double retryAt() const;                        // когда пробовать снова; 0 — нечего
    void put(std::span<const std::string> texts, std::vector<std::vector<Slip>> found, bool online, double now);
    void setOwn(std::set<std::string> words);      // свой словарь, строчными
    const std::set<std::string> &own() const { return m_own; }
    bool known(const std::string &text) const { return m_all.contains(text); }
    bool online(const std::string &text) const { const auto i = m_all.find(text); return i != m_all.end() && i->second.online; }
    std::vector<Slip> slips(const std::string &text) const;       // без слов своего словаря
    std::vector<Slip> without(const std::string &text, std::vector<Slip> all) const;

private:
    struct One { std::vector<Slip> slips; bool online = false; };
    std::unordered_map<std::string, One> m_all;
    std::vector<std::string> m_wanted;
    std::set<std::string> m_own;
    double m_offline = -1e9;
};

}  // namespace core
