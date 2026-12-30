#include "stage.h"
#include "join.h"
#include "drawing.h"
#include "files.h"
#include "picturelook.h"
#include "trace.h"
#include <algorithm>
#include <cmath>

namespace player {
using core::kFlicks;

namespace { constexpr std::size_t kOpen = 6; }             // открытых файлов, не больше

Stage::~Stage() {
    m_baker.reset();
    m_seat.reset();
    m_cleaner.request_stop();
    m_trashWake.notify_all();
    m_cleaner.join();
    m_open.clear();
}

void Stage::clean(std::stop_token stop) {
    for (;;) {
        std::vector<std::unique_ptr<Feed>> old;
        std::vector<std::unique_ptr<Stage>> nests;
        {
            std::unique_lock g(m_trashLock);
            if (!m_trashWake.wait(g, stop, [&] { return !m_trash.empty() || !m_oldNests.empty() || m_forget; })) return;
            old.swap(m_trash);
            nests.swap(m_oldNests);
        }
        old.clear();
        nests.clear();
        if (m_forget) { std::lock_guard g(m_painting); drop(); }   // кто первый: рисование или мы
    }
}

void Stage::close(Open &o) {
    if (!o.feed && !o.full && !o.nest) return;
    { std::lock_guard g(m_trashLock); if (o.nest) m_oldNests.push_back(std::move(o.nest)); for (auto *f : {&o.feed, &o.full}) if (*f) m_trash.push_back(std::move(*f)); }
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

void Stage::setProject(core::Project p) {
    if (m_baker) m_baker->setProject(p);
    std::lock_guard g(m_lock); m_project = std::move(p);
    ++m_version;
}
void Stage::show(std::int64_t t, bool moving) {
    if (m_baker) m_baker->touch(t, false);
    std::lock_guard g(m_lock); m_time = t; m_moving = moving;
    m_now = {};
}
void Stage::again(ID3D11RenderTargetView *target, const D3D11_RECT &rect) { std::lock_guard g(m_painting); if (m_composer && m_canvas) {
    m_composer->show(m_canvas, target, rect);
    core::Project p;
    Over over;
    { std::lock_guard k(m_lock); p = m_project; over = m_over; }
    overlay(p, m_frame >= 0 ? core::Grid(p).time(m_frame) : -1, over, target, rect);
} }
void Stage::setPainted(std::function<void()> f) { std::lock_guard g(m_lock); m_painted = std::move(f); }
void Stage::run(std::function<std::int64_t()> now, double rate) { std::lock_guard g(m_lock); m_now = std::move(now); m_rate = rate; }

void Stage::lost() { std::lock_guard g(m_painting); reset(); }

void Stage::reset() {
    closeAll();
    m_outs.clear();
    m_canvas = {};
    m_pictures.reset();
    m_luts.reset();
    m_composer.reset();
    m_captions.reset();
    m_inks.reset();
    m_veils.reset();
    m_cues.clear();
    m_shown.clear();
    m_cuesOf = 0;
    m_device = nullptr;
    m_drawn.clear();
    m_frame = -1;
    m_auto = 1;
    m_since = 0;
}

Stage::Open &Stage::open(const core::Layer &l) {
    Open &o = m_open[l.clip->id];
    o.used = clock();
    if (core::isCompound(*l.media)) {
        if (!o.nest || o.path != l.media->id.text()) {
            close(o);
            o = {};
            o.path = l.media->id.text();
            o.used = clock();
            o.nest = std::make_unique<Stage>(m_indexes);
            // Внутренняя сцена говорит через нас
            o.nest->setHooks([this] { ready(); }, [this](const core::Id &media, bool missing) { std::lock_guard g(m_readyLock); if (m_onBad) m_onBad(media, missing); });
            o.nest->setHeavy([this](const core::Id &media) { std::lock_guard g(m_readyLock); if (m_onHeavy) m_onHeavy(media); });
        }
        return o;
    }
    std::filesystem::path light;
    if (m_use) if (const auto i = m_use->find(l.media->path); i != m_use->end()) light = i->second;
    const std::filesystem::path file = core::realPath(l.media->path);      // папка данных переезжает вместе с проектом
    const std::string path = core::toUtf8(file);
    if (!o.feed || o.path != path || (!m_running && o.light != light)) {
        close(o);
        o = {};
        o.path = path;
        o.light = light;
        o.used = clock();
        // Ролик, разрезанный на куски, — один файл: берётся уже открытый у куска, который давно не на экране.
        // Открыть заново — это новый декодер, и видеодрайвер на это время держит всё окно
        auto spare = m_open.end();
        for (auto i = m_open.begin(); i != m_open.end(); ++i) {
            const Open &x = i->second;
            if (&x == &o || !x.feed || x.path != path || x.light != light || o.used - x.used < 500 || x.feed->state() != Feed::State::Works) continue;
            if (std::any_of(m_layers.begin(), m_layers.end(), [&](const core::Layer &y) { return y.clip->id == i->first; })) continue;
            if (spare == m_open.end() || x.used < spare->second.used) spare = i;
        }
        if (spare != m_open.end()) {
            o.feed = std::move(spare->second.feed);
            close(spare->second);
            m_open.erase(spare);
            return o;
        }
        o.feed = std::make_unique<Feed>(core::fromUtf8(o.path), m_indexes, m_device, [this] { ready(); }, light);
    }
    return o;
}

// ---------------------------------------------------------------- составной клип

Stage &Stage::nest(Open &o, const core::Layer &l, const core::Project &p) {
    Stage &n = *o.nest;
    if (n.m_composer != m_composer) {
        n.reset();
        n.m_device = m_device;
        n.m_composer = m_composer;
        n.m_captions = m_captions;
        n.m_inks = m_inks;
        n.m_veils = m_veils;
        n.m_pictures = m_pictures;
    }
    n.m_luts = m_luts;
    if (!o.content || o.version != m_seen) {
        o.content = core::contentOf(p, l.media->id);
        o.version = m_seen;
        if (!o.content) o.content = std::make_shared<const core::Project>();
        n.m_layersAt = -1;
        n.m_seen = m_seen;
        std::erase_if(n.m_open, [&](auto &x) { if (o.content->get<core::Clip>(x.first)) return false; n.close(x.second); return true; });
        n.m_drawn.assign(1, {});                           // холст устарел
        n.m_outer.chain = m_outer.chain;
        n.m_outer.chain.push_back(l.clip);
    }
    n.m_plans = m_plans;
    n.m_use = m_use;
    n.m_running = m_running;
    n.m_film = m_film;
    n.m_strict = m_strict;
    n.m_inside = m_inside;
    n.m_counts = m_counts;
    n.m_hurt = m_hurt;
    n.m_filmMs = m_filmMs;
    n.m_ran = m_ran;
    return n;
}

// Кадр ролика, на котором виден этот кадр внутри
std::int64_t Stage::rootFrame(std::int64_t frame, const core::Grid &grid) const {
    if (m_outer.chain.empty()) return frame;
    std::int64_t t = grid.time(frame) + (grid.time(frame + 1) - grid.time(frame)) / 2;
    for (auto i = m_outer.chain.rbegin(); i != m_outer.chain.rend(); ++i) t = core::outside(**i, t);
    return std::max<std::int64_t>(0, grid.frame(std::max<std::int64_t>(0, t)));
}

Feed::View Stage::view(Open &o, const core::Layer &l, const core::Grid &grid, std::int64_t frame, bool running, std::size_t room) {
    if (m_outer.chain.empty()) return {l.clip, grid, frame, running, room, l.from, l.to};
    if (o.from != l.clip || o.version != m_seen || !o.clip) {
        core::Clip c = *l.clip;
        for (auto i = m_outer.chain.rbegin(); i != m_outer.chain.rend(); ++i) c = core::carried(c, **i);
        o.clip = std::make_shared<const core::Clip>(std::move(c));
        o.from = l.clip;
        o.version = m_seen;
    }
    std::int64_t a = l.from, b = l.to;
    for (auto i = m_outer.chain.rbegin(); i != m_outer.chain.rend(); ++i) { a = core::outside(**i, a); b = core::outside(**i, b); }
    return {o.clip, grid, m_outer.frame, running, room, std::min(a, b), std::max(a, b)};
}

std::int64_t Stage::gather(Open &o, const core::Layer &l, const core::Project &p, std::int64_t frame, const core::Grid &grid, bool running, bool moving, int less, std::size_t room) {
    Stage &n = nest(o, l, p);
    const std::int64_t inner = core::innerFrame(*l.clip, *o.content, grid, grid.time(frame));
    n.m_room = room;
    n.m_outer.frame = m_outer.chain.empty() ? frame : m_outer.frame;
    // Содержимое кончилось раньше клипа: стоит крайний кадр, и файл читается на нём же
    if (const std::int64_t shown = n.rootFrame(inner, grid); std::abs(shown - n.m_outer.frame) > std::max<std::int64_t>(1, 2 * l.clip->speedDen / std::max<std::int64_t>(1, l.clip->speedNum) + 1)) n.m_outer.frame = shown;
    n.compose(*o.content, inner, grid, running, moving, less);
    n.m_frame = inner;
    n.evict();
    return n.m_canvas ? n.m_made : -1;
}

void Stage::warm(const core::Layer &l, const core::Project &p, std::int64_t frame, const core::Grid &grid) {
    Open &o = open(l);
    if (o.nest) {
        Stage &n = nest(o, l, p);
        const std::int64_t inner = core::innerFrame(*l.clip, *o.content, grid, grid.time(frame)), was = n.m_outer.frame;
        n.m_outer.frame = m_outer.chain.empty() ? frame : m_outer.frame;
        for (const core::Layer &x : core::layersAt(*o.content, grid.time(inner))) n.warm(x, *o.content, inner, grid);
        n.m_outer.frame = was;
        return;
    }
    o.feed->show(view(o, l, grid, frame, false, 0));
    std::shared_ptr<const engine::Lut> early;
    for (const core::Effect &e : l.clip->effects) if (e.on && e.type == core::EffectType::Cube) lut(p, e, early);
}

int Stage::nested() const { int n = 0; for (const auto &x : m_open) if (x.second.nest) n += 1 + x.second.nest->nested(); return n; }

// Давно не нужное закрывается
void Stage::evict() {
    while (m_open.size() > kOpen) {
        auto old = m_open.end();
        for (auto i = m_open.begin(); i != m_open.end(); ++i) if (old == m_open.end() || i->second.used < old->second.used) old = i;
        if (clock() - old->second.used < 500) break;
        close(old->second);
        m_open.erase(old);
    }
}

Luts::State Stage::lut(const core::Project &p, const core::Effect &e, std::shared_ptr<const engine::Lut> &out) {
    const auto m = p.get<core::Media>(core::Id::parse(e.file));
    if (!m) return Luts::State::Missing;
    if (!m_luts) m_luts = std::make_shared<Luts>(m_device, [this] { ready(); });
    return m_luts->get(m->path, out);
}

bool Stage::effects(Open &o, const core::Project &p, std::vector<core::EffectNow> list) {
    if (o.ready && o.whole && o.effects == list) return true;
    std::vector<engine::Effect> now;
    bool whole = true;
    for (const core::EffectNow &x : list) {
        const core::Effect &e = x.effect;
        engine::Effect r{engine::Effect::Kind(e.type), e.v, e.color, e.seed, x.frame, {}};
        // Файл пропал или испорчен — эффект ничего не меняет
        if (e.type == core::EffectType::Cube && lut(p, e, r.lut) == Luts::State::Reading) whole = false;
        now.push_back(std::move(r));
    }
    o.ready = m_composer->effects(o.image, now);
    if (!o.ready) o.ready = o.image;
    o.effects = std::move(list);
    o.whole = whole;
    return whole;
}

Stage::Memory Stage::ask() {
    if (memory) return memory();
    DXGI_QUERY_VIDEO_MEMORY_INFO i{};
    if (!m_adapter || FAILED(m_adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &i))) return {};
    return {i.Budget, i.CurrentUsage};
}

void Stage::squeeze() {
    const double now = engine::nowMs();
    m_short = m_composer->shortage() || m_short;
    if (m_plain || (now - m_asked < 500 && !m_short)) return;
    m_asked = now;
    const Memory m = ask();
    const bool tight = m_short || (m.budget && m.used + std::min<std::uint64_t>(m.budget / 10, std::uint64_t(256) << 20) > m.budget);
    if (m_baker) m_baker->setTight(tight);
    if (!tight) {
        // Освободилось надолго — запас возвращается
        if (!m.budget || m.used > m.budget / 10 * 7) m_easy = 0;
        else if (!m_easy) m_easy = now;
        else if (m_room < m_most && now - m_easy > 20000) { m_room = std::min(m_most, m_room * 2); m_easy = now; }
        return;
    }
    m_easy = 0;
    if (m_squeezed && now - m_squeezed < 1500) return;     // отданное возвращается не сразу
    m_squeezed = now;
    m_short = false;
    const auto say = [&](Tight what, const core::Id &media) { std::lock_guard g(m_readyLock); if (m_onTight) m_onTight(what, media); };
    m_composer->trim();
    // Файлы, которых сейчас нет на экране, закрываются
    const std::function<void(Stage &)> slim = [&](Stage &z) {
        std::erase_if(z.m_open, [&](auto &x) {
            if (now - x.second.used < 500) { if (x.second.nest) slim(*x.second.nest); return false; }
            z.close(x.second);
            return true;
        });
    };
    slim(*this);
    if (m_running) for (auto &x : m_open) if (x.second.full) { { std::lock_guard g(m_trashLock); m_trash.push_back(std::move(x.second.full)); } m_trashWake.notify_all(); }
    if (m_room > kLeast) {
        m_room = std::max(kLeast, m_room / 4);
        if (!std::exchange(m_saidLess, true)) say(Tight::Less, {});
        return;
    }
    // Нейросеть, которая не считает, выгружается здесь, когда они появятся. Дальше — копия для самого тяжёлого
    const Open *big = nullptr;
    core::Id media;
    const auto points = [](const Open &o) { const media::Info i = o.feed->info(); return std::int64_t(i.width) * i.height * (i.bits > 8 ? 2 : 1); };
    for (const core::Layer &l : m_layers)
        if (const auto i = m_open.find(l.clip->id); i != m_open.end() && i->second.feed && i->second.feed->heavy() && std::find(m_told.begin(), m_told.end(), l.media->id) == m_told.end())
            if (!big || points(i->second) > points(*big)) { big = &i->second; media = l.media->id; }
    if (!big) return;
    m_told.push_back(media);
    say(Tight::Copy, media);
}

// Две порции по две секунды подряд, где не успел каждый четвёртый кадр, — файл тяжёлый
void Stage::judge(Open &o, const core::Id &media, bool late, int less) {
    const double now = engine::nowMs();
    if (o.ran != m_ran || o.at != less) { o.ran = m_ran; o.at = less; o.since = 0; o.bad = 0; }
    if (now - m_ran < 500) return;
    if (!o.since) { o.since = now; o.seen = o.missed = 0; }
    ++o.seen;
    o.missed += late;
    if (now - o.since < 2000) return;
    o.bad = o.seen >= 10 && o.missed * 4 >= o.seen ? o.bad + 1 : 0;
    o.since = 0;
    if (o.bad < 2 || !o.feed->heavy() || std::find(m_told.begin(), m_told.end(), media) != m_told.end()) return;
    m_told.push_back(media);
    std::lock_guard g(m_readyLock);
    if (m_onHeavy) m_onHeavy(media);
}

int Stage::level(Quality q, bool running, double budget) {
    if (q != Quality::Auto) { m_auto = 1; m_lates.clear(); m_since = 0; return q == Quality::Half ? 2 : q == Quality::Quarter ? 4 : 1; }
    const double now = engine::nowMs(), spent = m_composer->spent();
    if (!running) { m_lates.clear(); m_since = 0; return m_auto; }
    if (!m_since) { m_since = m_calm = now; m_lates.clear(); }
    std::erase_if(m_lates, [&](double t) { return now - t > 1000 || t < m_since + 300; });   // пуск и смена качества — не в счёт
    if (!m_lates.empty()) m_calm = m_lates.back();
    // Опаздывает, а сборка кадра почти ничего не стоит, — дело в чтении файла, черновое качество не поможет
    if (m_auto < 4 && m_lates.size() >= 3 && spent > budget * .12) {
        if (m_raised && now - m_since < 10000) m_wait *= 2;   // подняли зря: в другой раз ждём дольше
        // Сразу на ту ступень, которая должна успевать
        do m_auto *= 2; while (m_auto < 4 && spent / 4 > budget * .7);
        m_raised = false;
        m_since = m_calm = now;
        m_lates.clear();
    } else if (m_auto > 1 && spent >= 0 && now - m_calm > (spent * 4.5 < budget * .6 ? m_wait : spent < budget * .45 ? m_wait * 20 : 1e12)) {
        m_auto /= 2;                                       // вчетверо больше точек, похоже, тоже поместится; не наверняка — пробуем редко
        m_raised = true;
        m_since = m_calm = now;
    }
    return m_auto;
}

// Кадр из кэша. Он весь просчитан: сборки нет, клипы не читаются
bool Stage::baked(std::int64_t frame, bool running, const core::Project &p, const core::Grid &grid) {
    core::Bank &bank = m_baker->bank();
    if (!bank.count()) return false;
    const auto size = p.settings();
    const std::size_t one = std::size_t(size->width) * std::size_t(size->height) * 4;
    // Запас — и по памяти, и по времени: при 120 кадрах в секунду четырёх кадров хватает всего на 33 мс
    const int ahead = std::max(int(std::clamp<std::size_t>((std::size_t(160) << 20) / one, 4, 12)), int(std::min<std::int64_t>(9, grid.frame(kFlicks * 3 / 40))));
    const int look = std::max(ahead, 45);
    std::vector<std::string> codes = m_baker->codes(frame, look);
    const std::vector<char> has = bank.which(codes);
    bank.want({codes.begin(), codes.begin() + ahead});     // и на паузе: пуск не ждёт
    if (!running || !has[0]) return false;
    if (const auto f = bank.take(codes[0]); f && f->w == size->width && f->h == size->height) {
        if (!(m_stored && m_frame == frame))
            if (auto image = m_composer->load(f->data.data(), std::size_t(f->w) * 4, f->w, f->h)) m_canvas = std::move(image);
        m_exact = m_stored = true;
        m_layersAt = -1;
        m_drawn.assign(1, {});                             // клипы на холст не ложились
    } else if (!m_stored) return false;                    // ещё читается: пока — как обычно
    else m_exact = false;                                  // не успел: стоит прошлый кадр
    // Готовое скоро кончится — клипы открываются и встают на место заранее
    if (const auto end = std::find(has.begin(), has.end(), 0); end != has.end()) {
        const std::int64_t next = frame + (end - has.begin());
        for (const core::Layer &l : core::layersAt(p, grid.time(next))) warm(l, p, next, grid);
    }
    return true;
}

// Контур картинки для обводки и тени
const engine::Captions::Figure &Stage::figure(Open &o, const core::Placement &at) {
    const double crop[4]{at.left, at.top, at.right, at.bottom};
    std::string key = o.path;
    for (const double v : crop) key += ' ' + std::to_string(v);
    if (o.figure.key == key) return o.figure;
    const bool clear = o.feed && o.feed->info().alpha;
    if (clear && o.alpha.empty()) {                        // хватает мельче: край между точками считается точно
        const double k = std::min(1., 1600. / std::max(o.image.showWidth, o.image.showHeight));
        o.wide = std::max(1, int(std::lround(o.image.showWidth * k)));
        o.high = std::max(1, int(std::lround(o.image.showHeight * k)));
        if (const auto small_ = m_composer->canvas(o.wide, o.high, true)) {
            m_composer->add(small_, o.image);
            const std::vector<float> dots = m_composer->read(small_);
            o.alpha.resize(dots.size() / 4);
            for (std::size_t i = 0; i < o.alpha.size(); ++i) o.alpha[i] = dots[i * 4 + 3];
        }
    }
    const core::Traced t = clear && !o.alpha.empty() ? core::traceShape(o.alpha, o.wide, o.high, crop) : core::plainShape(crop);
    auto shape = std::make_shared<letters::Contours>();
    for (const core::Loop &l : t.loops) for (std::size_t i = 0; i < l.size(); ++i) {
        shape->kinds.push_back(i ? letters::Contours::Line : letters::Contours::Move);
        shape->points.push_back({l[i].first, l[i].second});
    }
    o.figure = {std::move(key), std::move(shape), {at.left, at.top, 1 - at.right, 1 - at.bottom}, t.glass};
    return o.figure;
}

std::int64_t Stage::held(const core::Project &p, const core::Grid &grid, std::int64_t time, double order) const {
    for (std::size_t i = m_layers.size(); i-- > 0;) {
        const core::Clip &c = *m_layers[i].clip;
        const auto lane = p.get<core::Track>(c.track);
        if (!lane || lane->type != int(core::TrackType::Video) || lane->order <= order) continue;
        if (time < c.start || time >= c.start + c.length) return time;
        const auto o = m_open.find(c.id);
        return o != m_open.end() && o->second.feed ? o->second.feed->first(c, grid, time) : time;
    }
    return time;
}
std::optional<core::Ride> Stage::ride(const core::Project &p, const core::Json &bind, std::int64_t time) const {
    if (bind.isNull()) return {};
    const core::Grid grid = m_gridNow ? *m_gridNow : core::Grid(p);       // та же сетка, по которой стоит сама маска
    auto d = core::rideOf(p, core::bindFrom(bind), time, p.settings()->width, p.settings()->height, [&](std::int64_t t, double order) { return held(p, grid, t, order); });
    if (d && d->still()) d.reset();
    return d;
}

std::vector<core::MaskNow> Stage::masksOn(const core::Project &p, const core::Grid &grid, std::int64_t frame) const {
    auto r = core::masksAt(p, grid.time(frame));
    for (core::MaskNow &m : r) if (core::formed(*m.mask)) core::formAt(*m.mask, m.look, held(p, grid, grid.time(frame), m.order));
    return r;
}

// Замедленное видео повторяет кадры: пока стоит кадр, стоит и маска. Время берётся у верхнего видео под ней
core::MaskBox Stage::boxOf(const core::Project &p, const core::Grid &grid, std::int64_t time, const core::MaskNow &m, double w, double h) const {
    core::MaskBox box = core::maskBox(*m.mask, m.look, m.mask->keys.empty() ? time : held(p, grid, time, m.order), w, h);
    if (auto d = ride(p, m.mask->bind, time)) {
        d->plane = d->plane.zoomed(w / p.settings()->width, 0, 0);     // черновой холст мельче
        box = core::carried(box, *d);
    }
    return box;
}

Stage::Lack Stage::fillsAt(const core::Project &p, const core::Grid &grid, std::int64_t frame, const std::vector<core::MaskNow> &masks, const std::vector<char> &skip) const {
    Lack r;
    r.codes.resize(masks.size());
    const auto s = p.settings();
    const int k = core::fillLess(s->width, s->height), w = s->width / k, h = s->height / k;
    Fills &fills = *m_indexes.fills;
    // Маски над одним и тем же видео считаются вместе: чужая надпись рядом — тоже дыра
    std::map<std::string, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < masks.size(); ++i)
        if (masks[i].look.way == core::MaskWay::Erase) groups[core::videoCode(p, frame, grid, [&](const std::string &x) { return fills.stamp(x); }, masks[i].order, m_plans.get())].push_back(i);
    for (const auto &[video, group] : groups) {
        if (video.empty()) continue;
        Fills::Order o{p, m_seen, masks[group[0]].order, grid, frame, w, h, {}, {}};
        for (const std::size_t i : group) o.all.push_back({masks[i].mask->id, masks[i].look, boxOf(p, grid, grid.time(frame), masks[i], w, h)});
        for (std::size_t n = 0; n < group.size(); ++n) {
            const std::string code = core::fillCode(video, o.all, n, w, h);
            r.codes[group[n]] = code;
            if (!code.empty() && !(group[n] < skip.size() && skip[group[n]]) && !fills.has(code)) o.need.emplace_back(n, code);
        }
        if (!o.need.empty()) r.orders.push_back(std::move(o));
    }
    return r;
}

bool Stage::patches(const core::Project &p, const core::Grid &grid, std::int64_t frame, bool running, std::vector<engine::Masks::Patch> &out) {
    const auto &fills = m_indexes.fills;
    out.assign(m_masks.size(), {});
    m_lacks.clear();
    const auto erases = [](const std::vector<core::MaskNow> &l) { return std::any_of(l.begin(), l.end(), [](const core::MaskNow &m) { return m.look.way == core::MaskWay::Erase; }); };
    // На ходу и в рендере нужное наперёд читается и считается заранее
    const int ahead = !fills || (m_plain && !m_film) ? 0 : m_film ? 2 : running ? 8 : 0;
    std::vector<core::MaskNow> later;
    for (int i = 1; i <= ahead; ++i) for (core::MaskNow &m : masksOn(p, grid, frame + i)) later.push_back(std::move(m));
    const auto &paints = m_indexes.paints;
    m_paintWait = false;
    if ((!fills && !paints) || (!erases(m_masks) && !erases(later))) {
        if (m_seat) { m_seat->want({}); m_seat->order({}, m_device); }
        if (m_paintSeat) { m_paintSeat->want({}); m_paintSeat->order({}, m_device); }
        m_mixed.clear();
        return true;
    }
    std::vector<std::string> want;
    bool all = true;

    // «Хорошо»: готовый кусок, а пока его нет — «Быстро» этого кадра. Рендер ждёт свой
    std::vector<char> done(m_masks.size());
    const auto good = [](const core::MaskNow &m) { return m.look.way == core::MaskWay::Erase && m.look.quality >= 1; };
    if (paints && m_plans && (std::any_of(m_masks.begin(), m_masks.end(), good) || std::any_of(later.begin(), later.end(), good))) {
        const auto plan = m_plans->of(p);
        if (m_counts) paints->setCard(m_device);
        if (!m_paintSeat) m_paintSeat = std::make_unique<Paints::Seat>(paints, [this] { ready(); });
        core::PaintShelf &shelf = paints->shelf();
        const bool can = paints->able(), waits = m_film && can, best = can && paints->best();
        std::vector<core::PaintShelf::Key> keys;
        std::vector<Paints::Order> orders;
        bool asked = false, askedBest = false;
        const bool listing = shelf.loading();              // список готового ещё читается: чего в нём нет, неизвестно. Спрашивается до поиска: он может кончиться как раз посреди
        // Истина — все куски этого места готовы
        const auto look = [&](const core::Id &mask, std::int64_t f, std::vector<std::pair<core::PaintShelf::Key, double>> &parts, core::PaintPlan::Where &where, bool now) {
            const auto at = plan->at(mask, f);
            if (!at || at->parts.empty()) return false;
            where = *at;
            const core::PaintGroup &g = plan->groups()[std::size_t(at->group)];
            bool have = true;
            for (const auto &x : at->parts) {
                std::string code = plan->code(at->group, x.part);
                if (code.empty()) { parts.clear(); return false; }
                // «Максимум», пока не доработан, — «Хорошо»; рендер ждёт доработанного
                bool fine = false;
                if (g.best) {
                    const std::string c = core::PaintPlan::bestCode(code);
                    if (shelf.has(c)) code = c;
                    else {
                        if (now) { m_lacks.push_back(c); askedBest = askedBest || !listing; }
                        if (waits && best && !paints->failed(c)) { code = c; fine = true; }
                    }
                }
                parts.push_back({{code, int(f - g.start(std::size_t(x.part)))}, x.share});
                if (shelf.has(code)) { keys.push_back(parts.back().first); continue; }
                have = false;
                if (now) m_lacks.push_back(code);
                if (waits && !paints->failed(code) && std::none_of(orders.begin(), orders.end(), [&](const Paints::Order &o) { return o.code == code; })) orders.push_back({m_plans, plan, at->group, x.part, code, fine});
            }
            return have;
        };
        for (std::size_t i = 0; i < m_masks.size(); ++i) {
            if (!good(m_masks[i])) continue;
            std::vector<std::pair<core::PaintShelf::Key, double>> parts;
            core::PaintPlan::Where where;
            const core::Id &id = m_masks[i].mask->id;
            if (look(id, frame, parts, where, true)) {
                done[i] = 1;
                std::vector<core::PixelsPtr> dots;
                for (const auto &x : parts) if (auto d = shelf.take(x.first)) dots.push_back(std::move(d));
                if (dots.size() < parts.size()) { all = all && running && !m_film; continue; }      // читается с диска
                Mixed &m = m_mixed[id];
                if (m.from != dots) m = {dots, dots.size() == 1 ? dots[0] : std::make_shared<const core::Pixels>(core::mixed(*dots[0], *dots[1], parts[1].second))};
                const core::PaintGroup &g = plan->groups()[std::size_t(where.group)];
                out[i] = {m.dots, g.kept.x0, g.kept.y0, plan->width(), plan->height()};
                continue;
            }
            if (parts.empty()) continue;                   // здесь «Хорошо» не считается
            asked = !listing || asked;
            if (listing) { done[i] = 1; all = all && running && !m_film; continue; }
            if (waits && std::any_of(parts.begin(), parts.end(), [&](const auto &x) { return !shelf.has(x.first.first) && !paints->failed(x.first.first); })) { done[i] = 1; all = false; }
        }
        for (int i = 1; i <= ahead; ++i) for (const core::MaskNow &m : core::masksAt(p, grid.time(frame + i))) if (good(m)) {
            std::vector<std::pair<core::PaintShelf::Key, double>> parts;
            core::PaintPlan::Where where;
            look(m.mask->id, frame + i, parts, where, false);
        }
        if (m_counts && asked && paints->missing() && paints->onAsked) paints->onAsked(false);
        else if (m_counts && askedBest && can && !paints->best() && !paints->bestBroken() && paints->onAsked) paints->onAsked(true);
        m_paintWait = !orders.empty();
        m_paintSeat->want(std::move(keys));
        m_paintSeat->order(std::move(orders), m_device);
    } else if (m_paintSeat) { m_paintSeat->want({}); m_paintSeat->order({}, m_device); m_mixed.clear(); }
    if (!fills) return all;

    if (!m_seat) m_seat = std::make_unique<Fills::Seat>(fills, m_indexes, [this] { ready(); }, bool(m_film));
    const auto s = p.settings();
    const int k = core::fillLess(s->width, s->height), w = s->width / k, h = s->height / k;
    Lack now = fillsAt(p, grid, frame, m_masks, done);
    bool fast = true;                                      // всё «Быстро» этого кадра готово
    for (std::size_t i = 0; i < m_masks.size(); ++i) {
        const std::string &code = now.codes[i];
        if (code.empty() || done[i]) continue;
        want.push_back(code);
        if (auto dots = fills->take(code)) {
            const core::FillArea a = core::fillArea({m_masks[i].mask->id, m_masks[i].look, boxOf(p, grid, grid.time(frame), m_masks[i], w, h)}, w, h);
            out[i] = {std::move(dots), a.x0, a.y0, w, h};
        } else if (fills->has(code)) all = all && running && !m_film;      // читается с диска: на паузе стоит прежний кадр
        else { m_lacks.push_back(code); fast = false; }
    }
    const bool able = fills->able();
    if (m_counts && !able && !fast && fills->onAsked) fills->onAsked();
    for (int i = 1; i <= ahead; ++i) {
        const auto next = masksOn(p, grid, frame + i);
        std::vector<char> skip(next.size());               // «Хорошо» само придёт
        if (paints && paints->able() && m_plans) for (std::size_t n = 0; n < next.size(); ++n) skip[n] = good(next[n]) && m_plans->of(p)->at(next[n].mask->id, frame + i);
        Lack l = fillsAt(p, grid, frame + i, next, skip);
        for (std::size_t n = 0; n < l.codes.size(); ++n) if (!l.codes[n].empty() && !skip[n]) want.push_back(std::move(l.codes[n]));
        if (m_film) for (auto &o : l.orders) now.orders.push_back(std::move(o));
    }
    m_seat->want(std::move(want));
    m_seat->order(able && (m_film || (m_counts && !running)) ? std::move(now.orders) : std::vector<Fills::Order>(), m_device);
    if (m_film && able && !fast) all = false;
    return all;
}
bool Stage::filling() const {
    if ((m_seat && m_seat->working()) || m_paintWait) return true;
    return std::any_of(m_open.begin(), m_open.end(), [](const auto &x) { return x.second.nest && x.second.nest->filling(); });
}
std::string Stage::trouble() const {
    if (m_seat) if (std::string t = m_seat->trouble(); !t.empty()) return t;
    for (const auto &x : m_open) if (x.second.nest) if (std::string t = x.second.nest->trouble(); !t.empty()) return t;
    return {};
}

void Stage::compose(const core::Project &p, std::int64_t frame, const core::Grid &grid, bool running, bool moving, int less) {
    const auto s = p.settings();
    if (m_outer.chain.empty() && (!m_plans || m_plansOf != m_seen)) {
        m_plans = std::make_shared<core::PaintPlans>(grid, [&all = m_indexes](const std::string &file) { return all.paints ? all.paints->stamp(file) : std::string("?"); });
        m_plansOf = m_seen;
    }
    if (m_outer.chain.empty()) m_counts = bool(m_baker);
    m_gridNow = grid;
    // Файл открылся — форма маски берётся по настоящему кадру видео под ней
    int works = 0;
    for (const auto &x : m_open) works += x.second.feed && x.second.feed->state() == Feed::State::Works;
    if (m_layersAt == frame && works != m_worked && !m_masks.empty()) m_masks = masksOn(p, grid, frame);
    m_worked = works;
    if (m_layersAt != frame) {
        m_layers = core::layersAt(p, grid.time(frame));
        m_drawings = core::drawingsAt(p, grid.time(frame));
        std::reverse(m_drawings.begin(), m_drawings.end());
        m_masks = masksOn(p, grid, frame);
        m_seam = core::topCover(p, grid.time(frame));
        m_layersAt = frame;
        for (auto &[id, o] : m_open) if (o.feed && std::none_of(m_layers.begin(), m_layers.end(), [&](const core::Layer &x) { return x.clip->id == id; }) && clock() - o.used > 500) { o.feed->idle(); if (o.full) { std::lock_guard g(m_trashLock); m_trash.push_back(std::move(o.full)); m_trashWake.notify_all(); } }
        // Следующие клипы открываются заранее, первый кадр ждёт готовым
        if ((m_film ? frame % 4 == 0 : running && frame % 8 == 0) && m_outer.chain.empty())
            for (const core::Layer &l : core::layersAt(p, grid.time(frame) + kFlicks * 2))
                // Клип мог быть открыт раньше и стоять на другом месте
                if (std::none_of(m_layers.begin(), m_layers.end(), [&](const core::Layer &x) { return x.clip->id == l.clip->id; })) {
                    warm(l, p, grid.nearest(l.from), grid);
                }
    }
    std::vector<Drawn> now;
    std::map<core::Id, core::CueStyle> looks;              // оформление картинок на этом кадре, вместе с ключами
    bool all = true, fine = true;                          // fine — на паузе все кадры из самих файлов
    m_light = 0;
    std::vector<Open *> ready;
    const auto back = std::count_if(m_layers.begin(), m_layers.end(), [&](const core::Layer &l) { bool r = l.clip->reversed; for (const auto &c : m_outer.chain) r = r != c->reversed; return r; });
    for (const core::Layer &l : m_layers) {
        Open &o = open(l);
        if (o.nest) {
            const std::int64_t made = gather(o, l, p, frame, grid, running, moving, less, m_room / std::max<std::size_t>(1, m_layers.size()));
            all = all && o.nest->m_exact;
            fine = fine && o.nest->m_exact;
            m_light += o.nest->m_light;
            if (made < 0) { all = false; continue; }
            if (o.index != int(made) || !o.image) { o.image = o.nest->m_canvas; o.index = int(made); o.less = less; o.ready = {}; }
            // Содержимое стоит на крайнем кадре — и эффекты с ним
            const bool whole = effects(o, p, core::effectsAt(*l.clip, grid.time(frame), grid));
            all = all && whole;
            now.push_back({l.clip->id, o.index, o.less, false, core::placementAt(*l.clip, grid.time(frame)), {}, {}, o.effects, whole, l.join, l.part});
            ready.push_back(&o);
            continue;
        }
        const auto state = o.feed->state();
        if (state == Feed::State::Bad) {
            if (std::find(m_bad.begin(), m_bad.end(), l.media->id) == m_bad.end()) {
                m_bad.push_back(l.media->id);
                std::error_code ec;
                const bool missing = !std::filesystem::exists(core::realPath(l.media->path), ec);
                std::lock_guard g(m_readyLock);
                if (m_onBad) m_onBad(l.media->id, missing);
            }
            continue;
        }
        const bool ahead = running || m_film;              // рендеру тоже нужны кадры наперёд
        const Feed::View seen = view(o, l, grid, frame, ahead, m_room / (ahead ? std::size_t(std::max<std::ptrdiff_t>(1, back)) : std::max<std::size_t>(1, m_layers.size())));
        const int i = o.feed->show(seen);
        if (state != Feed::State::Works || i < 0) { all = false; continue; }
        // В переходе файл мог кончиться: стоит крайний кадр, а с ним и ключи.
        // Мельче в столько раз, чтобы картинке не пришлось увеличиваться на черновом холсте
        std::int64_t time = grid.time(frame);
        if (m_outer.chain.empty()) time = o.feed->live(*l.clip, time);
        else if (const std::int64_t root = grid.time(seen.frame), t = o.feed->live(*seen.clip, root); t != root) {
            time = t;
            for (const auto &c : m_outer.chain) time = core::insideFile(*c, time);
        }
        // Картинка едет за маской: место — с ней вместе, а перспектива ложится потом
        const auto drive = ride(p, l.clip->bind, grid.time(frame));
        const core::Placement at = drive ? core::carried(core::placementAt(*l.clip, time), *drive, core::Canvas(p)) : core::placementAt(*l.clip, time);
        const auto coarse = [&](const Feed &f) {
            const media::Info x = f.info();
            if (less <= 1 || x.showWidth <= 0 || x.showHeight <= 0) return 1;
            double scale = std::min(double(s->width) / x.showWidth, double(s->height) / x.showHeight) * at.size / less;
            if (f.light()) scale *= double(x.showWidth) / std::max(1, x.width);   // копия уже мельче
            return scale <= .25 * 1.001 ? 4 : scale <= .5 * 1.001 ? 2 : 1;
        };
        // Пауза: копия видна сразу, а следом — кадр самого файла
        Feed::Set best;
        // На ходу файл остаётся открытым: закрытие 4K задерживало рисование на Intel, а следующей паузе он снова нужен
        if (o.feed->light() && !running && !moving) {
            if (!o.full) o.full = std::make_unique<Feed>(core::fromUtf8(o.path), m_indexes, m_device, [this] { this->ready(); });
            Feed::View still = seen;
            still.running = false;
            still.room = 0;
            const int k = o.full->show(still);
            if (k == i && o.full->state() == Feed::State::Works) best = o.full->take(i, Feed::Exact);
            if (!best && !(o.index == i && !o.rough) && o.full->state() != Feed::State::Bad) fine = false;
        }
        const int want = coarse(best ? *o.full : *o.feed);
        if (best && (o.index != i || !o.image || o.rough || o.less != want))
            if (auto image = m_composer->convert(m_pictures->make(best.frame, o.full->info(), best.before, best.after), want)) {
                o.image = std::move(image);
                o.index = i;
                o.less = want;
                o.rough = false;
                o.ready = {};
            }
        if (o.index != i || !o.image || o.less > want || (o.less < want && moving)) {
            const Feed::Set f = o.feed->take(i, running ? Feed::Late : moving ? Feed::Near : Feed::Exact);
            if (m_film && f && f.frame.damaged) m_hurt->emplace(l.media->id, f.frame.index);
            if (f && (f.frame.index != o.index || !o.image || o.less != want)) {
                if (auto image = m_composer->convert(m_pictures->make(f.frame, o.feed->info(), f.before, f.after), want)) {
                    o.image = std::move(image);
                    o.index = f.frame.index;
                    o.less = want;
                    o.rough = o.feed->light();
                    o.ready = {};
                }
            }
            if (o.index != i || (!running && o.less > want)) all = false;
        }
        if (running && m_frame != frame) judge(o, l.media->id, o.index != i, less);
        if (!o.image) continue;
        m_light += o.rough;
        const bool whole = effects(o, p, core::effectsAt(*l.clip, time, grid));
        all = all && whole;
        Drawn d{l.clip->id, o.index, o.less, o.rough, at, {}, {}, o.effects, whole, l.join, l.part};
        if (l.media->type == int(core::MediaType::Image) && core::decorated(*l.clip)) {
            const core::CueStyle look = core::lookAt(*l.clip, time);
            d.look = core::toJson(look).dump();
            looks[l.clip->id] = look;
            if (m_demoNow && std::count(m_demoNow->what.clips.begin(), m_demoNow->what.clips.end(), l.clip->id)) d.motion = core::demoMotion(*l.clip, look, m_demoNow->what.parts, m_demoNow->ms(), m_demoNow->what.still);
            else d.motion = core::pictureMotion(*l.clip, look, time);
        }
        if (drive && !drive->level) d.lean = drive;
        now.push_back(std::move(d));
        ready.push_back(&o);
    }
    std::vector<engine::Masks::Patch> patched;
    all = patches(p, grid, frame, running || moving, patched) && all;
    for (const Open *o : ready) if (o->nest) m_lacks.insert(m_lacks.end(), o->nest->m_lacks.begin(), o->nest->m_lacks.end());
    m_exact = all && fine && !(m_strict && !m_lacks.empty());
    // На паузе прежний кадр стоит, пока не готов новый: без чёрного и полусобранного
    if (!all && !running && m_canvas && !(moving && ready.size() == m_layers.size())) return;
    const int w = m_film ? m_film->frame.picW : (s->width + less - 1) / less, h = m_film ? m_film->frame.picH : (s->height + less - 1) / less;
    // Надписи, над которыми есть картинка, рисунок, видео или маска, лежат на холсте, а не на экране
    if (m_outer.chain.empty() ? m_seam < 1e300 && m_below : m_inside) captions(p, grid.time(frame));
    std::vector<std::shared_ptr<const core::Cue>> written;
    if (!m_outer.chain.empty()) { if (m_inside) written = m_cues; }
    else if (m_seam < 1e300 && m_below) for (std::size_t i = 0; i < m_shown.size(); ++i) if (m_lanes[i] > m_seam) written.push_back(m_shown[i].cue);
    // Так же и водяной знак, если его положили ниже чего-то, что есть на кадре
    Marked mark;
    if (m_outer.chain.empty() && m_sunk && markSunk()) {
        const std::int64_t time = grid.time(frame);
        mark = {true, core::markSlot(m_mark, time, m_end).corner, core::markRides(p, m_mark, time), -1};
        if (core::animated(m_mark.style) || mark.rides || m_demoNow) mark.at = time;
    }
    const auto below = [&](double order) { return std::size_t(std::count_if(now.begin(), now.end(), [&](const Drawn &x) { const auto c = p.get<core::Clip>(x.clip); const auto t = c ? p.get<core::Track>(c->track) : nullptr; return t && t->order > order; })); };
    std::vector<Laid> laid;
    for (std::size_t i = 0; i < m_masks.size(); ++i) { const core::MaskNow &m = m_masks[i]; laid.push_back({{m.look, boxOf(p, grid, grid.time(frame), m, w, h)}, patched[i], below(m.order), m.order}); }
    std::vector<Inked> inked;
    for (const auto &d : m_drawings) {
        const double order = p.get<core::Track>(d->track)->order;
        auto strokes = d->strokes;
        if (const auto drive = ride(p, d->bind, grid.time(frame))) {
            if (m_rode.size() > 64) m_rode.clear();
            Rode &r = m_rode[d->id];
            if (r.own != d->strokes || !(r.drive == *drive)) r = {d->strokes, std::make_shared<const core::Strokes>(core::carried(*d->strokes, *drive, core::Canvas(p))), *drive};
            strokes = r.seen;
        }
        inked.push_back({std::move(strokes), below(order), order});
    }
    if (m_canvas && now == m_drawn && inked == m_inkedDrawn && laid == m_laidDrawn && written == m_cuesDrawn && mark == m_markDrawn && !(mark.on && m_demoNow) && !(!written.empty() && ((m_cuesMove && m_cuesAt != m_cuesDrawnAt) || m_demoNow)) && m_canvas.width == w && m_canvas.height == h) { if (!m_spent) return; }
    else m_fresh = true;                                   // кадр и так сменился
    m_spent = false;
    // Рендер, один клип ровно во весь кадр, без эффектов и оформления: его картинка и есть холст, второй проход не нужен
    const auto full = [&](const engine::Composer::Image &x) { return x.solid && x.width == w && x.height == h && x.showWidth == w && x.showHeight == h; };
    const bool whole = m_film && m_outer.chain.empty() && inked.empty() && laid.empty() && written.empty() && !mark.on && ready.size() == 1 && !ready[0]->nest && ready[0]->ready.texture == ready[0]->image.texture && full(ready[0]->image)
                       && now[0].join < 0 && now[0].look.empty() && !now[0].lean && now[0].place == core::Placement{};
    m_sole = whole;
    auto canvas = whole ? ready[0]->image : m_composer->canvas(w, h, !m_outer.chain.empty() || (m_film && m_film->clear));
    if (!canvas) { m_exact = false; return; }              // памяти нет: стоит прежний кадр
    m_canvas = std::move(canvas);
    ++m_made;
    // Маска закрывает видео, а надписи, картинки, рисунки и цвет под собой стирает: для неё видео собирается ещё и отдельно.
    // video — пусто, пока на холсте кроме видео ничего нет
    engine::Composer::Image video;
    const auto videoLane = [&](std::size_t i) { const auto c = p.get<core::Clip>(now[i].clip); const auto t = c ? p.get<core::Track>(c->track) : nullptr; return !t || t->type == int(core::TrackType::Video); };
    const bool blind = m_layers.empty() && !m_film && m_outer.chain.empty();
    std::size_t ink = 0, veil = 0;
    double sunk = 1e300;                                   // до какой дорожки надписи уже легли
    const auto aside = [&] {                               // сейчас ляжет не видео: дальше они порознь
        if (video || std::none_of(laid.begin() + std::ptrdiff_t(veil), laid.end(), [](const Laid &x) { return x.cut.look.way != core::MaskWay::Color; })) return;
        video = m_composer->canvas(w, h, true);
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
        m_device->GetImmediateContext(&context);
        if (video) context->CopyResource(video.texture.Get(), m_canvas.texture.Get());
        else m_exact = false;
    };
    // Сейчас ляжет то, что на дорожке order: сначала надписи с дорожек под ней
    bool pending = mark.on;                                // знак ещё не лёг
    const auto lettered = [&](double order) {
        if (pending && order <= m_markLane) {              // надписи под знаком, потом он сам
            pending = false;
            aside();
            if (!written.empty()) write(m_canvas.target.Get(), {0, 0, w, h}, m_markLane, sunk);
            sunk = std::min(sunk, m_markLane);
            writeMark(p, grid.time(frame), m_canvas.target.Get(), {0, 0, w, h});
        }
        if (!written.empty() && std::any_of(m_lanes.begin(), m_lanes.end(), [&](double lane) { return lane > order && lane <= sunk; })) { aside(); write(m_canvas.target.Get(), {0, 0, w, h}, order, sunk); }
        sunk = std::min(sunk, order);
    };
    const auto laneOf = [&](std::size_t i) { const auto c = p.get<core::Clip>(now[i].clip); const auto t = c ? p.get<core::Track>(c->track) : nullptr; return t ? t->order : 1e300; };
    const auto draw = [&](std::size_t upTo) {
        for (;;) {
            const bool a = ink < inked.size() && inked[ink].after <= upTo, b = veil < laid.size() && laid[veil].after <= upTo;
            if (a && (!b || inked[ink].order > laid[veil].order)) { lettered(inked[ink].order); aside(); if (m_inks) m_inks->draw(m_canvas, inked[ink].strokes); ++ink; continue; }
            if (!b) return;
            const Laid &x = laid[veil];
            lettered(x.order);
            if (x.cut.look.way == core::MaskWay::Color) { ++veil; aside(); --veil; }
            if (m_veils && !m_veils->draw(*m_composer, m_canvas, video, x.cut.look, x.cut.box, blind, x.patch)) m_exact = false;
            ++veil;
        }
    };
    // Что за картинка: по этому узнаётся уже нарисованное. Пусто — ещё не вся, запоминать нельзя
    const auto stampOf = [&](std::size_t i) {
        const Drawn &d = now[i];
        if (!d.whole) return std::string();
        std::string r = ready[i]->path + ' ' + std::to_string(d.index) + ' ' + std::to_string(d.less) + ' ' + std::to_string(d.rough);
        const auto add = [&](double v) { char b[32]; std::snprintf(b, sizeof b, " %.9g", v); r += b; };
        for (const double v : {d.place.left, d.place.right, d.place.top, d.place.bottom, d.place.size, d.place.turn, d.place.x, d.place.y}) add(v);
        for (const core::EffectNow &e : d.effects) { add(double(int(e.effect.type))); add(double(e.frame)); add(double(e.effect.seed)); for (const double v : e.effect.v) add(v); for (const double v : e.effect.color) add(v); r += e.effect.file; }
        return r;
    };
    const auto dressed = [&](std::size_t i, const core::Clip &c, const engine::Composer::Image &to, bool plain = false) {
        core::CueStyle look = looks[c.id];
        if (plain) look.blend = 0;
        const core::Placement at = core::movedBy(now[i].place, now[i].motion);
        return m_captions && m_captions->dress(*m_composer, to, ready[i]->ready, {at.size, at.turn, at.x, at.y, at.opacity, at.left, at.right, at.top, at.bottom}, figure(*ready[i], now[i].place), look, now[i].motion, stampOf(i), !c.keys.empty());
    };
    const auto place = [&](std::size_t i) { const core::Placement &x = now[i].place; return engine::Place{x.size, x.turn, x.x, x.y, x.opacity, x.left, x.right, x.top, x.bottom}; };
    // В перспективе: сначала картинка со всем оформлением на своём холсте с полями, потом он наклоняется
    const auto tilted = [&](std::size_t i, const core::Clip &c, const engine::Composer::Image &to) {
        const int px = std::min(w / 4, (16384 - w) / 2), py = std::min(h / 4, (16384 - h) / 2);
        auto own = m_composer->canvas(w + 2 * px, h + 2 * py, true);
        if (!own || !m_captions) return false;
        own.padX = px;
        own.padY = py;
        if (now[i].look.empty()) m_composer->add(own, ready[i]->ready, place(i));
        else if (!dressed(i, c, own, true)) return false;
        const core::Plane lean = now[i].lean->rest().zoomed(double(w) / s->width, 0, 0);
        const auto look = looks.find(c.id);
        if (look == looks.end() || look->second.blend <= 0) return m_captions->tilt(to, own, lean);
        const auto flat = m_composer->canvas(w, h, true);      // наложение — на видео, а не на пустой холст
        return flat && m_captions->tilt(flat, own, lean) && m_captions->lay(to, flat, 1, look->second.blend);
    };
    for (std::size_t k = 0; k < ready.size() && !whole; ++k) {
        draw(k);
        lettered(laneOf(k));
        // Второй клип перехода ещё не готов — виден один первый
        const auto mate = std::find_if(m_layers.begin(), m_layers.end(), [&](const core::Layer &l) { return l.clip->id == now[k].clip; });
        if (now[k].join >= 0 && k + 1 < ready.size() && mate + 1 != m_layers.end() && (mate + 1)->clip->id == now[k + 1].clip) {
            // Оформленная картинка сначала ложится на свой прозрачный холст — переход идёт вместе с обводкой и тенью
            engine::Composer::Image side[2]{ready[k]->ready, ready[k + 1]->ready};
            engine::Place at[2]{place(k), place(k + 1)};
            for (std::size_t i = 0; i < 2; ++i) if (!now[k + i].look.empty() || now[k + i].lean) if (const auto own = m_composer->canvas(w, h, true); own && (now[k + i].lean ? tilted(k + i, *(mate + std::ptrdiff_t(i))->clip, own) : dressed(k + i, *(mate + std::ptrdiff_t(i))->clip, own))) { side[i] = own; at[i] = {}; }
            if (!videoLane(k)) aside();
            m_composer->join(m_canvas, side[0], at[0], side[1], at[1], engine::Join(std::clamp(now[k].join % 64, 0, core::kJoins - 1)), now[k].part, now[k].join / 64);
            if (video && videoLane(k)) m_composer->join(video, side[0], at[0], side[1], at[1], engine::Join(std::clamp(now[k].join % 64, 0, core::kJoins - 1)), now[k].part, now[k].join / 64);
            ++k;
        } else if (now[k].lean && mate != m_layers.end()) {
            aside();
            if (!tilted(k, *mate->clip, m_canvas)) m_exact = false;
        } else if (!now[k].look.empty() && mate != m_layers.end()) {
            if (!videoLane(k)) aside();
            if (!dressed(k, *mate->clip, m_canvas) || (video && videoLane(k) && !dressed(k, *mate->clip, video))) m_exact = false;
        } else {
            if (!videoLane(k)) aside();
            m_composer->add(m_canvas, ready[k]->ready, place(k));
            if (video && videoLane(k)) m_composer->add(video, ready[k]->ready, place(k));
        }
    }
    draw(ready.size());
    if (pending) lettered(m_seam);                         // то, что над ним, не открылось — сам знак не пропадает
    m_markDrawn = mark;
    m_inkedDrawn = std::move(inked);
    m_laidDrawn = std::move(laid);
    if (!m_outer.chain.empty() && m_inside) write(m_canvas.target.Get(), {0, 0, w, h}, -1e300, sunk);
    m_cuesDrawn = std::move(written);
    m_cuesDrawnAt = m_cuesAt;
    m_outs.clear();
    if (m_far) for (std::size_t i = 0; i < ready.size(); ++i) if (!now[i].lean) m_outs.push_back({ready[i]->ready, place(i)});
    m_drawn = std::move(now);
}

// Кадр отдалили: всё, что стоит за его краем, — бледно вокруг. Сам кадр ложится сверху
void Stage::outside(ID3D11RenderTargetView *target, const D3D11_RECT &frame) {
    Microsoft::WRL::ComPtr<ID3D11Resource> r;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> t;
    target->GetResource(&r);
    if (m_outs.empty() || FAILED(r.As(&t))) return;
    D3D11_TEXTURE2D_DESC d;
    t->GetDesc(&d);
    const double w = frame.right - frame.left, h = frame.bottom - frame.top, k = std::max(d.Width / w, d.Height / h) * 1.01;
    const int cw = int(std::ceil(w * k)), ch = int(std::ceil(h * k));
    if (cw > 16384 || ch > 16384) return;
    const auto all = m_composer->canvas(cw, ch);
    if (!all) return;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    m_device->GetImmediateContext(&context);
    const float back[4]{.082f, .082f, .082f, 1};           // цвет пустого поля просмотра
    context->ClearRenderTargetView(all.target.Get(), back);
    for (auto [image, at] : m_outs) {
        at.size /= k;
        at.x /= k;
        at.y /= k;
        at.opacity *= .35;
        m_composer->add(all, image, at);
    }
    const LONG x = LONG(std::lround((frame.left + frame.right - cw) / 2.)), y = LONG(std::lround((frame.top + frame.bottom - ch) / 2.));
    m_composer->show(all, target, {x, y, x + cw, y + ch});
}

void Stage::captions(const core::Project &p, std::int64_t time) {
    if (m_cuesOf != m_seen) m_times = letters::CueTimes(p);
    auto now = m_times.at(time);
    const bool same = now == m_cues && m_cuesOf == m_seen;
    if (!same || (m_cuesMove && time != m_cuesAt)) {
        // Без ключей меняются только анимации: раскладывать заново нечего
        if (!same || std::any_of(now.begin(), now.end(), [](const auto &c) { return !c->keys.empty(); })) m_shown = letters::shownAt(p, now, time, m_captions->fonts());
        else letters::moveTo(m_shown, time);
        if (std::any_of(m_shown.begin(), m_shown.end(), [](const letters::Shown &x) { return !x.cue->bind.isNull(); })) {
            const core::Grid grid = m_gridNow ? *m_gridNow : core::Grid(p);
            letters::rideTo(m_shown, p, time, [&](std::int64_t t, double order) { return held(p, grid, t, order); });
        }
        m_cuesMove = std::any_of(m_shown.begin(), m_shown.end(), [](const letters::Shown &x) { return x.moves; });
    }
    m_cuesAt = time;
    m_lanes.clear();
    for (const letters::Shown &x : m_shown) { const auto t = x.cue ? p.get<core::Track>(x.cue->track) : nullptr; m_lanes.push_back(t ? t->order : -1e299); }
    if (same) return;
    m_cues = std::move(now);
    m_cuesOf = m_seen;
    m_wide = p.settings()->width;
    m_tall = p.settings()->height;
}

void Stage::write(ID3D11RenderTargetView *target, const D3D11_RECT &frame, double from, double to) {
    if (!m_captions || std::none_of(m_lanes.begin(), m_lanes.end(), [&](double lane) { return lane > from && lane <= to; })) return;
    Microsoft::WRL::ComPtr<ID3D11Resource> r;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> t;
    target->GetResource(&r);
    if (FAILED(r.As(&t))) return;
    D3D11_TEXTURE2D_DESC d;
    t->GetDesc(&d);
    std::vector<letters::Shown> demo;
    const bool acts = m_demoNow && !m_demoNow->what.mark && m_demoNow->what.clips.empty();
    if (acts) { demo = m_shown; letters::Demo now = m_demoNow->what; now.ms = m_demoNow->ms(); letters::moveTo(demo, now); }
    const std::vector<letters::Shown> &all = acts ? demo : m_shown;
    for (std::size_t i = 0; i < all.size() && i < m_lanes.size(); ++i) if (const letters::Shown &x = all[i]; m_lanes[i] > from && m_lanes[i] <= to) m_captions->draw(target, frame, int(d.Width), int(d.Height), x.text, x.style, m_wide, m_tall, x.motion, x.moves, x.ride ? &*x.ride : nullptr);
}

void Stage::overlay(const core::Project &p, std::int64_t time, const Over &over, ID3D11RenderTargetView *target, const D3D11_RECT &frame) {
    const bool mark = over.mark && m_mark.seen() && !markSunk() && time >= 0;
    const double lane = mark ? m_markLane : core::kOnTop;
    if (over.captions) write(target, frame, lane, m_seam);
    if (mark) writeMark(p, time, target, frame);
    if (over.captions && lane > core::kOnTop) write(target, frame, core::kOnTop, lane);
}

void Stage::writeMark(const core::Project &p, std::int64_t time, ID3D11RenderTargetView *target, const D3D11_RECT &frame) {
    if (!m_mark.seen() || !m_captions) return;
    auto shown = letters::markAt(p, m_mark, time, m_end, m_captions->fonts());
    Microsoft::WRL::ComPtr<ID3D11Resource> r;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> t;
    target->GetResource(&r);
    if (!shown || FAILED(r.As(&t))) return;
    D3D11_TEXTURE2D_DESC d;
    t->GetDesc(&d);
    if (m_demoNow && m_demoNow->what.mark) {
        std::vector<letters::Shown> one{*shown};
        letters::Demo now = m_demoNow->what;
        now.ms = m_demoNow->ms();
        letters::moveTo(one, now);
        shown = one[0];
    }
    const auto s = p.settings();
    const auto drive = core::markRides(p, m_mark, time) ? ride(p, m_mark.bind, time) : std::nullopt;
    m_captions->draw(target, frame, int(d.Width), int(d.Height), shown->text, shown->style, s->width, s->height, shown->motion, shown->moves || (drive && !p.get<core::Mask>(core::bindFrom(m_mark.bind).mask)->keys.empty()), drive ? &*drive : nullptr);
}

void Stage::begin(ID3D11Device *device, ID3D11DeviceContext *context) {
    if (m_device != device) {
        reset();
        m_device = device;
        m_composer = std::make_shared<engine::Composer>(device, context);
        m_captions = std::make_shared<engine::Captions>(device, context, letters::systemFonts());
        m_inks = std::make_shared<engine::Inks>(device, context);
        m_veils = std::make_shared<engine::Masks>(device, context);
        m_pictures = std::make_shared<media::Pictures>(device, context);
        if (m_baker) m_baker->setCard(device);
        // Под ход назад — четверть памяти видеокарты; у встроенной память общая с компьютером
        m_room = std::size_t(512) << 20;
        Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC d{};
        m_adapter.Reset();
        if (m_plain && !m_film) m_room = 0;
        else if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&d)) && (adapter.As(&m_adapter), true) && d.DedicatedVideoMemory >> 30)
            m_room = std::clamp<std::size_t>(d.DedicatedVideoMemory / 4, std::size_t(256) << 20, std::size_t(1) << 30);
        m_most = m_room;
    }
}

// Новые буквы: надписи внутри составного — на его холсте, и он собирается заново
void Stage::relook() {
    m_layersAt = -1;
    m_drawn.assign(1, {});
    m_cues.clear();
    for (auto &x : m_open) if (x.second.nest) x.second.nest->relook();
}

void Stage::reread(std::set<std::string> files) {
    if (m_baker) m_baker->reread(files);
    { std::lock_guard g(m_lock); m_reread.merge(files); }
    ready();
}
// Файл вернулся на место или его пересохранили: читается заново
void Stage::reopen(const std::set<std::string> &files) {
    std::erase_if(m_open, [&](auto &x) {
        if (x.second.nest) { x.second.nest->reopen(files); return false; }
        if (!files.contains(x.second.path)) { x.second.ready = {}; x.second.whole = false; return false; }
        close(x.second);
        return true;
    });
    m_layersAt = -1;
    m_drawn.assign(1, {});
}

void Stage::renew(const core::Project &p, std::uint64_t version) {
    std::set<std::string> files;
    { std::lock_guard g(m_lock); files.swap(m_reread); }
    if (!files.empty()) { if (m_luts) m_luts->forget(); reopen(files); }
    const bool edited = version != m_seen;
    if (edited) {
        m_layersAt = -1;
        m_end = core::projectEnd(p);
        m_mark = core::markOf(p);
        m_markLane = core::markLane(p);
        std::erase_if(m_open, [&](auto &x) { if (p.get<core::Clip>(x.first)) return false; close(x.second); return true; });
        m_drawn.clear();
        if (m_seen) m_drawn.emplace_back();                // холст устарел
    }
    if (const int f = m_captions->fonts().version(); f != m_fontsSeen) {
        if (m_fontsSeen >= 0) { m_drawn.clear(); m_drawn.emplace_back(); m_cues.clear(); for (auto &x : m_open) if (x.second.nest) x.second.nest->relook(); }
        m_fontsSeen = f;
    }
    m_seen = version;
}

void Stage::paint(ID3D11Device *device, ID3D11DeviceContext *context, ID3D11RenderTargetView *target, const D3D11_RECT &rect, double at) {
    struct Busy { std::atomic<bool> &on; explicit Busy(std::atomic<bool> &b) : on(b) { on = true; } ~Busy() { on = false; } } busy(m_paints);
    std::lock_guard painting(m_painting);
    drop();
    begin(device, context);
    squeeze();
    core::Project p;
    std::function<std::int64_t()> now;
    std::int64_t time;
    std::uint64_t version;
    bool moving;
    double rate;
    Quality quality;
    Over over;
    { std::lock_guard g(m_lock); over = m_over; m_use = m_lights; quality = m_quality; p = m_project; now = m_now; time = m_time; version = m_version; moving = m_moving; rate = m_rate; m_demoNow = now ? nullptr : m_demo; }
    const bool running = bool(now);
    m_below = over.below;
    m_sunk = over.sunk;
    m_inside = over.inside;
    m_running = running;
    if (running) time = now() + std::int64_t(std::clamp(at - engine::nowMs(), 0., 200.) / 1000 * rate * double(kFlicks));
    renew(p, version);
    const core::Grid grid(p);
    // В самом конце виден последний кадр, а не пустота
    std::int64_t frame = std::max<std::int64_t>(0, grid.frame(time));
    if (m_end > 0 && (running || time <= m_end)) frame = std::min(frame, std::max<std::int64_t>(0, grid.frame(m_end - 1)));       // а курсор, уведённый за конец, показывает пустоту
    const double budget = double(grid.time(frame + 1) - grid.time(frame)) / double(kFlicks) * 1000 / rate;
    if (m_baker && running) m_baker->touch(time, true);
    if (!running) { m_ran = 0; m_slow.clear(); } else if (!m_ran) m_ran = engine::nowMs();
    {   // отдалили — готовые кадры не годятся: в них нет того, что за краем
        Microsoft::WRL::ComPtr<ID3D11Resource> r;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> t;
        target->GetResource(&r);
        D3D11_TEXTURE2D_DESC d{};
        if (SUCCEEDED(r.As(&t))) t->GetDesc(&d);
        const bool away = rect.right - rect.left < LONG(d.Width) - 2 && rect.bottom - rect.top < LONG(d.Height) - 2;
        if (away != m_far) { m_far = away; m_outs.clear(); m_drawn.assign(1, {}); }
    }
    const bool stored = m_baker && !m_far && baked(frame, running, p, grid);
    if (!stored) m_stored = false;
    else m_seam = core::topCover(p, grid.time(frame));       // надписи, над которыми что-то есть, уже на кадре
    const int wanted = stored ? m_auto : level(quality, running, budget), less = !stored && (running || moving) ? wanted : 1;
    const bool count = running && !stored && m_frame != frame;
    if (count) m_composer->begin();
    if (!stored) compose(p, frame, grid, running, moving, less);
    if (m_far) outside(target, rect);
    m_composer->show(m_canvas, target, rect);
    if (m_captions) m_captions->hurry(running || moving || m_demoNow);
    if (over.captions) captions(p, grid.time(frame));
    overlay(p, grid.time(frame), over, target, rect);
    if (count) m_composer->end();
    if (running && !stored && m_frame >= 0 && m_frame != frame && (frame > m_frame + 1 || !m_exact))
        m_lates.insert(m_lates.end(), std::size_t(std::clamp<std::int64_t>(frame - m_frame - 1 + !m_exact, 1, 10)), engine::nowMs());
    // Этот участок не тянет: на досуге его кадры соберутся на диск
    if (m_baker && running && !stored) {
        const double t = engine::nowMs();
        if (m_frame >= 0 && m_frame != frame && t - m_ran > 500 && (frame > m_frame + 1 || !m_exact)) m_slow.push_back(t);
        std::erase_if(m_slow, [&](double x) { return t - x > 1000; });
        if ((quality == Quality::Auto && less > 1) || m_slow.size() >= 3) {
            std::vector<core::Id> clips;
            for (const core::Layer &l : m_layers) clips.push_back(l.clip->id);
            m_baker->slow(std::move(clips));
            m_slow.clear();
        }
    }
    {
        std::lock_guard g(m_lock);
        m_stats.baked += stored && m_exact && m_frame != frame;
        if (m_frame != frame || m_stats.frame < 0) ++m_stats.shown;
        if (running && m_frame >= 0 && frame > m_frame + 1) m_stats.late += int(frame - m_frame - 1);   // проскочили
        if (running && !m_exact && m_frame != frame) ++m_stats.late;
        m_stats.frame = frame;
        m_stats.exact = m_exact;
        m_stats.less = less;
        m_stats.light = stored ? 0 : m_light;
        m_stats.spent = m_composer->spent();
    }
    m_frame = frame;
    evict();
    std::lock_guard g(m_lock);
    if (m_painted) m_painted();
}

bool Stage::film(ID3D11Device *device, ID3D11DeviceContext *context, std::int64_t frame, engine::Composer::Image &out) {
    if (!m_film) return false;
    std::lock_guard painting(m_painting);
    drop();
    begin(device, context);
    core::Project p;
    std::uint64_t version;
    Over over;
    { std::lock_guard g(m_lock); p = m_project; version = m_version; over = m_over; }
    m_below = over.below;
    m_sunk = over.sunk;
    m_inside = over.inside;
    renew(p, version);
    const core::Grid &grid = m_film->grid;
    const std::int64_t time = grid.time(frame);
    m_filmMs = double(time) / double(kFlicks) * 1000;
    if (frame != m_frame) { m_lately = m_changed; m_changed = false; }
    m_fresh = false;
    compose(p, frame, grid, false, false, 1);
    m_changed = m_changed || m_fresh;
    m_frame = frame;
    evict();
    if (!m_exact || !m_canvas) return false;
    if (over.captions) captions(p, time);
    const core::RenderFrame &f = m_film->frame;
    if (!f.bars() && (!m_mark.seen() || markSunk()) && (!over.captions || m_shown.empty())) { out = m_canvas; return true; }
    // Клипы стоят — холст нужен и следующему кадру, рисуем на копии. Идут — он всё равно соберётся заново
    // Холст — сам кадр клипа: портить его выгодно, только когда клип меняется каждый кадр, иначе переводить цвет придётся дважды
    const bool own = m_fresh && !f.bars() && (!m_sole || m_lately);
    if (own && m_sole) for (auto &[id, o] : m_open) if (o.image.texture == m_canvas.texture) { o.image = o.ready = {}; o.index = -1; }
    const auto whole = own ? m_canvas : m_composer->canvas(f.w, f.h, m_film->clear);
    if (!whole) return false;
    m_spent = own;
    if (!own) context->CopySubresourceRegion(whole.texture.Get(), 0, UINT(f.x), UINT(f.y), 0, m_canvas.texture.Get(), 0, nullptr);
    const D3D11_RECT place{f.x, f.y, f.x + f.picW, f.y + f.picH};
    overlay(p, time, over, whole.target.Get(), place);
    out = whole;
    return true;
}

}  // namespace player
