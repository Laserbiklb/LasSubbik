#include "paintshelf.h"
#include "framepack.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <optional>

namespace core {
namespace {
constexpr char kMark[8] = {'L', 'S', 'F', 'I', 'L', 'L', '0', '1'};
constexpr const char *kTail = ".fill";
struct Head { char mark[8]; std::int32_t w = 0, h = 0, count = 0, spare = 0; };        // дальше count + 1 мест от начала файла и сами кадры
bool good(const Head &h, int frame) { return !std::memcmp(h.mark, kMark, sizeof kMark) && h.w > 0 && h.h > 0 && h.w <= 16384 && h.h <= 16384 && h.count > 0 && h.count <= 100000 && frame >= 0 && frame < h.count; }
}  // namespace

PaintShelf::PaintShelf(std::function<void()> ready) : m_ready(std::move(ready)), m_thread([this](std::stop_token s) { run(s); }) {}
PaintShelf::~PaintShelf() { m_thread.request_stop(); m_wake.notify_all(); m_thread.join(); }

fs::path PaintShelf::name(const fs::path &folder, const std::string &code) { return folder / fromUtf8(code + kTail); }

void PaintShelf::setFolders(std::vector<fs::path> folders, std::function<void()> make) {
    std::erase_if(folders, [](const fs::path &p) { return p.empty(); });
    {
        std::lock_guard g(m_lock);
        m_make = std::move(make);
        if (folders == m_folders) return;
        m_folders = std::move(folders);
        m_index.clear();
        m_bad.clear();
        m_scan = !m_folders.empty();
        ++m_turn;
        ++m_age;
    }
    m_wake.notify_all();
}

bool PaintShelf::has(const std::string &code) const {
    std::lock_guard g(m_lock);
    if (code.empty() || (!m_index.contains(code) && !m_loose.contains(code))) return false;
    m_used.insert(code);
    return true;
}

void PaintShelf::want(std::vector<Key> keys) {
    {
        std::lock_guard g(m_lock);
        if (keys == m_want) return;
        m_want = std::move(keys);
        std::erase_if(m_have, [&](const auto &x) { return std::find(m_want.begin(), m_want.end(), x.first) == m_want.end(); });
    }
    m_wake.notify_all();
}
PixelsPtr PaintShelf::take(const Key &k) const {
    std::lock_guard g(m_lock);
    const auto i = m_have.find(k);
    return i == m_have.end() ? nullptr : i->second;
}

std::string PaintShelf::packed(const std::vector<Pixels> &frames) {
    Head h{};
    std::memcpy(h.mark, kMark, sizeof kMark);
    h.w = frames[0].w;
    h.h = frames[0].h;
    h.count = std::int32_t(frames.size());
    std::vector<std::uint64_t> at(frames.size() + 1);
    std::string all(sizeof h + at.size() * 8, '\0'), one;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        at[i] = all.size();
        packFrame(frames[i].data.data(), std::size_t(h.w) * 4, h.w, h.h, one);
        all += one;
    }
    at.back() = all.size();
    std::memcpy(all.data(), &h, sizeof h);
    std::memcpy(all.data() + sizeof h, at.data(), at.size() * 8);
    return all;
}
PixelsPtr PaintShelf::read(const std::string &all, int frame) {
    Head h;
    if (all.size() < sizeof h) return {};
    std::memcpy(&h, all.data(), sizeof h);
    std::uint64_t at[2];
    if (!good(h, frame) || all.size() < sizeof h + (std::size_t(h.count) + 1) * 8) return {};
    std::memcpy(at, all.data() + sizeof h + std::size_t(frame) * 8, sizeof at);
    if (at[1] <= at[0] || at[1] > all.size()) return {};
    auto p = std::make_shared<Pixels>();
    p->w = h.w;
    p->h = h.h;
    p->data.resize(std::size_t(h.w) * std::size_t(h.h));
    return unpackFrame(std::string_view(all).substr(std::size_t(at[0]), std::size_t(at[1] - at[0])), h.w, h.h, p->data.data(), std::size_t(h.w) * 4) ? p : nullptr;
}
PixelsPtr PaintShelf::read(const fs::path &file, int frame) {
    std::ifstream f(file, std::ios::binary);
    Head h;
    std::uint64_t at[2];
    if (!f || !f.read(reinterpret_cast<char *>(&h), sizeof h) || !good(h, frame) || !f.seekg(std::streamoff(sizeof h + std::size_t(frame) * 8)) || !f.read(reinterpret_cast<char *>(at), sizeof at)) return {};
    if (at[1] <= at[0] || at[1] - at[0] > (std::uint64_t(1) << 30)) return {};
    std::string s(std::size_t(at[1] - at[0]), '\0');
    if (!f.seekg(std::streamoff(at[0])) || !f.read(s.data(), std::streamsize(s.size()))) return {};
    auto p = std::make_shared<Pixels>();
    p->w = h.w;
    p->h = h.h;
    p->data.resize(std::size_t(h.w) * std::size_t(h.h));
    return unpackFrame(s, h.w, h.h, p->data.data(), std::size_t(h.w) * 4) ? p : nullptr;
}

bool PaintShelf::put(const std::string &code, const std::vector<Pixels> &frames) {
    if (code.empty() || frames.empty()) return false;
    auto all = std::make_shared<const std::string>(packed(frames));
    fs::path folder;
    std::function<void()> make;
    int turn;
    { std::lock_guard g(m_lock); if (!m_folders.empty()) folder = m_folders[0]; make = m_make; turn = m_turn; }
    bool ok = false;
    if (!folder.empty()) {
        if (make) make();
        std::error_code ec;
        fs::create_directories(folder, ec);
        const auto room = fs::space(folder, ec);
        ok = !ec && room.available > reserve + all->size() && writeFile(name(folder, code), *all) == Error::None;
    }
    {
        std::lock_guard g(m_lock);
        m_used.insert(code);
        // Пока писали, проект переехал: на новом месте этого файла нет
        if (ok && turn == m_turn) m_index[code] = name(folder, code); else { m_loose[code] = std::move(all); ok = false; }
        std::erase_if(m_bad, [&](const Key &k) { return k.first == code; });
        ++m_age;
    }
    m_wake.notify_all();
    if (m_ready) m_ready();
    return ok;
}

int PaintShelf::sweep(const std::set<std::string> &keep) {
    std::vector<fs::path> gone;
    {
        std::lock_guard g(m_lock);
        if (m_scan || m_folders.empty()) return 0;
        for (auto i = m_index.begin(); i != m_index.end();) {
            if (keep.contains(i->first) || m_used.contains(i->first) || i->second.parent_path() != m_folders[0]) { ++i; continue; }
            gone.push_back(i->second);
            i = m_index.erase(i);
        }
        if (!gone.empty()) ++m_age;
    }
    std::error_code ec;
    for (const fs::path &p : gone) fs::remove(p, ec);
    return int(gone.size());
}

void PaintShelf::run(std::stop_token stop) {
    while (!stop.stop_requested()) {
        std::vector<fs::path> look;
        std::optional<Key> key;
        std::shared_ptr<const std::string> loose;
        fs::path file;
        int turn = 0;
        {
            std::unique_lock g(m_lock);
            const auto next = [&] {
                if (m_seen != m_turn) return true;
                for (const Key &k : m_want) if (!m_have.contains(k) && !m_bad.contains(k) && (m_index.contains(k.first) || m_loose.contains(k.first))) { key = k; return true; }
                return false;
            };
            if (!m_wake.wait(g, stop, next)) return;
            turn = m_turn;
            if (m_seen != m_turn) { m_seen = m_turn; look = m_folders; key.reset(); }
            else if (const auto i = m_loose.find(key->first); i != m_loose.end()) loose = i->second;
            else file = m_index.at(key->first);
        }
        if (!key) {
            std::map<std::string, fs::path> index;
            for (const fs::path &folder : look) {
                std::error_code ec;
                for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                    const std::string s = toUtf8(it->path().filename()), tail = kTail;
                    if (s.size() == 32 + tail.size() && s.ends_with(tail)) index.try_emplace(s.substr(0, 32), it->path());
                }
            }
            std::unique_lock g(m_lock);
            if (turn != m_turn) continue;
            for (auto &x : index) m_index.insert(std::move(x));
            m_scan = false;
            ++m_age;
            g.unlock();
            if (m_ready) m_ready();
            continue;
        }
        PixelsPtr p = loose ? read(*loose, key->second) : read(file, key->second);
        {
            std::lock_guard g(m_lock);
            if (p) { if (std::find(m_want.begin(), m_want.end(), *key) != m_want.end()) m_have[*key] = std::move(p); }
            else {
                // Файл испорчен или стёрт: куска нет, посчитается заново
                m_bad.insert(*key);
                if (!loose && turn == m_turn) { m_index.erase(key->first); ++m_age; }
            }
        }
        if (m_ready) m_ready();
    }
}

}  // namespace core
