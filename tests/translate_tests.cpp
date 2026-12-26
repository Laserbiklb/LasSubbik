// Перевод: разметка туда и обратно, части для чата, разбор ответа, вставка.
#include "translate.h"
#include "sequence.h"
#include <cstdio>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static RichText rich(std::initializer_list<std::pair<const char *, WordLook>> all) { RichText r; for (const auto &[s, k] : all) r.add(s, k); return r; }
static WordLook look(bool b, bool i, const char *color = "", int size = 0) { WordLook k; k.bold = b; k.italic = i; k.color = color; k.size = size; return k; }

static void markup() {
    const RichText t = rich({{"Hi, ", {}}, {"big", look(true, false, "#ff0000")}, {" & <b> ", {}}, {"small", look(false, true, "", 50)}, {"\nworld", {}}});
    const std::string m = markupOf(t, true);
    CHECK(m == "Hi, <font color=\"#ff0000\"><b>big</b></font> &amp; &lt;b&gt; <span id=\"k1\"><i>small</i></span><br>world");
    CHECK(fromMarkup(m, t) == t);                  // туда и обратно без потерь
    const RichText one = fromMarkup(markupOf(t, false), t);
    CHECK(one.text == "Hi, big & <b> small world" && one.words.size() == 2 && one.at(4).bold && one.at(4).color == "#ff0000");
    CHECK(markupOf(rich({{"  a \n\n b  ", {}}}), false) == "a b");
    CHECK(markupOf(rich({{"a ", look(true, false)}, {" b", {}}}), false) == "<b>a</b> b");
    CHECK(fromMarkup("<B>раз</B > <font color='#00ff00'>два</font>", {}) == rich({{"раз", look(true, false)}, {" ", {}}, {"два", look(false, false, "#00ff00")}}));
    CHECK(fromMarkup("<i>до конца", {}) == rich({{"до конца", look(false, true)}}));
    CHECK(fromMarkup("<span id=\"k7\">а</span> <u2> 3 < 4 <div>", {}).text == "<span id=\"k7\">а</span> <u2> 3 < 4 <div>");     // незнакомое — буквы
    CHECK(fromMarkup("<font color=\"красный\">а</font>", {}).text.starts_with("<font"));
    CHECK(fromMarkup("&quot;а&quot; &#39;б&#39; &amp;lt; &copy;", {}).text == "\"а\" 'б' &lt; &copy;");
    CHECK(fromMarkup("а</b></font>", {}) == rich({{"а", {}}}) && fromMarkup(" <br/> а <br> <br>б ", {}).text == "а\nб" && fromMarkup("", {}).text.empty());
}

static CueToTranslate cue(int n, const char *s) { return {{9, std::uint64_t(n)}, n, {s, {}}, {}}; }
static void chat() {
    const ChatRules rules{"Переведи.\n\n", "- формат", "- теги", "Это часть {k} из {n}."};
    std::vector<CueToTranslate> two{cue(3, "One\ntwo"), cue(7, "Three")};
    CHECK(chatText(two, 1, 1, rules) == "Переведи.\n- формат\n\n[3] One two\n[7] Three\n");
    two[1].from = rich({{"Three", look(true, false)}});
    CHECK(chatText(two, 2, 3, rules) == "Переведи.\n- формат\n- теги\n\nЭто часть 2 из 3.\n\n[3] One two\n[7] <b>Three</b>\n");
    ChatAnswer a = readChat("```\r\n [3] Раз два \r\n[ 7 ] <b>Три</b>\r\n[7] Ещё раз\n[9] чужое\n```", two);
    CHECK(a.found.size() == 2 && a.missing.empty() && a.found[0].second.text == "Раз два" && a.found[1].second.text == "Три" && a.found[1].second.at(0).bold);
    a = readChat("Вот перевод:\n3. Раз\n7) Три", two);
    CHECK(a.found.size() == 2);
    a = readChat("[3] Раз\n7. Три", two);          // есть скобки — список не разбирается
    CHECK(a.found.size() == 1 && a.missing == std::vector{7});
    a = readChat("[99] чужая часть\n3. Раз", two);
    CHECK(a.found.empty() && a.missing.size() == 2);
    CHECK(readChat("3.5 метра", two).found.empty() && readChat("", two).found.empty() && readChat("[3]   ", two).found.empty() && readChat("[99999999999999999999] а", two).found.empty());
    std::vector<CueToTranslate> many;
    for (int i = 1; i <= 250; ++i) many.push_back(cue(i, "word"));
    auto p = chatParts(many);
    CHECK(p.size() == 3 && p[0].size() == 100 && p[2].size() == 50 && p[2].front() == 200);
    const std::string big(3000, 'x');
    for (int i = 0; i < 5; ++i) many[std::size_t(i)].from.text = big;
    many.resize(5);
    p = chatParts(many);
    CHECK(p.size() == 3 && p[0].size() == 2 && chatParts({}).empty());
    many.resize(1);
    many[0].from.text = std::string(9000, 'x');
    CHECK(chatParts(many).size() == 1);            // одна длинная — одной частью
}

static void placing() {
    Project p;
    p.put(ProjectSettings{});
    const Id S{2, 1}, L{2, 2}, H{2, 3};
    const auto track = [&](const Id &id, double order, bool locked, bool visible) { Track t; t.id = id; t.type = int(TrackType::Subs); t.order = order; t.locked = locked; t.visible = visible; p.put(t); };
    track(S, -1, false, true); track(L, -2, true, true); track(H, -3, false, false);
    const auto put = [&](int n, const Id &on, int at, const char *text) { Cue c; c.id = {1, std::uint64_t(n)}; c.track = on; c.start = at * kFlicks; c.end = c.start + kFlicks; c.text = text; p.put(c); return c.id; };
    const Id a = put(1, S, 1, "One"), b = put(2, S, 3, "Two"), locked = put(3, L, 1, "Locked"), hidden = put(4, H, 5, "Hidden");
    put(5, S, 4, " \n ");
    { Cue c = *p.get<Cue>(b); c.words = toJson(rich({{"Two", look(true, false)}}).words); p.put(c); }
    ToTranslate t = toTranslate(p);
    CHECK(t.all.size() == 5 && t.cues.size() == 3 && t.cues[0].id == a && t.cues[0].number == 2 && t.cues[1].number == 3 && t.cues[2].id == hidden && t.cues[2].number == 5);
    CHECK(before(t, 5, 6) == "Locked\nOne\nTwo" && before(t, 3, 1) == "One" && before(t, 1, 6).empty());
    CHECK(t.cues[1].from.at(0).bold);
    std::vector<Translated> done;
    for (const auto &c : t.cues) done.push_back({c.id, c.was, rich({{"Перевод", look(false, true)}})});
    done.push_back({locked, printOf(*p.get<Cue>(locked)), rich({{"нет", {}}})});
    PlacedTranslation r = placeTranslated(p, done);
    CHECK(r.done == 3 && r.skipped == 1 && r.project.get<Cue>(b)->text == "Перевод" && r.project.get<Cue>(b)->original == "Two" && r.project.get<Cue>(locked)->text == "Locked");
    CHECK(wordsFrom(r.project.get<Cue>(b)->words, 100).at(0).look.italic);
    // Повторный — с оригинала, вместе с его оформлением
    const ToTranslate again = toTranslate(r.project);
    CHECK(again.cues[1].from.text == "Two" && again.cues[1].from.at(0).bold && again.all[2] == "Two");
    r = placeTranslated(r.project, {{b, again.cues[1].was, rich({{"Два", {}}})}});
    CHECK(r.done == 1 && r.project.get<Cue>(b)->text == "Два" && r.project.get<Cue>(b)->original == "Two" && r.project.get<Cue>(b)->words.isNull());
    // Пока переводили, реплику изменили, удалили, у слов сняли оформление
    { Project q = p; Cue c = *q.get<Cue>(a); c.text = "Changed"; q.put(c); c = *q.get<Cue>(b); c.words = Json(); q.put(c); q.erase<Cue>(hidden); r = placeTranslated(q, done); CHECK(r.done == 0 && r.skipped == 4 && r.project.get<Cue>(a)->text == "Changed"); }
    { Project q = p; Cue c = *q.get<Cue>(a); c.start += kFlicks; q.put(c); CHECK(placeTranslated(q, {done[0]}).done == 1); }       // сдвинули — перевод тот же
    r = placeTranslated(p, {{a, t.cues[0].was, {}}});
    CHECK(!r.done && !r.skipped);                  // пустой перевод не вставляется
}

static void here() {
    ToTranslate t;
    t.all = {"One", "Two", " ", "Three", "Four", "Five", "Six"};
    const CueToTranslate c{{1, 1}, 5, {"Four", {}}, {}};
    CHECK(questionFor(t, c) == "[Background Information]\nOne\nTwo\nThree\nFour\n\nPlease translate the following text into Russian, taking the provided background information into consideration. Only output the translated result without any additional explanation.\n\n[Source Text]\nFour");
    CHECK(questionFor(t, c, false) == "Translate the following text into Russian. Note that you should only output the translated result without any additional explanation.\n\nFour");
    ToTranslate alone;
    alone.all = {"A < B\nC"};
    CHECK(questionFor(alone, {{1, 1}, 1, {alone.all[0], {}}, {}}).ends_with("explanation.\n\nA < B\nC"));
    const RichText bold = rich({{"One", look(true, false)}, {"\ntwo", {}}});
    CHECK(questionFor(alone, {{1, 1}, 1, bold, {}}).ends_with(" Keep the HTML tags around the same words.\n\n<b>One</b>\ntwo"));

    const auto read = [](const char *a, const char *from) { return readAnswer(a, {from, {}}).text; };
    CHECK(read("  [Translation]\nПеревод: «Привет»\n", "Hi") == "Привет" && read("“Привет”", "Hi") == "Привет");
    CHECK(read("«Привет»", "\"Hi\"") == "«Привет»" && read("«Да», — сказал он", "Yes") == "«Да», — сказал он" && read("\"", "Hi") == "\"");
    CHECK(read("Без перерыва.", "without a break.") == "без перерыва." && read("Имя", "a name I'm") == "имя" && read("Маргарет", "to Margaret") == "Маргарет" && read("США", "the states") == "США" && read("Без", "Without") == "Без");
    CHECK(read("[Источник текста] [дверь]", "[door]") == "[дверь]");
    const auto wrong = [](const char *a, const char *from) { return strayed(a, {from, {}}); };
    CHECK(wrong("[Информация для контекста] Да", "Yes") && wrong("Портал Нether там", "The Nether portal is there") && wrong("Он рассказал о буре, а потом все они долго качали воду", "He told"));
    CHECK(!wrong("Он AFK, давай", "He's AFK") && !wrong("Да", "Yes") && !wrong("Почему бы и нет?", "Why?") && !wrong("5-й A4", "x"));
    CHECK(read("Раз\n\n два ", "One two") == "Раз два" && read("Раз\n\n два ", "One\ntwo") == "Раз\nдва");
    CHECK(read("A < B & <b>C</b> &lt;", "x") == "A < B & <b>C</b> &lt;" && read(" \n ", "x").empty());
    const RichText r = readAnswer("<b>Раз</b>\nдва", bold);
    CHECK(r.text == "Раз\nдва" && r.at(0).bold && !r.at(r.text.size() - 1).bold);
}

int main() {
    here();
    markup();
    chat();
    placing();
    std::printf("Перевод: проверок %d, не прошло %d\n", total, failed);
    return failed != 0;
}
