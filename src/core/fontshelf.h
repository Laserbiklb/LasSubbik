#pragma once
// Полка шрифтов: избранное, свои категории, недавние и что показать в списке окна «Шрифты». Глава «Шрифты».
#include <cstdint>
#include <string>
#include <vector>

namespace core {

inline constexpr int kFontGroups = 4;              // «Для роликов», «Комиксовые», «Мультяшные», «Рукописные»
struct FontInfo {
    std::string name;                              // имя семейства: по нему хранится всё остальное
    int faces = 1;
    bool russian = false;                          // есть все буквы А–Я, а–я, Ё и ё
    bool here = true;                              // есть на компьютере или в папке LasSubbik 2
    int group = -1;                                // раздел каталога
    std::uint64_t size = 0;                        // сколько скачивать
    std::int64_t added = 0;                        // когда появился, если недавно; 0 — был всегда
};

struct FontCategory { std::string name; int color = 0; std::vector<std::string> fonts; bool operator==(const FontCategory &) const = default; };
inline constexpr int kFontColors[] = {0x6fc7c5, 0xe0a350, 0xc79bff, 0x7fd49a, 0xff8f8f, 0x8fb4ff, 0xffd866, 0xf29ad8};
inline constexpr int kFontCategoryName = 40;

// Раздел слева: все, избранное, четыре каталога, дальше — свои категории по порядку
enum FontSection : int { kAllFonts, kFavoriteFonts, kCatalogFonts, kOwnFonts = kCatalogFonts + kFontGroups };

class FontShelf {
public:
    std::vector<std::string> favorites, recent;    // в порядке добавления; недавние — самый свежий первым
    std::vector<FontCategory> own;
    bool russian = false;                          // «Русские буквы»: только шрифты, где они есть
    bool video = true;                             // «Показывать на видео»

    bool favorite(const std::string &font) const;
    void setFavorite(const std::vector<std::string> &fonts, bool on);
    bool in(int category, const std::string &font) const;
    void put(int category, const std::vector<std::string> &fonts, bool on);
    void used(const std::string &font);            // применили: первым в недавние, всего 30
    // Имя без пробелов по краям и до 40 знаков; пусто — нельзя. taken — такое уже есть
    static std::string tidy(std::string name);
    bool taken(const std::string &name, int except = -1) const;
    int add(const std::string &name);              // номер новой; цвет — первый незанятый
    void drop(int category);
    bool operator==(const FontShelf &) const = default;
};

bool sameFont(const std::string &a, const std::string &b);         // без учёта регистра
bool fontBefore(const std::string &a, const std::string &b);       // по алфавиту, без учёта регистра

// Строка списка: подзаголовок с числом или шрифт
struct FontLine {
    enum Kind { Favorites, All, Catalog, Section, Font } kind = Font;
    int font = -1, count = 0;                      // какой из шрифтов; сколько под подзаголовком
    bool operator==(const FontLine &) const = default;
};
std::vector<FontLine> fontLines(const std::vector<FontInfo> &fonts, const FontShelf &shelf, int section, const std::string &search);
int fontCount(const std::vector<FontInfo> &fonts, const FontShelf &shelf, int section);        // без поиска и «Русских букв»
// Чего в разделе каталога ещё нет: сколько и сколько весит
struct FontsLeft { std::vector<int> fonts; std::uint64_t size = 0; };
FontsLeft fontsLeft(const std::vector<FontInfo> &fonts, int section);

}  // namespace core
