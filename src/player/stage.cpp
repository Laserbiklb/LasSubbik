#include "stage.h"
#include "files.h"
#include <algorithm>
#include <cmath>

namespace player {
using core::kFlicks;

namespace { constexpr std::size_t kOpen = 6; }             // открытых файлов, не больше

Stage::~Stage() {
    m_cleaner.request_stop();
    m_trashWake.notify_all();
    m_cleaner.join();
    m_open.clear();
}

void Stage::clean(std::stop_token stop) {
    for (;;) {
        std::vector<std::unique_ptr<Feed>> old;
        {
            std::unique_lock g(m_trashLock);
            if (!m_trashWake.wait(g, stop, [&] { return !m_trash.empty() || m_forget; })) return;
            old.swap(m_trash);
        }
        old.clear();
        if (m_forget) { std::lock_guard g(m_painting); drop(); }   // кто первый: рисование или мы
    }
}

void Stage::close(Open &o) {
    if (!o.feed) return;
    { std::lock_guard g(m_trashLock); m_trash.push_back(std::move(o.feed)); }
    m_trashWake.notify_all();
}

void Stage::closeAll() {
    for (auto &x : m_open) close(x.second);
    m_open.clear();
    m_layersAt = -1;
    m_drawn.clear();
    m_drawn.emplace_back();                                // холст устарел
}

void Stage::forget() {
    { std::lock_guard g(m_trashLock); m_forget = true; }
    m_trashWake.notify_all();
}

void Stage::setProject(core::Project p) { std::lock_guard g(m_lock); m_project = std::move(p); ++m_version; }
void Stage::show(std::int64_t t, bool moving) { std::lock_guard g(m_lock); m_time = t; m_moving = moving; m_now = {}; }
void Stage::again(ID3D11RenderTargetView *target, const D3D11_RECT &rect) { std::lock_guard g(m_painting); if (m_composer && m_canvas) m_composer->show(m_canvas, target, rect); }
void Stage::run(std::function<std::int64_t()> now, double rate) { std::lock_guard g(m_lock); m_now = std::move(now); m_rate = rate; }

void Stage::lost() { std::lock_guard g(m_painting); reset(); }

void Stage::reset() {
    closeAll();
    m_canvas = {};
    m_pictures.reset();
    m_composer.reset();
    m_device = nullptr;
    m_drawn.clear();
    m_frame = -1;
}

Stage::Open &Stage::open(const core::Layer &l) {
    Open &o = m_open[l.clip->id];
    if (!o.feed || o.path != l.media->path) {
        close(o);
        o = {};
        o.path = l.media->path;
        o.feed = std::make_unique<Feed>(core::fromUtf8(o.path), m_indexes, m_device, [this] { ready(); });
    }
    o.used = engine::nowMs();
    return o;
}

void Stage::compose(const core::Project &p, std::int64_t frame, const core::Grid &grid, bool running, bool moving) {
    if (m_layersAt != frame) {
        m_layers = core::layersAt(p, grid.time(frame));
        m_layersAt = frame;
        // Следующие клипы открываются заранее, первый кадр ждёт готовым
        if (running && frame % 8 == 0)
            for (const core::Layer &l : core::layersAt(p, grid.time(frame) + kFlicks * 2))
                // Клип мог быть открыт раньше и стоять на другом месте
                if (std::none_of(m_layers.begin(), m_layers.end(), [&](const core::Layer &x) { return x.clip->id == l.clip->id; }))
                    open(l).feed->wantTime(core::insideFile(*l.clip, l.clip->start), false);
    }
    std::vector<std::pair<core::Id, int>> now;
    bool all = true;
    struct Ready { const core::Layer *layer; Open *open; };
    std::vector<Ready> ready;
    for (const core::Layer &l : m_layers) {
        Open &o = open(l);
        const auto state = o.feed->state();
        if (state == Feed::State::Bad) {
            if (std::find(m_bad.begin(), m_bad.end(), l.media->id) == m_bad.end()) {
                m_bad.push_back(l.media->id);
                std::error_code ec;
                const bool missing = !std::filesystem::exists(core::fromUtf8(l.media->path), ec);
                std::lock_guard g(m_readyLock);
                if (m_onBad) m_onBad(l.media->id, missing);
            }
            continue;
        }
        const int i = state == Feed::State::Works ? o.feed->at(l.at) : -1;
        if (i < 0) { o.feed->wantTime(l.at, running); all = false; continue; }
        o.feed->want(i, running);
        if (o.index != i || !o.image) {
            const Feed::Set s = o.feed->take(i, running ? Feed::Late : moving ? Feed::Near : Feed::Exact);
            if (s && (s.frame.index != o.index || !o.image)) {
                if (auto image = m_composer->convert(m_pictures->make(s.frame, o.feed->info(), s.before, s.after))) {
                    o.image = std::move(image);
                    o.index = s.frame.index;
                }
            }
            if (o.index != i) all = false;
        }
        if (o.image) { now.emplace_back(l.clip->id, o.index); ready.push_back({&l, &o}); }
    }
    m_exact = all;
    // На паузе прежний кадр стоит, пока не готов новый: без чёрного и полусобранного
    if (!all && !running && m_canvas && !(moving && ready.size() == m_layers.size())) return;
    const auto s = p.settings();
    if (m_canvas && now == m_drawn && m_canvas.width == s->width && m_canvas.height == s->height) return;
    m_canvas = m_composer->canvas(s->width, s->height);
    for (const Ready &r : ready) m_composer->add(m_canvas, r.open->image, {.size = r.layer->clip->size});
    m_drawn = std::move(now);
}

void Stage::paint(ID3D11Device *device, ID3D11DeviceContext *context, ID3D11RenderTargetView *target, const D3D11_RECT &rect, double at) {
    std::lock_guard painting(m_painting);
    drop();
    if (m_device != device) {
        reset();
        m_device = device;
        m_composer.emplace(device, context);
        m_pictures.emplace(device, context);
    }
    core::Project p;
    std::function<std::int64_t()> now;
    std::int64_t time;
    std::uint64_t version;
    bool moving;
    double rate;
    { std::lock_guard g(m_lock); p = m_project; now = m_now; time = m_time; version = m_version; moving = m_moving; rate = m_rate; }
    const bool running = bool(now);
    if (running) time = now() + std::int64_t(std::clamp(at - engine::nowMs(), 0., 200.) / 1000 * rate * double(kFlicks));
    const bool edited = version != m_seen;
    if (edited) {
        m_layersAt = -1;
        m_end = core::projectEnd(p);
        std::erase_if(m_open, [&](auto &x) { if (p.get<core::Clip>(x.first)) return false; close(x.second); return true; });
        m_drawn.clear();
        if (m_seen) m_drawn.emplace_back();                // холст устарел
    }
    m_seen = version;
    const core::Grid grid(p);
    // В самом конце виден последний кадр, а не пустота
    std::int64_t frame = std::max<std::int64_t>(0, grid.frame(time));
    if (m_end > 0) frame = std::min(frame, std::max<std::int64_t>(0, grid.frame(m_end - 1)));
    compose(p, frame, grid, running, moving);
    m_composer->show(m_canvas, target, rect);
    {
        std::lock_guard g(m_lock);
        if (m_frame != frame || m_stats.frame < 0) ++m_stats.shown;
        if (running && m_frame >= 0 && frame > m_frame + 1) m_stats.late += int(frame - m_frame - 1);   // проскочили
        if (running && !m_exact && m_frame != frame) ++m_stats.late;
        m_stats.frame = frame;
        m_stats.exact = m_exact;
    }
    m_frame = frame;
    // Закрываем давно не нужное
    while (m_open.size() > kOpen) {
        auto old = m_open.end();
        for (auto i = m_open.begin(); i != m_open.end(); ++i) if (old == m_open.end() || i->second.used < old->second.used) old = i;
        if (engine::nowMs() - old->second.used < 500) break;
        close(old->second);
        m_open.erase(old);
    }
}

}  // namespace player
