#include "baker.h"
#include "frames.h"
#include "paints.h"
#include "stage.h"
#include "face.h"
#include "picturecode.h"
#include <algorithm>

namespace player {
namespace fs = std::filesystem;
using core::kFlicks;

Baker::Baker(Indexes &indexes, std::function<void()> came, std::function<void()> changed)
    : m_changed(std::move(changed)), m_indexes(indexes), m_bank([this, came = std::move(came)] { m_wake.notify_all(); if (came) came(); }),
      m_thread([this](std::stop_token s) { run(s); }) {}

Baker::~Baker() {
    m_thread.request_stop();
    m_wake.notify_all();
    m_thread.join();
}

void Baker::setProject(const core::Project &p) {
    auto old = std::make_shared<const std::vector<Part>>();        // тысячи строк освобождаются уже без замка
    {
        std::lock_guard g(m_lock);
        m_project = p;
        ++m_version;
        m_parts.swap(old);                                 // прежние коды к новой версии не подходят
        m_touched = engine::nowMs();
    }
    m_wake.notify_all();
}

void Baker::replan() {
    { std::lock_guard g(m_lock); ++m_version; m_parts = std::make_shared<const std::vector<Part>>(); m_touched = engine::nowMs(); }
    m_wake.notify_all();
}
void Baker::reread(const std::set<std::string> &files) {
    { std::lock_guard g(m_lock); m_reread.insert(files.begin(), files.end()); }
    replan();
}

void Baker::setCard(ID3D11Device *shown) {
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC d{};
    if (FAILED(shown->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&d))) return;
    std::lock_guard g(m_lock);
    m_card = d.AdapterLuid;
    m_known = true;
}

void Baker::touch(std::int64_t cursor, bool playing) {
    std::lock_guard g(m_lock);
    m_cursor = cursor;
    m_playing = playing;
    m_touched = engine::nowMs();
}

void Baker::slow(std::vector<core::Id> clips) {
    if (clips.empty()) return;
    {
        std::lock_guard g(m_lock);
        if (!m_slow.insert(std::move(clips)).second) return;
        m_newSlow = true;
    }
    m_wake.notify_all();
}

std::vector<std::string> Baker::codes(std::int64_t frame, int count) const {
    std::vector<std::string> r(static_cast<std::size_t>(count));
    std::shared_ptr<const std::vector<Part>> parts;
    { std::lock_guard g(m_lock); parts = m_parts; }
    for (const Part &p : *parts)
        for (std::int64_t f = std::max(frame, p.from), end = std::min(frame + count, p.from + std::int64_t(p.codes.size())); f < end; ++f) r[std::size_t(f - frame)] = p.codes[std::size_t(f - p.from)];
    return r;
}

std::string Baker::stamp(const std::string &path) {
    const auto [i, fresh] = m_stamps.try_emplace(path);
    if (fresh) {
        // Шрифт: другой файл — другие буквы
        if (path.starts_with(core::kFontStamp)) {
            const auto fonts = letters::systemFonts();
            for (const bool bold : {false, true}) if (const auto f = fonts ? fonts->face({path.substr(std::char_traits<char>::length(core::kFontStamp)), bold, false}) : nullptr) { i->second += f->file().path; if (const auto there = core::stampOf(core::fromUtf8(f->file().path))) i->second += there->text(); }
            return i->second;
        }
        if (const auto there = core::stampOf(core::realPath(path))) i->second = there->text();
    }
    return i->second;
}

bool Baker::quiet() const { std::lock_guard g(m_lock); return !m_tight && *m_held == 0 && !m_playing && engine::nowMs() - m_touched >= kCalm && m_version == m_planned && !m_newSlow; }

void Baker::plan() {
    core::Project p;
    std::set<std::vector<core::Id>> slow;
    int version;
    {
        std::lock_guard g(m_lock);
        p = m_project;
        slow = m_slow;
        version = m_version;
        m_newSlow = false;
        m_age = m_bank.age();
    }
    const core::Grid grid(p);
    const core::Stamp look = [this](const std::string &path) { return stamp(path); };
    if (version != m_planned) m_stamps.clear();
    if (version != m_planned || !m_paint) m_paint = std::make_shared<core::PaintPlans>(grid, look);
    std::vector<Part> parts;
    for (const core::Stretch &s : core::stretches(p)) {
        // Участок нужен, если не успевал играть сейчас или его уже готовили в прошлый раз
        bool need = slow.contains(s.clips);
        if (!need && m_bank.count())
            for (const std::int64_t f : {s.from, (s.from + s.to) / 2, s.to - 1})
                if (const std::string c = core::pictureCode(p, f, grid, look, m_paint.get()); !c.empty() && m_bank.has(c)) need = true;
        if (!need) continue;
        Part x{s.from, {}};
        x.codes.reserve(std::size_t(s.to - s.from));
        for (std::int64_t f = s.from; f < s.to; ++f) {
            x.codes.push_back(core::pictureCode(p, f, grid, look, m_paint.get()));
            if (f % 256 == 0) { std::lock_guard g(m_lock); if (m_version != version) return; }   // уже поправили — считать заново
        }
        parts.push_back(std::move(x));
    }
    std::lock_guard g(m_lock);
    if (m_version != version) return;
    m_parts = std::make_shared<const std::vector<Part>>(std::move(parts));
    m_planned = version;
}

std::vector<Baker::Task> Baker::todo() {
    core::Project project;
    std::shared_ptr<const std::vector<Part>> parts;
    std::int64_t cursor;
    { std::lock_guard g(m_lock); project = m_project; parts = m_parts; cursor = m_cursor; }       // дальше без замка: его ждут окно и просмотр
    const core::Grid grid(project);
    const auto size = project.settings();
    // Пока не знаем, как сожмётся, считаем по 2 байта на точку
    const std::uint64_t one = m_bank.count() ? std::max<std::uint64_t>(1, m_bank.size() / m_bank.count()) : std::uint64_t(size->width) * std::uint64_t(size->height) * 2;
    m_limit = std::int64_t(m_bank.limit() / one * 8 / 10);
    std::vector<Task> r;
    std::int64_t place = 0;
    const std::int64_t from = std::max<std::int64_t>(0, grid.frame(cursor)), end = grid.frame(cursor + kAhead * kFlicks);
    for (const Part &p : *parts) {
        const std::vector<char> has = m_bank.which(p.codes);
        for (std::int64_t f = std::max(from, p.from); f < std::min(end, p.from + std::int64_t(p.codes.size())) && place < m_limit; ++f) {
            const std::size_t i = std::size_t(f - p.from);
            if (p.codes[i].empty()) continue;
            ++place;
            if (const auto u = m_unfilled.find(p.codes[i]); u != m_unfilled.end()) {
                if (!m_indexes.fills || std::any_of(u->second.begin(), u->second.end(), [&](const std::string &c) { return !m_indexes.fills->has(c) && !(m_indexes.paints && m_indexes.paints->shelf().has(c)); })) continue;
                m_unfilled.erase(u);
            }
            if (!has[i] && !m_failed.contains(p.codes[i])) r.push_back({f, p.codes[i]});
        }
    }
    return r;
}

void Baker::paintSpans() {
    std::vector<Span> now;
    {
        core::Project project;
        std::shared_ptr<const std::vector<Part>> parts;
        int version;
        { std::lock_guard g(m_lock); project = m_project; parts = m_parts; version = m_version; }
        const core::Grid grid(project);
        for (const Part &p : *parts) {
            const std::vector<char> has = m_bank.which(p.codes);
            for (std::size_t i = 0; i < has.size();) {
                std::size_t k = i;
                while (k < has.size() && has[k] == has[i]) ++k;
                now.push_back({grid.time(p.from + std::int64_t(i)), grid.time(p.from + std::int64_t(k)), has[i] != 0});
                i = k;
            }
        }
        std::lock_guard g(m_lock);
        if (version != m_version || now == m_spans) return;
        m_spans = std::move(now);
    }
    if (m_changed) m_changed();
}

bool quietDevice(const LUID &card, Microsoft::WRL::ComPtr<ID3D11Device> &device, Microsoft::WRL::ComPtr<ID3D11DeviceContext> &context) {
    Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) return false;
    if (FAILED(factory->EnumAdapterByLuid(card, IID_PPV_ARGS(&adapter)))) return false;
    for (const UINT video : {UINT(D3D11_CREATE_DEVICE_VIDEO_SUPPORT), 0u})
        if (SUCCEEDED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | video, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context))) break;
    if (!device) return false;
    Microsoft::WRL::ComPtr<ID3D11Multithread> many;
    if (SUCCEEDED(context.As(&many))) many->SetMultithreadProtected(TRUE);
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
    if (SUCCEEDED(device.As(&dxgi))) dxgi->SetGPUThreadPriority(-7);
    return true;
}

bool Baker::makeDevice() {
    LUID want;
    { std::lock_guard g(m_lock); if (!m_known) return false; want = m_card; }
    if (m_device && want.LowPart == m_made.LowPart && want.HighPart == m_made.HighPart && m_device->GetDeviceRemovedReason() == S_OK) return true;
    m_stage.reset();
    m_target.Reset();
    m_context.Reset();
    m_device.Reset();
    if (!quietDevice(want, m_device, m_context)) return false;
    const CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_B8G8R8A8_UNORM, 16, 16, 1, 1, D3D11_BIND_RENDER_TARGET);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> t;
    if (FAILED(m_device->CreateTexture2D(&d, nullptr, &t)) || FAILED(m_device->CreateRenderTargetView(t.Get(), nullptr, &m_target))) { m_device.Reset(); return false; }
    m_made = want;
    m_shown = -1;
    return true;
}

bool Baker::bake(const Task &task, std::stop_token stop) {
    if (!m_stage) {
        m_stage = std::make_unique<Stage>(m_indexes);
        m_stage->setStrict();
        m_stage->setHooks([this] { m_ready = true; m_wake.notify_all(); }, {});
        m_shown = -1;
    }
    core::Project p;
    int version;
    { std::lock_guard g(m_lock); p = m_project; version = m_version; }
    if (version != m_planned) return false;
    {
        std::set<std::string> files;
        { std::lock_guard g(m_lock); files.swap(m_reread); }
        if (!files.empty()) m_stage->reread(std::move(files));
    }
    if (m_shown != version) { m_stage->setProject(p); m_shown = version; }
    m_stage->show(core::Grid(p).time(task.frame));
    for (const double end = engine::nowMs() + 20000; engine::nowMs() < end;) {
        if (stop.stop_requested() || !quiet()) return false;
        m_ready = false;
        m_stage->paint(m_device.Get(), m_context.Get(), m_target.Get(), {0, 0, 16, 16}, engine::nowMs());
        if (const auto s = m_stage->stats(); s.exact && s.frame == task.frame) {
            const auto image = m_stage->last();
            const int turn = m_bank.turn();
            const bool ok = image && m_stage->composer()->save(image, [&](const void *data, std::size_t pitch) { return m_bank.put(task.code, image.width, image.height, data, pitch); });
            // Диск полон или папка пропала — отдыхаем. Папку сменили, пока кадр писался, — это не беда
            if (!ok && turn == m_bank.turn() && !m_bank.loading()) { m_rest = engine::nowMs() + 60000; m_restTurn = turn; }
            return ok;
        }
        // «Стереть» ещё не посчитано: в кэш кадр ляжет, когда нужные куски появятся
        if (auto l = m_stage->lacks(); !l.empty()) { m_unfilled[task.code] = std::move(l); return true; }
        m_context->Flush();
        std::unique_lock g(m_lock);
        m_wake.wait_for(g, stop, std::chrono::milliseconds(20), [&] { return bool(m_ready); });
    }
    m_failed.insert(task.code);                            // кадр никак не собирается: дальше без него
    return true;
}

void Baker::run(std::stop_token stop) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    double drawn = 0;
    bool full = true;                                      // всё, что можно, уже готово
    for (;;) {
        bool replan;
        {
            std::unique_lock g(m_lock);
            const auto news = [&] { return m_version != m_planned || (m_newSlow && !m_playing); };      // пока идёт — не мешать: готовить всё равно начнём на паузе
            const double wait = full || m_tight || *m_held > 0 ? 500 : std::clamp(m_touched + kCalm - engine::nowMs(), 1., 500.);
            m_wake.wait_for(g, stop, std::chrono::milliseconds(int(wait)), news);
            replan = news() || (m_age != m_bank.age() && m_parts->empty());   // или склад прочитан после открытия
        }
        if (stop.stop_requested()) break;
        if (m_bank.loading()) continue;
        if (replan) { plan(); paintSpans(); full = false; continue; }
        if (m_tight || *m_held > 0) m_stage.reset();
        if (!quiet()) { full = false; paintSpans(); continue; }
        const std::vector<Task> list = engine::nowMs() < m_rest && m_restTurn == m_bank.turn() ? std::vector<Task>() : todo();
        full = list.empty();
        if (full || !makeDevice()) {
            paintSpans();
            if (m_stage && full) m_stage.reset();          // видеопамять — тем, кто работает
            full = true;
            continue;
        }
        m_busy = true;
        for (const Task &t : list) {
            if (!bake(t, stop)) break;
            if (engine::nowMs() - drawn > 500) { drawn = engine::nowMs(); paintSpans(); }
        }
        m_busy = false;
        paintSpans();
    }
    m_stage.reset();
}

}  // namespace player
