// Файлы субтитров: кодировки, разбор .srt, .vtt, .ass, раскладка по дорожкам, запись и обратное чтение.
#include "cueplace.h"
#include "cuestyle.h"
#include "richtext.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
using S = std::string;

// Текст с оформлением для сравнения: [bi:буквы]
static S shown(const RichText &t) {
    S r;
    std::size_t at = 0;
    for (const WordSpan &w : t.words) {
        r += t.text.substr(at, w.from - at) + "[" + (w.look.bold ? "b" : "") + (w.look.italic ? "i" : "") + (w.look.under ? "u" : "") + (w.look.strike ? "s" : "") + ":" + t.text.substr(w.from, w.to - w.from) + "]";
        at = w.to;
    }
    return r + t.text.substr(at);
}
static S one(const S &text) { const CueFile f = readCues("1\n00:00:01,000 --> 00:00:02,000\n" + text); return f.cues.size() == 1 ? shown(f.cues[0].text) : "(" + std::to_string(f.cues.size()) + ")"; }
static S vtt(const S &text) { const CueFile f = readCues("WEBVTT\n\n00:01.000 --> 00:02.000 line:0\n" + text); return f.cues.size() == 1 ? shown(f.cues[0].text) : "(" + std::to_string(f.cues.size()) + ")"; }
static S ass(const S &text, const S &more = "") { const CueFile f = readCues("[Script Info]\n" + more + "\n[V4+ Styles]\nFormat: Name, Fontname, Bold, Italic, Underline, StrikeOut\nStyle: Default,Arial,0,0,0,0\nStyle: Кур,Arial,0,-1,0,0\nStyle: Жир,Arial,700,0,0,0\n[Events]\nFormat: Layer, Start, End, Style, Text\nDialogue: 0,0:00:01.00,0:00:02.00," + text); return f.cues.size() == 1 ? shown(f.cues[0].text) : "(" + std::to_string(f.cues.size()) + ")"; }

static void codes() {
    CHECK(textOf("\xEF\xBB\xBFПривет") == "Привет" && textOf("Привет") == "Привет");
    CHECK(textOf("\xCF\xF0\xE8\xE2\xE5\xF2, \xEC\xE8\xF0") == "Привет, мир");                      // 1251
    CHECK(textOf("d\xE9j\xE0 vu, na\xEFve \x93" "caf\xE9\x94") == "déjà vu, naïve “café”");       // 1252
    CHECK(textOf(S("\xFF\xFE\x1F\x04\x40\x04", 6)) == "Пр" && textOf(S("\xFE\xFF\x04\x1F\x04\x40", 6)) == "Пр");
    CHECK(textOf(S("H\0i\0!\0", 6)) == "Hi!" && textOf(S("\0H\0i\0!", 6)) == "Hi!");               // UTF-16 без метки
    CHECK(textOf(S("\xFF\xFEH\0i", 5)) == "H\xEF\xBF\xBD" && textOf(S("\xFF\xFE\x3D\xD8\x00\xDE", 6)) == "😀");
    CHECK(!textOf(S("\xFF\xFE\0\0A\0\0\0", 8)) && !textOf(S("abc\0def and more", 16)) && !textOf(S(100, '\x01')) && textOf("") == "");
    CHECK(readCues(S("\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16)).state == CueFile::Unreadable && readCues("просто текст").state == CueFile::Empty && readCues("").state == CueFile::Empty);
}

static void times() {
    const auto t = [](const S &line) { const CueFile f = readCues(line + "\nа"); return f.cues.size() == 1 ? std::pair{f.cues[0].start, f.cues[0].end} : std::pair<std::int64_t, std::int64_t>{-1, -1}; };
    using P = std::pair<std::int64_t, std::int64_t>;
    CHECK(t("00:00:01,000 --> 00:00:02,500") == P{1000, 2500} && t("0:0:1.5-->0:0:2.05") == P{1500, 2050} && t("00:01,000 --> 00:02,000") == P{1000, 2000});
    CHECK(t("123:00:01,000 --> 123:00:02,000") == P{442801000, 442802000} && t("00:75,000 --> 01:80,000") == P{75000, 140000});
    CHECK(t("время 00:00:01,000\xC2\xA0-->\xC2\xA0" "00:00:02,0001 X1:10") == P{1000, 2000} && t("-00:00:01,000 --> -00:00:02,000") == P{1000, 2000});
    CHECK(t("00:00:01 --> 00:00:02") == P{-1, -1} && t("00:00:01,1234 --> 00:00:02,000") == P{-1, -1} && t("00:00:02,000 --> 00:00:02,000") == P{-1, -1} && t("00:00:02,000 --> 00:00:01,000") == P{-1, -1});
}

static void srt() {
    const CueFile f = readCues("мусор\r\n5\r\n00:00:05,000 --> 00:00:06,000\r\nПятая\r\n1\r\n00:00:01,000 --> 00:00:02,000\r\n Первая \r\n\r\nпродолжение\r\n\r\nметка\r\n00:00:03,000 --> 00:00:04,000\r\nТретья\r\n");
    CHECK(f.state == CueFile::Good && f.format == CueFormat::Srt && f.cues.size() == 3);
    if (f.cues.size() == 3) CHECK(f.cues[0].text.text == "Первая\nпродолжение" && f.cues[1].text.text == "Третья" && f.cues[2].text.text == "Пятая");
    CHECK(readCues("1\r00:00:01,000 --> 00:00:02,000\rОдна\r\r2\r00:00:03,000 --> 00:00:04,000\rДве").cues.size() == 2);        // одни CR
    CHECK(readCues("00:00:01,000 --> 00:00:02,000\nа\n\n00:00:01,000 --> 00:00:02,000\nа").cues.size() == 2);                // повторы — оба
    CHECK(one("<i>кур</i>сив <B>жир</B> <u>ч</u><s>з</s>") == "[i:кур]сив [b:жир] [u:ч][s:з]");
    CHECK(one("<i>две\nстроки</i> и") == "[i:две]\n[i:строки] и" && one("<b>не закрыт") == "[b:не закрыт]" && one("лишний</b>") == "лишний");
    CHECK(one("<font color=\"red\">цвет</font> <музыка> <music> a < b <3") == "цвет <музыка> <music> a < b <3");
    CHECK(one("раз<br>два<BR/>три<br />") == "раз\nдва\nтри" && one("<i> </i>\nтекст") == "текст" && one("<i></i>") == "(0)");
    CHECK(one("{\\i1}кур{\\i0} {\\an8}верх {\\b700}ж{\\b400}н {смех}") == "[i:кур] верх [b:ж]н {смех}");
    CHECK(one("{\\b1\\i1}оба{\\r}нет {\\bord2\\blur1\\shad3}так") == "[bi:оба]нет так" && one("{\\t(0,100,\\b1)}нет") == "нет" && one("{\\i1 без пары") == "{\\i1 без пары");
    CHECK(one("{\\\\i1}буквы") == "{\\i1}буквы");
    CHECK(one("&lt;i&gt; &AMP; &nbsp;x &#33; &#x41; &copy; &foo; & b") == "<i> & \xC2\xA0x ! A &copy; &foo; & b");
    CHECK(one("таб\tвнутри \xE3\x80\x80") == "таб\tвнутри" && one("\xC2\xA0\n \nтекст") == "текст");
    CHECK(one("<00:00:01.500>слово") == "слово" && one("<i>a<b>b</i>c</b>") == "[i:a][bi:b][b:c]");
}

static void web() {
    const CueFile f = readCues("\xEF\xBB\xBFWEBVTT - имя\nKind: captions\n\nNOTE тут\n00:01.000 --> 00:02.000\nне реплика\n\nSTYLE\n::cue{}\n\nметка\n00:03.000 --> 00:04.000 align:left\n<v Иван>Привет\n\n00:05.000 --> 00:06.000\n<c.red.big>да</c> <lang en>yes</lang>\nещё\n\nхвост без времени");
    CHECK(f.format == CueFormat::Vtt && f.cues.size() == 2);
    if (f.cues.size() == 2) CHECK(f.cues[0].text.text == "Привет" && f.cues[1].text.text == "да yes\nещё");
    CHECK(vtt("<ruby>漢<rt>かん</rt></ruby>字") == "漢字" && vtt("&copy; &hellip; &rarr; &Omega; &eacute; &quot;") == "© … → Ω é \"" && vtt("<i.big>к</i>") == "[i:к]");
    CHECK(formatOf("WEBVTTx\n") == CueFormat::Srt && formatOf("[events]\n") == CueFormat::Ass && formatOf("Dialogue: 0\n00:00:01,000 --> 00:00:02,000") == CueFormat::Srt);
}

static void script() {
    CHECK(ass("Default,раз\\Nдва\\nтри\\hчет, с запятой") == "раз\nдва три\xC2\xA0чет, с запятой" && ass("Default,раз\\nдва", "WrapStyle: 2") == "раз\nдва");
    CHECK(ass("кур,кур{\\i0}нет{\\r}да") == "[i:кур]нет[i:да]" && ass("Жир,ж{\\rКур}к{\\rнету}ж") == "[b:ж][i:к][b:ж]" && ass("Чужой,как обычно") == "как обычно");
    CHECK(ass("Default,{TL note}текст \\{скобки\\}\tтаб") == "текст {скобки} таб" && ass("Default,{\\p1}m 0 0 l 5 5{\\p0}видно") == "видно" && ass("Default,{\\p1}m 0 0") == "(0)");
    CHECK(ass("Default,&amp; <i>буквы</i>") == "&amp; <i>буквы</i>");
    // Без Format, старый вид, слои, стили ниже, комментарии, сотые
    const CueFile f = readCues("[Events]\nComment: 0,0:00:00.00,0:00:09.00,Default,,0,0,0,,нет\nDialogue: 5,0:00:01.5,0:00:02.50,Default,,0,0,0,,верх, запятая\nDialogue: 0,0:00:07.00,0:00:08.123,Default,,0,0,0,,поздняя\nDialogue: -1,0:00:09.00,0:00:10.00,Ж,,0,0,0,,низ\n[V4+ Styles]\nStyle: Ж,Arial,20,&H0,&H0,&H0,&H0,-1,0,0,0\n");
    CHECK(f.format == CueFormat::Ass && f.cues.size() == 3);
    if (f.cues.size() == 3) CHECK(shown(f.cues[0].text) == "[b:низ]" && f.cues[1].end == 8000 + 1230 && f.cues[2].start == 1050 && f.cues[2].text.text == "верх, запятая" && f.cues[2].layer == 5);
    const CueFile old = readCues("[Script Info]\nScriptType: v4.00\n[V4 Styles]\nStyle: Default,Arial,20,1,1,1,1,-1,0\n[Events]\nDialogue: Marked=0,0:00:01.00,0:00:02.00,*Default,,0,0,0,,да\r");
    CHECK(old.cues.size() == 1 && shown(old.cues[0].text) == "[b:да]");
}

static void laying() {
    const auto cue = [](std::int64_t a, std::int64_t b, int layer = 0) { FileCue c; c.start = a; c.end = b; c.layer = layer; c.text.text = "x"; return c; };
    const Grid g(25, 1);
    const auto l = layCues({cue(0, 1000), cue(500, 1500), cue(1000, 1001), cue(1010, 2000), cue(0, 100, 2), cue(50, 90, 2)}, g);
    CHECK(l.size() == 6 && l[0].lane == 0 && l[1].lane == 1 && l[2].lane == 0 && l[2].end - l[2].start == g.time(1) && l[3].lane == 2 && l[4].lane == 3 && l[5].lane == 4);
    CHECK(layCues({cue(20, 40)}, g)[0].start == g.time(1));            // ровно посередине — на более поздний
}

static void saving() {
    const Grid g(30000, 1001);
    const auto text = [](std::initializer_list<std::pair<const char *, WordLook>> all) { RichText r; for (const auto &[s, k] : all) r.add(s, k); return r; };
    WordLook b, i, red;
    b.bold = true; i.italic = i.under = true; red.color = "#ff0000"; red.size = 150;
    const std::vector<SavedCue> cues{{g.time(1), g.time(31), text({{"Обычные ", {}}, {"жирные", b}, {" и\n \n", {}}, {"к\nу", i}, {" красные", red}})}, {g.time(40), g.time(50), text({{" \n", {}}})}, {g.time(100), g.time(200), text({{"<i> a<b &amp; & {\\i1} {\\\\ --> <3 a>b", {}}})}};
    const S s = writeCues(cues, CueFormat::Srt, g), v = writeCues(cues, CueFormat::Vtt, g);
    CHECK(s == "\xEF\xBB\xBF" "1\r\n00:00:00,034 --> 00:00:01,035\r\nОбычные <b>жирные</b> и\r\n<i><u>к</u></i>\r\n<i><u>у</u></i> красные\r\n\r\n2\r\n00:00:03,337 --> 00:00:06,674\r\n&lt;i> a&lt;b &amp;amp; & {\\\\i1} {\\\\\\ --&gt; &lt;3 a>b\r\n\r\n");
    CHECK(v.starts_with("\xEF\xBB\xBFWEBVTT\r\n\r\n00:00:00.034 --> ") && v.find("&lt;i&gt; a&lt;b &amp;amp; &amp; {\\\\i1}") != S::npos && v.ends_with("\r\n\r\n"));
    CHECK(writeCues({{0, g.time(5), text({{"  ", {}}})}}, CueFormat::Srt, g).empty() && writeCues({}, CueFormat::Vtt, g).empty());
    // Записали и прочитали — то же самое, на тех же кадрах; на случайном тексте тоже
    std::mt19937 r(5);
    static const char *const bits[] = {"a", "б", " ", "<", ">", "&", ";", "{", "\\", "}", "-", "#", "1", "/", "i", "amp", "lt", "\n", "漢", "😀", ":", ","};
    bool good = true;
    S bad;
    for (int n = 0; n < 4000 && good; ++n) {
        RichText t;
        for (int k = 0, m = int(r() % 14) + 1; k < m; ++k) { WordLook z; if (r() % 3 == 0) { z.bold = r() % 2; z.italic = r() % 2; z.strike = r() % 4 == 0; } t.add(bits[r() % std::size(bits)], z); }
        // Как после чтения: без пустых строк и пробелов по краям
        RichText want;
        std::size_t from = 0;
        while (from <= t.text.size()) {
            std::size_t to = t.text.find('\n', from), a = from;
            if (to == S::npos) to = t.text.size();
            std::size_t e = to;
            while (a < e && t.text[a] == ' ') ++a;
            while (e > a && t.text[e - 1] == ' ') --e;
            if (a < e) { if (!want.text.empty()) want.add("\n", {}); for (std::size_t k = a; k < e; ++k) want.add(t.text.substr(k, 1), t.at(k)); }
            from = to + 1;
        }
        const std::int64_t a = std::int64_t(r() % 100000), e = a + 1 + r() % 100;
        for (const CueFormat f : {CueFormat::Srt, CueFormat::Vtt}) {
            const S out = writeCues({{g.time(a), g.time(e), t}}, f, g);
            if (want.text.empty()) { good = good && out.empty(); continue; }
            const CueFile back = readCues(out);
            const bool same = back.cues.size() == 1 && back.cues[0].text == want && layCues(back.cues, g)[0].start == g.time(a) && layCues(back.cues, g)[0].end == g.time(e);
            if (!same) { good = false; bad = out + "\nхотели: " + shown(want) + "\nвышло: " + (back.cues.empty() ? S("ничего") : shown(back.cues[0].text)); }
        }
    }
    CHECK(good);
    if (!good) std::printf("%s\n", bad.c_str());
    // Оформление в проекте
    const RichText k = cues[0].text;
    CHECK(wordsFrom(toJson(k.words), k.text.size()) == k.words && wordsFrom(toJson(k.words), 10).empty());
}

// На дорожки проекта: «Заменить», «Добавить поверх», запертые и скрытые, сохранение
static void placing() {
    const auto file = [](const S &text) { return readCues(text).cues; };
    const auto one = file("00:00:01,000 --> 00:00:03,000\nпервая <i>кур</i>\n\n00:00:02,000 --> 00:00:04,000\nвнахлёст\n\n00:00:05,000 --> 00:00:06,000\nтретья"), two = file("00:00:01,000 --> 00:00:02,000\nвторой файл");
    Project p;
    const auto rows = [](const Project &q) { std::vector<std::shared_ptr<const Track>> v; q.each<Track>([&](const Track &t) { v.push_back(q.get<Track>(t.id)); }); std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a->order > b->order; }); return v; };
    const auto on = [](const Project &q, const Id &track) { S r; std::vector<std::pair<std::int64_t, S>> v; q.each<Cue>([&](const Cue &c) { if (c.track == track) v.push_back({c.start, c.text}); }); std::sort(v.begin(), v.end()); for (const auto &x : v) r += (r.empty() ? "" : "|") + x.second; return r; };
    const LaidCues a = loadCues(p, {{one}, {two}}, false);
    auto t = rows(a.project);
    CHECK(a.cues == 4 && a.tracks == 3 && t.size() == 3 && t[0]->main && !t[1]->main && t[0]->name == "Субтитры 1" && t[2]->name == "Субтитры 3");
    if (t.size() != 3) return;
    CHECK(on(a.project, t[0]->id) == "первая кур|третья" && on(a.project, t[1]->id) == "внахлёст" && on(a.project, t[2]->id) == "второй файл");
    CHECK(hasCues(a.project) && !hasCues(p));
    // Поверх — на новые; заменить — на опустевшие, лишние убраны
    const LaidCues over = loadCues(a.project, {{two}}, false);
    CHECK(over.tracks == 1 && rows(over.project).size() == 4 && over.project.table(Kind::Cue).size() == 5 && on(over.project, rows(over.project)[3]->id) == "второй файл");
    const LaidCues instead = loadCues(a.project, {{two}}, true);
    CHECK(rows(instead.project).size() == 1 && on(instead.project, t[0]->id) == "второй файл");
    // Запертая и скрытая остаются как были
    Project q = a.project;
    { Track x = *t[0]; x.locked = true; q.put(x); x = *t[1]; x.visible = false; q.put(x); }
    const LaidCues part = loadCues(q, {{one}}, true);
    CHECK(on(part.project, t[0]->id) == "первая кур|третья" && on(part.project, t[1]->id) == "внахлёст" && on(part.project, t[2]->id) == "первая кур|третья" && rows(part.project).size() == 4 && on(part.project, rows(part.project)[3]->id) == "внахлёст");
    // Сохраняются видимые, запертые тоже; снизу вверх при равном начале
    const auto s = cuesToSave(part.project);
    CHECK(s.size() == 5 && s[0].text.text == "первая кур" && s[0].text.words.size() == 1 && s[0].text.words[0].look.italic && s[4].text.text == "третья");
    // Сдвиг к видео встаёт на кадры
    const LaidCues late = loadCues(p, {{two, kFlicks * 10 + 1234567}}, false);
    late.project.each<Cue>([&](const Cue &c) { CHECK(c.start == Grid(p).snap(c.start) && std::abs(double(c.start - kFlicks * 11)) < double(kFlicks) / 20 && c.end > c.start); });
    CHECK(nameBefore("Серия 2.srt", "серия 10.srt") && !nameBefore("серия 10.srt", "Серия 2.srt") && nameBefore("a", "a1") && nameBefore("А.srt", "б.srt") && nameBefore("s01e02", "s1e10") && !nameBefore("x", "x"));
}

// «+ Реплика» и время числом
static void timing() {
    Project p;
    const Grid g(p);
    const auto sec = [](double s) { return std::int64_t(s * double(kFlicks)); };
    const auto get = [&](const Id &id) { return *p.get<Cue>(id); };
    const Id a = addCue(p, sec(1), "Текст"), b = addCue(p, sec(2), "Текст"), c = addCue(p, sec(3), "Текст");
    CHECK(get(a).start == sec(1) && get(a).end == sec(3) && !(get(a).track == get(b).track) && get(c).track == get(a).track && p.table(Kind::Track).size() == 2);
    { Track t = *p.get<Track>(get(a).track); t.locked = true; p.put(t); }
    CHECK(get(addCue(p, sec(10), "Текст")).track == get(b).track);                       // на запертую не ложится
    {   // Просили дорожку: свободна — на неё, занята, заперта или не субтитров — как обычно
        Project q;
        const Id x = addCue(q, 0, "низ"), y = addCue(q, 0, "верх");
        const Id low = q.get<Cue>(x)->track, high = q.get<Cue>(y)->track;
        const auto lane = [&](std::int64_t at, const Id &want) { return q.get<Cue>(addCue(q, at, "Текст", {}, 2 * kFlicks, want))->track; };
        CHECK(lane(sec(5), high) == high && lane(sec(5), high) == low && lane(sec(20), {7, 7}) == low);
        { Track t = *q.get<Track>(high); t.locked = true; q.put(t); }
        CHECK(lane(sec(30), high) == low);
    }
    // a: 1–3, c: 3–5 на одной дорожке
    CHECK(retime(p, a, sec(1), sec(3)) == Retimed::Same && retime(p, a, sec(2), sec(4)) == Retimed::NoRoom && get(a).start == sec(1));
    CHECK(retime(p, a, sec(5), sec(7)) == Retimed::Done && get(a).start == sec(5) && retime(p, a, -sec(3), -sec(1)) == Retimed::Done && get(a).start == 0 && get(a).end == sec(2));
    CHECK(retime(p, a, 0, sec(9)) == Retimed::Done && get(a).end == sec(3));             // подрезка — не дальше соседа
    CHECK(retime(p, a, sec(2), sec(1)) == Retimed::Short && retime(p, a, sec(2.5), sec(2.5)) == Retimed::Short && retime(p, a, sec(2.9), sec(3)) == Retimed::Done && get(a).end - get(a).start == g.time(3));
    CHECK(retime(p, c, sec(4) + 12345, sec(5)) == Retimed::Done && get(c).start == sec(4));       // на кадр
}

// Дорожка внутри видео: записи с готовым временем
static void inside() {
    const auto mov = [](S s) { return S{char(s.size() >> 8), char(s.size() & 255)} + s; };
    // Нет длины — до следующей, но 300 мс … 7 с, последняя — 3 с; пустые пропущены; порядок по времени
    CueFile f = readTrack({{20000, 0, "третья"}, {1000, 0, "<i>первая</i>\n\nстрока"}, {1100, 0, "вторая"}, {5000, 100, " \n"}, {40000, 0, "x"}}, RawKind::Srt);
    CHECK(f.state == CueFile::Good && f.cues.size() == 4 && f.cues[0].text.text == "первая\nстрока" && f.cues[0].text.at(0).italic && !f.cues[0].text.at(14).italic);
    CHECK(f.cues[0].end == 1300 && f.cues[1].end == 8100 && f.cues[2].end == 27000 && f.cues[3].end == 43000);
    // Началась раньше картинки — сдвинута вся
    f = readTrack({{-500, 400, "а"}, {1000, 400, "б"}}, RawKind::Vtt);
    CHECK(f.cues.size() == 2 && f.cues[0].start == 0 && f.cues[0].end == 400 && f.cues[1].start == 1500);
    // .mp4: длина впереди, оформление после текста отброшено; UTF-16 — только у своей записи
    f = readTrack({{0, 500, mov("раз") + S("\0\0\0\x0Cstyl\0\0\0\0", 12)}, {600, 500, mov(S("\xFE\xFF\x04\x14\x04\x30", 6))}, {1200, 500, mov("")}, {1300, 1, "x"}}, RawKind::Mov);
    CHECK(f.cues.size() == 2 && f.cues[0].text.text == "раз" && f.cues[1].text.text == "Да");
    // Старая кодировка — одна на дорожку
    f = readTrack({{0, 500, "\xCF\xF0\xE8\xE2\xE5\xF2"}, {600, 500, "ok"}}, RawKind::Srt);
    CHECK(f.cues.size() == 2 && f.cues[0].text.text == "Привет");
    // .ass: стиль из начала файла, слой, порядок записи, точные миллисекунды, запятые в тексте
    const S head = "[Script Info]\nScriptType: v4.00+\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, Bold, Italic\nStyle: Default,Arial,20,0,0\nStyle: Sign,Arial,20,-1,0\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
    f = readTrack({{1001, 1233, "1,0,Default,,0,0,0,,Да, {\\i1}конечно{\\i0}\\Nвот"}, {1001, 500, "0,0,Sign,,0,0,0,,вывеска"}, {0, 500, "2,3,Default,,0,0,0,,слой"}, {0, 500, "битая"}}, RawKind::Ass, head);
    CHECK(f.format == CueFormat::Ass && f.cues.size() == 3 && f.cues[0].text.text == "вывеска" && f.cues[0].text.at(0).bold && f.cues[1].text.text == "Да, конечно\nвот" && f.cues[1].start == 1001 && f.cues[1].end == 2234 && f.cues[2].layer == 3);
    CHECK(readTrack({}, RawKind::Ass).state == CueFile::Empty && readTrack({{0, 1, "\0\0"}}, RawKind::Srt).state == CueFile::Empty);
}

static void copying() {
    Project p;
    const Id a = addCue(p, 0, "низ"), b = addCue(p, 0, "верх"), c = addCue(p, 0, "третья");
    const auto lane = [&](const Id &id) { return *p.get<Track>(p.get<Cue>(id)->track); };
    const auto r = copyAbove(p, {a, b});
    CHECK(r.size() == 2 && p.table(Kind::Track).size() == 5 && p.table(Kind::Cue).size() == 5);
    for (const Id &id : r) { const bool low = p.get<Cue>(id)->text == "низ"; CHECK(lane(id).order < lane(low ? a : b).order && lane(id).order > lane(low ? b : c).order && p.get<Cue>(id)->start == 0); }
    { Track t = lane(c); t.locked = true; p.put(t); }
    CHECK(copyAbove(p, {c}).empty());
    // Маска: своя дорожка масок над прежней, то же время
    Track t; t.id = Id::make(); t.type = int(TrackType::Mask); t.order = 50; p.put(t);
    Mask m; m.id = Id::make(); m.track = t.id; m.start = 5; m.end = 90; p.put(m);
    const auto k = copyAbove(p, {m.id});
    CHECK(k.size() == 1 && p.table(Kind::Mask).size() == 2);
    if (k.size() == 1) { const auto n = p.get<Mask>(*k.begin()); const auto o = p.get<Track>(n->track); CHECK(n->start == 5 && n->end == 90 && o->type == int(TrackType::Mask) && o->order < 50); }
}

static void hard() {
    // Мусор не роняет; 20 000 реплик — быстро
    std::mt19937 r(9);
    static const char *const bits[] = {"[Events]\n", "Dialogue: ", "WEBVTT\n", "\n", "\n\n", "00:00:01,000 --> 00:00:02,000", ",", "0:00:01.00", "{\\", "}", "<", ">", "&#x", ";", "\\N", "Format: ", "Style: ", "Text", "\xFF", "\xD0", "[V4+ Styles]\n", "(", ")", "p1", "b", "r"};
    for (int i = 0; i < 20000; ++i) { S s; for (int k = 0, n = int(r() % 30); k < n; ++k) s += bits[r() % std::size(bits)]; readCues(s); }
    CHECK(true);
    S big;
    for (int i = 0; i < 20000; ++i) big += std::to_string(i + 1) + "\r\n" + "00:" + std::to_string(i / 60 % 60) + ":" + std::to_string(i % 60) + ",000 --> 00:" + std::to_string(i / 60 % 60) + ":" + std::to_string(i % 60) + ",900\r\nОбычная <i>реплика</i> ролика, строка первая\r\nи строка вторая\r\n\r\n";
    const auto t0 = std::chrono::steady_clock::now();
    const CueFile f = readCues(big);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  20 000 реплик: %.0f мс\n", ms);
    CHECK(f.cues.size() == 20000 && ms < 2000);
}

// Разделить и объединить; свой вид у вписанной руками; готовый стиль меняет только краски
static void halves() {
    Project p;
    { ProjectSettings s = *p.settings(); s.fpsNum = 25; s.fpsDen = 1; p.put(s); }
    const Grid g(p);
    const auto sec = [&](double s) { return g.snap(std::int64_t(s * double(kFlicks))); };
    const Id a = addCue(p, sec(1), "Привет, мой друг", {}, sec(4));
    CHECK(!p.get<Cue>(a)->style.isNull() && levelOf(p, *p.get<Cue>(a)) == Level::Cue);
    { Cue c = *p.get<Cue>(a); RichText t; t.add("Привет, мой ", {}); WordLook k; k.bold = true; t.add("друг", k); c.text = t.text; c.words = toJson(t.words); c.original = "Hi"; p.put(c); }
    const Project whole = p;
    Id b;
    CHECK(splitCue(p, a, kMiddle, &b) == Split::Done && b);
    const auto x = p.get<Cue>(a), y = p.get<Cue>(b);
    CHECK(x && y && x->text == "Привет," && y->text == "мой друг" && x->end == y->start && x->start == sec(1) && y->end == sec(5) && x->end == g.snap(x->end));
    CHECK(x->words.isNull() && x->original == "Hi" && y->original.empty());
    const auto w = wordsFrom(y->words, y->text.size());
    CHECK(w.size() == 1 && y->text.substr(w[0].from, w[0].to - w[0].from) == "друг" && w[0].look.bold);
    CHECK(nextCue(p, a) == b && !nextCue(p, b) && joinCue(p, a) && !joinCue(p, a));
    const auto z = p.get<Cue>(a);
    CHECK(z->text == "Привет, мой друг" && z->start == sec(1) && z->end == sec(5) && !p.get<Cue>(b) && wordsFrom(z->words, z->text.size()).size() == 1);
    // У заданного места, не посреди буквы; одно слово и пара кадров не делятся
    Project q = whole;
    CHECK(splitCue(q, a, std::string("Привет, мой").size(), &b) == Split::Done && q.get<Cue>(a)->text == "Привет, мой" && q.get<Cue>(b)->text == "друг");
    q = whole;
    CHECK(splitCue(q, a, 3) == Split::Done && q.get<Cue>(a)->text == "Пр");
    q = whole;
    CHECK(splitCue(q, a, 0) == Split::OneWord && splitCue(q, a, 9999) == Split::OneWord);
    { Cue c = *q.get<Cue>(a); c.text = "слово"; c.words = {}; q.put(c); }
    CHECK(splitCue(q, a) == Split::OneWord);
    { Cue c = *whole.get<Cue>(a); c.end = c.start + g.time(1); q.put(c); }
    CHECK(splitCue(q, a) == Split::Short);
    { Track t = *whole.get<Track>(whole.get<Cue>(a)->track); t.locked = true; q = whole; q.put(t); }
    CHECK(splitCue(q, a) != Split::Done && !joinCue(q, a));

    CueStyle was, look;
    was.face = "Impact"; was.size = 90; was.side = 100; was.edge = CueStyle::Top; was.turn = 12; was.in = 3; was.bend = 2;
    look.color = "#ffe14d"; look.box = true; look.size = 40; look.in = 1; look.face = "Arial";
    was.frameWide = 400; was.frameHigh = 50;
    { CueStyle big = was; resize(big, 180); CHECK(big.size == 180 && big.frameWide == 800 && big.frameHigh == 100 && big.side == 100); }
    const CueStyle now = painted(was, look);
    CHECK(now.face == "Impact" && now.size == 90 && now.side == 100 && now.edge == CueStyle::Top && now.turn == 12 && now.in == 3 && now.bend == 2 && now.color == "#ffe14d" && now.box);
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    codes(); times(); srt(); web(); script(); laying(); saving(); placing(); timing(); inside(); copying(); hard(); halves();
    std::printf("Файлы субтитров: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
