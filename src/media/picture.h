#pragma once
// Кадр из Reader → вид, который понимает сборка кадра. Кадр видеокарты берётся как есть, без копий;
// процессорный загружается в запас текстур.
#include "compose.h"
#include "reader.h"
#include <memory>
#include <vector>

namespace media {

class Pictures {
public:
    // Вызывать из потока, который владеет контекстом
    Pictures(ID3D11Device *device, ID3D11DeviceContext *context) : m_device(device), m_context(context) {}
    // Пустой plane[0] — не вышло. before и after нужны только чересстрочному
    engine::Source make(const Frame &frame, const Info &info, const Frame &before = {}, const Frame &after = {});

private:
    struct Set {                                   // плоскости одного кадра
        std::array<Microsoft::WRL::ComPtr<ID3D11Texture2D>, 4> texture;
        std::array<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>, 4> view;
        std::array<std::array<int, 3>, 4> shape{};  // ширина, высота, формат
    };
    bool planes(const Frame &f, engine::Source &s);
    bool picture(const Frame &f, engine::Source &s);
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_context;
    std::vector<std::shared_ptr<Set>> m_sets;
};

}  // namespace media
