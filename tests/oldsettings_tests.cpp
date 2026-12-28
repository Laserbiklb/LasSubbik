// Перенос из старого LasSubbik: придуманный settings.json — стили, клавиши, слова, шрифты, остальное.
#include "oldsettings.h"
#include "cueanim.h"
#include <algorithm>
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#endif

using namespace core;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

static const char *const kFile = R"json({
 "presets": {
  "Жёлтый": {"font": "Impact", "size": 72, "bold": false, "color": "#ffd400", "outline": 6, "outline_color": "#101010", "shadow_color": "#000000", "margin": 90, "offset_x": -40, "rotation": 5, "blend": "screen", "wear": 30, "wear_seed": 7,
             "anim_in": "slide_up", "anim_in_ms": 500, "anim_out": "fall", "anim_loop": "wave", "anim_loop_speed": 150, "grad_on": true, "grad_color": "#ff0000", "grad_angle": 45},
  "Прежний": {"anim": "pop", "anim_ms": 320, "shadow_color": "#11223344", "vertical": true, "scale_y": 130},
  "Битый": {"size": "много", "outline": -500, "color": 12}
 },
 "default_preset": "Жёлтый", "volume": 63, "colors": ["#12ab34", "красный", "#FFFFFF"],
 "hotkeys": {"play": ["Return", "Ctrl+["], "razor": ["X"], "marker": [], "snap": ["Media Play"], "неизвестная": ["Q"], "step_back": ["Shift+Left", "PgUp", "A"]},
 "spell_ignore": ["Лазербик", "", "имба"], "font_favorites": ["Impact", "Lobster"], "font_recent": ["Comic Sans MS"],
 "font_categories": {"Мемы": ["Impact", "Bangers"], "  ": ["X"]}, "font_category_colors": {"Мемы": "#ff8800"},
 "prompt_translate": "Переводи весело", "deepl_key": "k-deepl", "groq_key": "", "assembly_key": "k-as", "asr_where": "groq",
 "ripple_gap": false, "snap": false, "touchpad": true, "toast_pos": "tl", "track_mode": "shape", "translate_with": "offline", "mask_brush": 35.5, "pen_shape": "ellipse", "pen_color": "#abcdef", "pen_size": 22, "pen_fill": true, "font_cyr": true
})json";

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    OldSettings o;
    CHECK(!oldSettings("", o) && !oldSettings("{}", o) && !oldSettings("[1]", o) && !oldSettings("{\"presets\": 5, \"volume\": 1}", o) && !oldSettings("{\"format\":1,\"program\":\"LasSubbik 2\"}", o));
    CHECK(oldSettings(kFile, o) && oldSettings(std::string("\xEF\xBB\xBF") + kFile, o));
    CHECK(o.styles.size() == 3 && o.styles[0].name == "Жёлтый" && o.freshStyle == "Жёлтый");
    if (o.styles.size() == 3) {
        const CueStyle &s = o.styles[0].style;
        CHECK(s.face == "Impact" && s.size == 72 && !s.bold && s.color == "#ffd400" && s.outline.width == 6 && s.outline.color == "#101010" && s.shadowColor == "#000000bf" && s.offset == 90 && s.side == -40 && s.turn == 5);
        CHECK(s.blend == 4 && s.wear == 30 && s.wearSeed == 7);
        CHECK(s.in == int(Enter::Up) && s.inMs == 500 && s.out == int(Enter::Fall) && s.loop == int(Around::Wave) && s.loopSpeed == 150);
        CHECK(s.gradient.on && s.gradient.kind == Gradient::Linear && s.gradient.angle == 45 && s.gradient.scale == 100 && s.gradient.dots.size() == 2 && s.gradient.dots[0].color == "#ffd400" && s.gradient.dots[1].color == "#ff0000");
        const CueStyle &b = o.styles[1].style;
        CHECK(b.in == int(Enter::ZoomIn) && b.out == b.in && b.inMs == 320 && b.outMs == 320 && b.shadowColor == "#11223344" && b.column && b.high == 130 && b.face == "Arial");
        const CueStyle &c = o.styles[2].style;
        CHECK(c.size == 56 && c.outline.width >= 0 && c.color == "#ffffff");
    }
    CHECK(o.keys.size() == 4 && o.keys["play"] == std::vector<std::string>({"Enter", "Ctrl+VK219"}) && o.keys["cut.tool"] == std::vector<std::string>{"X"});
    CHECK(o.keys.contains("marker") && o.keys["marker"].empty() && !o.keys.contains("magnet") && o.keys["frame.prev"] == std::vector<std::string>({"Shift+←", "PageUp"}));
    CHECK(oldKey("Ctrl+Shift+Z") == "Ctrl+Shift+Z" && oldKey("F11") == "F11" && oldKey("Space") == "Space" && oldKey("Alt+-") == "Alt+VK189" && oldKey("Ы").empty() && oldKey("").empty());
    CHECK(o.words == std::vector<std::string>({"Лазербик", "имба"}) && o.colors == std::vector<std::string>({"#12ab34", "#FFFFFF"}));
    CHECK(o.fonts.favorites.size() == 2 && o.fonts.own.size() == 1 && o.fonts.own[0].name == "Мемы" && o.fonts.own[0].color == 0xff8800 && o.fonts.own[0].fonts.size() == 2 && o.fonts.recent.size() == 1);
    CHECK(o.promptTranslate == "Переводи весело" && o.promptCover.empty() && o.deepl == "k-deepl" && o.groq.empty() && o.assembly == "k-as");
    CHECK(o.other["asrWhere"].toString() == "here");       // ключа Groq нет
    CHECK(!o.other["closeGaps"].toBool(true) && !o.other["magnet"].toBool(true) && o.other["touchpad"].toBool() && o.other["toStart"].isNull() && o.other["volume"].toInt() == 63 && o.other["maskBrush"].toInt() == 35);
    CHECK(o.other["messageSpot"].toString() == "tl" && o.other["trackWay"].toString() == "form" && o.other["translateWay"].toString() == "here" && o.other["fontsRussian"].toBool());
    CHECK(o.other["pen"]["shape"].toString() == "oval" && o.other["pen"]["color"].toString() == "#abcdef" && o.other["pen"]["width"].toDouble() == 22 && o.other["pen"]["fill"].toBool());

    // Занятое имя получает пометку, одинаковое пропускается, второй перенос ничего не добавляет
    std::vector<NamedStyle> own{{"Прежний", CueStyle()}, {"Мой", CueStyle()}};
    std::map<std::string, std::string> renamed;
    CHECK(addStyles(own, o.styles, " (из старой)", renamed) == 3 && own.size() == 5 && renamed.size() == 1 && renamed["Прежний"] == "Прежний (из старой)");
    CHECK(std::any_of(own.begin(), own.end(), [](const NamedStyle &s) { return s.name == "Прежний (из старой)" && s.style.column; }) && std::any_of(own.begin(), own.end(), [](const NamedStyle &s) { return s.name == "Прежний" && s.style == CueStyle(); }));
    renamed.clear();
    CHECK(addStyles(own, o.styles, " (из старой)", renamed) == 0 && own.size() == 5 && renamed["Прежний"] == "Прежний (из старой)");
    FontShelf shelf;
    shelf.favorites = {"impact"};
    shelf.own = {{"мемы", 0x123456, {"Oswald", "bangers"}}};
    addShelf(shelf, o.fonts);
    CHECK(shelf.favorites.size() == 2 && shelf.own.size() == 1 && shelf.own[0].color == 0x123456 && shelf.own[0].fonts.size() == 3 && shelf.recent.size() == 1);
    std::printf("Перенос из старой программы: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
