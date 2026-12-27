#include "strips.h"
#include "frames.h"
#include "baker.h"
#include "compose.h"
#include "engine.h"
#include "files.h"
#include "picture.h"
#include "sound.h"
#include "splitting.h"
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <optional>

namespace strips {
namespace {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
constexpr char kMark[8] = {'L', 'A', 'S', 'M', 'I', 'N', 'I', '1'};
constexpr std::size_t kPictures = 1500, kBlocks = 160;     // миниатюр и кусков волны в памяти, не больше
constexpr int kReaders = 4;                                // открытых видео
constexpr double kRest = 3000;                             // без дела видеофайлы закрываются, мс

std::string stampOf(const std::string &path) {
    const auto there = core::stampOf(core::fromUtf8(path));
    return there ? there->text() : std::string();
}

// JPEG средствами Windows: миниатюра занимает около 8 КБ
class Jpeg {
public:
    Jpeg() { m_com = CoInitializeEx(nullptr, COINIT_MULTITHREADED); CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_wic)); }
    ~Jpeg() { m_wic.Reset(); if (SUCCEEDED(m_com)) CoUninitialize(); }
    bool pack(const engine::Strips::Picture &p, std::string &out) {
        ComPtr<IStream> s;
        ComPtr<IWICBitmapEncoder> e;
        ComPtr<IWICBitmapFrameEncode> f;
        ComPtr<IWICBitmap> b;
        ComPtr<IWICFormatConverter> c;
        ComPtr<IPropertyBag2> bag;
        if (!m_wic || FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &s)) || FAILED(m_wic->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &e)) || FAILED(e->Initialize(s.Get(), WICBitmapEncoderNoCache))
            || FAILED(e->CreateNewFrame(&f, &bag))) return false;
        PROPBAG2 name{};
        name.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT v{};
        v.vt = VT_R4;
        v.fltVal = .85f;
        bag->Write(1, &name, &v);
        WICPixelFormatGUID kind = GUID_WICPixelFormat24bppBGR;
        if (FAILED(f->Initialize(bag.Get())) || FAILED(f->SetSize(UINT(p.w), UINT(p.h))) || FAILED(f->SetPixelFormat(&kind))
            || FAILED(m_wic->CreateBitmapFromMemory(UINT(p.w), UINT(p.h), GUID_WICPixelFormat32bppBGR, UINT(p.w * 4), UINT(p.dots.size() * 4), reinterpret_cast<BYTE *>(const_cast<std::uint32_t *>(p.dots.data())), &b))
            || FAILED(m_wic->CreateFormatConverter(&c)) || FAILED(c->Initialize(b.Get(), kind, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))
            || FAILED(f->WriteSource(c.Get(), nullptr)) || FAILED(f->Commit()) || FAILED(e->Commit())) return false;
        STATSTG st{};
        if (FAILED(s->Stat(&st, STATFLAG_NONAME))) return false;
        out.resize(std::size_t(st.cbSize.QuadPart));
        ULONG got = 0;
        return SUCCEEDED(s->Seek({}, STREAM_SEEK_SET, nullptr)) && SUCCEEDED(s->Read(out.data(), ULONG(out.size()), &got)) && got == out.size();
    }
    engine::Strips::PicturePtr unpack(const std::string &data) {
        ComPtr<IWICStream> s;
        ComPtr<IWICBitmapDecoder> d;
        ComPtr<IWICBitmapFrameDecode> f;
        ComPtr<IWICFormatConverter> c;
        UINT w = 0, h = 0;
        if (!m_wic || FAILED(m_wic->CreateStream(&s)) || FAILED(s->InitializeFromMemory(reinterpret_cast<BYTE *>(const_cast<char *>(data.data())), DWORD(data.size())))
            || FAILED(m_wic->CreateDecoderFromStream(s.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &d)) || FAILED(d->GetFrame(0, &f)) || FAILED(f->GetSize(&w, &h))
            || !w || !h || w > UINT(engine::Strips::kPictureW) || h > UINT(engine::Strips::kPictureH)
            || FAILED(m_wic->CreateFormatConverter(&c)) || FAILED(c->Initialize(f.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return {};
        auto p = std::make_shared<engine::Strips::Picture>();
        p->w = int(w);
        p->h = int(h);
        p->dots.resize(std::size_t(w) * h);
        if (FAILED(c->CopyPixels(nullptr, w * 4, UINT(p->dots.size() * 4), reinterpret_cast<BYTE *>(p->dots.data())))) return {};
        return p;
    }

private:
    HRESULT m_com;
    ComPtr<IWICImagingFactory> m_wic;
};

// Видеокарта в стороне: кадр файла → маленькая картинка
struct Maker {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    std::unique_ptr<engine::Composer> composer;
    std::unique_ptr<media::Pictures> pictures;
    ComPtr<ID3D11Texture2D> out, copy;
    ComPtr<ID3D11RenderTargetView> target;
    bool make(const LUID &card) {
        if (device && device->GetDeviceRemovedReason() == S_OK) return true;
        *this = {};
        if (!player::quietDevice(card, device, context)) return false;
        const CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_B8G8R8A8_UNORM, engine::Strips::kPictureW, engine::Strips::kPictureH, 1, 1, D3D11_BIND_RENDER_TARGET);
        const CD3D11_TEXTURE2D_DESC r(DXGI_FORMAT_B8G8R8A8_UNORM, d.Width, d.Height, 1, 1, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ);
        if (FAILED(device->CreateTexture2D(&d, nullptr, &out)) || FAILED(device->CreateRenderTargetView(out.Get(), nullptr, &target)) || FAILED(device->CreateTexture2D(&r, nullptr, &copy))) { *this = {}; return false; }
        composer = std::make_unique<engine::Composer>(device.Get(), context.Get());
        pictures = std::make_unique<media::Pictures>(device.Get(), context.Get());
        return true;
    }
    engine::Strips::PicturePtr shrink(const media::Frame &f, const media::Info &info) {
        const double k = std::min({1., double(engine::Strips::kPictureW) / std::max(1, info.showWidth), double(engine::Strips::kPictureH) / std::max(1, info.showHeight)});
        auto p = std::make_shared<engine::Strips::Picture>();
        p->w = std::clamp(int(std::lround(info.showWidth * k)), 1, engine::Strips::kPictureW);
        p->h = std::clamp(int(std::lround(info.showHeight * k)), 1, engine::Strips::kPictureH);
        const auto image = composer->convert(pictures->make(f, info), k <= .25 ? 4 : k <= .5 ? 2 : 1);
        const auto canvas = composer->canvas(p->w, p->h);
        if (!image || !canvas) return {};
        composer->add(canvas, image);
        composer->show(canvas, target.Get(), {0, 0, p->w, p->h});
        context->CopyResource(copy.Get(), out.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m))) return {};
        p->dots.resize(std::size_t(p->w) * std::size_t(p->h));
        for (int y = 0; y < p->h; ++y) {
            std::uint32_t *to = &p->dots[std::size_t(y) * std::size_t(p->w)];
            std::memcpy(to, static_cast<const char *>(m.pData) + std::size_t(y) * m.RowPitch, std::size_t(p->w) * 4);
            for (int x = 0; x < p->w; ++x) to[x] |= 0xff000000;
        }
        context->Unmap(copy.Get(), 0);
        return p;
    }
};
}  // namespace

Store::Store(std::shared_ptr<player::Indexes> indexes, std::shared_ptr<const sound::EditStore> edits, std::function<void()> changed)
    : m_indexes(std::move(indexes)), m_edits(std::move(edits)), m_changed(std::move(changed)), m_filmThread([this](std::stop_token s) { films(s); }), m_soundThread([this](std::stop_token s) { sounds(s); }) {}

Store::~Store() { close(); }

void Store::close() {
    { std::lock_guard g(m_lock); m_closed = true; }
    m_filmThread.request_stop();
    m_soundThread.request_stop();
    m_wakeFilms.notify_all();
    m_wakeSounds.notify_all();
    if (m_filmThread.joinable()) m_filmThread.join();
    if (m_soundThread.joinable()) m_soundThread.join();
}

void Store::setFolder(const fs::path &folder, std::function<void()> make) {
    std::lock_guard g(m_lock);
    m_make = std::move(make);
    m_folder = folder;
}

void Store::forget() {
    {
        std::lock_guard g(m_lock);
        m_films.clear();
        m_sounds.clear();
        m_shots.clear(); m_open.clear(); m_parts.clear(); m_whole.clear();
        ++m_turn;
    }
    m_wakeFilms.notify_all();
    m_wakeSounds.notify_all();
}

void Store::editsChanged() {
    { std::lock_guard g(m_lock); std::erase_if(m_sounds, [](const auto &x) { return !x.second->clip.edits.empty(); }); }
    m_changed();
}

Store::Stats Store::stats() const {
    std::lock_guard g(m_lock);
    Stats s = m_stats;
    s.quiet = !m_filmsBusy && !m_soundsBusy && m_shots.empty() && m_open.empty() && m_parts.empty() && m_whole.empty();
    return s;
}

// ---------------------------------------------------------------- что нужно рисованию

void Store::begin(ID3D11Device *shown) {
    std::lock_guard g(m_lock);
    ++m_tick;
    m_askedShots.clear(); m_askedOpen.clear(); m_askedParts.clear(); m_askedWhole.clear();
    if (m_card || !shown) return;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> a;
    DXGI_ADAPTER_DESC d{};
    if (SUCCEEDED(shown->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&a)) && SUCCEEDED(a->GetDesc(&d))) m_card = d.AdapterLuid;
}

void Store::end() {
    {
        std::lock_guard g(m_lock);
        m_shots.swap(m_askedShots);
        m_open.swap(m_askedOpen);
        m_parts.swap(m_askedParts);
        m_whole.swap(m_askedWhole);
        trim();
    }
    m_wakeFilms.notify_all();
    m_wakeSounds.notify_all();
}

void Store::trim() {
    std::size_t all = 0;
    for (const auto &[path, f] : m_films) all += f->have.size();
    if (all > kPictures) {
        std::vector<std::uint64_t> ages;
        for (const auto &[path, f] : m_films) for (const auto &[i, t] : f->used) ages.push_back(t);
        std::nth_element(ages.begin(), ages.begin() + std::ptrdiff_t(all / 4), ages.end());
        const std::uint64_t old = std::min(ages[all / 4], m_tick - 1);
        for (auto &[path, f] : m_films) std::erase_if(f->have, [&](const auto &x) { if (f->used[x.first] > old) return false; f->used.erase(x.first); return true; });
    }
    all = 0;
    for (const auto &[key, s] : m_sounds) all += s->blocks.size();
    if (all > kBlocks)
        for (auto &[key, s] : m_sounds) std::erase_if(s->blocks, [&](const auto &x) { if (s->used[x.first] + 60 > m_tick) return false; s->used.erase(x.first); return true; });
}

double Store::shape(const core::Media &m) {
    std::lock_guard g(m_lock);
    if (m_closed) return 0;
    auto &f = m_films[m.path];
    if (!f) { f = std::make_shared<Film>(); f->path = m.path; }
    if (!f->open && !f->bad) m_askedOpen.push_back(f);
    return f->shape;
}

engine::Strips::PicturePtr Store::picture(const core::Media &m, std::int64_t time, std::int64_t step) {
    std::lock_guard g(m_lock);
    const auto at = m_films.find(m.path);
    if (at == m_films.end() || !at->second->open) return {};
    Film &f = *at->second;
    int want = 0;
    if (f.index && f.index->size() > 1) {
        const int count = f.index->size();
        const double one = double(f.index->duration()) / count;
        // Шаг — степень двойки кадров: при смене масштаба половина миниатюр уже готова
        int by = 1;
        while (by < count && by * 2 * one <= double(step)) by *= 2;
        want = std::clamp(f.index->at(time), 0, count - 1) / by * by;
    }
    PicturePtr r;
    const auto i = f.have.lower_bound(want);
    if (i != f.have.end() && i->first == want) { f.used[want] = m_tick; return i->second; }
    if (!f.failed.contains(want)) m_askedShots.push_back({at->second, want});
    // Ближайшая готовая с любой стороны
    if (i != f.have.end()) { r = i->second; f.used[i->first] = m_tick; }
    if (i != f.have.begin()) if (const auto p = std::prev(i); !r || want - p->first <= i->first - want) { r = p->second; f.used[p->first] = m_tick; }
    return r;
}

// У отделённого голоса прежний звук вокруг не показывается: там тишина
static bool lone(const core::Clip &c) { const core::EditStep *s = core::splitOf(c.edits); return s && s->voice; }

std::string Store::soundKey(const core::Media &m, const core::Clip &c) {
    const int stream = c.edits.empty() ? c.stream : c.edits[0].stream;
    const bool center = (c.edits.empty() ? c.channels : c.edits[0].channels) == core::Channels::Center;
    return m.path + "|" + std::to_string(stream) + (center ? "|c" : "|") + (c.edits.empty() ? std::string() : "|" + core::editsKey(m, c.edits));
}

Store::SoundPtr Store::soundOf(const core::Media &m, const core::Clip &c) {
    auto &s = m_sounds[soundKey(m, c)];
    if (!s) {
        s = std::make_shared<Sound>();
        s->media = m;
        s->clip = c;
        s->key = soundKey(m, c);
    }
    // После разового эффекта сначала показывается исходная волна
    if (!s->whole && !c.edits.empty() && !lone(c)) {
        core::Clip raw = c;
        raw.stream = c.edits[0].stream;
        raw.channels = c.edits[0].channels;
        raw.edits.clear();
        const SoundPtr r = soundOf(m, raw);
        if (r->done) s->whole = r->whole;
        else if (!r->bad) m_askedWhole.push_back(r);
        return s;
    }
    return s;
}

engine::Strips::WavePtr Store::wave(const core::Media &m, const core::Clip &c) {
    std::lock_guard g(m_lock);
    if (m_closed) return {};
    const SoundPtr s = soundOf(m, c);
    if (!s->done && !s->bad && (c.edits.empty() || s->whole || lone(c))) m_askedWhole.push_back(s);
    return s->whole;
}

engine::Strips::WavePtr Store::block(const core::Media &m, const core::Clip &c, std::int64_t number) {
    std::lock_guard g(m_lock);
    if (m_closed) return {};
    const SoundPtr s = soundOf(m, c);
    s->used[number] = m_tick;
    const auto i = s->blocks.find(number);
    if (i != s->blocks.end()) return i->second;
    if (!s->bad) m_askedParts.push_back({s, number});
    return {};
}

fs::path Store::fileFor(const std::string &path, const std::string &more, const wchar_t *end) const {
    fs::path folder;
    { std::lock_guard g(m_lock); folder = m_folder; }
    const std::string stamp = folder.empty() ? std::string() : stampOf(core::toUtf8(core::realPath(path)));
    if (stamp.empty()) return {};
    fs::path r = folder / core::quickHash(path + " " + stamp + " " + more);
    r += end;
    return r;
}

// ---------------------------------------------------------------- миниатюры

void Store::films(std::stop_token stop) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    Jpeg jpeg;
    Maker maker;
    struct Open { std::string path; std::unique_ptr<media::Reader> reader; };
    std::deque<Open> readers;
    int turn = 0;
    while (!stop.stop_requested()) {
        FilmPtr opening;
        Shot shot;
        std::optional<LUID> card;
        {
            std::unique_lock g(m_lock);
            m_filmsBusy = false;
            const auto work = [&] { return m_turn != turn || !m_open.empty() || !m_shots.empty(); };
            if (!m_wakeFilms.wait_for(g, stop, std::chrono::milliseconds(int(kRest)), work)) {
                if (stop.stop_requested()) return;
                g.unlock();
                readers.clear();               // без дела чужие файлы не держим
                continue;
            }
            if (m_turn != turn) { turn = m_turn; g.unlock(); readers.clear(); continue; }
            card = m_card;
            if (!m_open.empty()) { opening = m_open.front(); m_open.erase(m_open.begin()); }
            else { shot = m_shots.front(); m_shots.erase(m_shots.begin()); if (shot.film->have.contains(shot.frame) || shot.film->failed.contains(shot.frame)) continue; }
            m_filmsBusy = true;
        }
        const FilmPtr film = opening ? opening : shot.film;
        const fs::path file = core::realPath(film->path);
        const auto reader = [&]() -> media::Reader * {
            const auto i = std::find_if(readers.begin(), readers.end(), [&](const Open &o) { return o.path == film->path; });
            if (i != readers.end()) return i->reader.get();
            auto r = std::make_unique<media::Reader>();
            if (!card || !maker.make(*card) || r->open(file, maker.device.Get(), -1, true) != media::Fail::None) return nullptr;
            if (film->index) r->setIndex(film->index);
            if (readers.size() >= std::size_t(kReaders)) readers.pop_front();
            readers.push_back({film->path, std::move(r)});
            return readers.back().reader.get();
        };
        if (opening) {
            if (film->open || film->bad) continue;
            const auto index = m_indexes->get(file, stop);
            double shape = 0;
            if (index) if (const media::Reader *r = reader()) shape = double(std::max(1, r->info().showWidth)) / std::max(1, r->info().showHeight);
            if (stop.stop_requested()) return;
            film->disk = fileFor(film->path, "", L".mini");
            if (std::ifstream in(film->disk, std::ios::binary); in) {
                char mark[8]{};
                in.read(mark, 8);
                if (!std::memcmp(mark, kMark, 8))
                    for (std::int32_t head[2]; in.read(reinterpret_cast<char *>(head), 8) && head[1] > 0 && head[1] < 1 << 20; in.seekg(head[1], std::ios::cur)) film->saved[head[0]] = {std::uint64_t(in.tellg()), head[1]};
            }
            {
                std::lock_guard g(m_lock);
                film->index = index;
                film->shape = shape;
                film->bad = shape <= 0;
                film->open = shape > 0;
            }
            if (shape > 0) { std::erase_if(readers, [&](const Open &o) { return o.path == film->path; }); m_changed(); }
            continue;
        }
        PicturePtr p;
        bool fromDisk = false;
        if (const auto s = film->saved.find(shot.frame); s != film->saved.end()) {
            std::ifstream in(film->disk, std::ios::binary);
            std::string data(std::size_t(s->second.second), '\0');
            if (in.seekg(std::streamoff(s->second.first)) && in.read(data.data(), std::streamsize(data.size()))) p = jpeg.unpack(data);
            if (p) fromDisk = true;
            else film->saved.erase(shot.frame);
        }
        if (!p) {
            // Просмотр важнее: пока он идёт, видео в стороне не читаем
            bool given = true;
            while (wait && wait() && !stop.stop_requested()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                std::lock_guard g(m_lock);
                if (m_turn != turn) { given = false; break; }
            }
            if (stop.stop_requested()) return;
            if (!given) continue;
            if (media::Reader *r = reader()) {
                // Крупным шагом хватает опорного кадра рядом: он читается сразу
                int i = shot.frame;
                if (const auto &x = film->index; x && i % 2 == 0 && i > 0) {
                    int by = 1;
                    while (i % (by * 2) == 0) by *= 2;
                    if (const int key = x->find(x->key(x->keyOf(i)).pts); key >= 0 && i - key < by / 2) i = key;
                }
                if (const media::Frame f = r->read(i, stop); f) p = maker.shrink(f, r->info());
            }
            if (stop.stop_requested()) return;
            if (p) {
                std::string data;
                if (!film->disk.empty() && jpeg.pack(*p, data)) {
                    std::function<void()> make;
                    { std::lock_guard g(m_lock); make = m_make; }
                    std::error_code ec;
                    const bool fresh = !fs::exists(film->disk, ec);
                    if (fresh && make) make();
                    std::ofstream o(film->disk, std::ios::binary | std::ios::app);
                    if (fresh) o.write(kMark, 8);
                    const std::int32_t head[2] = {shot.frame, std::int32_t(data.size())};
                    o.write(reinterpret_cast<const char *>(head), 8);
                    const auto place = std::uint64_t(o.tellp());
                    if (o.write(data.data(), std::streamsize(data.size())) && o.flush()) film->saved[shot.frame] = {place, head[1]};
                }
            }
        }
        {
            std::lock_guard g(m_lock);
            if (p) { film->have[shot.frame] = p; film->used[shot.frame] = m_tick; ++(fromDisk ? m_stats.loaded : m_stats.read); }
            else film->failed.insert(shot.frame);
        }
        if (p) m_changed();
    }
}

// ---------------------------------------------------------------- волна

bool Store::serve(std::stop_token stop) {
    bool any = false;
    std::string last;
    std::optional<sound::ClipFile> file;
    for (;;) {
        Part p;
        {
            std::lock_guard g(m_lock);
            if (m_parts.empty() || stop.stop_requested()) return any;
            p = m_parts.front();
            m_parts.erase(m_parts.begin());
            if (p.sound->blocks.contains(p.number)) continue;
        }
        bool good = last == p.sound->key;
        if (!good) {
            good = file.emplace().open(p.sound->media, p.sound->clip, m_edits, false);
            last = good ? p.sound->key : std::string();
        }
        if (!good) { std::lock_guard g(m_lock); p.sound->bad = true; continue; }
        std::vector<float> s(std::size_t(kBlock) * 2);
        file->read(p.number * kBlock, s.data(), kBlock);
        auto w = std::make_shared<core::Wave>(kBlock, 1);
        w->put(0, s.data(), kBlock);
        w->setReady(kBlock);
        { std::lock_guard g(m_lock); p.sound->blocks[p.number] = std::move(w); ++m_stats.blocks; }
        any = true;
        m_changed();
    }
}

void Store::count(const SoundPtr &s, std::stop_token stop) {
    int turn;
    WavePtr before;
    { std::lock_guard g(m_lock); if (s->done || s->bad) return; turn = m_turn; before = s->whole; }
    const bool raw = s->clip.edits.empty();
    const std::int64_t samples = s->media.duration / media::kFlicksPerSample;
    const auto finish = [&](WavePtr w, bool done) {
        { std::lock_guard g(m_lock); s->whole = std::move(w); s->done = done; s->bad = done && !s->whole; m_stats.waves += done; }
        m_changed();
    };
    const fs::path disk = raw ? fileFor(s->media.path, s->key, L".volna") : fs::path();
    if (std::string data; !disk.empty() && core::readFile(disk, data) == core::Error::None) {
        auto w = std::make_shared<core::Wave>();
        if (core::Wave::load(data, *w) && w->samples() == samples && w->ready() == samples) return finish(std::move(w), true);
    }
    sound::ClipFile file;
    if (samples <= 0 || !file.open(s->media, s->clip, m_edits, false)) return finish(raw ? WavePtr() : before, true);
    core::Wave w = !raw && before ? *before : core::Wave(samples, 256);
    std::int64_t from = 0, to = samples;
    if (!raw) {                                // меняется только то место, где эффект
        const core::Span h = core::heardOf(s->clip);
        from = std::clamp<std::int64_t>(h.from, 0, samples) / 256 * 256;
        to = std::clamp<std::int64_t>(h.to, 0, samples);
    }
    constexpr int kPart = 1 << 16;
    std::vector<float> part(std::size_t(kPart) * 2);
    double told = engine::nowMs() - 200;
    for (std::int64_t at = from; at < to; at += kPart) {
        serve(stop);
        {
            std::lock_guard g(m_lock);
            // Клип ушёл с экрана — досчитаем, когда вернётся; но начатое больше чем наполовину — до конца
            if (stop.stop_requested() || m_turn != turn) return;
        }
        const int n = int(std::min<std::int64_t>(kPart, to - at));
        file.read(at, part.data(), n);
        w.put(at, part.data(), n);
        if (raw) w.setReady(at + n);
        if (const double now = engine::nowMs(); now - told > 250) { told = now; finish(std::make_shared<core::Wave>(w), false); }
    }
    w.setReady(samples);
    finish(std::make_shared<core::Wave>(w), true);
    if (disk.empty()) return;
    std::function<void()> make;
    { std::lock_guard g(m_lock); make = m_make; }
    if (make) make();
    core::writeFile(disk, w.save());           // не записалось — посчитаем в другой раз
}

void Store::sounds(std::stop_token stop) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    while (!stop.stop_requested()) {
        SoundPtr s;
        {
            std::unique_lock g(m_lock);
            m_soundsBusy = false;
            if (!m_wakeSounds.wait(g, stop, [&] { return !m_parts.empty() || !m_whole.empty(); })) return;
            m_soundsBusy = true;
            if (m_parts.empty()) { s = m_whole.front(); m_whole.erase(m_whole.begin()); }
        }
        if (s) count(s, stop);
        else serve(stop);
    }
}

}  // namespace strips
