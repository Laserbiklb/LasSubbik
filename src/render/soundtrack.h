#pragma once
// Звук ролика: всё сведённое — во временный файл (48 кГц, стерео, 32 бита), затем норма громкости.
#include "fit.h"
#include "render.h"
#include <filesystem>

namespace render {

struct SoundJob {
    core::Project project;                                 // снимок
    std::int64_t from = 0, samples = 0;                    // флики таймлайна; отсчётов ровно столько, сколько длится картинка
    core::RenderNorm norm = core::RenderNorm::Keep;
    std::filesystem::path to;                              // временный файл
    sound::Stores have;
    sound::Progress progress;                              // 0…1
};
// Plugin — плагин сломался, Speech — речь для «Тише под речь» найти не вышло
enum class SoundFail { None, Stopped, Plugin, Speech, Disk, Full };
struct SoundResult {
    SoundFail fail = SoundFail::None;
    std::optional<double> lufs;                            // что вышло; пусто — тишина или меньше 0,4 с
    double peak = 0;                                       // истинный пик, усиление; больше 1 — перегруз
    double gain = 0;                                       // на сколько поднято, дБ
    bool limited = false, reached = true;                  // работал ограничитель; норма достигнута
    std::vector<std::string> without{};                    // без каких плагинов
    std::optional<sound::PlugFailure> broken{};
};
// Ждёт до конца: из своего потока. При неудаче файл стёрт
SoundResult makeSound(const SoundJob &job, std::stop_token stop = {});
std::int64_t samplesOf(const core::RenderClock &c);        // столько же, сколько длятся кадры

}  // namespace render
