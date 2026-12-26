#pragma once
// Группировка голосов, как в pyannote community-1: окна по 10 секунд через секунду, в каждом до трёх голосов,
// похожие отпечатки собираются в людей (сначала по расстоянию, потом VBx). Глава «Автосубтитры и перевод», «Кто говорит».
#include "excerpts.h"
#include <array>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace hear {

inline constexpr std::int64_t kVoiceWindow = 160000, kVoiceStep = 16000;               // отсчёты
inline constexpr double kFrameStep = 270, kFrameLook = 991;                            // кадр участков речи, отсчёты

struct VoiceWindow {
    std::vector<std::uint8_t> who;                 // на кадр: биты 0…2 — кто из трёх голосов окна говорит
    std::array<std::vector<float>, 3> print;       // отпечатки; кто молчит — пусто
};
int windowsOf(std::int64_t samples);               // сколько окон у звука такой длины
// Какие кадры окна отдать отпечатку голоса: где он говорит один; такого почти нет — где говорит вообще. Молчит — пусто
std::vector<float> clearFrames(const VoiceWindow &w, int voice);

// Числа группировки из файлов модели
struct Plda {
    std::vector<double> mean1, lda, mean2, mu, turn, psi;          // lda — [вход][выход], turn — [выход][выход]
    std::size_t in() const { return mean1.size(); }
    std::size_t out() const { return psi.size(); }
};
Plda readPlda(const std::filesystem::path &transform, const std::filesystem::path &plda);       // .npz; не то — std::runtime_error

struct VoicePart { std::int64_t from = 0, to = 0; int who = -1; bool operator==(const VoicePart &) const = default; };      // отсчёты
struct Voices {
    std::vector<VoicePart> parts;                  // по порядку, не пересекаются: говорят вместе — остаётся главный
    std::vector<std::vector<float>> prints;        // отпечаток каждого голоса; пусто — речи на него не хватило
};
struct VoiceRules { double apart = .6, fa = .07, fb = .8; };       // из config.yaml модели
// check зовётся время от времени и может бросить: остановили
Voices voicesOf(const std::vector<VoiceWindow> &all, const Plda &plda, std::int64_t samples, const std::function<void()> &check = {}, const VoiceRules &rules = {});

// Шаги по отдельности — для сверки с оригиналом
std::vector<int> nearGroups(const std::vector<std::vector<float>> &prints, double apart, const std::function<void()> &check = {});
// Доли людей в каждом отпечатке: [отпечаток][человек]; исчезнувшие люди убраны
std::vector<std::vector<double>> steadyGroups(const std::vector<std::vector<float>> &prints, const std::vector<int> &first, const Plda &plda, const VoiceRules &rules, const std::function<void()> &check = {});

}  // namespace hear
