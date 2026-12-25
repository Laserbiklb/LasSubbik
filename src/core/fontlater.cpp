#include "fontlater.h"
#include "fontshelf.h"
#include "person.h"
#include <algorithm>

namespace core {
namespace {
std::string faceOf(const Project &p, Level level, const Id &id) {
    if (level == Level::Cue) if (const auto c = p.get<Cue>(id)) return styleOf(p, *c).face;
    if (level == Level::Person) if (const auto n = p.get<Person>(id); n && !n->style.isNull()) return styleFrom(n->style).face;
    return generalStyle(p).face;
}
bool there(const Project &p, Level level, const Id &id) { return level == Level::All || (level == Level::Cue ? bool(p.get<Cue>(id)) : bool(p.get<Person>(id))); }
}  // namespace

FontLater fontLater(const Project &p, Level level, const Picked &cues, const KeyPlace &at, std::string font) {
    FontLater l{std::move(font), level, {}, at};
    if (level == Level::All) l.was[Id{}] = faceOf(p, level, {});
    else for (const Id &id : cues) if (const auto c = p.get<Cue>(id)) {
        if (level == Level::Cue) l.was[id] = faceOf(p, level, id);
        else if (speakerOf(p, *c)) l.was[c->speaker] = faceOf(p, level, c->speaker);
    }
    return l;
}
bool keepLater(const Project &p, FontLater &l) {
    std::erase_if(l.was, [&](const auto &w) { return !there(p, l.level, w.first) || faceOf(p, l.level, w.first) != w.second; });
    return !l.was.empty();
}
bool sameTargets(const FontLater &a, const FontLater &b) {
    return a.level == b.level && a.was.size() == b.was.size() && std::equal(a.was.begin(), a.was.end(), b.was.begin(), [](const auto &x, const auto &y) { return x.first == y.first; });
}
void dropLater(std::vector<FontLater> &all, const FontLater &by) {
    for (FontLater &l : all) if (l.level == by.level) for (const auto &w : by.was) l.was.erase(w.first);
    std::erase_if(all, [](const FontLater &l) { return l.was.empty(); });
}
bool putLater(Project &p, const FontLater &l) {
    const Restyle f = [&](CueStyle &s) { s.face = l.font; };
    if (l.level == Level::All) return restyleAt(p, l.level, {}, l.at, f);
    if (l.level == Level::Person) {
        std::set<Id> who;
        for (const auto &w : l.was) who.insert(w.first);
        return restylePeople(p, who, f);
    }
    Picked cues;
    for (const auto &w : l.was) cues.insert(w.first);
    return restyleAt(p, l.level, cues, l.at, f);
}
}  // namespace core
