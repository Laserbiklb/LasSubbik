#include "frames.h"
#include <algorithm>
#include <cctype>
#include <map>
#include <set>

namespace core {
namespace {
std::string lower(std::string s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32); return s; }
bool picture(const std::string &suffix) {
    const auto dot = suffix.rfind('.');
    static const std::set<std::string> kinds{"png", "jpg", "jpeg", "tif", "tiff", "bmp", "webp"};
    return dot != std::string::npos && kinds.contains(lower(suffix.substr(dot + 1)));
}
}  // namespace

std::string FrameRun::name(std::int64_t i) const {
    std::string n = std::to_string(first + i);
    if (int(n.size()) < digits) n.insert(0, std::size_t(digits) - n.size(), '0');
    return prefix + n + suffix;
}

std::optional<FrameRun> frameRun(const std::vector<std::string> &names) {
    struct Key { std::string prefix, suffix; int digits; auto operator<=>(const Key &) const = default; };
    std::map<Key, std::set<std::int64_t>> rows;
    for (const std::string &n : names) {
        const auto dot = n.rfind('.');
        if (dot == std::string::npos || !dot) continue;
        std::size_t end = dot;                     // последнее число перед расширением
        while (end > 0 && !std::isdigit(static_cast<unsigned char>(n[end - 1]))) --end;
        std::size_t from = end;
        while (from > 0 && std::isdigit(static_cast<unsigned char>(n[from - 1]))) --from;
        if (from == end || end - from > 15 || !picture(n.substr(end))) continue;
        const int width = int(end - from);
        const bool padded = n[from] == '0' && width > 1;
        const std::int64_t v = std::stoll(n.substr(from, end - from));
        if (v > 1'000'000'000) continue;           // это время съёмки, а не номер; FFmpeg больше и не читает
        // «кадр10» подходит и ряду «кадр9», и ряду «кадр08»
        if (!padded) rows[{n.substr(0, from), n.substr(end), 0}].insert(v);
        rows[{n.substr(0, from), n.substr(end), width}].insert(v);
    }
    std::optional<FrameRun> best;
    for (const auto &[k, numbers] : rows) {
        std::int64_t from = 0, last = -2;
        const auto close = [&] { if (last - from + 1 >= 2 && (!best || last - from + 1 > best->count)) best = FrameRun{k.prefix, k.suffix, k.digits, from, last - from + 1}; };
        for (const std::int64_t v : numbers) { if (v != last + 1) { if (last >= 0) close(); from = v; } last = v; }
        if (last >= 0) close();
    }
    return best;
}

std::optional<FrameRun> framesIn(const fs::path &folder) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return {};
    std::vector<std::string> names;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) { std::error_code no; if (!it->is_directory(no)) names.push_back(toUtf8(it->path().filename())); }
    return frameRun(names);
}

std::string FileMark::text() const { return std::to_string(size) + " " + std::to_string(time); }

std::optional<FileMark> stampOf(const fs::path &p) {
    std::error_code ec;
    FileMark s;
    if (!fs::is_directory(p, ec)) {
        s.size = fs::file_size(p, ec);
        if (ec) return {};
        s.time = std::int64_t(fs::last_write_time(p, ec).time_since_epoch().count());
        return ec ? std::nullopt : std::optional(s);
    }
    const auto run = framesIn(p);
    if (!run) return {};
    std::set<std::string> ours;
    for (std::int64_t i = 0; i < run->count; ++i) ours.insert(run->name(i));
    // Размер и время каждого кадра уже есть в самом списке папки: файлы не открываются
    for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) {
        if (!ours.contains(toUtf8(it->path().filename()))) continue;
        std::error_code no;
        s.size += std::uint64_t(it->file_size(no));
        s.time = std::max(s.time, std::int64_t(it->last_write_time(no).time_since_epoch().count()));
    }
    return s;
}

std::string printOf(const fs::path &p) {
    const auto run = framesIn(p);
    return quickPrint(run ? p / fromUtf8(run->name(0)) : p);
}

}  // namespace core
