#include "log.h"
#include <algorithm>
#include <cstdio>
#include <ctime>

namespace core {
namespace {
std::atomic<Log *> g_log{nullptr};
std::mutex g_secretsMutex;
std::vector<std::string> g_secrets;

std::tm local(std::int64_t ms) {
    const std::time_t t = std::time_t(ms / 1000);
    std::tm r{};
#ifdef _WIN32
    localtime_s(&r, &t);
#else
    localtime_r(&t, &r);
#endif
    return r;
}
bool letter(unsigned char c) { return c >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool latin(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }
void replaceAll(std::string &s, const std::string &what, const char *to) {
    if (what.size() < 3) return;                  // короткое имя встретится в любом слове
    std::string low(s), w(what);
    std::transform(low.begin(), low.end(), low.begin(), lower);
    std::transform(w.begin(), w.end(), w.begin(), lower);
    for (std::size_t i = 0; (i = low.find(w, i)) != std::string::npos;) {
        s.replace(i, w.size(), to);
        low.replace(i, w.size(), to);
        i += std::strlen(to);
    }
}
}  // namespace

void setLog(Log *l) { g_log = l; }
Log *theLog() { return g_log; }

std::string LogTail::lost() const {
    const std::uint64_t p = put, w = written;
    if (p <= w) return {};
    const std::uint64_t from = p - std::min<std::uint64_t>(p - w, kSize);
    std::string r;
    r.reserve(std::size_t(p - from));
    for (std::uint64_t i = from; i < p; ++i) r += data[i % kSize];
    if (from > w) if (const auto n = r.find('\n'); n != std::string::npos) r.erase(0, n + 1);  // первая строка неполная
    return r;
}

Log::Log(fs::path folder) : Log(std::move(folder), Options()) {}
Log::Log(fs::path folder, Options o) : m_folder(std::move(folder)), m_o(std::move(o)), m_thread([this] { run(); }) {}
Log::~Log() {
    if (g_log == this) g_log = nullptr;
    { std::lock_guard l(m_mutex); m_stop = true; }
    m_wake.notify_all();
    m_thread.join();
}

void Log::setTail(LogTail *t) { drain(2000); std::lock_guard l(m_mutex); m_tail = t; }

void Log::write(LogLevel l, Word event, std::initializer_list<Field> fields) {
    std::string s = event.text;
    for (const Field &f : fields) {
        s += ' ';
        s += f.name.text;
        s += '=';
        if (const auto *i = std::get_if<std::int64_t>(&f.value)) s += std::to_string(*i);
        else if (const auto *d = std::get_if<double>(&f.value)) { char b[32]; std::snprintf(b, sizeof b, "%.2f", *d); s += b; }
        else s += std::get<const char *>(f.value);
    }
    line(l, s);
}

void Log::foreign(LogLevel l, Word from, std::string_view text) {
    line(l, std::string(from.text) + ": " + clean(text.substr(0, 2000)));
}

void Log::line(LogLevel l, std::string_view text) {
    const std::int64_t now = m_o.clock ? m_o.clock() : nowMs();
    const std::tm t = local(now);
    char head[32];
    std::snprintf(head, sizeof head, "%02d:%02d:%02d.%03d %c ", t.tm_hour, t.tm_min, t.tm_sec, int(now % 1000), "iWE"[int(l)]);
    std::string s = head;
    s += text;
    std::replace(s.begin(), s.end(), '\n', ' ');
    s += '\n';
    {
        std::lock_guard g(m_mutex);
        if (m_queue.size() >= 20000) return;      // диск встал: память не растёт без конца
        if (m_tail) {
            const std::uint64_t p = m_tail->put;
            for (std::size_t i = 0; i < s.size(); ++i) m_tail->data[(p + i) % LogTail::kSize] = s[i];
            m_tail->put = p + s.size();
        }
        m_queue.emplace_back(now, std::move(s));
    }
    m_wake.notify_one();
}

bool Log::drain(int ms) {
    std::unique_lock l(m_mutex);
    return m_done.wait_for(l, std::chrono::milliseconds(ms), [this] { return m_queue.empty() && !m_busy; });
}

void Log::run() {
    std::unique_lock l(m_mutex);
    for (;;) {
        m_wake.wait(l, [this] { return m_stop || !m_queue.empty(); });
        if (m_queue.empty()) return;
        const auto lines = std::exchange(m_queue, {});
        LogTail *tail = m_tail;
        m_busy = true;
        l.unlock();
        std::string part;
        std::uint64_t done = 0;
        const auto put = [&] { if (!part.empty()) { m_file.append(part); m_bytes += std::int64_t(part.size()); part.clear(); } };
        for (const auto &[when, s] : lines) {
            if (const std::string d = day(when); d != m_day) { put(); open(d); prune(when); }
            if (m_bytes + std::int64_t(part.size() + s.size()) > m_o.maxBytes) {
                put();
                m_file.close();
                std::error_code ec;
                const fs::path p = m_folder / (m_day + ".txt");
                fs::remove(m_folder / (m_day + ".old.txt"), ec);
                fs::rename(p, m_folder / (m_day + ".old.txt"), ec);
                if (ec) fs::remove(p, ec);
                open(m_day);
            }
            part += s;
            done += s.size();
        }
        put();
        if (tail) tail->written += done;
        l.lock();
        m_busy = false;
        m_done.notify_all();
    }
}

void Log::open(const std::string &d) {
    std::error_code ec;
    fs::create_directories(m_folder, ec);
    m_day = d;
    const fs::path p = m_folder / (d + ".txt");
    m_file.openEnd(p);
    const auto n = fs::file_size(p, ec);
    m_bytes = ec ? 0 : std::int64_t(n);
}

void Log::prune(std::int64_t now) {
    // Сегодня и ещё days−1 дней до него. Полдень — чтобы перевод часов не сдвинул день
    std::vector<std::string> keep;
    for (int i = 0; i < m_o.days; ++i) keep.push_back(day(now - std::int64_t(i) * 86400000));
    for (const fs::path &p : files(m_folder)) {
        const std::string name = toUtf8(p.filename()).substr(0, 10);
        if (name < *std::min_element(keep.begin(), keep.end())) { std::error_code ec; fs::remove(p, ec); }
    }
}

std::string Log::day(std::int64_t ms) {
    const std::tm t = local(ms);
    char b[48];
    std::snprintf(b, sizeof b, "%04d-%02d-%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
    return b;
}

std::vector<fs::path> Log::files(const fs::path &folder) {
    std::vector<fs::path> r;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string n = toUtf8(it->path().filename());
        const bool date = n.size() >= 14 && n[4] == '-' && n[7] == '-' && std::all_of(n.begin(), n.begin() + 10, [](char c) { return c == '-' || (c >= '0' && c <= '9'); });
        if (date && (n.substr(10) == ".txt" || n.substr(10) == ".old.txt")) r.push_back(it->path());
    }
    // «….old.txt» раньше «….txt» того же дня
    std::sort(r.begin(), r.end());
    return r;
}

void Log::hide(std::string s) {
    std::lock_guard l(g_secretsMutex);
    if (std::find(g_secrets.begin(), g_secrets.end(), s) == g_secrets.end()) g_secrets.push_back(std::move(s));
}

std::string Log::clean(std::string_view in) {
    std::string out;
    const auto skipPath = [&](std::size_t i) {    // путь может быть с пробелами: режем до конца строки, кавычки или знака, которого в пути нет
        while (i < in.size() && !std::strchr("\n\r\"'<>|*?;", in[i])) ++i;
        return i;
    };
    for (std::size_t i = 0; i < in.size();) {
        const char c = in[i];
        const bool start = i == 0 || !letter(static_cast<unsigned char>(in[i - 1]));
        // C:\… , C:/… , \\сервер\… , /home/… , file:… , https://…
        if ((start && i + 2 < in.size() && latin(c) && in[i + 1] == ':' && (in[i + 2] == '\\' || in[i + 2] == '/')) ||
            (c == '\\' && i + 1 < in.size() && in[i + 1] == '\\') || (c == '/' && start && i + 1 < in.size() && letter(static_cast<unsigned char>(in[i + 1])))) {
            out += "<path>";
            i = skipPath(i + 3);
            continue;
        }
        if (start && latin(c)) {
            std::size_t e = i;
            while (e < in.size() && latin(in[e])) ++e;
            if (in.substr(e, 3) == "://" || in.substr(i, e - i) == "file") {
                out += "<url>";
                while (i < in.size() && !std::strchr(" \n\r\"'<>", in[i])) ++i;
                continue;
            }
        }
        if (c == '"' || c == '\'' || in.substr(i, 2) == "\xC2\xAB") {  // «
            const std::string_view close = c == '"' ? "\"" : c == '\'' ? "'" : "\xC2\xBB";
            // Апостроф внутри слова — не кавычка: can't
            if (c != '\'' || start) {
                const std::size_t from = i + (static_cast<unsigned char>(c) == 0xC2 ? 2 : 1), e = in.find(close, from);
                out += "<text>";
                i = e == std::string_view::npos ? in.size() : e + close.size();
                continue;
            }
        }
        if (static_cast<unsigned char>(c) >= 0x80) {  // не латиница: в сообщениях Qt это может быть только имя или текст человека
            while (i < in.size() && static_cast<unsigned char>(in[i]) >= 0x80) ++i;
            out += "<text>";
            continue;
        }
        if (start && letter(static_cast<unsigned char>(c))) {
            // Длинная смесь букв и цифр — похоже на ключ
            std::size_t e = i;
            bool digit = false;
            while (e < in.size() && (letter(static_cast<unsigned char>(in[e])) || in[e] == '_' || in[e] == '-') && static_cast<unsigned char>(in[e]) < 0x80) { digit |= in[e] >= '0' && in[e] <= '9'; ++e; }
            if (digit && e - i >= 20) { out += "<key>"; i = e; continue; }
            out += in.substr(i, e - i);
            i = std::max(e, i + 1);
            continue;
        }
        out += c;
        ++i;
    }
    std::lock_guard l(g_secretsMutex);
    for (const std::string &s : g_secrets) replaceAll(out, s, "<name>");
    return out;
}

}  // namespace core
