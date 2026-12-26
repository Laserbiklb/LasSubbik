#pragma once
// Рендер кадров: участок ролика от первого кадра до последнего — в файл. Сборка та же, что у просмотра.
#include "feed.h"
#include "render.h"
#include <filesystem>
#include <functional>
#include <map>
#include <stop_token>
#include <string>
#include <vector>

struct AVFrame;

namespace render {

struct FilmJob {
    core::Project project;                                 // снимок
    core::RenderSetup setup;
    core::RenderFrame frame;
    core::RenderClock clock;
    std::filesystem::path to;                              // временный файл: имя даёт тот, кто просит
    std::filesystem::path sound;                           // звук от makeSound; пусто — ролик без звука
    std::int64_t samples = 0;
    std::filesystem::path cover;                           // обложка — кадром перед роликом; пусто — без неё
    player::Indexes *indexes = nullptr;                    // общие с просмотром: файлы разобраны один раз
    ID3D11Device *device = nullptr;                        // своё, не просмотра
    ID3D11DeviceContext *context = nullptr;
    std::function<void(std::int64_t done)> progress;       // готово кадров; из потока рендера
    std::function<bool()> wait;                            // уступить: просмотру нужна видеокарта
    // Файл проекта перестал читаться или отдал испорченный кадр: правда — его больше нет, и рендер останавливается
    std::function<bool(const core::Id &media)> lost;
    std::filesystem::path coder;                           // ffmpeg.exe с x264 и x265; пусто — его нет
    // Только эти кадры ролика: файл начинается с опорного, на соседей не ссылается, звука в нём нет. Меньше нуля — ролик целиком.
    // Ноль кадров с обложкой — одна обложка
    std::int64_t from = 0, count = -1;
    std::function<void(const AVFrame &)> peek;             // для проверок: кадр перед сжатием; из памяти видеокарты не виден
    std::int64_t frames() const { return count < 0 ? clock.frames : count; }
    std::int64_t all() const { return frames() + (cover.empty() ? 0 : 1); }     // кадров в файле
};
// NoMaker — кодировщика нет или ни с какими настройками не начал; Encoder — сломался посреди
// Source — исходник пропал посреди рендера; Stuck — кадр не дождались; Erase — «Стереть»: нейросеть не справилась, причина в detail
enum class FilmFail { None, Stopped, NoMaker, Encoder, Disk, Full, Device, Source, Stuck, Erase };
struct FilmResult {
    FilmFail fail = FilmFail::None;
    std::string encoder, detail;                           // для журнала
    bool direct = false;                                   // кадр не покидал видеокарту
    int ease = 0;                                          // какая по счёту настройка подошла: 0 — обычная
    std::int64_t frames = 0;
    std::uint64_t bytes = 0;                               // сколько было в файле, когда он закончился или сорвался
    bool noCover = false;                                  // обложку прочитать не вышло: вместо неё чёрный кадр не ставится
    core::Id source;                                       // какой исходник пропал
    std::map<core::Id, int> damaged;                       // в каком файле сколько испорченных кадров
    // На что ушло время потока рендера, мс: чтение и сборка кадра, передача кодировщику, сжатие и запись
    struct Spent { double frame = 0, hand = 0, code = 0; } spent;
};
// Ждёт до конца: звать из своего потока. Недописанный файл стирает сама
FilmResult makeFilm(const FilmJob &job, std::stop_token stop = {});

struct Original;                                           // см. original.h
// «Без пересжатия»: картинка — сжатые кадры исходника как есть. Готовое проверяется; не сошлось — Encoder, нужен makeFilm
FilmResult copyFilm(const FilmJob &job, const Original &from, std::stop_token stop = {});

// Готовые участки — в один ролик без пересжатия, со звуком. По порядку: обложка, если она есть, и все кадры.
// Число кадров и картинка по обе стороны каждого стыка проверяются; не сошлось — Encoder, нужен makeFilm
FilmResult glueFilm(const FilmJob &job, const std::vector<std::filesystem::path> &pieces, std::stop_token stop = {});

bool cpuCan(core::RenderCodec c);                          // процессор умеет сам; H.264 и H.265 — только с ffmpeg.exe
core::RenderMaker makerOf(ID3D11Device *device);           // чей кодировщик у этой видеокарты; Cpu — ничей
// Что она правда умеет: пробует открыть каждый кодировщик. Долго (до секунды), звать из своего потока
core::RenderCan canOf(ID3D11Device *device);

}  // namespace render
