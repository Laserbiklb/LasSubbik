#include "update.h"
#include "json.h"
#include "sign.h"
#include <algorithm>
#include <charconv>

namespace core {

std::optional<Version> Version::parse(std::string_view s) {
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.remove_prefix(1);
    Version v;
    int *const to[] = {&v.major, &v.minor, &v.patch};
    for (int i = 0; i < 3; ++i) {
        const char *end = s.data() + s.size();
        const auto [p, e] = std::from_chars(s.data(), end, *to[i]);
        if (e != std::errc() || *to[i] < 0 || p == s.data()) return {};
        s.remove_prefix(std::size_t(p - s.data()));
        if (i < 2) { if (s.empty() || s[0] != '.') return {}; s.remove_prefix(1); }
    }
    if (!s.empty()) return {};
    return v;
}
std::string Version::text() const { return std::to_string(major) + '.' + std::to_string(minor) + '.' + std::to_string(patch); }

std::vector<VersionNote> parseNotes(std::string_view t) {
    std::vector<VersionNote> r;
    if (t.starts_with("\xEF\xBB\xBF")) t.remove_prefix(3);
    bool known = false;
    while (!t.empty()) {
        const auto n = t.find('\n');
        std::string_view line = t.substr(0, n);
        t.remove_prefix(n == t.npos ? t.size() : n + 1);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        if (line.starts_with("# ")) {
            line.remove_prefix(2);
            const auto space = line.find(' ');
            const auto v = Version::parse(line.substr(0, space));
            if ((known = v.has_value())) {
                std::string date;
                if (line.size() >= 10) {
                    const std::string_view d = line.substr(line.size() - 10);
                    if (d[4] == '-' && d[7] == '-' && std::all_of(d.begin(), d.end(), [](char c) { return c == '-' || (c >= '0' && c <= '9'); })) date = d;
                }
                r.push_back({*v, date, {}});
            }
        } else if (line.starts_with("- ") && known) r.back().lines.emplace_back(line.substr(2));
        else if (line.starts_with("  ") && known && !r.back().lines.empty()) {   // продолжение строки
            while (line.starts_with(' ')) line.remove_prefix(1);
            r.back().lines.back() += ' ' + std::string(line);
        }
    }
    std::stable_sort(r.begin(), r.end(), [](const auto &a, const auto &b) { return a.version > b.version; });
    return r;
}

const UpdateFile *UpdateList::full() const {
    for (const UpdateFile &f : files) if (!f.delta && f.version == version) return &f;
    return nullptr;
}

std::vector<const UpdateFile *> UpdateList::path(const Version &now) const {
    std::vector<const UpdateFile *> r;
    std::uint64_t size = 0;
    for (Version at = now; at < version;) {
        const auto f = std::find_if(files.begin(), files.end(), [&](const UpdateFile &x) { return x.delta && x.from == at && x.version > at && x.version <= version; });
        if (f == files.end()) return {};
        r.push_back(&*f);
        size += f->file.size;
        at = f->version;
    }
    const UpdateFile *all = full();
    if (r.size() > 10 || !all || size * 10 > all->file.size * 7) return {};
    return r;
}

namespace { constexpr std::string_view kHead = "LasSubbik-update-1 "; }

std::string signedList(const std::string &body, const std::string &secret) {
    const std::string s = signText(body, secret);
    return s.empty() ? s : std::string(kHead) + s + '\n' + body;
}

bool readUpdateList(std::string_view text, const std::string &key, const std::string &program, const std::string &base, UpdateList &out) {
    const auto n = text.find('\n');
    if (!text.starts_with(kHead) || n == text.npos) return false;
    const std::string sign(text.substr(kHead.size(), n - kHead.size()));
    const std::string_view body = text.substr(n + 1);
    Json j;
    if (!checkSign(body, sign, key) || !Json::parse(body, j) || j["program"].toString() != program) return false;
    UpdateList l;
    const auto v = Version::parse(j["version"].toString());
    if (!v) return false;
    l.version = *v;
    l.notes = j["notes"].toString();
    for (const Json &f : j["files"].array()) {
        const auto fv = Version::parse(f["version"].toString()), from = Version::parse(f["from"].toString());
        const std::string &name = f["name"].toString(), &sha = f["sha256"].toString();
        // Имя уходит в путь на диске: только простое
        const bool plain = !name.empty() && name[0] != '.' && std::all_of(name.begin(), name.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == '_'; });
        if (!fv || !plain || sha.size() != 64 || f["size"].toInt() <= 0) return false;
        UpdateFile u;
        u.version = *fv;
        u.delta = from.has_value();
        if (from) u.from = *from;
        u.file = {name, std::uint64_t(f["size"].toInt()), sha, {base + "download/v" + fv->text() + "/" + name}};
        l.files.push_back(std::move(u));
    }
    if (!l.full()) return false;
    out = std::move(l);
    return true;
}

UpdateState UpdateState::load(const fs::path &data) {
    UpdateState s;
    std::string t;
    Json j;
    if (readFile(path(data), t) != Error::None || !Json::parse(t, j)) return s;
    s.ready = j["ready"].toString();
    s.package = j["package"].toString();
    s.sha256 = j["sha256"].toString();
    s.attempt = j["attempt"].toString();
    s.failed = j["failed"].toString();
    s.why = j["why"].toString();
    s.seen = j["seen"].toString();
    return s;
}

Error UpdateState::save(const fs::path &data) const {
    std::error_code ec;
    fs::create_directories(data, ec);
    return writeFile(path(data), Json(Json::Object{{"ready", ready}, {"package", package}, {"sha256", sha256}, {"attempt", attempt}, {"failed", failed}, {"why", why}, {"seen", seen}}).dump());
}

Install shouldInstall(UpdateState &s, const Version &now) {
    const auto v = Version::parse(s.ready);
    if (!v || *v <= now) {                    // уже стоит или готового нет
        s.ready.clear();
        s.attempt.clear();
        return Install::No;
    }
    if (s.attempt == s.ready) {
        s.attempt.clear();
        s.failed = s.ready;
        return Install::Failed;
    }
    return Install::Yes;
}

std::string installTrouble(std::string_view log) {
    // Причина — в последней попытке
    if (const auto at = log.rfind("Command: Apply"); at != log.npos) log.remove_prefix(at);
    const auto has = [&](std::string_view s) { return log.find(s) != log.npos; };
    if (has("os error 112") || has("os error 39)")) return "update.why.space";
    if (has("os error 32") || has("os error 5)") || has("os error 33")) return "update.why.busy";
    return "update.why.log";
}

namespace { fs::path countPath(const fs::path &data) { return data / "start.json"; } }
StartCount StartCount::load(const fs::path &data) {
    std::string t;
    Json j;
    if (readFile(countPath(data), t) != Error::None || !Json::parse(t, j)) return {};
    return {int(j["starts"].toInt()), int(j["restores"].toInt())};
}
void StartCount::save(const fs::path &data) const {
    std::error_code ec;
    if (!starts && !restores) { fs::remove(countPath(data), ec); return; }
    fs::create_directories(data, ec);
    writeFile(countPath(data), Json(Json::Object{{"starts", starts}, {"restores", restores}}).dump());
}

}  // namespace core
