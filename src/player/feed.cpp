#include "feed.h"
#include "frames.h"
#include "lightcopy.h"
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
    const auto there = core::stampOf(file);
    if (!there) { if (why) *why = media::Fail::NotFound; return {}; }
    // Файл поменяли — указатель строится заново
    const std::string stamp = there->text();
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

Feed::Feed(fs::path file, Indexes &indexes, ID3D11Device *device, std::function<void()> ready, fs::path light)
    : m_file(std::move(file)), m_light(std::move(light)), m_indexes(indexes), m_device(device), m_ready(std::move(ready)), m_thread([this](std::stop_token s) { run(s); }) {}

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
    const std::size_t one = std::max<std::size_t>(1, std::size_t(m_info.width) * std::size_t(m_info.height) * 3 / 2 * (m_info.bits > 8 ? 2 : 1));
    // Назад — не больше 120: длинные куски занимают видеокарту надолго, и рисование опаздывает
    const std::size_t room = std::clamp<std::size_t>(m_view.room / one, 8, c.reversed ? std::min<std::size_t>(m_most, 120) : m_most);
    // На паузе вперёд — чтобы шаг был мгновенным; назад и на паузе весь запас: пуск не ждёт чтения с опорного кадра
    std::size_t count = !c.reversed ? m_view.running || !m_view.room ? kAhead : std::min(kStart, room / 2) : m_view.running ? room : room * 3 / 4;
    const auto mine = [&](int i) { return std::any_of(m_have.begin(), m_have.end(), [&](const auto &x) { return x.index == i && x.mine; }); };
    m_list.clear();
    m_more = false;
    for (int k = 0; k < 600; ++k) {                        // при 0,1× один кадр файла — десятки кадров проекта
        const std::int64_t t = m_view.grid.time(m_view.frame + k);
        if (k && t >= m_view.to) break;
        const int i = std::clamp(core::shownFrame(c, *m_index, std::max(t, m_view.from)), 0, last);
        if (!m_list.empty() && m_list.back() == i) continue;
        if (m_list.size() == count) { m_more = true; break; }
        m_list.push_back(i);
        // Пуск после паузы: запас доигрывается, пока чтение догоняет
        if (m_view.running && !c.reversed && m_list.size() == count - kAhead + 1 && mine(i)) ++count;
    }
    m_ahead = m_list.size();
    if (m_view.running || !m_view.room) return;
    for (int k = 1; k < 600 && m_view.frame - k >= 0; ++k) {   // то, что перед курсором, пока есть место
        const std::int64_t t = m_view.grid.time(m_view.frame - k);
        if (t < m_view.from) break;
        const int i = std::clamp(core::shownFrame(c, *m_index, t), 0, last);
        if (std::find(m_list.begin(), m_list.end(), i) != m_list.end()) continue;
        if (m_list.size() >= room) { m_more = true; break; }
        m_list.push_back(i);
    }
}

void Feed::idle() {
    std::vector<media::Frame> old;                         // освобождаются без замка
    std::lock_guard g(m_lock);
    if (!m_index || !m_view.clip || !m_view.room) return;
    m_view.room = 0;
    m_view.running = false;
    follow();
    trim(old);
}

void Feed::trim(std::vector<media::Frame> &old) {
    m_part.clear();
    const auto hold = wanted();
    for (auto it = m_have.begin(); it != m_have.end();)
        if (std::find(hold.begin(), hold.end(), it->index) == hold.end() && it->index != m_fresh) { old.push_back(std::move(*it)); it = m_have.erase(it); } else ++it;
    std::erase_if(old, [](const media::Frame &f) { return f.mine; });   // свои — сразу, пока запас их не подобрал
    m_spare->clear();
}

std::vector<int> Feed::wanted() const {
    const int last = m_index ? m_index->size() - 1 : 0;
    std::vector<int> r;
    const auto add = [&](int i) { if (i >= 0 && i <= last && std::find(r.begin(), r.end(), i) == r.end()) r.push_back(i); };
    const bool back = m_view.clip && m_view.clip->reversed;
    if (!m_info.interlaced) return m_list;
    add(m_list[0]);                            // чересстрочному нужны соседи
    for (const int i : m_list)
        for (const int k : {i - 1, i, i + 1}) if (back || !m_view.running || r.size() < 4u) add(k);
    return r;
}

bool Feed::have(int i) const {
    return std::any_of(m_have.begin(), m_have.end(), [&](const auto &x) { return x.index == i; }) || std::find(m_failed.begin(), m_failed.end(), i) != m_failed.end();
}

int Feed::next() {
    const std::vector<int> need = wanted();
    std::vector<int> miss;
    for (const int k : need) if (!have(k)) miss.push_back(k);
    if (miss.empty()) { m_part.clear(); return -1; }
    // Нужное сейчас — раньше запаса
    const bool soon = std::find(m_list.begin(), m_list.begin() + std::ptrdiff_t(m_ahead), miss[0]) != m_list.begin() + std::ptrdiff_t(m_ahead) || std::abs(miss[0] - m_list[0]) <= 1;
    if (!m_view.clip || (!m_view.clip->reversed && (m_view.running || soon))) {
        // Соседи чересстрочного кадра — по порядку файла, иначе лишний переход
        if (m_info.interlaced) for (std::size_t i = 1; i < 3 && i < need.size(); ++i) if (!have(need[i]) && need[i] < miss[0] && miss[0] == need[0]) return need[i];
        return miss[0];
    }
    // Назад и запас перед курсором: начатый кусок дочитывается, даже когда показ уже идёт по нему
    std::erase_if(m_part, [&](int k) { return std::find(miss.begin(), miss.end(), k) == miss.end(); });
    if (m_part.empty() && !miss.empty()) {
        const int key = m_read->keyOf(miss[0]);
        for (const int k : miss) if (m_read->keyOf(k) == key) m_part.push_back(k);
        std::sort(m_part.begin(), m_part.end());
        // Каждый кусок читается от опорного кадра: по одному кадру вышло бы в сотни раз дольше. Ждём, пока наберётся
        const auto at = std::find(need.begin(), need.end(), miss[0]) - need.begin();
        const bool whole = m_read->keyOf(need.back()) != key || !m_more;
        if (at > 3 && !whole && m_part.size() < need.size() / 2) m_part.clear();
    }
    return m_part.empty() ? -1 : m_part[0];
}

int Feed::show(const View &v) {
    int i;
    std::vector<media::Frame> old;             // освобождаются без замка
    {
        std::lock_guard g(m_lock);
        if (v.clip == m_view.clip && v.frame == m_view.frame && v.running == m_view.running && v.room == m_view.room && v.from == m_view.from && v.to == m_view.to) return m_index ? m_list[0] : -1;
        const bool turned = m_view.clip && m_view.clip->reversed != v.clip->reversed, less = v.room < m_view.room / 2;
        const bool other = m_view.clip && m_view.clip->id != v.clip->id;
        m_view = v;
        if (other) {                           // файл достался другому клипу: прежние кадры ему не показывать
            old.swap(m_have);
            m_part.clear();
            m_fresh = -1;
            ++m_owner;
            m_cancel.request_stop();
        }
        if (!m_index) return -1;               // указатель ещё строится: кадр найдётся потом
        if (turned) { m_have.clear(); m_part.clear(); }     // там кадры из запаса декодера, а он мал
        follow();
        i = m_list[0];
        if (less) trim(old);                   // места стало меньше: отдаём сразу, а не при следующем чтении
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
    ++s_opened;
    media::Reader reader;
    const auto index = m_indexes.get(m_file, stop);
    media::Fail f = media::Fail::Broken;
    auto read = index;
    // Лёгкая копия: кадры под теми же номерами. Не подошла — читаем сам файл
    std::unique_ptr<media::Reader> mask;
    media::LightTag tag;
    if (index && !m_light.empty()) {
        const auto open = [&](media::Reader &r, int video, std::shared_ptr<const core::FrameIndex> &out) {
            auto x = std::make_shared<core::FrameIndex>();
            if (media::indexFile(m_light, *x, stop, {}, true, video) != media::Fail::None || x->size() != index->size() || r.open(m_light, m_device.Get(), video, true) != media::Fail::None) return false;
            r.setIndex(x);
            out = x;
            return true;
        };
        bool good = open(reader, 0, read) && media::lightTag(reader.info(), tag);
        if (good && tag.alpha) { mask = std::make_unique<media::Reader>(); std::shared_ptr<const core::FrameIndex> other; good = open(*mask, 1, other); }
        if (good) { m_isLight = true; f = media::Fail::None; } else { mask.reset(); read = index; }
    }
    if (index && !m_isLight) { f = reader.open(m_file, m_device.Get()); if (f == media::Fail::None) reader.setIndex(index); }
    if (stop.stop_requested()) return;
    // Размер — как у оригинала: на кадре проекта копия встаёт на то же место
    const auto about = [&] {
        media::Info i = reader.info();
        if (m_isLight) { i.showWidth = tag.showWidth; i.showHeight = tag.showHeight; i.alpha = tag.alpha; }
        return i;
    };
    {
        std::lock_guard g(m_lock);
        m_state = f == media::Fail::None ? State::Works : State::Bad;
        m_index = index;
        m_read = read;
        m_info = about();
        m_heavy = index && f == media::Fail::None && !m_isLight && media::lightHelps(m_info, *index, reader.onGpu());
        m_detail = reader.detail();
        if (index && m_view.clip) follow();
    }
    m_ready();
    if (f != media::Fail::None) return;
    for (;;) {
        int i = -1;
        bool back = false, keep = false, calm = false;
        std::vector<media::Frame> copy;
        std::stop_token cancel;
        int owner = 0;
        std::vector<media::Frame> old;         // освобождаются без замка
        {
            std::unique_lock g(m_lock);
            m_reading = -1;
            if (!m_wake.wait(g, stop, [&] { return (i = next()) >= 0; })) return;
            // Лишнее отдаём: запас декодера мал. Последний показанный кадр остаётся на случай опоздания
            const auto hold = wanted();
            const int now = m_list[0];
            back = m_view.clip && m_view.clip->reversed;
            int recent = -1;
            for (const auto &x : m_have) if (back ? x.index > now && (recent < 0 || x.index < recent) : x.index < now && x.index > recent) recent = x.index;
            if (!m_view.running && m_fresh >= 0) recent = m_fresh;
            const bool spare = std::none_of(m_have.begin(), m_have.end(), [&](const auto &x) { return x.index == now; });
            for (auto it = m_have.begin(); it != m_have.end();)
                if (std::find(hold.begin(), hold.end(), it->index) == hold.end() && !(spare && it->index == recent && (back || int(m_have.size()) < media::Reader::kHold))) { old.push_back(std::move(*it)); it = m_have.erase(it); }
                else ++it;
            // Назад на ходу, а показывать ещё есть что: читаем не во всю силу, чтобы видеокарта успевала рисовать
            int stock = 0;
            for (const int k : m_list) { if (!have(k)) break; ++stock; }
            calm = back && m_view.running && stock > 20;
            keep = back || (!m_view.running && m_view.room);                // держать надо больше, чем запас декодера
            if (keep) for (const auto &x : m_have) if (!x.mine) copy.push_back(x);
            m_reading = i;
            owner = m_owner;
            m_cancel = std::stop_source();
            cancel = m_cancel.get_token();
        }
        old.clear();
        if (!copy.empty()) {                               // встали на паузу: кадры декодера переезжают в свою память
            for (auto &x : copy) x = x.own(m_spare);
            std::lock_guard g(m_lock);
            for (auto &x : copy) for (auto &h : m_have) if (x && h.index == x.index) std::swap(h, x);
        }
        copy.clear();
        media::Frame r = reader.read(i, cancel);
        if (r && mask) { const media::Frame a = mask->read(i, cancel); if (a) r.mask = std::make_shared<const media::Frame>(a); else r = {}; }
        if (stop.stop_requested()) return;
        m_decoded = reader.decoded();
        bool full = false;
        if (keep && r) { r = r.own(m_spare); full = !r; }         // запас декодера мал, а держать надо десятки кадров
        {
            std::lock_guard g(m_lock);
            if (owner != m_owner) {}                   // пока читали, файл перешёл к другому клипу
            else if (full && m_have.size() > 8) { m_most = std::max<std::size_t>(8, m_have.size() / 2); follow(); }   // память кончилась: держим меньше
            else if (r && back != (m_view.clip && m_view.clip->reversed)) {}   // пока читали, клип развернули
            else if (r) { r.index = i; m_fresh = i; m_have.push_back(std::move(r)); }
            else if (!cancel.stop_requested()) {
                m_detail = reader.detail();
                m_failed.push_back(i);         // испорчено: покажется соседний
                if (m_failed.size() > 64) m_failed.erase(m_failed.begin());
            }
            m_info = about();
        }
        m_ready();
        if (calm) Sleep(kRest);
    }
}

}  // namespace player
