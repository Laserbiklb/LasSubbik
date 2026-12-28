#include "oldsettings.h"
#include "keys.h"
#include <algorithm>
#include <cctype>

namespace core {
namespace {
// Виды появления и циклы — в том же порядке, что у новой программы: сверено с кадрами старой, tests/caption_tests.cpp
constexpr const char *kMoves[] = {"none", "fade", "zoom_in", "zoom_out", "spring", "slide_up", "slide_down", "slide_left", "slide_right", "spin", "blur", "type", "letters", "words", "cursor", "drop", "scatter", "shuffle",
                                  "neon", "punch", "wipe", "wipe_left", "wipe_up", "wipe_down", "wipe_mid", "fall", "lift"};
constexpr const char *kAround[] = {"none", "pulse", "shake", "swing", "bounce", "spin", "float", "wave", "jitter", "blink", "glow", "rainbow", "neon", "colors"};
constexpr const char *kBlends[] = {"normal", "multiply", "overlay", "soft_light", "screen"};
template <std::size_t N> int at(const char *const (&list)[N], const std::string &s) { for (std::size_t i = 0; i < N; ++i) if (s == list[i]) return int(i); return 0; }

constexpr std::pair<const char *, const char *> kCommands[] = {
    {"play", "play"}, {"play_here", "play.here"}, {"step_back", "frame.prev"}, {"step_fwd", "frame.next"}, {"home", "go.start"}, {"end", "go.end"}, {"full", "full"}, {"select", "cursor"}, {"razor", "cut.tool"},
    {"pen", "pencil"}, {"split", "split"}, {"delete", "delete"}, {"marker", "marker"}, {"range_in", "range.in"}, {"range_out", "range.out"}, {"range_clear", "range.clear"}, {"snap", "magnet"}, {"record", "autokey"},
    {"key", "key.add"}, {"fit", "timeline.fit"}, {"copy", "copy"}, {"cut", "cut"}, {"paste", "paste"}, {"select_all", "select.all"}, {"undo", "undo"}, {"redo", "redo"}, {"import", "import"}, {"open", "open"},
    {"save", "save"}, {"save_as", "save.as"}, {"render", "render"}, {"frame", "save.frame"}, {"keys", "keys"}};

std::vector<std::string> strings(const Json &j, std::size_t most) {
    std::vector<std::string> r;
    for (const Json &x : j.array()) if (x.isString() && !x.toString().empty() && r.size() < most) r.push_back(x.toString());
    return r;
}
bool solid(const std::string &c) { return c.size() == 7 && c[0] == '#' && std::all_of(c.begin() + 1, c.end(), [](unsigned char x) { return std::isxdigit(x); }); }
}  // namespace

CueStyle oldStyle(const Json &o) {
    CueStyle s;
    const auto num = [&](const char *n, double &v) { v = o[n].toDouble(v); };
    const auto yes = [&](const char *n, bool &v) { v = o[n].toBool(v); };
    const auto str = [&](const char *n, std::string &v) { if (o[n].isString() && !o[n].toString().empty()) v = o[n].toString(); };
    str("font", s.face); num("size", s.size); yes("bold", s.bold); yes("italic", s.italic); str("color", s.color); yes("vertical", s.column);
    num("letter_spacing", s.letters); num("line_spacing", s.lines); num("scale_y", s.high); num("scale_x", s.wide);
    yes("outline_on", s.outline.on); num("outline", s.outline.width); str("outline_color", s.outline.color);
    yes("shadow", s.shadow); num("shadow_offset", s.shadowShift); num("shadow_blur", s.shadowBlur);
    str("shadow_color", s.shadowColor);
    if (s.shadowColor.size() == 7) s.shadowColor += "bf";                      // без своей прозрачности старая рисовала на 75 %
    yes("box", s.box); str("box_color", s.boxColor); num("box_opacity", s.boxOpacity); num("box_pad", s.boxPad); num("box_radius", s.boxRadius);
    yes("glow", s.glow); str("glow_color", s.glowColor); num("glow_strength", s.glowPower); num("glow_size", s.glowWidth);
    num("rotation", s.turn); num("offset_x", s.side); num("margin", s.offset); num("box_w", s.frameWide); num("box_h", s.frameHigh); num("opacity", s.opacity);
    s.blend = at(kBlends, o["blend"].toString());
    num("wear", s.wear);
    s.wearSeed = int(o["wear_seed"].toInt(1));
    const auto two = [&](const char *on, const char *to, const char *angle, Gradient &g, const std::string &first, const char *usual) {
        if (!o[on].toBool(false)) return;
        std::string second = usual;
        str(to, second);
        turnOn(g, first, second);
        num(angle, g.angle);
    };
    two("grad_on", "grad_color", "grad_angle", s.gradient, s.color, "#ffd400");
    two("outline_grad_on", "outline_grad_color", "outline_grad_angle", s.outline.gradient, s.outline.color, "#ff3b8a");
    s.in = at(kMoves, o["anim_in"].toString());
    s.out = at(kMoves, o["anim_out"].toString());
    s.loop = at(kAround, o["anim_loop"].toString());
    num("anim_in_ms", s.inMs); num("anim_out_ms", s.outMs); num("anim_loop_speed", s.loopSpeed);
    if (const std::string both = o["anim"].toString(); !s.in && !s.out) {      // прежняя одна анимация — и появление, и уход
        const int kind = both == "fade" ? 1 : both == "pop" ? 2 : both == "slide" ? 5 : 0;
        if (kind) { s.in = s.out = kind; s.inMs = s.outMs = o["anim_ms"].toDouble(250); }
    }
    return styleFrom(toJson(s));                                               // испорченное — в пределах
}

std::string oldKey(const std::string &name) {
    std::string mods, s = name;
    for (bool more = true; more;) {
        more = false;
        for (const char *m : {"Ctrl+", "Shift+", "Alt+"}) if (s.size() > std::string(m).size() && s.starts_with(m)) { mods += m; s.erase(0, std::string(m).size()); more = true; }
    }
    static constexpr std::pair<const char *, const char *> kNames[] = {
        {"Return", "Enter"}, {"Left", "←"}, {"Right", "→"}, {"Up", "↑"}, {"Down", "↓"}, {"Del", "Delete"}, {"Ins", "Insert"}, {"PgUp", "PageUp"}, {"PgDown", "PageDown"},
        {";", "VK186"}, {"=", "VK187"}, {",", "VK188"}, {"-", "VK189"}, {".", "VK190"}, {"/", "VK191"}, {"`", "VK192"}, {"[", "VK219"}, {"\\", "VK220"}, {"]", "VK221"}, {"'", "VK222"}};
    for (const auto &[was, now] : kNames) if (s == was) { s = now; break; }
    const Key k = parseKey(mods + s);
    return k.vk ? keyText(k) : std::string();
}

bool oldSettings(const std::string &text, OldSettings &out) {
    Json j;
    if (!Json::parse(text.starts_with("\xEF\xBB\xBF") ? std::string_view(text).substr(3) : std::string_view(text), j) || !j.isObject()) return false;
    // Есть у любой версии старой программы и вместе не встречаются у чужих файлов
    if (!j["presets"].isObject() || j["volume"].isNull()) return false;
    OldSettings r;
    for (const auto &[name, style] : j["presets"].object()) if (!name.empty() && style.isObject() && r.styles.size() < 500) r.styles.push_back({name, oldStyle(style)});
    if (const std::string d = j["default_preset"].toString(); std::any_of(r.styles.begin(), r.styles.end(), [&](const NamedStyle &s) { return s.name == d; })) r.freshStyle = d;
    for (const auto &[id, list] : j["hotkeys"].object()) {
        if (!list.isArray()) continue;
        for (const auto &[was, now] : kCommands) if (id == was) {
            std::vector<std::string> keys;
            for (const std::string &k : strings(list, 2)) if (const std::string x = oldKey(k); !x.empty()) keys.push_back(x);
            if (keys.empty() && !list.array().empty()) break;                  // таких клавиш здесь нет — останется обычная
            r.keys[now] = std::move(keys);                                     // пустой список — команда отключена
        }
    }
    r.words = strings(j["spell_ignore"], 5000);
    for (const std::string &c : strings(j["colors"], 200)) if (solid(c)) r.colors.push_back(c);
    r.fonts.favorites = strings(j["font_favorites"], 2000);
    r.fonts.recent = strings(j["font_recent"], 20);
    int n = 0;
    for (const auto &[name, list] : j["font_categories"].object()) {
        const std::string tidy = FontShelf::tidy(name), color = j["font_category_colors"][name].toString();
        if (tidy.empty() || r.fonts.taken(tidy) || !list.isArray()) continue;
        r.fonts.own.push_back({tidy, solid(color) ? std::stoi(color.substr(1), nullptr, 16) : kFontColors[std::size_t(n++) % std::size(kFontColors)], strings(list, 2000)});
    }
    r.promptTranslate = j["prompt_translate"].toString();
    r.promptCover = j["prompt_cover"].toString();
    r.deepl = j["deepl_key"].toString();
    r.groq = j["groq_key"].toString();
    r.assembly = j["assembly_key"].toString();

    r.other = Json(Json::Object{});
    const auto flag = [&](const char *was, const char *now) { if (!j[was].isNull()) r.other.set(now, j[was].toBool()); };
    flag("ripple_gap", "closeGaps"); flag("ripple_start", "toStart"); flag("touchpad", "touchpad"); flag("snap", "magnet"); flag("notify_on", "windowsNotify"); flag("animations", "motion");
    flag("always_save", "saveSilently"); flag("auto_update", "updateAuto"); flag("show_source", "showOriginal");
    if (!j["volume"].isNull()) r.other.set("volume", std::clamp<std::int64_t>(j["volume"].toInt(100), 0, 100));
    if (!j["mask_brush"].isNull()) r.other.set("maskBrush", std::clamp<std::int64_t>(std::int64_t(j["mask_brush"].toDouble(20)), 1, 500));
    if (const std::string s = j["toast_pos"].toString(); s == "br" || s == "bl" || s == "tr" || s == "tl" || s == "c") r.other.set("messageSpot", s);
    if (const std::string s = j["track_mode"].toString(); s == "object" || s == "plane" || s == "shape") r.other.set("trackWay", s == "shape" ? "form" : s);
    // Нейросеть без интернета здесь другая: выбор способа тот же, модель — обычная
    if (const std::string s = j["translate_with"].toString(); s == "chatgpt" || s == "deepl" || s == "offline") r.other.set("translateWay", s == "offline" ? "here" : s);
    const std::string where = j["asr_where"].toString();
    r.other.set("asrWhere", where == "groq" && !r.groq.empty() ? "groq" : where == "assembly" && !r.assembly.empty() ? "assemblyai" : "here");
    if (!j["pen_color"].isNull() || !j["pen_size"].isNull()) {
        const std::string shape = j["pen_shape"].toString();
        Json pen{Json::Object{}};
        pen.set("shape", shape == "ellipse" ? std::string("oval") : shape == "rect" || shape == "line" || shape == "arrow" ? shape : std::string("free"));
        if (solid(j["pen_color"].toString())) pen.set("color", j["pen_color"].toString());
        pen.set("width", std::clamp(j["pen_size"].toDouble(10), 1., 200.));
        pen.set("fill", j["pen_fill"].toBool());
        r.other.set("pen", std::move(pen));
    }
    if (!j["font_cyr"].isNull()) r.other.set("fontsRussian", j["font_cyr"].toBool());
    if (!j["font_on_video"].isNull()) r.other.set("fontsVideo", j["font_on_video"].toBool());
    out = std::move(r);
    return true;
}

int addStyles(std::vector<NamedStyle> &own, const std::vector<NamedStyle> &from, const std::string &suffix, std::map<std::string, std::string> &renamed) {
    int n = 0;
    const auto find = [&](const std::string &name) { return std::find_if(own.begin(), own.end(), [&](const NamedStyle &s) { return s.name == name; }); };
    for (const NamedStyle &s : from) {
        std::string name = s.name;
        auto i = find(name);
        if (i != own.end() && i->style == s.style) continue;
        if (i != own.end()) {
            name += suffix;
            for (int k = 2; (i = find(name)) != own.end() && !(i->style == s.style); ++k) name = s.name + suffix + " " + std::to_string(k);
            renamed[s.name] = name;
            if (i != own.end()) continue;                                      // переносили раньше
        }
        n += keepStyle(own, name, s.style);
    }
    return n;
}

void addShelf(FontShelf &own, const FontShelf &from) {
    own.setFavorite(from.favorites, true);
    for (const FontCategory &c : from.own) {
        auto i = std::find_if(own.own.begin(), own.own.end(), [&](const FontCategory &x) { return sameFont(x.name, c.name); });
        if (i == own.own.end()) { own.own.push_back(c); continue; }
        for (const std::string &f : c.fonts) if (std::none_of(i->fonts.begin(), i->fonts.end(), [&](const std::string &x) { return sameFont(x, f); })) i->fonts.push_back(f);
    }
    for (const std::string &f : from.recent) if (own.recent.size() < 30 && std::none_of(own.recent.begin(), own.recent.end(), [&](const std::string &x) { return sameFont(x, f); })) own.recent.push_back(f);
}

}  // namespace core
