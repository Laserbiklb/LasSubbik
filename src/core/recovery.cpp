#include "recovery.h"
#include <cstdlib>
#include <tuple>
#include <algorithm>
#include <climits>
#include <array>
#include <charconv>

namespace core {
namespace {
std::uint32_t crc(std::string_view s) {
    static const auto table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) { std::uint32_t c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; }
        return t;
    }();
    std::uint32_t c = ~0u;
    for (const char ch : s) c = table[(c ^ static_cast<unsigned char>(ch)) & 255] ^ (c >> 8);
    return ~c;
}

std::string seal(const std::string &json) {
    std::string s(9, '0');
    char b[8];
    const auto r = std::to_chars(b, b + 8, crc(json), 16);
    std::copy(b, r.ptr, s.begin() + (8 - (r.ptr - b)));
    s[8] = ' ';
    s.reserve(json.size() + 10);
    s += json;
    return s += '\n';
}

// Следующая целая строка; false — конец или обрыв
bool next(std::string_view &rest, std::string_view &json) {
    const auto n = rest.find('\n');
    if (n == rest.npos || n < 10) return false;
    std::uint32_t c = 0;
    if (std::from_chars(rest.data(), rest.data() + 8, c, 16).ptr != rest.data() + 8) return false;
    json = rest.substr(9, n - 9);
    if (crc(json) != c) return false;
    rest.remove_prefix(n + 1);
    return true;
}

// Шаг: правки уже лежат текстом, поэтому собираем строку без разбора
std::string stepJson(const Step &s) {
    return "{\"serial\":" + std::to_string(s.serial) + ",\"title\":" + Json(s.title).dump() + ",\"time\":" + std::to_string(s.time) + ",\"changes\":" + s.raw() + "}";
}
StepPtr stepFrom(const Json &j) {
    return std::make_shared<const Step>(j["serial"].toInt(), j["title"].toString(), j["time"].toInt(), j["changes"].dump());
}

std::string fullJson(const State &s) {
    std::string r = "{\"full\":{";
    for (int i = 0; i < kKinds; ++i) {
        r += std::string("\"") + kindName(Kind(i)) + "\":[";
        bool first = true;
        s.project.table(Kind(i)).each([&](const ObjectPtr &o) { if (!first) r += ','; first = false; o->json().dump(r); });
        r += "],";
    }
    r += "\"steps\":[";
    for (std::size_t i = 0; i < s.steps.size(); ++i) { if (i) r += ','; r += stepJson(*s.steps[i]); }
    return r + "],\"pos\":" + std::to_string(s.pos) + ",\"base\":" + std::to_string(s.base) + ",\"next\":" + std::to_string(s.next) + "}}";
}
bool fullFrom(const Json &f, State &s) {
    s = State();
    for (int i = 0; i < kKinds; ++i)
        for (const Json &j : f[kindName(Kind(i))].array()) {
            ObjectPtr o = readObject(Kind(i), j);
            if (!o) return false;
            s.project.putObject(std::move(o));
        }
    for (const Json &j : f["steps"].array()) s.steps.push_back(stepFrom(j));
    s.pos = std::size_t(std::max<std::int64_t>(0, f["pos"].toInt()));
    s.base = f["base"].toInt();
    s.next = f["next"].toInt(1);
    return s.pos <= s.steps.size();
}

fs::path stubFolder(const fs::path &data) { return data / "recovery"; }
fs::path stubPath(const fs::path &data, const fs::path &journal) {
    char b[17]{};
    // Имя — по месту журнала: у одного проекта их может быть два
    std::uint64_t h = 1469598103934665603ull;
    for (const char c : toUtf8(journal)) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    std::to_chars(b, b + 16, h, 16);
    return stubFolder(data) / (std::string(b) + ".json");
}
constexpr std::size_t kCompact = 32u << 20;
}  // namespace

fs::path Journal::nearPath(const fs::path &project) { fs::path p = project; p += "-recovery"; return p; }
fs::path Journal::dataPath(const fs::path &data, const Id &id) { return data / id.text() / "project.lsub-recovery"; }

Journal::Journal(fs::path data) : m_data(std::move(data)), m_thread([this] { run(); }) {}

Journal::~Journal() {
    { std::lock_guard l(m_mutex); m_stop = true; }
    m_wake.notify_all();
    m_thread.join();
}

std::uint64_t Journal::push(Op op) {
    std::uint64_t n;
    { std::lock_guard l(m_mutex); m_queue.push_back(std::move(op)); n = ++m_pushed; }
    m_wake.notify_one();
    return n;
}

void Journal::start(const fs::path &project, const Meta &m, const State &s, std::int64_t savedId, bool full, bool near_) { push({Op::Start, project, m, s, nullptr, savedId, full, near_}); }
void Journal::step(const State &a, StepPtr s, bool amended) { push({Op::Record, {}, {}, a, std::move(s), 0, amended}); }
void Journal::go(const State &a) { push({Op::Record, {}, {}, a, nullptr, 0, false}); }
std::uint64_t Journal::mark(const Id &mark) { Meta m; m.mark = mark; return push({Op::Mark, {}, m, {}, nullptr, 0, false}); }
void Journal::saved(const fs::path &p, const Meta &m, const State &s) { push({Op::Saved, p, m, {}, nullptr, s.id(), false}); }
void Journal::notSaved() { push({Op::NotSaved, {}, {}, {}, nullptr, 0, false}); }
void Journal::finish() { wait(push({Op::Finish, {}, {}, {}, nullptr, 0, false})); }
void Journal::wait(std::uint64_t t) { std::unique_lock l(m_mutex); m_done.wait(l, [&] { return m_handled >= t; }); }
bool Journal::drain(int ms) { std::unique_lock l(m_mutex); return m_done.wait_for(l, std::chrono::milliseconds(ms), [&] { return m_handled >= m_pushed; }); }

void Journal::run() {
    using clock = std::chrono::steady_clock;
    auto flushed = clock::now(), tried = clock::now();
    std::unique_lock l(m_mutex);
    for (;;) {
        m_wake.wait_for(l, std::chrono::milliseconds(m_unflushed ? 200 : 1000), [&] { return m_stop || !m_queue.empty(); });
        const bool idle = m_queue.empty();
        if (!idle) {
            Op op = std::move(m_queue.front());
            m_queue.pop_front();
            l.unlock();
            handle(op);
            l.lock();
            ++m_handled;
            m_done.notify_all();
        } else if (m_stop)
            break;
        l.unlock();
        const auto now = clock::now();
        // На диск — раз в секунду или в паузе
        if (m_unflushed && m_file.isOpen() && (idle || now - flushed > std::chrono::seconds(1))) { m_file.flush(); m_unflushed = false; flushed = now; }
        if (m_failed && now - tried > std::chrono::seconds(10)) { tried = now; open(true, {}); }
        l.lock();
    }
    l.unlock();
    if (m_file.isOpen()) m_file.flush();
}

void Journal::trouble(Error e) {
    const bool bad = e != Error::None;
    if (bad == m_failed) return;
    m_failed = bad;
    if (onTrouble) onTrouble(e);
}

Error Journal::openAt(const fs::path &target, bool full, const std::string &tail) {
    std::error_code ec;
    if (target != nearPath(m_project)) fs::create_directories(target.parent_path(), ec);
    Json h{Json::Object()};
    h.set("lassubbik", kJournalFormat);
    h.set("app", m_meta.app);
    h.set("id", m_meta.project.text());
    h.set("mark", m_meta.mark.text());
    h.set("project", toUtf8(m_project));
    h.set("saved", m_savedId);
    std::string text = seal(h.dump());
    // Метки раньше полной копии: с какой бы из них ни совпал .lsub, копия новее
    for (const Id &m : m_marks) text += seal("{\"mark\":\"" + m.text() + "\"}");
    if (full) text += seal(fullJson(m_state));
    text += tail;
    // Сначала запись в списке, потом сам журнал: иначе при сбое между ними работа не найдётся
    const fs::path stub = stubPath(m_data, target);
    const auto list = [&] {
        std::error_code no;
        if (fs::exists(stub, no)) { fs::last_write_time(stub, fs::file_time_type::clock::now(), no); if (!no) return Error::None; }     // свежую запись не уберут
        Json s{Json::Object()};
        s.set("journal", toUtf8(target));
        fs::create_directories(stubFolder(m_data), no);
        return writeFile(stub, s.dump());
    };
    if (const Error e = list(); e != Error::None) return e;     // без неё работу после сбоя не предложат
    fs::path tmp = target;
    tmp += ".tmp";
    m_file.close();
    Error e = m_file.create(tmp);
    if (e == Error::None) e = m_file.append(text);
    if (e == Error::None) e = m_file.flush();
    // Открытый файл Windows переименовать даёт: он открыт с правом удаления
    if (e == Error::None) e = replaceFile(tmp, target);
    // Список как раз читали и приняли запись за лишнюю — возвращаем
    if (e == Error::None && !fs::exists(stub, ec)) e = list();
    if (e != Error::None) { m_file.close(); fs::remove(tmp, ec); return e; }
    const fs::path old = m_path;
    m_path = target;
    m_bytes = m_fullBytes = text.size();
    if (!old.empty() && old != target) remove(old);
    return Error::None;
}

void Journal::open(bool full, const std::string &tail) {
    Error e = Error::NotFound;
    if (m_near && !m_project.empty()) e = openAt(nearPath(m_project), full, tail);
    // Рядом с проектом нельзя — полная копия в папке данных: диск с проектом может и не вернуться
    if (e != Error::None) {
        const bool all = full || !m_project.empty();
        e = openAt(dataPath(m_data, m_meta.project), all, all ? std::string() : tail);
    }
    trouble(e);
}

void Journal::remove(const fs::path &file) {
    std::error_code ec;
    fs::remove(file, ec);
    fs::remove(stubPath(m_data, file), ec);
}

void Journal::write(const std::string &line) {
    if (m_failed) return;  // при следующей попытке уйдёт полная копия
    if (!m_file.isOpen()) return open(false, line);
    if (m_file.append(line) != Error::None) {
        m_file.close();
        return open(true, {});
    }
    m_bytes += line.size();
    m_unflushed = true;
    // Очень длинная работа — вместо тысяч действий пишем полную копию
    if (!m_saving && m_bytes > kCompact && m_bytes > m_fullBytes * 4) open(true, {});
}

void Journal::handle(Op &op) {
    switch (op.type) {
    case Op::Start:
        m_file.close();
        m_path.clear();
        m_project = op.project;
        m_meta = op.meta;
        m_state = op.state;
        m_savedId = op.savedId;
        m_near = op.near_;
        m_marks.clear();
        m_tail.clear();
        m_saving = false;
        trouble(Error::None);
        if (op.flag) open(true, {});
        break;
    case Op::Record: {
        m_state = std::move(op.state);
        const std::string line = seal(op.step ? std::string(op.flag ? "{\"amend\":" : "{\"step\":") + stepJson(*op.step) + "}"
                                              : "{\"go\":" + std::to_string(m_state.id()) + ",\"time\":" + std::to_string(nowMs()) + "}");
        if (m_saving) m_tail += line;
        write(line);
        break;
    }
    case Op::Mark:
        m_saving = true;
        m_tail.clear();
        m_marks.push_back(op.meta.mark);
        if (m_file.isOpen()) { write(seal("{\"mark\":\"" + op.meta.mark.text() + "\"}")); if (m_file.isOpen()) m_file.flush(); }
        break;
    case Op::NotSaved:
        m_saving = false;
        m_tail.clear();
        break;
    case Op::Saved: {
        m_file.close();
        const fs::path old = m_path;
        m_path.clear();
        m_project = op.project;
        m_meta = op.meta;
        m_savedId = op.savedId;
        m_near = true;                             // сохранили — файл теперь наш
        m_marks.clear();
        m_saving = false;
        trouble(Error::None);
        const std::string tail = std::move(m_tail);
        m_tail.clear();
        if (!tail.empty()) open(false, tail);
        // Рядом с тем же проектом журнал скоро появится снова: запись в списке остаётся
        if (!old.empty() && old != m_path) { if (old == nearPath(m_project)) { std::error_code ec; fs::remove(old, ec); } else remove(old); }
        break;
    }
    case Op::Finish:
        m_file.close();
        if (!m_path.empty()) remove(m_path);
        if (m_near && !m_project.empty()) remove(nearPath(m_project));
        m_path.clear();
        m_saving = m_failed = m_unflushed = false;
        m_state = State();
        break;
    }
}

// ---------------------------------------------------------------- чтение

namespace {
struct Head {
    Json j;
    bool full = false;
    std::size_t work = 0;                                       // сколько действий
    std::vector<std::pair<std::string, std::size_t>> marks;     // метка и сколько действий было до неё
    // Есть ли действия после последней такой метки
    bool workAfter(const std::string &mark) const {
        for (auto it = marks.rbegin(); it != marks.rend(); ++it) if (it->first == mark) return it->second < work;
        return false;
    }
};

bool scan(const std::string &text, Head &h) {
    std::string_view rest = text, line;
    if (!next(rest, line) || !Json::parse(line, h.j) || !h.j["lassubbik"].toInt()) return false;
    h.marks.emplace_back(h.j["mark"].toString(), 0);
    while (next(rest, line)) {
        if (line.starts_with("{\"mark\"")) { Json m; Json::parse(line, m); h.marks.emplace_back(m["mark"].toString(), h.work); continue; }
        ++h.work;
        h.full |= line.starts_with("{\"full\"");
    }
    return true;
}

bool look(const fs::path &journal, Pending &p) {
    std::string text;
    Head h;
    if (readFile(journal, text) != Error::None || !scan(text, h) || !h.work) return false;
    p.journal = journal;
    p.project = fromUtf8(h.j["project"].toString());
    p.id = Id::parse(h.j["id"].toString());
    p.app = h.j["app"].toString();
    p.otherVersion = h.j["lassubbik"].toInt() != kJournalFormat;
    p.name = toUtf8(p.project.stem());
    std::error_code ec;
    const auto t = fs::last_write_time(journal, ec);
    p.time = ec ? 0 : nowMs() - std::chrono::duration_cast<std::chrono::milliseconds>(fs::file_time_type::clock::now() - t).count();
    if (p.project.empty()) return true;
    // Проект должен быть тем самым: номер и метка сходятся
    Meta m;
    if (readMeta(p.project, m) != Error::None) return h.full;
    return m.project == p.id && h.workAfter(m.mark.text());
}
}  // namespace

// Папку данных перенесли: журналы лежат в ней же, а записи о них помнят прежний путь
void healPending(const fs::path &data) {
    std::error_code ec;
    std::vector<fs::path> all;
    for (fs::directory_iterator it(stubFolder(data), ec), end; !ec && it != end; it.increment(ec)) if (it->path().extension() == ".json") all.push_back(it->path());
    for (const fs::path &stub : all) {
        std::string text;
        Json j;
        if (readFile(stub, text) != Error::None || !Json::parse(text, j)) continue;
        const fs::path journal = fromUtf8(j["journal"].toString()), now = data / journal.parent_path().filename() / journal.filename();
        if (journal.filename() != "project.lsub-recovery" || journal == now || !fs::exists(now, ec)) continue;
        Json s{Json::Object()};
        s.set("journal", toUtf8(now));
        const fs::path fresh = stubPath(data, now);
        if (writeFile(fresh, s.dump()) == Error::None && fresh != stub) fs::remove(stub, ec);
    }
}

std::vector<Pending> findPending(const fs::path &data) {
    std::vector<Pending> r;
    std::vector<fs::path> old;
    std::error_code ec;
    for (fs::directory_iterator it(stubFolder(data), ec), end; !ec && it != end; it.increment(ec)) {
        std::string text;
        Json j;
        if (it->path().extension() != ".json" || readFile(it->path(), text) != Error::None || !Json::parse(text, j)) continue;
        const fs::path journal = fromUtf8(j["journal"].toString());
        Pending p;
        if (!look(journal, p)) {
            // Журнала больше нет, а диск на месте — забываем о нём. Запись появляется раньше журнала, поэтому свежую не трогаем
            std::error_code gone;
            if (!fs::exists(journal, gone) && fs::exists(journal.root_path(), gone)) {
                const auto t = fs::last_write_time(it->path(), gone);
                if (!gone && fs::file_time_type::clock::now() - t > std::chrono::hours(1)) old.push_back(it->path());
            }
            continue;
        }
        // У одного проекта два журнала — берём тот, где правки позже
        const auto twin = std::find_if(r.begin(), r.end(), [&](const Pending &x) { return x.id == p.id; });
        if (twin == r.end()) r.push_back(std::move(p));
        else if (twin->time < p.time) *twin = std::move(p);
    }
    for (const fs::path &f : old) fs::remove(f, ec);
    std::sort(r.begin(), r.end(), [](const Pending &a, const Pending &b) { return a.time > b.time; });
    return r;
}

bool findPendingFor(const fs::path &data, const fs::path &project, Pending &out) {
    Meta m;
    if (readMeta(project, m) != Error::None) return false;
    Pending a, b;
    const bool near = look(Journal::nearPath(project), a) && a.id == m.project, far = look(Journal::dataPath(data, m.project), b);
    if (!near && !far) return false;
    out = !far || (near && a.time >= b.time) ? a : b;
    out.project = project;
    out.name = toUtf8(project.stem());
    return true;
}

// Журнал писала версия до 2.0.4: её действия — со старыми дорожками, поправить можно только всё сразу
static bool before204(const std::string &app) {
    long v[3]{};
    const char *at = app.c_str();
    for (long &x : v) { char *end = nullptr; x = std::strtol(at, &end, 10); if (end == at) return false; at = *end == '.' ? end + 1 : end; }
    return std::tuple(v[0], v[1], v[2]) < std::tuple(2L, 0L, 4L);
}

Recovered recover(const Pending &p, int limit) {
    Recovered r;
    std::string text;
    if ((r.error = readFile(p.journal, text)) != Error::None) return r;
    Head h;
    if (!scan(text, h)) { r.error = Error::Broken; return r; }
    std::string mark = h.marks.front().first;
    std::error_code ec;
    if (!p.project.empty() && fs::exists(p.project, ec)) {
        static_cast<Loaded &>(r) = loadProject(p.project, !before204(p.app));
        if (r.error != Error::None && !h.full) return r;
        if (r.error == Error::None) mark = r.meta.mark.text();
        r.error = Error::None;
    }
    if (!r.meta.project) { r.meta.project = p.id; r.meta.mark = Id::parse(h.marks.front().first); r.meta.app = p.app; }
    r.savedId = p.project.empty() ? 0 : r.state.id();

    std::string_view rest = text, line;
    next(rest, line);
    // Сохранили уже после начала журнала — нужны только действия после метки
    const bool later = mark != h.marks.front().first;
    bool active = !later;
    while (next(rest, line)) {
        Json j;
        if (!Json::parse(line, j)) break;
        if (!j["mark"].isNull()) { if (later && j["mark"].toString() == mark) active = true; continue; }
        if (!active) continue;
        if (!j["full"].isNull()) { if (!fullFrom(j["full"], r.state)) { r.error = Error::Broken; return r; } }
        else if (const bool amend = !j["amend"].isNull(); amend || !j["step"].isNull()) {
            StepPtr s = stepFrom(j[amend ? "amend" : "step"]);
            if (s->broken()) break;
            addStep(r.state, std::move(s), amend, INT_MAX);        // обрезать — в конце: дальше могут вернуться к раннему шагу
        } else if (!goToId(r.state, j["go"].toInt()))
            break;  // дальше действия опираются на то, чего нет: берём, что успели
    }
    if (before204(p.app)) mendOld(r.state);
    Document whole(limit);
    whole.reset(std::move(r.state));
    r.state = whole.state();
    return r;
}

void discard(const fs::path &data, const Pending &p) {
    std::error_code ec;
    const fs::path all[] = {p.journal, Journal::dataPath(data, p.id), p.project.empty() ? fs::path() : Journal::nearPath(p.project)};
    for (const fs::path &f : all) if (!f.empty()) { fs::remove(f, ec); fs::remove(stubPath(data, f), ec); }
    // Проект так и не сохраняли — его папка данных тоже не нужна
    if (p.id) { if (p.project.empty()) fs::remove_all(data / p.id.text(), ec); else fs::remove(data / p.id.text(), ec); }
}

}  // namespace core
