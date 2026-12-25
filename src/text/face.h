#pragma once
// Шрифт из файла: мерки, расстановка букв, контуры. Числа — в точках при размере px.
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace letters {

// Какой файл отвечает на имя шрифта. Нет жирного или наклонного начертания — делаем сами
struct FontFile {
    std::string path;                              // UTF-8
    int index = 0;
    bool boldened = false, slanted = false;
    std::vector<std::pair<std::uint32_t, float>> axes;         // у переменного шрифта
    auto operator<=>(const FontFile &) const = default;
};
struct FontWish { std::string family; bool bold = false, italic = false; auto operator<=>(const FontWish &) const = default; };

struct Point { double x = 0, y = 0; };
// Контур: отрезки и кривые подряд. Ось y — вниз, ноль — на базовой линии
struct Contours {
    enum Kind : std::uint8_t { Move, Line, Quad, Cubic };       // точек: 1, 1, 2, 3; контуры замкнуты
    std::vector<Kind> kinds;
    std::vector<Point> points;
    void add(const Contours &c, double k, double x, double y);  // в k раз крупнее, на своё место
    void box(double x, double y, double w, double h);
    bool empty() const { return kinds.empty(); }
};
struct Bounds { double left = 0, top = 0, right = 0, bottom = 0; bool empty() const { return right <= left || bottom <= top; } };
Bounds boundsOf(const Contours &c);                // точные, а не по опорным точкам

struct Metrics { double up = 0, down = 0, gap = 0, thick = 0, under = 0, strike = 0; };        // under — верх подчёркивания под линией, strike — середина над ней
struct Placed { std::uint32_t glyph = 0; std::size_t at = 0; double advance = 0, x = 0, y = 0; };        // at — место знака в строке; x, y — сдвиг буквы

class Face {
public:
    ~Face();
    static std::shared_ptr<const Face> open(const FontFile &f);            // пусто — не читается
    Metrics metrics(double px) const;
    // Кусок одного вида слева направо. ligatures — слитные буквы: при своём интервале их нет. Нет буквы — glyph 0
    std::vector<Placed> shape(std::u32string_view s, double px, bool ligatures = true) const;
    bool has(char32_t c) const;
    std::shared_ptr<const Contours> outline(std::uint32_t glyph) const;    // при размере 1
    const FontFile &file() const { return m_file; }

private:
    Face() = default;
    struct Impl;
    std::unique_ptr<Impl> m;
    FontFile m_file;
};

// Где искать шрифты. У каждой системы — свои; из любого потока
class Fonts {
public:
    virtual ~Fonts() = default;
    std::shared_ptr<const Face> face(const FontWish &w);       // нет такого — Arial; пусто — нет и его
    std::shared_ptr<const Face> other(std::u32string_view s, const FontWish &w);       // в чём есть эти буквы
    std::shared_ptr<const Face> emoji();
    bool known(const std::string &family);         // шрифт есть на компьютере

protected:
    virtual std::optional<FontFile> find(const FontWish &w) = 0;
    virtual std::optional<FontFile> fallback(std::u32string_view s, const FontWish &w) = 0;
    std::shared_ptr<const Face> opened(const FontFile &f);

private:
    std::mutex m_lock;
    std::map<FontFile, std::shared_ptr<const Face>> m_faces;
    std::map<FontWish, std::shared_ptr<const Face>> m_found;
    std::map<std::pair<std::u32string, FontWish>, std::shared_ptr<const Face>> m_other;
};
std::shared_ptr<Fonts> systemFonts();              // пусто — здесь их искать не умеем

}  // namespace letters
