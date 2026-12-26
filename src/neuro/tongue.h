#pragma once
// Перевод на этом компьютере: Hy-MT3 через llama.cpp. Реплики идут по одной, с соседними — для смысла.
#include "bench.h"
#include "translate.h"

namespace neuro {

// Чем переводить; автотест подставляет своё
struct Tongue {
    std::function<std::string(Room &, const std::string &question, int most)> say;
    std::function<bool(const Room &)> loaded = {};     // модель уже в памяти
};
// У каждого размера Hy-MT3 свои знаки разговора
enum class Hunyuan { Small, Middle, Large };
std::string wrapped(Hunyuan size, const std::string &question);
Tongue realTongue(const std::filesystem::path &model, Hunyuan size);

struct Interpreting {                              // что делается сейчас
    bool loading = false, gpu = false;
    int now = 0, of = 0;                           // реплика
    int left = -1;                                 // секунд осталось; −1 — ещё неизвестно
};
struct Interpreted {
    std::vector<core::Translated> got;             // готовое отдаётся и после остановки, и после ошибки
    bool gpu = false, cpu = false;                 // чем считалось
    bool fellBack = false;                         // видеокарта не справилась, досчитал процессор
    bool stopped = false;
    std::string trouble, card;                     // не вышло — почему; почему не справилась видеокарта
    std::optional<Trouble::Kind> kind;
};
Interpreted interpret(Bench &bench, const Tongue &tongue, const core::ToTranslate &what, std::stop_token stop, const std::function<void(const Interpreting &)> &progress = {});

}  // namespace neuro
