#pragma once
// Речь в текст (Qwen3-ASR, считает llama.cpp) и время каждого слова (Qwen3-ForcedAligner-Ultra). Звук — моно 16 кГц, отрывок до 170 секунд.
#include "bench.h"
#include "rows.h"
#include "tokens.h"
#include "wordtimes.h"
#include <functional>

namespace neuro {

// Файлы модели времени слов: счётная часть для видеокарты и процессора может быть разной, словарь и таблица слов общие
struct SpokenFiles {
    struct Side { std::filesystem::path audio, text; } card, cpu;
    std::filesystem::path words, tokens, shift;    // shift — уточнение границ, только у времени слов
};

class Listener {
public:
    Listener(std::filesystem::path text, std::filesystem::path sound) : m_text(std::move(text)), m_sound(std::move(sound)) {}       // две части модели, .gguf
    // Что сказано. hint — подсказка: имена и редкие слова. progress — 0…1, длина текста заранее неизвестна
    std::string text(Room &r, const std::vector<float> &sound, const std::string &hint = {}, const std::function<void(double)> &progress = {}) const;

private:
    const std::filesystem::path m_text, m_sound;
};

class Timer {
public:
    explicit Timer(SpokenFiles f);
    std::vector<float> hear(Room &r, const std::vector<float> &sound) const;
    // Время каждого слова от начала звука, мс. Слово из одних знаков стоит в конце предыдущего
    std::vector<hear::Times> times(Room &r, const std::vector<float> &heard, const std::vector<float> &sound, const std::vector<std::string> &words) const;

private:
    const SpokenFiles m_files;
    const hear::Tokens m_tokens;
    const Rows m_rows;
};

// Сбившись, нейросеть повторяет одно и то же: больше 20 повторов подряд — остаётся один
std::string unloop(const std::string &text);

}  // namespace neuro
