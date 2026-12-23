#include "feed.h"
#include "files.h"
#include <algorithm>
#include <cstdlib>

namespace player {
namespace fs = std::filesystem;


std::shared_ptr<const core::FrameIndex> Indexes::get(const fs::path &file, std::stop_token stop, const std::function<void(double)> &progress, media::Fail *why) {
    std::shared_ptr<Slot> s;
    fs::path cache;
    std::function<void()> make;
    { std::lock_guard g(m_lock); cache = m_cache; make = m_make; auto &x = m_slots[file]; if (!x) x = std::make_shared<Slot>(); s = x; }
    std::lock_guard g(s->lock);
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    const auto time = ec ? fs::file_time_type{} : fs::last_write_time(file, ec);
    if (ec) { if (why) *why = media::Fail::NotFound; return {}; }
    // Файл поменяли — указатель строится заново
    const std::string stamp = std::to_string(size) + " " + std::to_string(time.time_since_epoch().count());
    if (s->index && s->stamp == stamp) return s->index;
    auto x = std::make_shared<core::FrameIndex>();
    const fs::path saved = cache.empty() ? fs::path() : cache / (core::quickHash(core::toUtf8(fs::absolute(file, ec)) + " " + stamp) + ".idx");
    std::string data;
    if (saved.empty() || core::readFile(saved, data) != core::Error::None || !core::FrameIndex::load(data, *x)) {
        const media::Fail f = media::indexFile(file, *x, stop, progress);
        if (f != media::Fail::None || x->empty()) { if (why) *why = f == media::Fail::None ? media::Fail::Broken : f; return {}; }
        if (!saved.empty()) { if (make) make(); else fs::create_directories(cache, ec); core::writeFile(saved, x->save()); }   // не записалось — построим в другой раз
    }
    s->index = x;
    s->stamp = stamp;
    return x;
}

Feed::Feed(fs::path file, Indexes &indexes, ID3D11Device *device, std::function<void()> ready)
    : m_file(std::move(file)), m_indexes(indexes), m_device(device), m_ready(std::move(ready)), m_thread([this](std::stop_token s) { run(s); }) {}

Feed::~Feed() {
    m_thread.request_stop();
    { std::lock_guard g(m_lock); m_cancel.request_stop(); }
    m_wake.notify_all();
}

Feed::State Feed::state() const { std::lock_guard g(m_lock); return m_state; }
media::Info Feed::info() const { std::lock_guard g(m_lock); return m_info; }
std::string Feed::detail() const { std::lock_guard g(m_lock); return m_detail; }

void Feed::follow() {
    const core::Clip &c = *m_view.clip;
    const int last = m_index->size() - 1;
    std::size_t count = m_view.running ? 3 : 2;            // на паузе — следующий, чтобы шаг вперёд был мгновенным
    if (c.reversed) {
        const std::size_t one = std::max<std::size_t>(1, std::size_t(m_info.width) * std::size_t(m_info.height) * 3 / 2 * (m_info.bits > 8 ? 2 : 1));
        count = std::clamp<std::size_t>(m_view.room / one, 8, m_most);   // и на паузе: пуск не ждёт чтения с опорного кадра
    }
    m_list.clear();
    m_more = false;
    for (int k = 0; k < 600; ++k) {                        // при 0,1× один кадр файла — десятки кадров проекта
        const std::int64_t t = m_view.grid.time(m_view.frame + k);
        if (k && t >= m_view.to) break;
        const int i = std::clamp(core::shownFrame(c, *m_index, std::max(t, m_view.from)), 0, last);
        if (!m_list.empty() && m_list.back() == i) continue;
        if (m_list.size() == count) { m_more = true; break; }
        m_list.push_back(i);
    }
}

std::vector<int> Feed::wanted() const {
    const int last = m_index ? m_index->size() - 1 : 0;
    std::vector<int> r;
    const auto add = [&](int i) { if (i >= 0 && i <= last && std::find(r.begin(), r.end(), i) == r.end()) r.push_back(i); };
    const bool back = m_view.clip && m_view.clip->reversed;
    if (!m_info.interlaced) return m_list;
    add(m_list[0]);                            // чересстрочному нужны соседи
    for (const int i : m_list)
        for (const int k : {i - 1, i, i + 1}) if (back || r.size() < (m_view.running ? 4u : 3u)) add(k);
    return r;
}

bool Feed::have(int i) const {
    return std::any_of(m_have.begin(), m_have.end(), [&](const auto &x) { return x.index == i; }) || std::find(m_failed.begin(), m_failed.end(), i) != m_failed.end();
}

int Feed::next() {
    const std::vector<int> need = wanted();
    std::vector<int> miss;
    for (const int k : need) if (!have(k)) miss.push_back(k);
    if (!m_view.clip || !m_view.clip->reversed) {
        if (miss.empty()) return -1;
        // Соседи чересстрочного кадра — по порядку файла, иначе лишний переход
        if (m_info.interlaced) for (std::size_t i = 1; i < 3 && i < need.size(); ++i) if (!have(need[i]) && need[i] < miss[0] && miss[0] == need[0]) return need[i];
        return miss[0];
    }
    // Назад: начатый кусок дочитывается, даже когда показ уже идёт по нему
    std::erase_if(m_part, [&](int k) { return std::find(miss.begin(), miss.end(), k) == miss.end(); });
    if (m_part.empty() && !miss.empty()) {
        const int key = m_index->keyOf(miss[0]);
        for (const int k : miss) if (m_index->keyOf(k) == key) m_part.push_back(k);
        std::sort(m_part.begin(), m_part.end());
        // Каждый кусок читается от опорного кадра: по одному кадру вышло бы в сотни раз дольше. Ждём, пока наберётся
        const auto at = std::find(need.begin(), need.end(), miss[0]) - need.begin();
        const bool whole = m_index->keyOf(need.back()) != key || !m_more;
        if (at > 3 && !whole && m_part.size() < need.size() / 2) m_part.clear();
    }
    return m_part.empty() ? -1 : m_part[0];
}

int Feed::show(const View &v) {
    int i;
    {
        std::lock_guard g(m_lock);
        if (v.clip == m_view.clip && v.frame == m_view.frame && v.running == m_view.running && v.room == m_view.room && v.from == m_view.from && v.to == m_view.to) return m_index ? m_list[0] : -1;
        const bool turned = m_view.clip && m_view.clip->reversed != v.clip->reversed;
        m_view = v;
        if (!m_index) return -1;               // указатель ещё строится: кадр найдётся потом
        if (turned) { m_have.clear(); m_part.clear(); }     // там кадры из запаса декодера, а он мал
        follow();
        i = m_list[0];
        // Читается далёкое ненужное — бросаем. Близкое дочитать быстрее, и при быстром проходе его видно
        if (m_reading >= 0 && std::abs(m_reading - i) > 30 && std::find(m_list.begin(), m_list.end(), m_reading) == m_list.end()) m_cancel.request_stop();
    }
    m_wake.notify_all();
    return i;
}

Feed::Set Feed::take(int i, Pick pick) const {
    bool late = pick != Exact;
    std::lock_guard g(m_lock);
    const auto find = [&](int k) { for (const auto &f : m_have) if (f.index == k) return f; return media::Frame(); };
    Set s;
    s.frame = find(i);
    if (!s.frame && std::find(m_failed.begin(), m_failed.end(), i) != m_failed.end()) late = true;
    if (!s.frame && pick == Near)
        for (const auto &f : m_have) if (!s.frame || std::abs(f.index - i) < std::abs(s.frame.index - i)) s.frame = f;
    if (!s.frame && late)
        for (const auto &f : m_have)
            if (const bool back = m_view.clip && m_view.clip->reversed; back ? f.index > i && (!s.frame || f.index < s.frame.index) : f.index < i && (!s.frame || f.index > s.frame.index)) s.frame = f;
    if (s.frame && m_info.interlaced) {
        s.before = find(s.frame.index - 1);
        s.after = find(s.frame.index + 1);
        if (!late && ((!s.before && s.frame.index > 0 && std::find(m_failed.begin(), m_failed.end(), s.frame.index - 1) == m_failed.end()) ||
                      (!s.after && m_index && s.frame.index + 1 < m_index->size() && std::find(m_failed.begin(), m_failed.end(), s.frame.index + 1) == m_failed.end()))) return {};
    }
    return s;
}

void Feed::run(std::stop_token stop) {
    media::Reader reader;
    const auto index = m_indexes.get(m_file, stop);
    media::Fail f = index ? reader.open(m_file, m_device.Get()) : media::Fail::Broken;
    if (stop.stop_requested()) return;
    if (f == media::Fail::None) reader.setIndex(index);
    {
        std::lock_guard g(m_lock);
        m_state = f == media::Fail::None ? State::Works : State::Bad;
        m_index = index;
        m_info = reader.info();
        m_detail = reader.detail();
        if (index && m_view.clip) follow();
    }
    m_ready();
    if (f != media::Fail::None) return;
    for (;;) {
        int i = -1;
        bool back = false;
        std::stop_token cancel;
        std::vector<media::Frame> old;         // освобождаются без замка
        {
            std::unique_lock g(m_lock);
            m_reading = -1;
            if (!m_wake.wait(g, stop, [&] { return (i = next()) >= 0; })) return;
            // Лишнее отдаём: запас декодера мал. Последний показанный кадр остаётся на случай опоздания
            const auto keep = wanted();
            const int now = m_list[0];
            back = m_view.clip && m_view.clip->reversed;
            int recent = -1;
            for (const auto &x : m_have) if (back ? x.index > now && (recent < 0 || x.index < recent) : x.index < now && x.index > recent) recent = x.index;
            if (!m_view.running && m_fresh >= 0) recent = m_fresh;
            const bool spare = std::none_of(m_have.begin(), m_have.end(), [&](const auto &x) { return x.index == now; });
            for (auto it = m_have.begin(); it != m_have.end();)
                if (std::find(keep.begin(), keep.end(), it->index) == keep.end() && !(spare && it->index == recent && (back || int(m_have.size()) < media::Reader::kHold))) { old.push_back(std::move(*it)); it = m_have.erase(it); }
                else ++it;
            m_reading = i;
            m_cancel = std::stop_source();
            cancel = m_cancel.get_token();
        }
        old.clear();
        media::Frame r = reader.read(i, cancel);
        if (stop.stop_requested()) return;
        m_decoded = reader.decoded();
        bool full = false;
        if (back && r) { r = r.own(); full = !r; }         // запас декодера мал, а держать надо десятки кадров
        {
            std::lock_guard g(m_lock);
            if (full && m_have.size() > 8) { m_most = std::max<std::size_t>(8, m_have.size() / 2); follow(); }   // память кончилась: держим меньше
            else if (r && back != (m_view.clip && m_view.clip->reversed)) {}   // пока читали, клип развернули
            else if (r) { r.index = i; m_fresh = i; m_have.push_back(std::move(r)); }
            else if (!cancel.stop_requested()) {
                m_detail = reader.detail();
                m_failed.push_back(i);         // испорчено: покажется соседний
                if (m_failed.size() > 64) m_failed.erase(m_failed.begin());
            }
            m_info = reader.info();
        }
        m_ready();
    }
}

}  // namespace player
