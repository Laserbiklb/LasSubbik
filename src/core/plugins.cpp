#include "plugins.h"
#include <algorithm>
#include <set>
#include <tuple>

namespace core {

std::vector<PluginFound> PluginList::effects() const {
    std::vector<PluginFound> r;
    std::set<std::string> seen;
    for (const PluginFile &f : files) for (const PluginClass &c : f.effects) if (seen.insert(c.cid).second) r.push_back({&f, &c});
    const auto key = [](const PluginFound &x) { return std::tie(x.effect->vendor, x.effect->name, x.effect->cid); };
    std::sort(r.begin(), r.end(), [&](const PluginFound &a, const PluginFound &b) { return key(a) < key(b); });
    return r;
}
std::vector<const PluginFile *> PluginList::failed() const { std::vector<const PluginFile *> r; for (const PluginFile &f : files) if (!f.why.empty()) r.push_back(&f); return r; }
std::string PluginList::pathOf(const std::string &cid) const {
    for (const PluginFile &f : files) for (const PluginClass &c : f.effects) if (c.cid == cid) return f.path;
    return {};
}

Json PluginList::json() const {
    Json::Array all;
    for (const PluginFile &f : files) {
        Json x{Json::Object()};
        x.set("path", f.path);
        x.set("size", f.size);
        x.set("time", f.time);
        if (!f.why.empty()) x.set("why", f.why);
        Json::Array list;
        for (const PluginClass &c : f.effects) {
            Json y{Json::Object()};
            y.set("cid", c.cid);
            y.set("name", c.name);
            y.set("vendor", c.vendor);
            y.set("version", c.version);
            y.set("kind", c.kind);
            list.push_back(std::move(y));
        }
        x.set("effects", Json(std::move(list)));
        all.push_back(std::move(x));
    }
    Json j{Json::Object()};
    j.set("version", 1);
    j.set("files", Json(std::move(all)));
    return j;
}
PluginList PluginList::parse(const Json &j) {
    PluginList r;
    if (j["version"].toInt() != 1) return r;
    for (const Json &x : j["files"].array()) {
        PluginFile f{x["path"].toString(), x["size"].toInt(), x["time"].toInt(), x["why"].toString(), {}};
        if (f.path.empty()) continue;
        for (const Json &y : x["effects"].array()) if (PluginClass c{y["cid"].toString(), y["name"].toString(), y["vendor"].toString(), y["version"].toString(), y["kind"].toString()}; !c.cid.empty()) f.effects.push_back(std::move(c));
        r.files.push_back(std::move(f));
    }
    return r;
}
PluginList PluginList::load(const fs::path &file) {
    std::string text;
    Json j;
    return readFile(file, text) == Error::None && Json::parse(text, j) ? parse(j) : PluginList();
}
Error PluginList::save(const fs::path &file) const { return writeFile(file, json().dump()); }

}  // namespace core
