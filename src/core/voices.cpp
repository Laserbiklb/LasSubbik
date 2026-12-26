#include "voices.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace core {
namespace {
constexpr std::int64_t kReach = kFlicks / 2;
struct Pair { double by; int who; Id person; std::size_t print; };
}  // namespace

int whoSpeaks(const std::vector<Turn> &turns, std::int64_t from, std::int64_t to) {
    std::map<int, std::int64_t> sum;
    for (const Turn &t : turns) if (t.who >= 0) if (const std::int64_t both = std::min(to, t.to) - std::max(from, t.from); both > 0) sum[t.who] += both;
    int best = -1;
    std::int64_t most = 0;
    for (const auto &[who, long_] : sum) if (long_ > most) { best = who; most = long_; }
    return best;
}

void giveTurns(std::vector<HeardWord> &words, const std::vector<Turn> &turns) {
    for (HeardWord &w : words) {
        w.who = whoSpeaks(turns, w.from, w.to);
        if (w.who >= 0) continue;
        std::int64_t least = kReach + 1;
        for (const Turn &t : turns) if (t.who >= 0) if (const std::int64_t away = std::max(t.from - w.to, w.from - t.to); away < least) { least = away; w.who = t.who; }
    }
}

double apart(const Print &a, const Print &b) {
    if (a.empty() || a.size() != b.size()) return 2;
    double ab = 0, aa = 0, bb = 0;
    for (std::size_t i = 0; i < a.size(); ++i) { ab += double(a[i]) * b[i]; aa += double(a[i]) * a[i]; bb += double(b[i]) * b[i]; }
    if (!(aa > 0) || !(bb > 0)) return 2;
    return std::sqrt(std::max(0., 2 - 2 * ab / std::sqrt(aa * bb)));       // между концами отрезков длиной 1
}

std::vector<Print> printsOf(const Person &p) {
    std::vector<Print> r;
    for (const Json &j : p.voice.array()) {
        Print x;
        for (const Json &v : j.array()) x.push_back(float(v.toDouble()));
        if (!x.empty()) r.push_back(std::move(x));
    }
    return r;
}
void addPrint(Person &p, const Print &print) {
    double size = 0;
    for (const float v : print) size += double(v) * v;
    if (!(size > 0) || !std::isfinite(size)) return;
    Json::Array one, all = p.voice.array();
    for (const float v : print) one.push_back(std::round(v / std::sqrt(size) * 1e5) / 1e5);       // длина не нужна, а файл проекта короче
    all.push_back(std::move(one));
    p.voice = std::move(all);
}

std::map<int, Id> sameVoices(const Project &p, const std::map<int, Print> &prints) {
    std::vector<Pair> all;
    p.each<Person>([&](const Person &x) {
        const auto own = printsOf(x);
        for (std::size_t i = 0; i < own.size(); ++i) for (const auto &[who, print] : prints) if (const double d = apart(own[i], print); d <= kSameVoice) all.push_back({d, who, x.id, i});
    });
    std::sort(all.begin(), all.end(), [](const Pair &a, const Pair &b) { return std::tie(a.by, a.who, a.person, a.print) < std::tie(b.by, b.who, b.person, b.print); });
    std::map<int, Id> r;
    std::set<std::pair<Id, std::size_t>> taken;
    for (const Pair &x : all) if (!r.contains(x.who) && taken.emplace(x.person, x.print).second) r[x.who] = x.person;
    return r;
}

std::map<int, Id> sameTimes(const Project &p, const std::vector<HeardCue> &cues) {
    std::map<std::pair<int, Id>, std::int64_t> sum;
    p.each<Cue>([&](const Cue &c) {
        if (!speakerOf(p, c)) return;
        for (const HeardCue &h : cues) if (h.who >= 0) if (const std::int64_t both = std::min(h.to, c.end) - std::max(h.from, c.start); both > 0) sum[{h.who, c.speaker}] += both;
    });
    std::vector<Pair> all;
    for (const auto &[k, both] : sum) all.push_back({-double(both), k.first, k.second, 0});
    std::sort(all.begin(), all.end(), [](const Pair &a, const Pair &b) { return std::tie(a.by, a.who, a.person) < std::tie(b.by, b.who, b.person); });
    std::map<int, Id> r;
    std::set<Id> taken;
    for (const Pair &x : all) if (!r.contains(x.who) && taken.insert(x.person).second) r[x.who] = x.person;
    return r;
}

void learnVoices(Project &p, const std::map<Id, Print> &known) {
    for (const auto &[id, print] : known) if (const auto x = p.get<Person>(id); x && printsOf(*x).empty()) { Person y = *x; addPrint(y, print); p.put(std::move(y)); }
}

std::map<int, Id> castFor(Project &p, const std::vector<int> &order, std::map<int, Id> known, const std::map<int, Print> &prints, const std::string &word) {
    std::map<int, Id> r;
    for (const int who : order) {
        if (who < 0 || r.contains(who)) continue;
        const auto k = known.find(who);
        const bool old = k != known.end() && p.get<Person>(k->second);
        const Id id = old ? k->second : newPerson(p, word);
        r[who] = id;
        // Отпечаток получают новый и тот, у кого его ещё не было
        if (const auto i = prints.find(who); i != prints.end()) if (Person x = *p.get<Person>(id); printsOf(x).empty()) { addPrint(x, i->second); p.put(std::move(x)); }
    }
    return r;
}

std::vector<ReadyCue> readyCues(const Project &p) {
    std::vector<ReadyCue> r;
    p.each<Cue>([&](const Cue &c) { if (const auto t = p.get<Track>(c.track); t && !t->locked && !c.byHand) r.push_back({c.id, c.start, c.end}); });
    std::sort(r.begin(), r.end(), [](const ReadyCue &a, const ReadyCue &b) { return a.from != b.from ? a.from < b.from : a.id < b.id; });
    return r;
}

GivenVoices giveVoices(Project &p, const std::vector<ReadyCue> &was, const std::vector<Turn> &turns, const std::map<int, Print> &prints, const std::string &word) {
    std::vector<std::pair<Id, int>> found;
    std::vector<int> order;
    std::set<Id> open;
    for (const ReadyCue &x : readyCues(p)) open.insert(x.id);              // за это время реплику могли запереть или назначить вручную
    for (const ReadyCue &x : was) {
        const auto c = p.get<Cue>(x.id);
        if (!c || !open.contains(x.id) || c->start != x.from || c->end != x.to) continue;
        const int who = whoSpeaks(turns, x.from, x.to);
        if (who < 0) continue;                     // речи нет — остаётся как была
        found.push_back({x.id, who});
        order.push_back(who);
    }
    const auto cast = castFor(p, order, sameVoices(p, prints), prints, word);
    std::set<Id> people;
    int changed = 0;
    for (const auto &[id, who] : found) {
        const Id &person = cast.at(who);
        people.insert(person);
        if (Cue c = *p.get<Cue>(id); !(c.speaker == person)) { c.speaker = person; p.put(std::move(c)); ++changed; }
    }
    return {int(found.size()), int(people.size()), changed};
}

}  // namespace core
