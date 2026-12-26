#pragma once
// Речь клипов в слова на таймлайне: чтение звука, поиск речи, текст, время слов. Готовое хранится в папке данных проекта.
#include "autosubs.h"
#include "bench.h"
#include "speech.h"
#include "spoken.h"

namespace neuro {

// Чем слушать; автотест подставляет своё
struct Ears {
    using Progress = std::function<void(double)>;
    std::string name;                              // какая модель: распознанное другой не берётся
    std::function<std::string(Room &, const std::vector<float> &sound, const Progress &)> text;
    std::function<std::vector<hear::Times>(Room &, const std::vector<float> &sound, const std::vector<std::string> &words)> times;      // мс от начала звука
    std::function<bool(const Room &)> loaded = {};     // текстовая модель уже в памяти
    std::function<bool(const Room &)> together = {};   // обе модели помещаются сразу
};
// asr и aligner — папки моделей. Файлы открываются только при первом отрывке
Ears realEars(const std::filesystem::path &asr, const std::filesystem::path &aligner);

struct Hearing {                                   // что делается сейчас
    enum Doing { Reading, LoadText, Text, LoadTimes, Times } doing = Reading;
    int now = 0, of = 0;                           // отрывок
    double part = 0;                               // доля всего
};
struct Heard {
    std::vector<std::vector<core::HeardWord>> words;       // по клипу
    std::int64_t done = 0, all = 0;                // сколько звука распознано до конца и сколько было, по таймлайну
    bool speech = false;                           // речь нашлась
    bool gpu = false, cpu = false;                 // чем считалось; оба — часть там, часть там; ни того ни другого — взято готовое
    bool fellBack = false;                         // видеокарта не справилась, досчитал процессор
    bool stopped = false;
    std::string trouble, card;                     // не вышло — почему; почему не справилась видеокарта
    std::optional<Trouble::Kind> kind;
};
// folder — папка данных проекта на этот миг: сохранение может её перенести; пусто — не хранить. ready — создать её.
// Что успело распознаться, отдаётся и после остановки, и после ошибки
struct Keep { std::function<std::filesystem::path()> folder; std::function<void()> ready; };
Heard dictate(Bench &bench, const Ears &ears, const std::vector<core::HeardClip> &clips, const Keep &keep, std::stop_token stop, const std::function<void(const Hearing &)> &progress = {});

}  // namespace neuro
