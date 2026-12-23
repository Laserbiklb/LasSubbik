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
int Feed::at(std::int64_t time) const { std::lock_guard g(m_lock); return m_index ? m_index->at(time) : -1; }

std::vector<int> Feed::wanted() const {
    std::vector<int> r{m_want};
    const int last = m_index ? m_index->size() - 1 : 0;
    const auto add = [&](int i) { if (i >= 0 && i <= last) r.push_back(i); };
    if (m_info.interlaced) {                   // чересстрочному нужны соседи
        add(m_want - 1);
        add(m_want + 1);
        if (m_ahead) add(m_want + 2);
    } else {
        add(m_want + 1);                       // на паузе — чтобы шаг вперёд был мгновенным
        if (m_ahead) add(m_want + 2);
    }
    return r;
}

void Feed::wantTime(std::int64_t time, bool ahead) {
    {
        std::lock_guard g(m_lock);
        if (!m_index) { m_time = time; m_ahead = ahead; return; }   // указатель ещё строится: кадр найдётся потом
    }
    want(at(time), ahead);
}

void Feed::want(int i, bool ahead) {
    if (i < 0) return;
    {
        std::lock_guard g(m_lock);
        if (i == m_want && ahead == m_ahead) return;
        m_want = i;
        m_ahead = ahead;
        // Читается далёкое ненужное — бросаем. Близкое дочитать быстрее, и при быстром проходе его видно
        if (m_reading >= 0 && std::abs(m_reading - i) > 30) m_cancel.request_stop();
    }
    m_wake.notify_all();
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
        for (const auto &f : m_have) if (f.index < i && (!s.frame || f.index > s.frame.index)) s.frame = f;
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
        m_want = index ? std::max(0, index->at(m_time)) : 0;
    }
    m_ready();
    if (f != media::Fail::None) return;
    for (;;) {
        int i = -1;
        std::stop_token cancel;
        std::vector<media::Frame> old;         // освобождаются без замка
        {
            std::unique_lock g(m_lock);
            const auto next = [&] {
                for (int k : wanted())
                    if (std::none_of(m_have.begin(), m_have.end(), [&](const auto &x) { return x.index == k; }) && std::find(m_failed.begin(), m_failed.end(), k) == m_failed.end()) return k;
                return -1;
            };
            m_reading = -1;
            if (!m_wake.wait(g, stop, [&] { return (i = next()) >= 0; })) return;
            // Лишнее отдаём: запас декодера мал. Самый свежий прошлый кадр остаётся на случай опоздания
            const auto keep = wanted();
            int recent = -1;
            for (const auto &x : m_have) if (x.index < m_want) recent = std::max(recent, x.index);
            if (!m_ahead && m_fresh >= 0) recent = m_fresh;
            const bool spare = std::none_of(m_have.begin(), m_have.end(), [&](const auto &x) { return x.index == m_want; });
            for (auto it = m_have.begin(); it != m_have.end();)
                if (std::find(keep.begin(), keep.end(), it->index) == keep.end() && !(spare && it->index == recent && int(m_have.size()) < media::Reader::kHold)) { old.push_back(std::move(*it)); it = m_have.erase(it); }
                else ++it;
            m_reading = i;
            m_cancel = std::stop_source();
            cancel = m_cancel.get_token();
        }
        old.clear();
        media::Frame r = reader.read(i, cancel);
        if (stop.stop_requested()) return;
        {
            std::lock_guard g(m_lock);
            if (r) { r.index = i; m_fresh = i; m_have.push_back(std::move(r)); }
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
