#include "bank.h"
#include "framepack.h"
#include <algorithm>
#include <cstring>
#include <fstream>

namespace core {
namespace {
constexpr std::uint64_t kFile = 128ull << 20;              // файл кэша: по стольку и стирается
constexpr std::uint32_t kMark = 0x314B534C;                // LSK1
// Кадр 4K распаковывается 8–20 мс: при 60 и 120 кадрах в секунду трёх потоков мало
const int kThreads = std::clamp(int(std::thread::hardware_concurrency()) / 2, 3, 6);
struct Head {
    std::uint32_t mark = kMark, kind = 1;                  // kind — вид сжатия
    std::int32_t w = 0, h = 0;
    std::uint64_t size = 0, sum = 0;
    char code[32]{};
};
static_assert(sizeof(Head) == 64);

std::uint64_t sumOf(const std::uint8_t *p, std::size_t n) {
    std::uint64_t a = 0xcbf29ce484222325 ^ n, v = 0;
    for (; n >= 8; p += 8, n -= 8) { std::memcpy(&v, p, 8); a = (a ^ v) * 0x9E3779B97F4A7C15; a ^= a >> 29; }
    v = 0;
    std::memcpy(&v, p, n);
    a = (a ^ v) * 0x9E3779B97F4A7C15;
    return a ^ a >> 32;
}
bool good(const Head &h) { return h.mark == kMark && h.w > 0 && h.h > 0 && h.w <= 16384 && h.h <= 16384 && h.kind == 1 && h.size > 0 && h.size < 1ull << 30; }
}  // namespace

Bank::Bank(std::function<void()> ready) : m_ready(std::move(ready)) {
    for (int i = 0; i < kThreads; ++i) m_threads.emplace_back([this, i](std::stop_token s) { run(s, !i); });
}
Bank::~Bank() {
    for (auto &t : m_threads) t.request_stop();
    m_wake.notify_all();
    m_threads.clear();
}

fs::path Bank::name(const fs::path &folder, int n) const {
    char s[24];
    std::snprintf(s, sizeof s, "%08d.kadr", n);
    return folder / s;
}

void Bank::setFolder(fs::path folder, std::function<void()> make, std::uint64_t limit) {
    std::map<std::string, PixelsPtr> old;                      // память освобождается без замка
    {
        std::lock_guard g(m_lock);
        m_folder = std::move(folder);
        m_make = std::move(make);
        m_limit = limit;
        m_index.clear();
        m_files.clear();
        m_want.clear();
        old.swap(m_have);
        m_spare.clear();
        m_size = 0;
        m_last = m_open = 0;
        ++m_turn;
        ++m_age;
        m_scan = !m_folder.empty();
    }
    m_wake.notify_all();
}
void Bank::setLimit(std::uint64_t limit) { std::lock_guard g(m_lock); m_limit = limit; }
bool Bank::has(const std::string &code) const { std::lock_guard g(m_lock); return m_index.contains(code); }
std::vector<char> Bank::which(const std::vector<std::string> &codes) const {
    std::vector<char> r(codes.size());
    std::lock_guard g(m_lock);
    if (!m_index.empty()) for (std::size_t i = 0; i < r.size(); ++i) r[i] = m_index.contains(codes[i]);
    return r;
}
PixelsPtr Bank::take(const std::string &code) const {
    std::lock_guard g(m_lock);
    const auto i = m_have.find(code);
    return i == m_have.end() ? PixelsPtr() : i->second;
}

void Bank::want(std::vector<std::string> codes) {
    {
        std::lock_guard g(m_lock);
        if (codes == m_want) return;
        m_want = std::move(codes);
        for (auto i = m_have.begin(); i != m_have.end();)
            if (std::find(m_want.begin(), m_want.end(), i->first) == m_want.end()) {
                if (m_spare.size() < 4) m_spare.push_back(std::const_pointer_cast<Pixels>(i->second));
                i = m_have.erase(i);
            } else ++i;
    }
    m_wake.notify_all();
}

void Bank::forgetFile(int n) {
    std::erase_if(m_index, [&](const auto &x) { return x.second.file == n; });
    if (const auto i = m_files.find(n); i != m_files.end()) { m_size -= std::min(m_size, i->second); m_files.erase(i); }
    if (m_open == n) m_open = 0;
    ++m_age;
}

void Bank::scan(fs::path folder, int turn) {
    std::map<std::string, Place> index;
    std::map<int, std::uint64_t> files;
    std::uint64_t all = 0;
    std::error_code ec;
    std::vector<int> numbers;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string s = toUtf8(it->path().filename());
        if (s.size() == 13 && s.ends_with(".kadr") && std::all_of(s.begin(), s.begin() + 8, [](char c) { return c >= '0' && c <= '9'; })) numbers.push_back(std::atoi(s.c_str()));
    }
    std::sort(numbers.begin(), numbers.end());
    for (const int n : numbers) {
        { std::lock_guard g(m_lock); if (m_turn != turn) return; }
        const fs::path p = name(folder, n);
        const std::uint64_t size = fs::file_size(p, ec);
        if (ec) continue;
        files[n] = size;
        all += size;
        std::ifstream f(p, std::ios::binary);
        // Недописанный хвост после сбоя пропускается
        for (std::uint64_t at = 0; f && at + sizeof(Head) < size;) {
            Head h;
            f.seekg(std::streamoff(at));
            if (!f.read(reinterpret_cast<char *>(&h), sizeof h) || !good(h) || at + sizeof h + h.size > size) break;
            index[std::string(h.code, sizeof h.code)] = {n, at};
            at += sizeof h + h.size;
        }
    }
    {
        std::lock_guard g(m_lock);
        if (m_turn != turn) return;
        for (auto &[k, v] : index) m_index.try_emplace(k, v);
        for (auto &[k, v] : files) if (m_files.try_emplace(k, v).second) m_size += v;
        if (!numbers.empty()) m_last = std::max(m_last, numbers.back());
        m_scan = false;
        ++m_age;
    }
    if (m_ready) m_ready();
}

PixelsPtr Bank::load(const fs::path &file, std::uint64_t at, const std::string &code, std::string &buffer) {
    std::ifstream f(file, std::ios::binary);
    Head h;
    if (!f || !f.seekg(std::streamoff(at)) || !f.read(reinterpret_cast<char *>(&h), sizeof h) || !good(h) || std::string(h.code, sizeof h.code) != code) return {};
    buffer.resize(std::size_t(h.size));
    if (!f.read(buffer.data(), std::streamsize(h.size)) || sumOf(reinterpret_cast<const std::uint8_t *>(buffer.data()), buffer.size()) != h.sum) return {};
    std::shared_ptr<Pixels> p;
    {
        std::lock_guard g(m_lock);
        for (auto &x : m_spare) if (x.use_count() == 1) { p = std::move(x); std::swap(x, m_spare.back()); m_spare.pop_back(); break; }
    }
    if (!p) p = std::make_shared<Pixels>();
    p->w = h.w;
    p->h = h.h;
    p->data.resize(std::size_t(h.w) * std::size_t(h.h));
    return unpackFrame(buffer, h.w, h.h, p->data.data(), std::size_t(h.w) * 4) ? p : nullptr;
}

void Bank::run(std::stop_token stop, bool first) {
    std::string buffer;
    for (;;) {
        std::string code;
        fs::path folder;
        Place place;
        int turn = 0;
        bool look = false;
        {
            std::unique_lock g(m_lock);
            const auto pick = [&] {
                if (first && m_scan) { look = true; return true; }
                for (const std::string &x : m_want) {
                    if (m_have.contains(x) || m_busy.contains(x)) continue;
                    const auto i = m_index.find(x);
                    if (i == m_index.end()) continue;
                    code = x;
                    place = i->second;
                    return true;
                }
                return false;
            };
            if (!m_wake.wait(g, stop, pick)) return;
            folder = m_folder;
            turn = m_turn;
            if (!look) m_busy.insert(code);
        }
        if (look) { scan(folder, turn); continue; }
        PixelsPtr f = load(name(folder, place.file), place.at, code, buffer);
        const bool came = bool(f);
        {
            std::lock_guard g(m_lock);
            m_busy.erase(code);
            if (turn == m_turn) {
                if (!came) {                               // стёрт или испорчен: этого кадра больше нет
                    const auto i = m_index.find(code);
                    if (i != m_index.end() && i->second.file == place.file && i->second.at == place.at) { m_index.erase(i); ++m_age; }
                } else if (std::find(m_want.begin(), m_want.end(), code) != m_want.end()) m_have[code] = std::move(f);
            }
        }
        m_wake.notify_all();
        if (m_ready) m_ready();
    }
}

bool Bank::put(const std::string &code, int w, int h, const void *rgb10, std::size_t pitch) {
    if (code.size() != sizeof(Head::code) || w <= 0 || h <= 0) return false;
    packFrame(rgb10, pitch, w, h, m_packed);
    Head head;
    head.w = w;
    head.h = h;
    head.size = m_packed.size();
    head.sum = sumOf(reinterpret_cast<const std::uint8_t *>(m_packed.data()), m_packed.size());
    std::memcpy(head.code, code.data(), sizeof head.code);
    m_packed.insert(0, reinterpret_cast<const char *>(&head), sizeof head);
    const std::string &all = m_packed;

    fs::path folder;
    std::function<void()> make;
    std::vector<int> old;
    int turn, n;
    {
        std::lock_guard g(m_lock);
        if (m_folder.empty() || m_scan || m_limit < all.size()) return false;
        folder = m_folder;
        make = m_make;
        turn = m_turn;
        if (!m_open || m_files[m_open] + all.size() > kFile) m_open = ++m_last;
        n = m_open;
        // Больше предела — уходит самое старое
        while (m_size + all.size() > m_limit && !m_files.empty() && m_files.begin()->first != n) { old.push_back(m_files.begin()->first); forgetFile(old.back()); }
    }
    std::error_code ec;
    for (const int k : old) fs::remove(name(folder, k), ec);
    const fs::path file = name(folder, n);
    if (!fs::exists(file, ec)) {
        if (make) make();
        fs::create_directories(folder, ec);
    }
    if (const auto s = fs::space(folder, ec); ec || s.available < reserve + all.size()) return false;
    const std::uint64_t at = fs::exists(file, ec) ? fs::file_size(file, ec) : 0;
    AppendFile out;
    if (out.openEnd(file) != Error::None || out.append(all) != Error::None) return false;
    out.close();
    {
        std::lock_guard g(m_lock);
        if (turn != m_turn) return false;
        m_index[code] = {n, at};
        m_files[n] = at + all.size();
        m_size += all.size();
        ++m_age;
    }
    m_wake.notify_all();
    return true;
}

}  // namespace core
