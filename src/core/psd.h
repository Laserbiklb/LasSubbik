#pragma once
// Файлы Photoshop: .psd и .psb. Слои с именем, местом, непрозрачностью, маской и порядком. Без чужих библиотек.
// Не поддерживаются: эффекты слоёв, корректирующие слои, режимы наложения; CMYK, Lab и индексированный цвет.
#include "files.h"
#include <cstdint>
#include <string>
#include <vector>

namespace core {

struct PsdLayer {
    std::string name;
    int left = 0, top = 0, width = 0, height = 0;  // место на холсте; бывает и за его краем
    double opacity = 1;                            // вместе с группами
    bool hidden = false;                           // скрыт сам или его группа
    bool clipped = false;                          // виден только внутри слоя под ним
    std::string blend;                             // режим наложения Photoshop, «norm» — обычный
};

class Psd {
public:
    enum class Fail { None, NotFound, NotPsd, Unsupported, Broken };      // Unsupported — цвет не RGB и не серый
    Fail open(const fs::path &p);
    Fail read(std::string data);                   // то же из памяти
    int width() const { return m_width; }
    int height() const { return m_height; }
    const std::vector<PsdLayer> &layers() const { return m_layers; }      // снизу вверх; пустые и папки пропущены
    // Точки слоя: R, G, B, A по 8 бит, цвет не умножен на прозрачность; маска и обрезка по слою ниже учтены.
    // Ложь — данные испорчены
    bool pixels(int layer, std::vector<std::uint8_t> &rgba) const;
    // Готовая картинка целиком: если слоёв нет
    bool merged(std::vector<std::uint8_t> &rgba) const;

private:
    struct Channel { int id = 0; std::size_t at = 0, size = 0; };
    struct Mask { int left = 0, top = 0, width = 0, height = 0; std::uint8_t outside = 0; bool on = false; };
    struct Source { std::vector<Channel> channels; Mask mask; int base = -1; };        // base — слой, внутри которого виден
    class Reader;
    bool records(Reader &r, std::size_t end);
    bool plane(std::size_t at, std::size_t size, int w, int h, std::vector<std::uint8_t> &out) const;
    bool raw(int layer, std::vector<std::uint8_t> &rgba) const;
    std::string m_data;
    int m_width = 0, m_height = 0, m_channels = 0, m_depth = 8, m_mode = 3;
    bool m_big = false;                            // .psb
    std::size_t m_image = 0;                       // где готовая картинка
    std::vector<PsdLayer> m_layers;
    std::vector<Source> m_sources;
};

}  // namespace core
