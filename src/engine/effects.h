#pragma once
// Эффекты и переходы для Composer: числа уже готовы, ключи посчитаны.
#include <d3d11_1.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <memory>
#include <span>

namespace engine {

// Таблица цвета в памяти видеокарты: сначала 1D, за ней 3D
struct Lut {
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
    int line = 0, side = 0;
    std::array<float, 3> min{0, 0, 0}, max{1, 1, 1};
};
// Можно звать из любого потока; пусто — не вышло
std::shared_ptr<const Lut> makeLut(ID3D11Device *device, std::span<const std::array<float, 4>> points, int line, int side,
                                   const std::array<float, 3> &min, const std::array<float, 3> &max);

struct Effect {
    enum Kind { Color, Cube, Sharpen, Blur, Grain, Edges, Key, Mirror } kind = Color;   // порядок — как у core::EffectType
    std::array<double, 6> v{};             // в единицах человека, порядок — как в core::effectKind
    std::array<double, 3> color{};         // 0…255
    std::uint32_t seed = 0;
    std::int64_t frame = 0;
    std::shared_ptr<const Lut> lut;
};
enum class Join { Dissolve, Black, Slide, Wipe, White, Blur, ZoomIn, ZoomOut, Turn, Circle, Clock, Blinds, Mosaic, Glitch, Whip, Page };      // порядок — как у core::JoinType

}  // namespace engine
