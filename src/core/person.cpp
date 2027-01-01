#include "person.h"
#include "compound.h"
#include "richtext.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>

namespace core {
namespace {
constexpr int kColors[] = {0xC2410C, 0x0F766E, 0xBE185D, 0x4D7C0F, 0x1D4ED8, 0xA16207, 0x7E22CE, 0x475569};
const Project &allOf(const Project &p) { return p.whole ? p.whole->project : p; }
int mixed(int a, int b, double k) {
    int r = 0;
    for (const int s : {16, 8, 0}) r |= int(std::lround((a >> s & 255) * k + (b >> s & 255) * (1 - k))) << s;
    return r;
}
template <class F> void eachCue(Project &all, const Id &person, F f) {
    std::vector<Cue> found;
    all.each<Cue>([&](const Cue &c) { if (c.speaker == person) found.push_back(c); });
    for (Cue &c : found) { f(c); all.put(std::move(c)); }
}
}  // namespace

int personFill(int color) { return mixed(color, 0x1b1b1b, .45); }
int personEdge(int color) { return mixed(color, 0xffffff, .7); }

std::vector<std::shared_ptr<const Person>> persons(const Project &p) {
    std::map<Id, std::int64_t> first;
    p.each<Cue>([&](const Cue &c) { if (c.speaker) { const auto i = first.emplace(c.speaker, c.start).first; i->second = std::min(i->second, c.start); } });
    std::vector<std::shared_ptr<const Person>> r;
    p.each<Person>([&](const Person &x) { r.push_back(p.get<Person>(x.id)); });
    const auto at = [&](const auto &x) { const auto i = first.find(x->id); return i == first.end() ? INT64_MAX : i->second; };
    std::sort(r.begin(), r.end(), [&](const auto &a, const auto &b) { return at(a) != at(b) ? at(a) < at(b) : a->name != b->name ? a->name < b->name : a->id < b->id; });
    return r;
}

std::map<Id, int> cueCounts(const Project &p) { std::map<Id, int> r; allOf(p).each<Cue>([&](const Cue &c) { if (c.speaker) ++r[c.speaker]; }); return r; }
int cuesOf(const Project &p, const Id &person) { int n = 0; allOf(p).each<Cue>([&](const Cue &c) { n += c.speaker == person; }); return n; }
std::shared_ptr<const Person> speakerOf(const Project &p, const Cue &c) { return c.speaker ? p.get<Person>(c.speaker) : nullptr; }

Id newPerson(Project &p, const std::string &word) {
    std::set<std::string> names;
    std::map<int, int> used;
    p.each<Person>([&](const Person &x) { names.insert(x.name); ++used[x.color]; });
    Person n;
    n.id = Id::make();
    for (int i = 1;; ++i) if (n.name = word + " " + std::to_string(i); !names.count(n.name)) break;
    // Все цвета заняты — дальше по кругу: берётся тот, что встречается реже
    n.color = *std::min_element(std::begin(kColors), std::end(kColors), [&](int a, int b) { return used[a] < used[b]; });
    p.put(n);
    return n.id;
}

bool setSpeaker(Project &p, const Picked &cues, const Id &person) {
    bool any = false;
    for (const Id &id : cues) {
        const auto c = p.get<Cue>(id);
        const auto t = c ? p.get<Track>(c->track) : nullptr;
        if (!t || t->locked || (c->speaker == person && c->byHand == bool(person))) continue;
        Cue n = *c;
        n.speaker = person;
        n.byHand = bool(person);                   // выбранное человеком программа не меняет, пока не поставят «Никто»
        p.put(std::move(n));
        any = true;
    }
    return any;
}

bool rename(Project &p, const Id &person, const std::string &name) {
    const auto was = p.get<Person>(person);
    std::u32string u = decode(name);
    while (!u.empty() && isSpace(u.back())) u.pop_back();
    while (!u.empty() && isSpace(u.front())) u.erase(u.begin());
    if (!was || u.empty()) return false;
    if (u.size() > std::size_t(kPersonName)) u.resize(std::size_t(kPersonName));
    Person n = *was;
    n.name.clear();
    for (const char32_t c : u) append(n.name, c);
    if (n.name == was->name) return false;
    p.put(std::move(n));
    return true;
}

void mergePersons(Project &all, const Id &from, const Id &into) {
    const auto a = all.get<Person>(from), b = all.get<Person>(into);
    if (!a || !b || from == into) return;
    eachCue(all, from, [&](Cue &c) {
        c.speaker = into;
        // У запертых меняется метка, а вид остаётся
        const auto t = all.get<Track>(c.track);
        if (t && t->locked && c.style.isNull()) c.style = a->style;
    });
    Person n = *b;
    if (!a->voice.isNull()) {                      // отпечатки голоса хранятся оба
        Json::Array v = b->voice.array();
        v.insert(v.end(), a->voice.array().begin(), a->voice.array().end());
        n.voice = std::move(v);
        all.put(std::move(n));
    }
    all.erase<Person>(from);
}

void erasePerson(Project &all, const Id &person) {
    const auto was = all.get<Person>(person);
    if (!was) return;
    eachCue(all, person, [&](Cue &c) { c.speaker = {}; c.byHand = false; if (c.style.isNull()) c.style = was->style; });
    all.erase<Person>(person);
}

}  // namespace core
