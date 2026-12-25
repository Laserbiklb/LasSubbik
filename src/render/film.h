#pragma once
// Рендер кадров: участок ролика от первого кадра до последнего — в файл. Сборка та же, что у просмотра.
#include "feed.h"
#include "render.h"
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>

namespace render {

struct FilmJob {
    core::Project project;                                 // снимок
    core::RenderSetup setup;
    core::RenderFrame frame;
    core::RenderClock clock;
    std::filesystem::path to;                              // временный файл: имя даёт тот, кто просит
    std::filesystem::path sound;                           // звук от makeSound; пусто — ролик без звука
    std::int64_t samples = 0;
    player::Indexes *indexes = nullptr;                    // общие с просмотром: файлы разобраны один раз
    ID3D11Device *device = nullptr;                        // своё, не просмотра
    ID3D11DeviceContext *context = nullptr;
    std::function<void(std::int64_t done)> progress;       // готово кадров; из потока рендера
    std::function<bool()> wait;                            // уступить: просмотру нужна видеокарта
};
// NoMaker — кодировщика нет или ни с какими настройками не начал; Encoder — сломался посреди
enum class FilmFail { None, Stopped, NoMaker, Encoder, Disk, Full, Device, Stuck };
struct FilmResult {
    FilmFail fail = FilmFail::None;
    std::string encoder, detail;                           // для журнала
    bool direct = false;                                   // кадр не покидал видеокарту
    int ease = 0;                                          // какая по счёту настройка подошла: 0 — обычная
    std::int64_t frames = 0;
};
// Ждёт до конца: звать из своего потока. Недописанный файл стирает сама
FilmResult makeFilm(const FilmJob &job, std::stop_token stop = {});

core::RenderMaker makerOf(ID3D11Device *device);           // чей кодировщик у этой видеокарты; Cpu — ничей
// Что она правда умеет: пробует открыть каждый кодировщик. Долго (до секунды), звать из своего потока
core::RenderCan canOf(ID3D11Device *device);

}  // namespace render
