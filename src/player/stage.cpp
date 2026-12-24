#include "stage.h"
#include "files.h"
#include <algorithm>
#include <cmath>

namespace player {
using core::kFlicks;

namespace { constexpr std::size_t kOpen = 6; }             // открытых файлов, не больше

Stage::~Stage() {
    m_baker.reset();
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
    if (!o.feed && !o.full) return;
    { std::lock_guard g(m_trashLock); for (auto *f : {&o.feed, &o.full}) if (*f) m_trash.push_back(std::move(*f)); }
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
void Stage::again(ID3D11RenderTargetView *target, const D3D11_RECT &rect) { std::lock_guard g(m_painting); if (m_composer && m_canvas) m_composer->show(m_canvas, target, rect); }
void Stage::run(std::function<std::int64_t()> now, double rate) { std::lock_guard g(m_lock); m_now = std::move(now); m_rate = rate; }

void Stage::lost() { std::lock_guard g(m_painting); reset(); }

void Stage::reset() {
    closeAll();
    m_canvas = {};
    m_pictures.reset();
    m_luts.reset();
    m_composer.reset();
    m_device = nullptr;
    m_drawn.clear();
    m_frame = -1;
    m_auto = 1;
    m_since = 0;
}

Stage::Open &Stage::open(const core::Layer &l) {
    Open &o = m_open[l.clip->id];
    std::filesystem::path light;
    if (m_use) if (const auto i = m_use->find(l.media->path); i != m_use->end()) light = i->second;
    if (!o.feed || o.path != l.media->path || (!m_running && o.light != light)) {
        close(o);
        o = {};
        o.path = l.media->path;
        o.light = light;
        o.feed = std::make_unique<Feed>(core::fromUtf8(o.path), m_indexes, m_device, [this] { ready(); }, light);
    }
    o.used = engine::nowMs();
    return o;
}

Luts::State Stage::lut(const core::Project &p, const core::Effect &e, std::shared_ptr<const engine::Lut> &out) {
    const auto m = p.get<core::Media>(core::Id::parse(e.file));
    if (!m) return Luts::State::Missing;
    if (!m_luts) m_luts = std::make_unique<Luts>(m_device, [this] { ready(); });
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
    std::erase_if(m_open, [&](auto &x) {
        if (now - x.second.used < 500) return false;
        close(x.second);
        return true;
    });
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
        for (const core::Layer &l : core::layersAt(p, grid.time(next))) open(l).feed->show({l.clip, grid, next, false, 0, l.from, l.to});
    }
    return true;
}

void Stage::compose(const core::Project &p, std::int64_t frame, const core::Grid &grid, bool running, bool moving, int less) {
    const auto s = p.settings();
    if (m_layersAt != frame) {
        m_layers = core::layersAt(p, grid.time(frame));
        m_layersAt = frame;
        for (auto &[id, o] : m_open) if (o.feed && std::none_of(m_layers.begin(), m_layers.end(), [&](const core::Layer &x) { return x.clip->id == id; }) && engine::nowMs() - o.used > 500) { o.feed->idle(); if (o.full) { std::lock_guard g(m_trashLock); m_trash.push_back(std::move(o.full)); m_trashWake.notify_all(); } }
        // Следующие клипы открываются заранее, первый кадр ждёт готовым
        if (running && frame % 8 == 0)
            for (const core::Layer &l : core::layersAt(p, grid.time(frame) + kFlicks * 2))
                // Клип мог быть открыт раньше и стоять на другом месте
                if (std::none_of(m_layers.begin(), m_layers.end(), [&](const core::Layer &x) { return x.clip->id == l.clip->id; })) {
                    open(l).feed->show({l.clip, grid, grid.nearest(l.from), false, 0, l.from, l.to});
                    std::shared_ptr<const engine::Lut> early;
                    for (const core::Effect &e : l.clip->effects) if (e.on && e.type == core::EffectType::Cube) lut(p, e, early);
                }
    }
    std::vector<Drawn> now;
    bool all = true, fine = true;                          // fine — на паузе все кадры из самих файлов
    m_light = 0;
    std::vector<Open *> ready;
    const auto back = std::count_if(m_layers.begin(), m_layers.end(), [](const core::Layer &l) { return l.clip->reversed; });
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
        const int i = o.feed->show({l.clip, grid, frame, running, m_room / (running ? std::size_t(std::max<std::ptrdiff_t>(1, back)) : std::max<std::size_t>(1, m_layers.size())), l.from, l.to});
        if (state != Feed::State::Works || i < 0) { all = false; continue; }
        // В переходе файл мог кончиться: стоит крайний кадр, а с ним и ключи.
        // Мельче в столько раз, чтобы картинке не пришлось увеличиваться на черновом холсте
        const std::int64_t time = o.feed->live(*l.clip, grid.time(frame));
        const core::Placement at = core::placementAt(*l.clip, time);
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
            const int k = o.full->show({l.clip, grid, frame, false, 0, l.from, l.to});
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
        now.push_back({l.clip->id, o.index, o.less, o.rough, at, o.effects, whole, l.join, l.part});
        ready.push_back(&o);
    }
    m_exact = all && fine;
    // На паузе прежний кадр стоит, пока не готов новый: без чёрного и полусобранного
    if (!all && !running && m_canvas && !(moving && ready.size() == m_layers.size())) return;
    const int w = (s->width + less - 1) / less, h = (s->height + less - 1) / less;
    if (m_canvas && now == m_drawn && m_canvas.width == w && m_canvas.height == h) return;
    auto canvas = m_composer->canvas(w, h);
    if (!canvas) { m_exact = false; return; }              // памяти нет: стоит прежний кадр
    m_canvas = std::move(canvas);
    for (std::size_t k = 0; k < ready.size(); ++k) {
        const auto place = [&](std::size_t i) { const core::Placement &x = now[i].place; return engine::Place{x.size, x.turn, x.x, x.y, x.opacity, x.left, x.right, x.top, x.bottom}; };
        // Второй клип перехода ещё не готов — виден один первый
        const auto mate = std::find_if(m_layers.begin(), m_layers.end(), [&](const core::Layer &l) { return l.clip->id == now[k].clip; });
        if (now[k].join >= 0 && k + 1 < ready.size() && mate + 1 != m_layers.end() && (mate + 1)->clip->id == now[k + 1].clip) {
            m_composer->join(m_canvas, ready[k]->ready, place(k), ready[k + 1]->ready, place(k + 1), engine::Join(std::clamp(now[k].join, 0, 3)), now[k].part);
            ++k;
        } else m_composer->add(m_canvas, ready[k]->ready, place(k));
    }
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
        if (m_baker) m_baker->setCard(device);
        // Под ход назад — четверть памяти видеокарты; у встроенной память общая с компьютером
        m_room = std::size_t(512) << 20;
        Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC d{};
        m_adapter.Reset();
        if (m_plain) m_room = 0;
        else if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&d)) && (adapter.As(&m_adapter), true) && d.DedicatedVideoMemory >> 30)
            m_room = std::clamp<std::size_t>(d.DedicatedVideoMemory / 4, std::size_t(256) << 20, std::size_t(1) << 30);
        m_most = m_room;
    }
    squeeze();
    core::Project p;
    std::function<std::int64_t()> now;
    std::int64_t time;
    std::uint64_t version;
    bool moving;
    double rate;
    Quality quality;
    { std::lock_guard g(m_lock); m_use = m_lights; quality = m_quality; p = m_project; now = m_now; time = m_time; version = m_version; moving = m_moving; rate = m_rate; }
    const bool running = bool(now);
    m_running = running;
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
    const double budget = double(grid.time(frame + 1) - grid.time(frame)) / double(kFlicks) * 1000 / rate;
    if (m_baker && running) m_baker->touch(time, true);
    if (!running) { m_ran = 0; m_slow.clear(); } else if (!m_ran) m_ran = engine::nowMs();
    const bool stored = m_baker && baked(frame, running, p, grid);
    if (!stored) m_stored = false;
    const int wanted = stored ? m_auto : level(quality, running, budget), less = !stored && (running || moving) ? wanted : 1;
    const bool count = running && !stored && m_frame != frame;
    if (count) m_composer->begin();
    if (!stored) compose(p, frame, grid, running, moving, less);
    m_composer->show(m_canvas, target, rect);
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
