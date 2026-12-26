#pragma once
// Чтение текста с кадра (PP-OCRv6): что подать нейросети и что значат её ответы. Сами нейросети — в src/neuro/eyes.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace core {

struct Dots {                                     // картинка: по три байта на точку — красный, зелёный, синий
    int w = 0, h = 0;
    std::vector<std::uint8_t> rgb;
};
struct Cell {                                      // точки картинки; x1 и y1 — уже за рамкой
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int w() const { return x1 - x0; }
    int h() const { return y1 - y0; }
    bool operator==(const Cell &) const = default;
};
Dots cut(const Dots &s, Cell c);                 // за краем картинки ничего нет: рамка обрезается
Dots resized(const Dots &s, int w, int h);

// ---- где строки
// Таблица 1 × 3 × high × wide: стороны дополнены до 32, порядок цветов — синий, зелёный, красный
std::vector<float> forFinding(const Dots &s, int &wide, int &high);
// chance — ответ нейросети той же ширины wide: насколько здесь похоже на текст. Рамки — с запасом, сверху вниз
std::vector<Cell> linesIn(const float *chance, int wide, int w, int h);

// ---- что в строке
constexpr int kLineHigh = 48;
std::vector<float> forReading(const Dots &line, int &wide);       // 1 × 3 × 48 × wide

class Letters {
public:
    static Letters parse(std::string_view yml);    // character_dict из inference.yml; не нашёлся — пусто
    std::size_t count() const { return m_all.empty() ? 0 : m_all.size() + 2; }     // с «ничего» впереди и пробелом в конце
    struct Said { std::string text; double sure = 0; };
    Said said(const float *chance, int steps) const;       // steps × count()

private:
    std::vector<std::string> m_all;
};

// ---- вместе
struct ReadLine { Cell at; std::string text; double sure = 0; };
struct ReadBlock { Cell at; std::string text; };
// Строки одна под другой — один блок через пробел; high — высота картинки
void dropSpecks(std::vector<ReadLine> &lines);             // клочок в одну-две буквы, прочитанный неуверенно рядом с уверенной строкой, — не текст
std::vector<ReadBlock> blocksOf(std::vector<ReadLine> lines, int high);
double readingScale(int w, int h);                 // во сколько раз увеличить вырезку, обведённую рукой

}  // namespace core
