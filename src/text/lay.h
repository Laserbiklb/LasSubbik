#pragma once
// Раскладка надписи: строки, места букв, рамка. Всё в точках кадра проекта. Глава «Субтитры», «Раскладка».
#include "cuestyle.h"
#include "face.h"
#include "richtext.h"

namespace letters {

struct Letter { std::shared_ptr<const Face> face; std::uint32_t glyph = 0; double x = 0, y = 0, px = 0; int piece = 0; std::size_t at = 0; double width = 0; };     // x, y — на базовой линии; width — до следующего знака, без «Между буквами»; at — место в тексте реплики
struct Piece { core::WordLook look; Metrics metrics; double x = 0, base = 0, width = 0, px = 0; int line = 0; };          // кусок строки одного вида
struct Emoji { std::string what; double x = 0, base = 0, px = 0, width = 0; int piece = 0; std::size_t at = 0; };
struct Row { double x = 0, base = 0, width = 0; std::string text; };
struct Laid {
    std::vector<Letter> letters;
    std::vector<Piece> pieces;
    std::vector<Emoji> emojis;
    std::vector<Row> rows;
    Bounds frame;                                  // рамка раскладки: от неё плашка, поворот, растяжение
    double px = 0, lineHigh = 0, scale = 1;        // размер букв строки; высота строки; единица стиля в точках кадра
    bool empty() const { return rows.empty(); }
};
Laid lay(const core::RichText &t, const core::CueStyle &s, int width, int height, Fonts &fonts);

// Контуры букв и полос под словами: всё вместе и каждый кусок отдельно
Contours outlineOf(const Laid &l, int piece = -1);

}  // namespace letters
