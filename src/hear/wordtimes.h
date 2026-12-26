#pragma once
// Время слов: что спросить у нейросети и как из её ответа получить начало и конец каждого слова. Звук — моно 16 кГц.
#include <cstdint>
#include <string>
#include <vector>

namespace hear {

inline constexpr int kStepMs = 80;                 // шаг грубых отметок
inline constexpr int kLookFrames = 41, kLookParts = 91, kShifts = 13;

struct Times { double from = 0, to = 0; };         // мс от начала звука

// Слова так, как их видит нейросеть: буквы, цифры и апостроф. Слово из одних знаков — пустое
std::string bare(const std::string &word);
// Отметки должны идти по порядку: выбившиеся ставятся между соседями
std::vector<int> inOrder(const std::vector<int> &ms);
// Как звучит окрестность каждой отметки, ±200 мс: [отметок, 41, 91], ещё без поправки на среднее
std::vector<float> lookAround(const float *x, std::size_t n, const std::vector<int> &ms);
// Уточнённое время слов: ms — по две отметки на слово, shift — поправка к каждой, мс
std::vector<Times> settle(const std::vector<int> &ms, const std::vector<double> &shift, double duration);
double shiftOf(const float *scores);               // 13 оценок сдвига от −60 до +60 мс — в один сдвиг

}  // namespace hear
