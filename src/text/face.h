#pragma once
// Шрифт из файла: мерки, расстановка букв, контуры. Числа — в точках при размере px.
#include <array>
#include <atomic>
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
    // Пусто — не читается. copy — файл в память и отпустить: его можно заменить и удалить
    static std::shared_ptr<const Face> open(const FontFile &f, bool copy = false);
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

// Семейство для списка. ours — из папки LasSubbik 2, files — его файлы в ней
struct Family { std::string name; int faces = 0; bool russian = false, ours = false; std::vector<std::string> files; };

// Одно начертание, как его зовут
struct FaceName {
    std::string family, style;
    int weight = 400, stretch = 5, slant = 0;
    bool alike(const FaceName &o) const;           // то же самое: семейство без учёта регистра и толщина
};

// Где искать шрифты. У каждой системы — свои; из любого потока
class Fonts {
public:
    virtual ~Fonts() = default;
    std::shared_ptr<const Face> face(const FontWish &w);       // нет такого — Arial; пусто — нет и его
    std::shared_ptr<const Face> other(std::u32string_view s, const FontWish &w);       // в чём есть эти буквы
    std::shared_ptr<const Face> emoji();
    bool known(const std::string &family);         // шрифт есть на компьютере
    virtual std::vector<Family> families() { return {}; }                  // по алфавиту; долго: читает файлы, звать в стороне
    virtual std::vector<FaceName> faces(const std::string &) { return {}; }            // что в файле; пусто — не шрифт
    struct Twin { std::string path; bool ours = false; };
    virtual std::vector<Twin> twins(const FaceName &) { return {}; }       // такие же начертания в папке и в Windows
    // Папка шрифтов LasSubbik 2: они главнее установленных. Прочитать шрифты заново — звать после любой перемены
    void refresh(const std::string &folder);
    void refresh() { std::string f; { std::lock_guard g(m_lock); f = m_folder; } refresh(f); }
    int version() const { return m_version; }      // растёт с каждой переменой: готовые надписи устарели

protected:
    virtual std::optional<FontFile> find(const FontWish &w) = 0;
    virtual std::optional<FontFile> fallback(std::u32string_view s, const FontWish &w) = 0;
    virtual void reload(const std::string &) {}    // под замком
    virtual bool mine(const std::string &) const { return false; }         // файл из папки программы: в память, чтобы его можно было удалить
    std::shared_ptr<const Face> opened(const FontFile &f);
    std::mutex m_lock;
    std::string m_folder;

private:
    std::atomic<int> m_version{0};
    std::map<FontFile, std::shared_ptr<const Face>> m_faces;
    std::map<FontWish, std::shared_ptr<const Face>> m_found;
    std::map<std::pair<std::u32string, FontWish>, std::shared_ptr<const Face>> m_other;
};
std::shared_ptr<Fonts> systemFonts();              // пусто — здесь их искать не умеем

}  // namespace letters
