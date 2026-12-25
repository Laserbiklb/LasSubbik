// Проверка текста: слова, словари, ответ LanguageTool, исправление с оформлением, память проверенного
#include "dictionary.h"
#include "files.h"
#include <algorithm>
#include <chrono>
#include <cstdio>

#ifdef _WIN32
extern "C" __declspec(dllimport) int __stdcall SetConsoleOutputCP(unsigned);
#endif
using namespace core;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static std::string cut(const std::string &t, const Slip &s) { return t.substr(s.from, s.to - s.from); }
static double ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

static void words() {
    const auto all = [](const std::string &t) { std::string r; for (const WordAt &w : wordsToCheck(t)) r += t.substr(w.from, w.to - w.from) + "|"; return r; };
    CHECK(all("Микрофон стаял у Дмитрия, да") == "Микрофон|стаял|");               // имя и короткие — нет
    CHECK(all("ВНИМАНИЕ, кое-что don't mp4 файл_2 «Привет») x") == "кое-что|don't|");
    CHECK(all("ёлка Ёж") == "ёлка|" && all("") == "" && all("- -- '") == "");
    CHECK(all("Доброї ночі schön").empty());
    CHECK(russianText("ok да") && !russianText("okay да") && russianText("123"));
    CHECK(lowered("ЁЖ и ABC") == "ёж и abc");
}

static void dictionaries() {
    spell::Dictionary d(fromUtf8(LAS_DICT));
    CHECK(d.works());
    double t = ms();
    CHECK(d.knows("стоял"));
    const double ru = ms() - t;
    t = ms();
    CHECK(d.knows("microphone"));
    std::printf("  словари: русский %.0f мс, английский %.0f мс\n", ru, ms() - t);
    for (const char *w : {"проверим", "ещё", "еще", "всё", "её", "подъезд", "кое-что", "во-первых", "don't", "don’t", "ёлка", "пришёл", "далеко", "видео", "микрофон"}) { ++total; if (!d.knows(w)) { ++failed; std::printf("[НЕТ] верное слово не найдено: %s\n", w); } }
    for (const char *w : {"зопись", "далико", "превет", "microfone", "recieve", "кое-чьто"}) { ++total; if (d.knows(w)) { ++failed; std::printf("[НЕТ] ошибка не найдена: %s\n", w); } }
    const std::string text = "Превет! Это зопись";
    t = ms();
    const auto s = checkWords(text, d);
    std::printf("  варианты двух слов: %.0f мс\n", ms() - t);
    CHECK(s.size() == 2 && cut(text, s[0]) == "Превет" && cut(text, s[1]) == "зопись");
    const auto has = [](const Slip &x, const char *w) { return std::find(x.options.begin(), x.options.end(), w) != x.options.end(); };
    if (s.size() == 2) { CHECK(has(s[0], "Привет") && s[0].options[0] == "Привет" && s[1].options[0] == "запись" && has(s[1], "опись") && s[1].options.size() <= 5); for (const Slip &x : s) { for (const auto &o : x.options) std::printf("  %s", o.c_str()); std::printf("\n"); } }
    const std::string swapped = "Сначала праверим";
    const auto one = checkWords(swapped, d);
    CHECK(one.size() == 1 && !one[0].options.empty() && one[0].options[0] == "проверим");
    CHECK(!checkWords("лазербик", d).empty());
    // Папки нет — ничего не подчёркивается
    spell::Dictionary none("нет такой папки");
    CHECK(!none.works() && none.knows("зопись") && checkWords(text, none).empty());
    // Тысяча реплик
    t = ms();
    for (int i = 0; i < 1000; ++i) (void)d.knows(i % 2 ? "проверим" : "слишком");
    std::printf("  слово: %.1f мкс\n", (ms() - t));
}

static void online() {
    const std::vector<std::string> texts{"Микрофон 😀 стаял далеко", "Hello wrld", "  ", "теперь новая", "Это Лазербик. Стаял он"};
    const auto b = spellBatches(texts);
    CHECK(b.size() == 2 && b[0].russian && !b[1].russian && b[0].lines == std::vector<std::size_t>({0, 3, 4}) && b[1].lines == std::vector<std::size_t>{1});
    CHECK(b[0].text == texts[0] + "\n\n" + texts[3] + "\n\n" + texts[4]);
    CHECK(b[0].starts[1] == 9 + 3 + 12 + 2);               // значок занимает две единицы
    CHECK(spellForm(b[1]) == "language=en-US&disabledRules=UPPERCASE_SENTENCE_START&text=Hello%20wrld");
    CHECK(spellBatches(texts, 30).size() == 4);
    const auto match = [](int off, int len, const char *type, const char *cat, const char *what, const char *to) {
        return std::string("{\"message\":\"") + what + "\",\"offset\":" + std::to_string(off) + ",\"length\":" + std::to_string(len) + ",\"replacements\":[{\"value\":\"" + to + "\"}],\"rule\":{\"issueType\":\"" + type + "\",\"category\":{\"id\":\"" + cat + "\",\"name\":\"Своя\"}}}";
    };
    const int two = int(b[0].starts[1]), three = int(b[0].starts[2]);
    const std::string answer = "{\"matches\":[" + match(12, 5, "misspelling", "TYPOS", "Опечатка", "стоял") + "," + match(two, 12, "uncategorized", "PUNCTUATION", "Запятая", "теперь, новая") + "," +
        match(two + 10, 6, "grammar", "GRAMMAR", "стык", "x") + "," + match(three + 4, 8, "misspelling", "TYPOS", "имя", "x") + "," + match(three + 14, 5, "misspelling", "TYPOS", "Опечатка", "Стоял") + "," + match(three, 3, "нечто", "MISC", "м", "x") + "]}";
    std::vector<std::vector<Slip>> r;
    CHECK(readAnswer(b[0], answer, texts, r) && r.size() == 5);
    CHECK(r[0].size() == 1 && cut(texts[0], r[0][0]) == "стаял" && r[0][0].options[0] == "стоял" && r[0][0].kind == Flaw::Spelling && r[0][0].message == "Опечатка");
    CHECK(r[3].size() == 1 && r[3][0].kind == Flaw::Comma);
    CHECK(r[4].size() == 2 && r[4][0].kind == Flaw::Other && r[4][0].category == "Своя" && cut(texts[4], r[4][1]) == "Стаял");      // имя посреди фразы пропущено
    CHECK(!readAnswer(b[0], "<html>", texts, r) && !readAnswer(b[0], "{}", texts, r));
}

static void mending() {
    RichText t;
    WordLook red; red.color = "#ff0000";
    t.add("Микрофон ", {}); t.add("стаял", red); t.add(" тут", {});
    RichText a = t;
    const std::size_t from = std::string("Микрофон ").size(), to = from + std::string("стаял").size();
    CHECK(mend(a, from, to, "стаял", "простоял") && a.text == "Микрофон простоял тут" && a.words.size() == 1 && a.text.substr(a.words[0].from, a.words[0].to - a.words[0].from) == "простоял");
    CHECK(!mend(a, from, to, "стаял", "x"));               // там уже другое
    a = t;
    CHECK(mend(a, 0, std::string("Микрофон").size(), "Микрофон", "Mic") && a.text.substr(a.words[0].from, a.words[0].to - a.words[0].from) == "стаял");
    a = t;
    CHECK(mend(a, to, to, "", ",") && a.text == "Микрофон стаял, тут" && a.words[0].to == to);
    a = t;
    CHECK(mend(a, from, to, "стаял", "") && a.words.empty());
}

static void book() {
    SpellBook b;
    b.want({"а стаял", "б", "а стаял", ""});
    CHECK(b.todo(0) == std::vector<std::string>({"а стаял", "б"}));
    const std::vector<std::string> two{"а стаял", "б"};
    Slip s; s.from = 3; s.to = 13; s.kind = Flaw::Spelling;
    b.put(two, {{s}, {}}, false, 100);
    CHECK(b.known("б") && b.todo(200).empty() && b.todo(401).size() == 2 && b.retryAt() == 400);
    CHECK(b.slips("а стаял").size() == 1);
    b.setOwn({"стаял"});
    CHECK(b.slips("а стаял").empty() && b.slips("нет").empty());
    b.put(two, {{s}, {}}, true, 402);
    CHECK(b.todo(9999).empty() && b.retryAt() == 0);
}

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(65001);
#endif
    words(); dictionaries(); online(); mending(); book();
    std::printf("Проверка текста: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
