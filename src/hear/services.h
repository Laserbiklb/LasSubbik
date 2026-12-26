#pragma once
// Распознавание в интернете: запросы к Groq и AssemblyAI, повторы, разбор ответов. Сеть — за Wire: в программе её даёт Windows, в проверках — подделка.
#include "excerpts.h"
#include <functional>
#include <stdexcept>
#include <stop_token>
#include <string>

namespace hear {

enum class Service { Groq, Assembly };
struct Ask {
    std::string url, key, type, body;              // key — весь заголовок Authorization; пустое body у GET
    bool post = true;
    int waitMs = 120000;                           // сколько ждать ответа
};
struct Answer {
    int code = 0;                                  // 0 — ответа нет: пустое why — нет связи, иначе — почему не вышло
    std::string body, why;
    double retryAfter = -1;                        // сколько секунд просит подождать; −1 — не сказал
};
using Wire = std::function<Answer(const Ask &, std::stop_token)>;

struct ServiceTrouble : std::runtime_error {
    enum Kind { Key, Money, Limit, NoLink, Refused, Silent, BadSound, NoJob, BadJob, Slow } kind;
    int code = 0, minutes = 0;                     // ответ сервера у Refused; через сколько снова — у Limit
    ServiceTrouble(Kind k, const std::string &text = {}, int c = 0, int m = 0) : std::runtime_error(text), kind(k), code(c), minutes(m) {}
};
struct ServiceStopped {};

struct ServiceWord { double from = 0, to = 0; std::string text, who = {}; };     // мс от начала отправленного звука; who — метка говорящего; в слове нет пробелов

struct Call {
    Wire wire;
    std::string key;
    std::stop_token stop;
    double secondMs = 1000;                        // автотест ждёт быстрее
    std::function<void(int left)> limit = {};      // ждём конца лимита, секунд осталось
};

// Куски для Groq: не длиннее 10 минут, разрез — в самом тихом месте последних 25 секунд. Отсчёты 16 кГц
std::vector<Part> groqPieces(std::int64_t length, const std::function<std::vector<float>(std::int64_t from, std::int64_t to)> &read);
std::string wavOf(const std::vector<float> &sound);                    // 16 кГц, моно, 16 бит
std::vector<ServiceWord> askGroq(const Call &c, const std::string &wav);
std::vector<ServiceWord> groqWords(const std::string &json);           // выдумки на тишине отброшены, знаки — из текста отрывков

struct AssemblyStep { enum Doing { Sending, Queued, Working } doing = Sending; int seconds = 0; double part = 0; };       // part — доля ожидания
std::vector<ServiceWord> askAssembly(const Call &c, const std::string &sound, double seconds, const std::function<void(const AssemblyStep &)> &progress = {}, bool speakers = false);        // speakers — отметить, кто говорит

// Перевод через DeepL, с английского на русский. Ключ на «:fx» — бесплатный тариф. Тексты — с разметкой HTML, ответ — в том же порядке;
// around — предыдущие реплики: DeepL их учитывает, но не переводит и не считает
std::vector<std::string> askDeepl(const Call &c, const std::vector<std::string> &texts, const std::string &around);

// Предложения для уточнения времени: номера слов [from, to). Режется и длинной паузой: в тишине уточнять нечего
struct Sentence { std::size_t from = 0, to = 0; };
std::vector<Sentence> sentences(const std::vector<ServiceWord> &words);

}  // namespace hear
