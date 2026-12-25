// Полка шрифтов: разделы, порядок, поиск, избранное и свои категории.
#include "fontshelf.h"
#include <cstdio>
#include <cstdlib>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
using Names = std::vector<std::string>;

static std::vector<FontInfo> fonts() {
    return {{"Verdana", 4, true}, {"arial", 4, true}, {"Impact", 1, false}, {"Ёлка", 1, true}, {"Яблоко", 1, true}, {"Бумага", 1, true},
        {"Lobster", 1, true, true, 2, 400}, {"Pacifico", 1, true, false, 2, 321000}, {"Caveat", 1, true, false, 3, 100}, {"Amatic SC", 2, true, false, 2, 343000}};
}
// «#» — подзаголовок
static Names shown(const std::vector<FontInfo> &f, const FontShelf &s, int section, const std::string &search = {}) {
    Names r;
    for (const FontLine &l : fontLines(f, s, section, search)) r.push_back(l.kind == FontLine::Font ? f[std::size_t(l.font)].name : "#" + std::to_string(int(l.kind)) + ":" + std::to_string(l.count));
    return r;
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    auto f = fonts();
    FontShelf s;
    CHECK(s.video && !s.russian);
    CHECK(shown(f, s, kAllFonts) == Names{"#1:7", "arial", "Impact", "Lobster", "Verdana", "Бумага", "Ёлка", "Яблоко"});
    // Недавние, потом новые, потом алфавит; избранные — своей группой и ниже не повторяются
    s.used("Verdana"); s.used("Яблоко"); s.used("VERDANA");
    CHECK(s.recent == Names{"VERDANA", "Яблоко"});
    f[2].added = 5; f[5].added = 9;
    CHECK(shown(f, s, kAllFonts) == Names{"#1:7", "Verdana", "Яблоко", "Бумага", "Impact", "arial", "Lobster", "Ёлка"});
    s.setFavorite({"Impact", "Arial", "Pacifico"}, true);
    CHECK(s.favorite("arial") && s.favorite("impact") && !s.favorite("Verdana"));
    CHECK(shown(f, s, kAllFonts) == Names{"#0:2", "Impact", "arial", "#1:5", "Verdana", "Яблоко", "Бумага", "Lobster", "Ёлка"});
    CHECK(shown(f, s, kFavoriteFonts) == Names{"#3:3", "Impact", "arial", "Pacifico"} && fontCount(f, s, kFavoriteFonts) == 3 && fontCount(f, s, kAllFonts) == 7);
    f[2].added = f[5].added = 0;
    s.setFavorite({"arial"}, false);
    s.setFavorite({"arial"}, true);
    CHECK(shown(f, s, kFavoriteFonts) == Names{"#3:3", "Impact", "Pacifico", "arial"});       // порядок добавления
    // Поиск — кусок имени без учёта регистра; ниже — что можно скачать
    CHECK(shown(f, s, kAllFonts, "ЯБЛ") == Names{"#1:1", "Яблоко"} && shown(f, s, kAllFonts, "ёЛ") == Names{"#1:1", "Ёлка"});
    CHECK(shown(f, s, kAllFonts, "a") == Names{"#0:2", "arial", "Impact", "#1:1", "Verdana", "#2:3", "Amatic SC", "Caveat", "Pacifico"});
    CHECK(shown(f, s, kAllFonts, "нет такого").empty());
    s.russian = true;
    CHECK(shown(f, s, kFavoriteFonts) == Names{"#3:2", "Pacifico", "arial"} && fontCount(f, s, kFavoriteFonts) == 3);
    // Каталог — в своём порядке
    CHECK(shown(f, s, kCatalogFonts + 2) == Names{"#3:3", "Lobster", "Pacifico", "Amatic SC"} && fontCount(f, s, kCatalogFonts + 2) == 3 && shown(f, s, kCatalogFonts).empty());
    const FontsLeft left = fontsLeft(f, kCatalogFonts + 2);
    CHECK(left.fonts == std::vector<int>{7, 9} && left.size == 664000 && fontsLeft(f, kAllFonts).fonts.empty());
    // Свои категории
    CHECK(FontShelf::tidy("  Титры \n") == "Титры" && FontShelf::tidy(" \t").empty());
    std::string longName;
    for (int i = 0; i < 50; ++i) longName += "Ж";
    CHECK(FontShelf::tidy(longName).size() == 80);
    const int a = s.add("Титры"), b = s.add("Обложки");
    CHECK(a == 0 && b == 1 && s.own[0].color == kFontColors[0] && s.own[1].color == kFontColors[1] && s.taken("ТИТРЫ") && !s.taken("ТИТРЫ", 0) && !s.taken("Нет"));
    s.put(b, {"Verdana", "Caveat", "Пропавший"}, true);
    s.put(b, {"verdana"}, true);
    CHECK(s.in(b, "VERDANA") && !s.in(a, "Verdana") && s.own[1].fonts.size() == 3 && fontCount(f, s, kOwnFonts + b) == 2);
    CHECK(shown(f, s, kOwnFonts + b) == Names{"#3:2", "Verdana", "Caveat"} && shown(f, s, kOwnFonts + a).empty() && shown(f, s, kOwnFonts + 7).empty());
    s.drop(a);
    CHECK(s.own.size() == 1 && s.own[0].name == "Обложки" && s.own[size_t(s.add("Ещё"))].color == kFontColors[0]);      // первый незанятый цвет
    for (int i = 0; i < 6; ++i) s.add("К" + std::to_string(i));
    CHECK(s.own.size() == 8 && s.own[7].color == kFontColors[7] && s.own[size_t(s.add("Девятая"))].color == kFontColors[0]);
    s.put(b, {"Verdana"}, false);
    s.put(0, {"Verdana"}, false);
    CHECK(s.own[0].fonts == Names{"Caveat", "Пропавший"});
    for (int i = 0; i < 40; ++i) s.used("Ш" + std::to_string(i));
    CHECK(s.recent.size() == 30 && s.recent[0] == "Ш39");
    CHECK(fontBefore("arial", "Verdana") && fontBefore("Zebra", "Ёлка") && fontBefore("Ёлка", "Жук") && fontBefore("Дом", "Ёлка") && !fontBefore("б", "А"));
    std::printf("Полка шрифтов: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
