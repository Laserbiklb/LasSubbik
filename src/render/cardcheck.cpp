#include "cardcheck.h"
#include "baker.h"
#include "cuestyle.h"
#include "effect.h"
#include "failure.h"
#include "film.h"
#include "mask.h"
#include "reader.h"
#include "sequence.h"
#include "stage.h"
#include "tracks.h"
extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixdesc.h>
}
#include <dxgi1_6.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>

using namespace core;
namespace fs = std::filesystem;
template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;

namespace render {
namespace {
constexpr int kW = 1280, kH = 720, kFrames = 30;

bool device(const LUID *card, ComPtr<ID3D11Device> &d, ComPtr<ID3D11DeviceContext> &c) {
    if (card) return player::quietDevice(*card, d, c);
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &d, nullptr, &c))) return false;
    ComPtr<ID3D11Multithread> m;
    if (SUCCEEDED(c.As(&m))) m->SetMultithreadProtected(TRUE);
    return true;
}
std::string utf8(const wchar_t *w) { return toUtf8(fs::path(w)); }

// Яркость кадра по точкам, 0–255
std::vector<float> luma(const media::Frame &f, int w, int h) {
    std::vector<float> r;
    const AVFrame *v = f ? f.av() : nullptr;
    if (!v || v->width < w || v->height < h) return r;
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(AVPixelFormat(v->format));
    if (!d || d->flags & AV_PIX_FMT_FLAG_RGB) return r;
    const int depth = d->comp[0].depth, shift = d->comp[0].shift;
    r.reserve(std::size_t(w) * std::size_t(h));
    for (int y = 0; y < h; ++y) {
        const std::uint8_t *row = v->data[0] + std::ptrdiff_t(y) * v->linesize[0];
        for (int x = 0; x < w; ++x) r.push_back(depth > 8 ? float(reinterpret_cast<const std::uint16_t *>(row)[x] >> shift) / float(1 << (depth - 8)) : float(row[x]));
    }
    return r;
}
std::vector<std::vector<float>> film(const fs::path &file, ID3D11Device *card, bool &onCard) {
    std::vector<std::vector<float>> r;
    auto x = std::make_shared<FrameIndex>();
    media::Reader reader;
    if (media::indexFile(file, *x) != media::Fail::None || reader.open(file, card) != media::Fail::None) return r;
    reader.setIndex(x);
    for (const int i : {0, kFrames / 2, kFrames - 1}) if (i < x->size()) r.push_back(luma(reader.read(i).toCpu(), kW, kH));
    onCard = reader.onGpu();                               // видно только после первого кадра
    return r;
}
// Среднее отличие яркости двух кадров
double apart(const std::vector<float> &a, const std::vector<float> &b) {
    if (a.empty() || a.size() != b.size()) return 255;
    double sum = 0;
    for (std::size_t i = 0; i < a.size(); ++i) sum += std::abs(a[i] - b[i]);
    return sum / double(a.size());
}
}  // namespace

bool CardResult::good() const { return std::none_of(parts.begin(), parts.end(), [](const CardPartResult &p) { return p.says == CardSays::Differs; }); }

bool cardPicture(const fs::path &to) {
    // Плавные переходы, чистые цвета, тонкие линии и круги
    const int w = 960, h = 540;
    std::string s(54, '\0');
    const auto put = [&](std::size_t at, std::uint32_t v, int n) { for (int i = 0; i < n; ++i) s[at + std::size_t(i)] = char(v >> (8 * i) & 255); };
    s[0] = 'B'; s[1] = 'M';
    put(2, std::uint32_t(54 + w * h * 3), 4); put(10, 54, 4); put(14, 40, 4); put(18, std::uint32_t(w), 4); put(22, std::uint32_t(h), 4); put(26, 1, 2); put(28, 24, 2);
    static constexpr std::array<std::array<int, 3>, 8> kBars{{{255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0}, {255, 0, 255}, {255, 0, 0}, {0, 0, 255}, {16, 16, 16}}};
    for (int y = h - 1; y >= 0; --y) for (int x = 0; x < w; ++x) {
        std::array<int, 3> c;
        if (y < h / 3) c = {x * 255 / (w - 1), y * 255 / (h / 3), 255 - x * 255 / (w - 1)};
        else if (y < h * 2 / 3) c = kBars[std::size_t(x * 8 / w)];
        else { const double d = std::hypot(x - w / 2., y - h * 5 / 6.); const int v = x < w / 4 ? (x / 2 % 2) * 255 : int(127.5 + 127.5 * std::cos(d * d / 900)); c = {v, v, v}; }
        for (int k = 2; k >= 0; --k) s += char(c[std::size_t(k)]);
    }
    std::ofstream f(to, std::ios::binary);
    f.write(s.data(), std::streamsize(s.size()));
    return bool(f);
}

Project cardScene(CardPart part, const fs::path &picture) {
    Project p;
    ProjectSettings set = *p.settings();
    set.width = kW; set.height = kH; set.fpsNum = 30; set.fpsDen = 1;
    p.put(set);
    const Grid g(p);
    const std::int64_t length = g.time(kFrames);
    const auto lane = [&](std::uint64_t n, TrackType t, double order) { Track x; x.id = {1, n}; x.type = int(t); x.order = order; p.put(x); return x.id; };
    const Id low = lane(1, TrackType::Video, 0), high = lane(2, TrackType::Image, -1);
    Media m; m.id = {2, 1}; m.type = int(MediaType::Image); m.path = toUtf8(picture); p.put(m);
    Clip c; c.id = {3, 1}; c.track = low; c.media = m.id; c.length = length;
    if (part == CardPart::Picture) {
        Effect color = usualEffect(EffectType::Color), blur = usualEffect(EffectType::Blur), sharp = usualEffect(EffectType::Sharpen);
        color.id = 1; color.v[0] = 15; color.v[1] = 20;
        sharp.id = 2;
        blur.id = 1;
        c.effects = {color, sharp};
        Clip d = c; d.id = {3, 2}; d.track = high; d.size = .5; d.turn = 17; d.opacity = .7; d.x = .18; d.effects = {blur};
        p.put(d);
    }
    p.put(c);
    if (part == CardPart::Letters) {
        const Id subs = lane(3, TrackType::Subs, -2);
        const auto cue = [&](std::uint64_t n, const char *text, const std::function<void(CueStyle &)> &f) { Cue q; q.id = {5, n}; q.track = subs; q.end = length; q.text = text; CueStyle s; f(s); q.style = toJson(s); p.put(q); };
        cue(1, "Проверка букв: АаЁё 123", [](CueStyle &s) { s.size = 90; s.offset = 80; s.shadowBlur = 8; s.shadowShift = 8; s.second.on = true; s.second.width = 6; s.second.color = "#2b6fe8"; });
        cue(2, "Градиент и сияние", [](CueStyle &s) { s.edge = CueStyle::Center; s.size = 110; s.gradient.on = true; s.gradient.dots = {{"#ffd400", 0}, {"#ff3b8a", 1}}; s.glow = true; s.glowColor = "#ffffff"; s.innerShadow = true; });
        cue(3, "Изгиб и поворот", [](CueStyle &s) { s.edge = CueStyle::Top; s.size = 80; s.turn = -6; s.bend = 1; s.bevel = true; s.box = true; });
    }
    if (part == CardPart::Masks) {
        const Id masks = lane(4, TrackType::Mask, -3), draws = lane(5, TrackType::Drawing, -4);
        const auto mask = [&](std::uint64_t n, const std::function<void(MaskLook &)> &f) { Mask x; x.id = {6, n}; x.track = masks; x.end = length; MaskLook l; f(l); setLook(x, l); p.put(x); };
        mask(1, [](MaskLook &l) { l.middle = {.25, .3}; l.size = {.3, .4}; l.strength = 40; l.turn = 12; });
        mask(2, [](MaskLook &l) { l.form = MaskForm::Oval; l.middle = {.7, .35}; l.size = {.3, .4}; l.way = MaskWay::Color; l.color = "#1f7a5c"; l.soft = 30; });
        Drawing d; d.id = {7, 1}; d.track = draws; d.end = length;
        Stroke s; s.color = "#e5484dcc"; s.width = 18;
        for (int i = 0; i <= 60; ++i) s.dots.push_back({.1 + .8 * i / 60, .75 + .12 * std::sin(i / 60. * 4 * std::numbers::pi), .4 + .6 * i / 60});
        d.strokes = std::make_shared<const Strokes>(Strokes{s});
        p.put(d);
    }
    return p;
}

Shot cardShot(const Project &p, const LUID *card, const fs::path &, std::stop_token stop) {
    Shot r;
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> c;
    if (!device(card, d, c)) return r;
    player::Indexes indexes;
    player::Stage stage(indexes);
    stage.setFilm({renderFrame(RenderSize::Project, kW, kH), Grid(p), false}, true);
    stage.setProject(p);
    engine::Composer::Image image;
    try {
        for (const double end = engine::nowMs() + 30000; !stop.stop_requested() && engine::nowMs() < end; Sleep(4)) {
            if (!stage.film(d.Get(), c.Get(), kFrames / 2, image)) continue;
            r.dots = stage.composer()->read(image);
            r.w = kW; r.h = kH;
            break;
        }
    } catch (const std::exception &) { r = {}; }                       // видеокарта сбросилась посреди кадра
    stage.lost();
    return r;
}

CardPartResult compare(CardPart part, const Shot &a, const Shot &b) {
    CardPartResult r;
    r.part = part;
    if (!a || !b || a.dots.size() != b.dots.size()) { r.says = CardSays::Differs; r.off = 255; r.far_ = 100; r.why = !a ? "видеокарта не нарисовала кадр" : "нет образца"; return r; }
    double sum = 0;
    std::size_t far_ = 0, all = 0;
    for (std::size_t i = 0; i < a.dots.size(); i += 4, ++all) {
        double worst = 0;
        for (std::size_t k = 0; k < 3; ++k) {
            const double e = std::abs(std::clamp(double(a.dots[i + k]), 0., 1.) - std::clamp(double(b.dots[i + k]), 0., 1.)) * 255;
            sum += std::isfinite(a.dots[i + k]) ? e : 255;
            worst = std::max(worst, std::isfinite(a.dots[i + k]) ? e : 255);
        }
        far_ += worst > 4;
    }
    r.off = sum / double(all * 3);
    r.far_ = double(far_) * 100 / double(all);
    // Края букв и линий у видеокарт сглажены чуть по-разному — на это и доля; сдвиг или другой цвет её перекроет
    if (r.off > 1 || r.far_ > .5) r.says = CardSays::Differs;
    return r;
}

std::vector<CardResult> checkCards(const fs::path &temp, const std::function<void(double)> &progress, std::stop_token stop) {
    std::vector<CardResult> out;
    std::error_code ec;
    fs::create_directories(temp, ec);
    const fs::path picture = temp / "proba.bmp", movie = temp / "proba.mp4";
    struct Away { const fs::path a, b; ~Away() { std::error_code e; fs::remove(a, e); fs::remove(b, e); } } away{picture, movie};
    std::vector<DXGI_ADAPTER_DESC1> cards;
    ComPtr<IDXGIFactory6> f;
    if (SUCCEEDED(CreateDXGIFactory2(0, IID_PPV_ARGS(&f)))) {
        ComPtr<IDXGIAdapter1> a;
        for (UINT i = 0; f->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_ADAPTER_DESC1 d;
            if (a && SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) cards.push_back(d);
            a.Reset();
        }
    }
    if (cards.empty() || !cardPicture(picture)) return out;
    const double steps = 3 + double(cards.size()) * kCardParts;
    double done = 0;
    const auto step = [&] { if (progress) progress(++done / steps); };
    constexpr CardPart kDrawn[] = {CardPart::Picture, CardPart::Letters, CardPart::Masks};
    std::vector<Shot> samples;
    for (const CardPart p : kDrawn) { if (stop.stop_requested()) return {}; samples.push_back(cardShot(cardScene(p, picture), nullptr, temp, stop)); step(); }
    for (const DXGI_ADAPTER_DESC1 &card : cards) {
        CardResult r;
        r.card = utf8(card.Description);
        for (std::size_t i = 0; i < std::size(kDrawn); ++i) {
            if (stop.stop_requested()) return {};
            r.parts.push_back(compare(kDrawn[i], cardShot(cardScene(kDrawn[i], picture), &card.AdapterLuid, temp, stop), samples[i]));
            step();
        }
        // Ролик: сжимает видеокарта, читает процессор — и наоборот
        CardPartResult write, read;
        write.part = CardPart::Write; read.part = CardPart::Read;
        write.says = read.says = CardSays::Cannot;
        ComPtr<ID3D11Device> d;
        ComPtr<ID3D11DeviceContext> c;
        const Project p = cardScene(CardPart::Write, picture);
        if (stop.stop_requested()) return {};
        if (device(&card.AdapterLuid, d, c)) {
            player::Indexes indexes;
            FilmJob j;
            j.project = p;
            j.setup.size = RenderSize::Project;
            j.setup.codec = RenderCodec::H264;
            j.frame = renderFrame(RenderSize::Project, kW, kH);
            j.clock = renderClock(p, j.setup, renderWhole(p));
            j.to = movie;
            j.indexes = &indexes;
            j.device = d.Get();
            j.context = c.Get();
            const FilmResult made = makeFilm(j, stop);
            if (made.fail == FilmFail::None) {
                bool on = false;
                const auto plain = film(movie, nullptr, on), fast = film(movie, d.Get(), on);
                // Образец — тот же кадр до сжатия: яркость по BT.709
                const Shot sample = cardShot(p, nullptr, temp, stop);
                std::vector<float> want;
                for (std::size_t i = 0; i + 3 < sample.dots.size(); i += 4) want.push_back(float(16 + 219 * (.2126 * std::clamp(sample.dots[i], 0.f, 1.f) + .7152 * std::clamp(sample.dots[i + 1], 0.f, 1.f) + .0722 * std::clamp(sample.dots[i + 2], 0.f, 1.f))));
                write.says = CardSays::Same;
                for (const auto &x : plain) write.off = std::max(write.off, apart(x, want));
                if (plain.size() != 3 || write.off > 4) write.says = CardSays::Differs;
                write.why = made.encoder;
                if (on) {
                    read.says = CardSays::Same;
                    for (std::size_t i = 0; i < plain.size(); ++i) read.off = std::max(read.off, i < fast.size() ? apart(fast[i], plain[i]) : 255);
                    if (read.off > 1) read.says = CardSays::Differs;
                }
            } else if (made.fail != FilmFail::NoMaker && made.fail != FilmFail::Stopped) { write.says = CardSays::Differs; write.off = 255; write.why = made.encoder + " " + made.detail; }
        }
        if (stop.stop_requested()) return {};
        r.parts.push_back(write); step();
        r.parts.push_back(read); step();
        out.push_back(std::move(r));
    }
    return out;
}

}  // namespace render
