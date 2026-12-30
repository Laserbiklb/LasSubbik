// Проверка общей части: без окна, Qt и Windows. Собирается и в облаке.
#include "frameindex.h"
#include "hotkeys.h"
#include "secret.h"
#include "layout.h"
#include "messages.h"
#include "timecode.h"
#include <cstdio>
#include <algorithm>
#include <limits>
#include <random>

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
using namespace core;

static void time() {
    CHECK(formatTime(32.48) == "00:32.480");
    CHECK(formatTime(0) == "00:00.000");
    CHECK(fileTime(83.4) == "01-23-400" && fileTime(3683.4) == "1-01-23-400" && fileTime(0) == "00-00-000");
    CHECK(formatTime(59.9996) == "01:00.000");
    CHECK(formatTime(3723.5) == "1:02:03.500");
    CHECK(formatTime(-2.5) == "-00:02.500");
    CHECK(formatMark(12, 6) == "00:12");
    CHECK(formatMark(12.5, .5) == "00:12.500");
    // Масштаб макета: 6 секунд — 123,7 точки
    const double k = 123.7 / 6;
    CHECK(markStep(k, 90) == 6);
    const auto m = marks(9, k, 1154);
    CHECK(m.size() == 10 && m[0].seconds == 6 && m[1].seconds == 12 && m[1].x > 61 && m[1].x < 62.5);
    CHECK(marks(0, k, 0).empty() && marks(0, 0, 100).empty());
    for (double z = .001; z < 50000; z *= 1.7) {  // подписи не слипаются и их не бывает слишком много
        const auto v = marks(5, z, 1900);
        CHECK(v.size() <= 24);
        for (size_t i = 1; i < v.size(); ++i) CHECK(v[i].x - v[i - 1].x >= 89.9);
    }
}

static void window() {
    // Главный лист макета 1366×768
    LayoutOut o = layout({1366, 768});
    CHECK((o.left == Rect{0, 40, 300, 431}));
    CHECK((o.preview == Rect{300, 40, 766, 431}));
    CHECK((o.right == Rect{1066, 40, 300, 431}));
    CHECK((o.timeline == Rect{0, 471, 1366, 275}));
    CHECK((o.hint == Rect{0, 746, 1366, 22}));
    // Самое маленькое окно 1280×672
    o = layout({1280, 672});
    CHECK(o.preview.h >= 382 && o.preview.h <= 383 && o.preview.w == 680);
    CHECK(layout({1920, 1080}).left.w == 360);
    CHECK(sideWidth(1500) == 300 && sideWidth(1501) == 360 && sideWidth(1200) == 300 && sideWidth(1199) == 240);
    // Во всех размерах ряды заполняют окно без дыр, таймлайн не меньше 160 под полосой инструментов
    for (int w = 800; w < 4000; w += 97)
        for (int h = 560; h < 2300; h += 61)
            for (int t : {0, 50, 300, 5000}) {
                LayoutIn in{w, h};
                in.timelineHeight = t;
                o = layout(in);
                CHECK(o.left.w + o.preview.w + o.right.w == w);
                CHECK(o.preview.h + o.timeline.h == h - 62 && o.timeline.h >= kTimelineMin && o.preview.h >= kPreviewMin);
            }
    // Место оторванной панели занимают соседи
    LayoutIn in{1366, 768};
    in.timeline = false;
    CHECK((layout(in).preview == Rect{300, 40, 766, 706}) && layout(in).left.h == 706);
    in.preview = false;
    CHECK((layout(in).empty == Rect{300, 40, 766, 706}));
    in.timeline = true;
    CHECK((layout(in).timeline == Rect{300, 40, 766, 706}));
    in.preview = true, in.left = false;
    CHECK(layout(in).preview.x == 0 && layout(in).preview.w == 1066);
    // Блоки переставлены
    LayoutIn mine{1366, 768};
    mine.at.left = 1;                                      // список — к настройкам, слева пусто
    o = layout(mine);
    CHECK((o.preview.x == 0 && o.preview.w == 1066 && o.left.x == 1066 && o.right.x == 1066 && o.left.y == 40 && o.right.y == o.left.y + o.left.h && o.left.h + o.right.h == o.preview.h && !o.side[0].w && o.side[1].w && o.stack.w == 300));
    mine.at.leftBelow = true;
    mine.at.share = .3;
    o = layout(mine);
    CHECK(o.right.y == 40 && o.left.y == 40 + o.right.h && o.right.h < o.left.h);
    mine.at = {};
    mine.at.timelineTop = true;
    o = layout(mine);
    CHECK(o.timeline.y == 40 && o.preview.y == o.timeline.y + o.timeline.h && o.preview.y + o.preview.h == o.hint.y && o.left.y == o.preview.y);
    for (int w = 800; w < 3000; w += 131) for (int a = 0; a < 4; ++a) for (const int wide : {0, 100, 500, 5000}) for (const double share : {0., .5, 1.}) {
        LayoutIn x{w, 700};
        x.at.left = a & 1; x.at.right = a >> 1; x.at.wide[0] = x.at.wide[1] = wide; x.at.share = share;
        o = layout(x);
        const int l = std::max(o.left.x == 0 ? o.left.w : 0, o.right.x == 0 ? o.right.w : 0), r = w - o.preview.x - o.preview.w;
        CHECK(o.preview.x == l && o.preview.w >= std::min(kMiddleMin, w - 2 * sideWidth(w)) && r >= 0 && o.left.h > 0 && o.right.h > 0);
    }
    // Куда встанет: край окна, половина соседа, середина — никуда
    const LayoutIn usual{1366, 768};
    auto d = dockAt(usual, DockPart::List, 1200, 60);
    CHECK(d && d->at.left == 1 && !d->at.leftBelow && d->place.x == 1066 && d->place.y == 40);
    d = dockAt(usual, DockPart::List, 1200, 460);
    CHECK(d && d->at.left == 1 && d->at.leftBelow && d->place.y > 40);
    d = dockAt(usual, DockPart::List, 30, 200);
    CHECK(d && d->at == usual.at);
    CHECK(!dockAt(usual, DockPart::List, 683, 200) && !dockAt(usual, DockPart::List, -5, 200) && !dockAt(usual, DockPart::Timeline, 683, 380));
    d = dockAt(usual, DockPart::Look, 100, 60);
    CHECK(d && d->at.right == 0 && d->at.leftBelow && d->place.y == 40);
    d = dockAt(usual, DockPart::Timeline, 683, 60);
    CHECK(d && d->at.timelineTop && d->place.y == 40);
    CHECK((fitFrame(766, 431, 1920, 1080) == Rect{0, 0, 766, 431}));
    CHECK((fitFrame(766, 431, 1080, 1920) == Rect{262, 0, 242, 431}));
    CHECK((fitFrame(0, 431, 1080, 1920) == Rect{}));
    // Приближение: точка под мышью остаётся на месте, кадр не отрывается от краёв
    for (const double k : {1.1, 2., 5., 12.})
        for (const double px : {10., 383., 700.})
            for (const double py : {5., 215., 430.}) {
                const Zoom a = zoomAt(766, 431, 1920, 1080, {}, k, px, py);
                const Rect r = zoomedFrame(766, 431, 1920, 1080, a);
                CHECK(a.k == k && r.x <= 0 && r.y <= 0 && r.x + r.w >= 766 && r.y + r.h >= 431);
                CHECK(std::abs((px - r.x) / r.w - px / 766) < .002 && std::abs((py - r.y) / r.h - py / 431) < .004);
                const Zoom b = zoomAt(766, 431, 1920, 1080, a, 1.02, px, py);
                CHECK((b == Zoom{}));
                CHECK(zoomAt(766, 431, 1920, 1080, a, 99, px, py).k == 12);
            }
    // Вертикальный кадр в широком окне: пока по ширине помещается, стоит посередине
    CHECK(boundZoom(766, 431, 1080, 1920, {2, .1, .1}).x == .5 && std::abs(boundZoom(766, 431, 1080, 1920, {2, .1, .1}).y - .25) < 1e-9);
    CHECK((zoomMap(1000, 600, 1920, 1080, 1) == Rect{854, 512, 132, 74}) && (zoomMap(1000, 600, 1080, 1920, 1) == Rect{902, 436, 84, 150}));
    CHECK((zoomMap(1000, 600, 1920, 1080, 2) == Rect{708, 423, 264, 149}));
    // «Перейти ко времени»
    const auto time = [](const char *s) { const auto t = parseTime(s); return t && t->frame < 0 ? t->seconds * (t->relative ? t->relative : 1) : -999; };
    CHECK(time("1:23.5") == 83.5 && time("0:01:23") == 83 && time("83") == 83 && time("+5") == 5 && time("−2.5") == -2.5 && time("-2,5") == -2.5 && time("01:05,700") == 65.7);
    CHECK(time(" 1:01:05.250 ") == 3665.25 && time("90:00") == 5400 && time(".5") == .5 && time("5.") == 5);
    CHECK(parseTime("120к")->frame == 120 && parseTime("120 К")->frame == 120 && parseTime("7k")->frame == 7 && parseTime("+3к")->relative == 1);
    for (const char *s : {"", " ", "+", "к", ":", "1:", ":5", "1::2", "1:2:3:4", "1:75", "1.2.3", "1.5к", "1:2к", "абв", "5с", "--5", "1e5", "99999999999999999999999999"}) CHECK(!parseTime(s));
}

static Message msg(const char32_t *t, bool sticky = false) { Message m; m.title = t; m.sticky = sticky; return m; }

static void messages() {
    Message m = msg(U"Готово");
    CHECK(toastDurationMs(m) == 4000);
    m.title.assign(75, U'а');
    CHECK(toastDurationMs(m) == 8000);
    m.title.assign(500, U'а');
    CHECK(toastDurationMs(m) == 10000);
    m.title = U"Да";
    m.actions = {1};
    CHECK(toastDurationMs(m) == 8000);

    MessageCenter c;
    CHECK(c.nextEvent() == -1);
    const int a = c.add(msg(U"а"), 0);
    CHECK(c.add(msg(U"а"), 1000) == a && c.visible().size() == 1 && c.visible()[0].m.count == 2);
    CHECK(c.nextEvent() == 5000 && !c.tick(4999) && c.tick(5000) && c.visible().empty());
    CHECK(c.add(msg(U"а"), 6000) != a);  // первая уже исчезла — это новая плашка
    c.add(msg(U"б"), 6100), c.add(msg(U"в"), 6200), c.add(msg(U"г"), 6300);
    CHECK(c.visible().size() == 3 && c.visible()[0].m.title == U"б");
    // Мышь на плашке останавливает время
    const int b = c.visible()[0].m.id;
    c.hover(b, true, 7000);
    c.tick(60000);
    CHECK(c.visible().size() == 1);
    c.hover(b, false, 60000);
    CHECK(c.nextEvent() == 60000 + 4000 - 900);
    // «Пока не закроют» не вытесняются, новая ждёт
    MessageCenter s;
    const int first = s.add(msg(U"1", true), 0);
    s.add(msg(U"2", true), 0), s.add(msg(U"3", true), 0), s.add(msg(U"4"), 0);
    CHECK(s.visible().size() == 3 && s.visible()[2].m.title == U"3" && !s.tick(999999));
    s.close(first);
    CHECK(s.nextEvent() == 0 && s.tick(1000000) && s.visible().size() == 3 && s.visible()[2].m.title == U"4");
    // Колокольчик: последние 100, точка только при непрочитанной ошибке
    CHECK(!s.unreadErrors());
    for (int i = 0; i < 150; ++i) { Message e; e.title = std::u32string(size_t(i + 1), U'е'); e.kind = MessageKind::Error; s.add(e, 0); }
    CHECK(s.history().size() == 100 && s.history().front().title.size() == 150 && s.unreadErrors());
    s.markRead();
    CHECK(!s.unreadErrors());
}

static void keys() {
    for (const char *t : {"Ctrl+Z", "Ctrl+Shift+Z", "F", "F11", "Space", "Alt+G", "Delete", "←", "Shift+Z", "Ctrl+Shift+E", "7", "F1"})
        CHECK(keyText(parseKey(t)) == t);
    CHECK(parseKey("Ctrl+").vk == 0 && parseKey("Ы").vk == 0 && parseKey("F25").vk == 0 && parseKey("").vk == 0);
    CHECK(parseKey("V").vk == 'V');
    auto field = [](const char *t, Focus f) { return keyBelongsToField(parseKey(t), f); };
    for (const char *t : {"V", "Space", "Ctrl+Z", "F1"}) CHECK(!field(t, Focus::None));
    for (const char *t : {"V", "Space", "Delete", "←", "Shift+Z", "Ctrl+Z", "Ctrl+Shift+X", "Ctrl+B", "Ctrl+Shift+←", "Alt+↑"}) CHECK(field(t, Focus::Text));
    for (const char *t : {"F1", "F11", "Ctrl+S", "Ctrl+M", "Alt+G", "Ctrl+Shift+S"}) CHECK(!field(t, Focus::Text));
    for (const char *t : {"Ctrl+Z", "Ctrl+Y", "Ctrl+Shift+Z", "Ctrl+B"}) CHECK(!field(t, Focus::Number));
    for (const char *t : {"5", "Ctrl+A", "↑", "Enter", "Home"}) CHECK(field(t, Focus::Number));
    CHECK(field("Space", Focus::Control) && field("Enter", Focus::Control) && !field("V", Focus::Control) && !field("Ctrl+Z", Focus::Control));
}

static void hotkeys() {
    // Любая клавиша переживает запись: буквы без латинского знака — по коду
    for (int vk = 1; vk < 255; ++vk) for (int m = 0; m < 8; ++m) { const Key k{vk, (m & 1) != 0, (m & 2) != 0, (m & 4) != 0}; CHECK(parseKey(keyText(k)) == k); }
    CHECK(plainVk(0x65) == '5' && plainVk(0x6B) == 0xBB && plainVk(0x6D) == 0xBD && plainVk(0x6A) == 0x6A && plainVk('V') == 'V');
    auto key = [](const char *t) { return parseKey(t); };
    for (const char *t : {"Esc", "Ctrl+Esc", "Ctrl+Shift+Esc", "Tab", "Shift+Tab", "Alt+Tab", "F2", "F10", "Alt+F4", "Alt+←", "Alt+Shift+↑", "Alt+Space"}) CHECK(!keyAllowed(key(t)));
    for (int vk : {0x10, 0x11, 0x12, 0x5B, 0x5C, 0x14, 0xA3, 0}) CHECK(!keyAllowed({vk, true}));
    for (const char *t : {"V", "Ctrl+A", "Ctrl+Z", "Ctrl+Shift+X", "F1", "F11", "Space", "Enter", "Delete", "Ctrl+F2", "Ctrl+←", "Alt+G", "VK186"}) CHECK(keyAllowed(key(t)));

    const auto make = [&] {
        KeyMap m;
        m.add("split", {key("Ctrl+B")});
        m.add("delete", {key("Delete"), key("Backspace")});
        m.add("cursor", {key("V")});
        m.add("mute", {});
        return m;
    };
    KeyMap m = make();
    CHECK(!m.anyChanged() && m.saved().empty() && m.owner(key("Ctrl+B")) == "split" && m.owner(key("Q")).empty());
    // Занятая клавиша переходит, у прежней команды убирается
    CHECK(m.assign("mute", 0, key("Ctrl+B")) == "split" && m.keys("split").empty() && m.owner(key("Ctrl+B")) == "mute" && m.changed("split") && m.changed("mute"));
    CHECK(m.assign("mute", 1, key("F2")).empty() && m.keys("mute").size() == 1);       // запрещённая
    CHECK(m.assign("mute", 1, key("Ctrl+B")).empty() && m.keys("mute").size() == 1);   // уже есть
    CHECK(m.assign("cursor", 1, key("Q")).empty() && m.keys("cursor").size() == 2);
    CHECK(m.assign("cursor", 0, key("Q")).empty() && m.keys("cursor")[0] == key("Q") && m.keys("cursor")[1] == key("V"));
    const KeyMap::Saved s = m.saved();
    CHECK(s.size() == 3 && s.at("split").empty() && s.at("mute") == std::vector<std::string>{"Ctrl+B"});
    KeyMap n = make();
    n.load(s);
    for (const char *id : {"split", "delete", "cursor", "mute"}) CHECK(n.keys(id) == m.keys(id));
    // Вернуть одну: своя клавиша забирается обратно
    const auto from = n.reset("split");
    CHECK(from.size() == 1 && from[0].second == "mute" && n.keys("split").size() == 1 && n.keys("mute").empty() && !n.changed("mute"));
    n.clear("delete", 0);
    CHECK(n.keys("delete") == std::vector<Key>{key("Backspace")});
    n.resetAll();
    CHECK(!n.anyChanged() && n.keys("delete").size() == 2);
    // Новая версия: у новой команды обычная клавиша занята человеком — остаётся у него
    KeyMap later = make();
    later.add("new", {key("Q"), key("F7")});
    later.load(s);
    CHECK(later.owner(key("Q")) == "cursor" && later.keys("new") == std::vector<Key>{key("F7")});
    // Чужой или испорченный файл: незнакомое, запрещённое и повторы пропускаются
    KeyMap odd = make();
    odd.load({{"nobody", {"Q"}}, {"split", {"F10", "Ы", "", "W", "W", "E", "R"}}, {"cursor", {"W"}}});
    CHECK(odd.keys("split") == (std::vector<Key>{key("W"), key("E")}) && odd.keys("cursor").empty() && odd.keys("delete").size() == 2);
}

static void secrets() {
    std::string s;
    CHECK(!openSecret("", s) && !openSecret("не base64", s) && !openSecret("AAAA", s) && sealSecret("").empty());
#ifdef _WIN32
    const std::string key = "gsk_Пример-1234567890", a = sealSecret(key);
    CHECK(a.size() > 100 && a.find("gsk_") == std::string::npos && openSecret(a, s) && s == key);
    std::string bad = a;
    bad[a.size() / 2] = bad[a.size() / 2] == 'A' ? 'B' : 'A';
    CHECK(!openSecret(bad, s) && s.empty());
#endif
}

static void frames() {
    // Умножение с делением сверяется с точным целым: a·b/c = q и остаток
    CHECK(scaled(1, kFlicks, 24) == kFlicks / 24 && scaled(-3, 10, 4) == -8 && scaled(5, 1, 2) == 3 && scaled(0, 5, 7) == 0);
    CHECK(scaled(1'000'000'007'000'000'003, 1001 * kFlicks, 1001 * kFlicks) == 1'000'000'007'000'000'003);
    CHECK(scaled(90'000ll * 3600 * 100, kFlicks, 90'000) == kFlicks * 360'000);
    CHECK(scaled(999'999'999'999, 1001 * kFlicks, 1'000'000'000'000) == 1001 * kFlicks - 1);  // без 0,7063 — вверх до целого
    // Порядок в файле I P B B, показ I B B P; второй кусок — открытый: два кадра показаны до своего опорного
    //                  показ:  0 3 1 2 | 6 4 5 7
    std::vector<Packet> p;
    const int order[] = {0, 3, 1, 2, 6, 4, 5, 7};
    for (int i = 0; i < 8; ++i) p.push_back({order[i] * 512 + 1024, i * 512, 512, i == 0 || i == 4});
    FrameIndex x = FrameIndex::build(p, 1, 15360, 1024);
    CHECK(x.size() == 8 && x.keys() == 2 && x.time(0) == 0 && x.time(3) == kFlicks / 10 && x.duration() == kFlicks * 8 / 30 && !x.variable());
    const int need[] = {0, 0, 0, 0, 0, 0, 1, 1};
    for (int i = 0; i < 8; ++i) CHECK(x.keyOf(i) == need[i] && x.find(x.pts(i)) == i);
    CHECK(x.find(1) == -1);
    const std::int64_t f = kFlicks / 30;
    CHECK(x.at(-5) == 0 && x.at(0) == 0 && x.at(f - 40000) == 0 && x.at(f) == 1 && x.at(f * 3 + f / 2) == 3 && x.at(f * 100) == 7);
    CHECK(x.before(f) == 0 && x.before(f + f / 2) == 1 && x.before(f * 8) == 7 && x.before(0) == 0);
    // Файл начинается с середины: до первого опорного кадра показывать нечего; скрытый кадр читается, но не показывается
    std::vector<Packet> cut{{0, 0, 1, false}, {1, 1, 1, false}, {2, 2, 1, true, true}, {3, 3, 1, false}, {4, 4, 1, false}, {4, 5, 1, false}};
    x = FrameIndex::build(cut, 1, 25, 0);
    CHECK(x.size() == 2 && x.pts(0) == 3 && x.keyOf(1) == 0);
    x = FrameIndex::build({}, 1, 25, 0);
    CHECK(x.empty() && x.at(0) == -1 && x.duration() == 0);
    // MKV хранит время до 1 мс: в проекте той же частоты кадры не повторяются и не теряются, вперёд и назад
    for (const auto &[n, d] : {std::pair<std::int64_t, std::int64_t>{24000, 1001}, {30000, 1001}, {60000, 1001}, {30, 1}, {60, 1}, {120, 1}, {25, 1}}) {
        std::vector<Packet> m;
        for (int i = 0; i < 20000; ++i) m.push_back({scaled(i, d * 1000, n), scaled(i, d * 1000, n), 1000 * d / n, i % 250 == 0});
        x = FrameIndex::build(m, 1, 1000, 0);
        bool good = !x.variable();
        for (int i = 0; i < 20000; ++i) {
            const std::int64_t t = scaled(i, d * kFlicks, n);
            good = good && x.at(t) == i && (!i || x.before(t) == i - 1);
        }
        CHECK(good);
    }
    // Крупная единица (AVI): кадр не показывается на полкадра раньше
    for (Packet &q : p) { q.pts = (q.pts - 1024) / 512; q.dts /= 512; q.duration = 1; }
    x = FrameIndex::build(p, 1, 30, 0);
    CHECK(x.at(f / 2) == 0 && x.at(f) == 1 && x.at(f + f / 2) == 1);
    // Телефон: кадры неровно. Сохранение и чтение, обрыв и порча в любом месте
    std::mt19937 rnd(7);
    std::vector<Packet> v;
    std::int64_t t = -3000;
    for (int i = 0; i < 5000; ++i) { v.push_back({t, i % 7 ? t - 100 : std::numeric_limits<std::int64_t>::min(), 0, i % 40 == 0}); t += 2000 + rnd() % 3000; }
    x = FrameIndex::build(v, 1, 90000, -3000);
    CHECK(x.variable() && x.size() == 5000);
    const std::string s = x.save();
    FrameIndex y;
    CHECK(FrameIndex::load(s, y) && y == x && s.size() < 25000);
    bool safe = true;
    for (std::size_t i = 0; i < s.size(); i += 13) {
        std::string bad = s;
        bad[i] = char(bad[i] ^ 0x41);
        safe = safe && !FrameIndex::load(bad, y) && !FrameIndex::load(std::string_view(s).substr(0, i), y);
    }
    CHECK(safe && y == x);
}

// Отдаление: кадр посередине и меньше окна, рядом с единицей — весь кадр
static void farZoom() {
    const Zoom z = zoomAt(1600, 900, 1920, 1080, {}, .5, 10, 10);
    const Rect f = zoomedFrame(1600, 900, 1920, 1080, z);
    CHECK(z.k == .5 && z.x == .5 && f.w == 800 && f.h == 450 && f.x == 400 && f.y == 225);
    CHECK(zoomAt(1600, 900, 1920, 1080, z, .97, 0, 0) == Zoom{} && boundZoom(1600, 900, 1920, 1080, {.01, 0, 0}).k == Zoom::kMin && boundZoom(1600, 900, 1920, 1080, {0, 0, 0}) == Zoom{});
}

int main() {
    farZoom();
    frames();
    hotkeys();
    secrets();
    time();
    window();
    messages();
    keys();
    std::printf("Общая часть: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
