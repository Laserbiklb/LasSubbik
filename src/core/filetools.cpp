#include "filetools.h"
#include "sequence.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <map>
#include <set>

namespace core {
namespace {
// Windows не различает «Клип» и «клип»: сравниваем без регистра, и кириллицу тоже
std::string lower(const std::string &s) {
    std::string r;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto a = static_cast<unsigned char>(s[i]);
        if (a >= 'A' && a <= 'Z') { r += char(a + 32); continue; }
        if ((a & 0xe0) != 0xc0 || i + 1 >= s.size()) { r += s[i]; continue; }
        unsigned c = unsigned(a & 0x1f) << 6 | (static_cast<unsigned char>(s[++i]) & 0x3f);
        if ((c >= 0x410 && c <= 0x42f) || (c >= 0xc0 && c <= 0xde && c != 0xd7)) c += 0x20;
        else if (c >= 0x400 && c <= 0x40f) c += 0x50;
        r += char(0xc0 | c >> 6);
        r += char(0x80 | (c & 0x3f));
    }
    return r;
}
bool picture(const std::string &suffix) {
    const auto dot = suffix.rfind('.');
    static const std::set<std::string> kinds{"png", "jpg", "jpeg", "tif", "tiff", "bmp", "webp"};
    return dot != std::string::npos && kinds.contains(lower(suffix.substr(dot + 1)));
}
bool own(const std::string &path) { return path.rfind(dataName(""), 0) == 0; }      // лежит в папке данных проекта

// Тот же проход по всем версиям файла в проекте и его истории
void eachMedia(State &s, const std::function<bool(Media &)> &f) {
    std::vector<Media> now;
    s.project.each<Media>([&](const Media &m) { Media n = m; if (f(n)) now.push_back(n); });
    for (Media &m : now) s.project.put(std::move(m));
    for (StepPtr &step : s.steps) {
        const auto touches = [](const Change &c) { return c.kind == Kind::Media; };
        if (std::none_of(step->changes().begin(), step->changes().end(), touches)) continue;
        std::vector<Change> all = step->changes();
        bool changed = false;
        for (Change &c : all) if (touches(c)) for (ObjectPtr *o : {&c.before, &c.after}) if (*o) { Media n = static_cast<const Media &>(**o); if (f(n)) { *o = std::make_shared<const Media>(std::move(n)); changed = true; } }
        if (changed) step = std::make_shared<const Step>(step->serial, step->title, step->time, std::move(all));
    }
}

void put(std::string &s, std::uint64_t v, int bytes) { for (int i = 0; i < bytes; ++i) s += char(v >> (8 * i) & 255); }
constexpr std::uint32_t kStamp = 0x5b980000;       // дата в архиве одинаковая: сборка не зависит от часов
}  // namespace

// ---------------------------------------------------------------- последовательность кадров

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

// ---------------------------------------------------------------- файлы рядом с проектом

Project withRelative(const Project &p, const fs::path &folder) {
    Project r = p;
    p.each<Media>([&](const Media &m) {
        if (own(m.path) || m.path.empty()) return;
        const fs::path file = fromUtf8(m.path), rel = file.lexically_relative(folder);
        const std::string now = toUtf8(rel.empty() ? file.filename() : rel);
        if (now == m.relative) return;
        Media n = m;
        n.relative = now;
        r.put(n);
    });
    return r;
}

int relink(State &s, const fs::path &folder) {
    std::map<std::string, std::string> found;      // прежний путь — новый; пусто — рядом нет
    int count = 0;
    eachMedia(s, [&](Media &m) {
        if (own(m.path) || m.path.empty()) return false;
        const auto [i, fresh] = found.try_emplace(m.path);
        std::error_code ec;
        if (fresh && !fs::exists(fromUtf8(m.path), ec))
            for (const std::string &name : {m.relative, toUtf8(fromUtf8(m.path).filename())}) {
                if (name.empty()) continue;
                const fs::path near_ = (folder / fromUtf8(name)).lexically_normal();
                if (!fs::is_regular_file(near_, ec)) continue;
                if (m.size && std::int64_t(fs::file_size(near_, ec)) != m.size) continue;
                if (!m.print.empty() && quickPrint(near_) != m.print) continue;
                i->second = toUtf8(near_);
                ++count;
                break;
            }
        if (i->second.empty()) return false;
        m.path = i->second;
        return true;
    });
    return count;
}

std::vector<Media> missingFiles(const Project &p) {
    std::vector<Media> r;
    p.each<Media>([&](const Media &m) { std::error_code ec; if (!m.path.empty() && !fs::exists(realPath(m.path), ec)) r.push_back(m); });
    return r;
}

// ---------------------------------------------------------------- «Собрать проект»

PackPlan packPlan(const State &s, const std::string &project, const fs::path &data) {
    PackPlan r;
    r.state = s;
    std::set<std::string> used;
    std::map<std::string, std::string> places;     // путь — имя в архиве
    std::set<std::string> lost;
    std::set<Id> live;                             // нужное проекту сейчас: в истории могут быть давно убранные файлы
    s.project.each<Media>([&](const Media &m) { live.insert(m.id); });
    eachMedia(r.state, [&](Media &m) {
        if (own(m.path) || m.path.empty()) return false;
        const auto [i, fresh] = places.try_emplace(m.path);
        if (fresh) {
            const fs::path from = fromUtf8(m.path);
            std::error_code ec;
            const std::uint64_t size = fs::file_size(from, ec);
            if (ec) { if (live.contains(m.id)) lost.insert(toUtf8(from.filename())); }
            else if (live.contains(m.id)) {
                const std::string stem = toUtf8(from.stem()), end = toUtf8(from.extension());
                std::string name = stem + end;
                for (int n = 2; !used.insert(lower(name)).second; ++n) name = stem + " (" + std::to_string(n) + ")" + end;
                i->second = "Файлы/" + name;
                r.items.push_back({from, i->second, size});
                r.size += size;
            }
        }
        if (i->second.empty()) return false;
        m.relative = i->second;
        return true;
    });
    std::error_code ec;
    if (!data.empty() && fs::is_directory(data, ec))
        for (fs::recursive_directory_iterator it(data, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const std::uint64_t size = it->file_size(ec);
            r.items.push_back({it->path(), toUtf8(dataFolderFor(fromUtf8(project + ".lsub")).filename()) + "/" + toUtf8(it->path().lexically_relative(data)), size});
            std::replace(r.items.back().name.begin(), r.items.back().name.end(), '\\', '/');
            r.size += size;
        }
    r.missing.assign(lost.begin(), lost.end());
    return r;
}

std::uint32_t crc32(std::uint32_t crc, const void *data, std::size_t size) {
    // Восемь таблиц: 8 байт за шаг, иначе сборка больших видео упиралась бы в счёт
    static const auto table = [] {
        std::array<std::array<std::uint32_t, 256>, 8> t{};
        for (std::uint32_t i = 0; i < 256; ++i) { std::uint32_t c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1; t[0][i] = c; }
        for (std::uint32_t i = 0; i < 256; ++i) for (std::size_t k = 1; k < 8; ++k) t[k][i] = (t[k - 1][i] >> 8) ^ t[0][t[k - 1][i] & 255];
        return t;
    }();
    const auto *p = static_cast<const unsigned char *>(data);
    crc = ~crc;
    for (; size >= 8; size -= 8, p += 8) {
        const std::uint32_t a = crc ^ (std::uint32_t(p[0]) | std::uint32_t(p[1]) << 8 | std::uint32_t(p[2]) << 16 | std::uint32_t(p[3]) << 24);
        crc = table[7][a & 255] ^ table[6][a >> 8 & 255] ^ table[5][a >> 16 & 255] ^ table[4][a >> 24] ^ table[3][p[4]] ^ table[2][p[5]] ^ table[1][p[6]] ^ table[0][p[7]];
    }
    while (size--) crc = (crc >> 8) ^ table[0][(crc ^ *p++) & 255];
    return ~crc;
}

// Размер и сумма пишутся после файла: читать его дважды не нужно. Имена — UTF-8
void ZipWriter::header(const Entry &e) {
    m_out.clear();
    put(m_out, 0x04034b50, 4); put(m_out, 45, 2); put(m_out, 0x0808, 2); put(m_out, 0, 2); put(m_out, kStamp, 4);
    put(m_out, 0, 4); put(m_out, 0xffffffff, 4); put(m_out, 0xffffffff, 4); put(m_out, e.name.size(), 2); put(m_out, 20, 2);
    m_out += e.name;
    put(m_out, 1, 2); put(m_out, 16, 2); put(m_out, 0, 8); put(m_out, 0, 8);
}

Error ZipWriter::tail(Entry e) {
    m_out.clear();
    put(m_out, 0x08074b50, 4); put(m_out, e.crc, 4); put(m_out, e.size, 8); put(m_out, e.size, 8);
    m_at += m_out.size();
    m_all.push_back(std::move(e));
    return m_file.append(m_out);
}

Error ZipWriter::add(const std::string &name, const fs::path &from, std::stop_token stop, const Progress &progress) {
    std::ifstream in(from, std::ios::binary);
    if (!in) return Error::NotFound;
    Entry e{name, 0, m_at, 0};
    header(e);
    if (const Error r = m_file.append(m_out); r != Error::None) return r;
    m_at += m_out.size();
    std::vector<char> part(1 << 20);
    while (in) {
        if (stop.stop_requested()) return Error::Io;
        in.read(part.data(), std::streamsize(part.size()));
        const auto n = std::size_t(in.gcount());
        if (!n) break;
        e.crc = crc32(e.crc, part.data(), n);
        e.size += n;
        if (const Error r = m_file.append({part.data(), n}); r != Error::None) return r;
        if (progress) progress(n);
    }
    if (in.bad()) return Error::Io;
    m_at += e.size;
    return tail(std::move(e));
}

Error ZipWriter::addData(const std::string &name, std::string_view data) {
    Entry e{name, data.size(), m_at, crc32(0, data.data(), data.size())};
    header(e);
    if (const Error r = m_file.append(m_out); r != Error::None) return r;
    m_at += m_out.size();
    if (const Error r = m_file.append(data); r != Error::None) return r;
    m_at += data.size();
    return tail(std::move(e));
}

Error ZipWriter::finish() {
    const std::uint64_t from = m_at;
    std::string s;
    for (const Entry &e : m_all) {
        put(s, 0x02014b50, 4); put(s, 45, 2); put(s, 45, 2); put(s, 0x0808, 2); put(s, 0, 2); put(s, kStamp, 4); put(s, e.crc, 4);
        put(s, 0xffffffff, 4); put(s, 0xffffffff, 4); put(s, e.name.size(), 2); put(s, 28, 2); put(s, 0, 2); put(s, 0, 2); put(s, 0, 2); put(s, 0, 4); put(s, 0xffffffff, 4);
        s += e.name;
        put(s, 1, 2); put(s, 24, 2); put(s, e.size, 8); put(s, e.size, 8); put(s, e.at, 8);
    }
    const std::uint64_t size = s.size(), end = from + size;
    put(s, 0x06064b50, 4); put(s, 44, 8); put(s, 45, 2); put(s, 45, 2); put(s, 0, 4); put(s, 0, 4); put(s, m_all.size(), 8); put(s, m_all.size(), 8); put(s, size, 8); put(s, from, 8);
    put(s, 0x07064b50, 4); put(s, 0, 4); put(s, end, 8); put(s, 1, 4);
    put(s, 0x06054b50, 4); put(s, 0, 4); put(s, 0xffff, 2); put(s, 0xffff, 2); put(s, 0xffffffff, 4); put(s, 0xffffffff, 4); put(s, 0, 2);
    if (const Error r = m_file.append(s); r != Error::None) return r;
    const Error r = m_file.flush();
    m_file.close();
    return r;
}

bool safeName(std::string_view name) {
    if (name.empty() || name.front() == '/' || name.find('\\') != std::string_view::npos || name.find(':') != std::string_view::npos || name.find('\0') != std::string_view::npos) return false;
    for (std::size_t at = 0; at <= name.size();) {
        const auto end = std::min(name.find('/', at), name.size());
        const std::string_view part = name.substr(at, end - at);
        if (part.empty() && end != name.size()) return false;
        if (part == "." || part == ".." || (!part.empty() && (part.back() == '.' || part.back() == ' '))) return false;
        at = end + 1;
    }
    return true;
}

}  // namespace core
