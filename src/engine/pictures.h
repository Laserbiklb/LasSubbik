#pragma once
// Кадры-миниатюры и волна для клипов на таймлайне: что рисованию нужно от того, кто их готовит.
// Зовётся из потока видеокарты и никогда не ждёт: чего ещё нет, готовится в стороне, и таймлайн рисуется ещё раз.
#include "project.h"
#include "wave.h"
#include <d3d11.h>
#include <memory>
#include <vector>

namespace engine {

struct Strips {
    struct Picture { int w = 0, h = 0; std::vector<std::uint32_t> dots; };     // 0xAARRGGBB
    using PicturePtr = std::shared_ptr<const Picture>;
    using WavePtr = std::shared_ptr<const core::Wave>;
    static constexpr int kPictureW = 192, kPictureH = 108;                     // миниатюра вписана в этот размер
    static constexpr int kBlock = 65536;                                       // отсчётов в куске волны крупным планом

    virtual ~Strips() = default;
    // Между begin и end спрашивают всё, что видно, по порядку; что не спросили — больше не нужно
    virtual void begin(ID3D11Device *shown) = 0;
    virtual void end() = 0;
    virtual double shape(const core::Media &m) = 0;    // ширина к высоте; 0 — ещё не знаем или картинки нет
    // Кадр около этого места файла; step — сколько времени файла на одну миниатюру. Нужного нет — ближайший готовый
    virtual PicturePtr picture(const core::Media &m, std::int64_t time, std::int64_t step) = 0;
    virtual WavePtr wave(const core::Media &m, const core::Clip &c) = 0;       // весь файл; пусто — ещё не начато
    virtual WavePtr block(const core::Media &m, const core::Clip &c, std::int64_t number) = 0;   // отсчёты number·kBlock и дальше
};

}  // namespace engine
