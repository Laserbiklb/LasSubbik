#include "reader.h"
#include "files.h"
#include <d3d11_4.h>  // до FFmpeg: он включает его внутри extern "C"
#include "ff.h"
extern "C" {
#include <libavutil/display.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/pixdesc.h>
}
#include <algorithm>
#include <cmath>

#include <wrl/client.h>

namespace media {
namespace {
using Microsoft::WRL::ComPtr;

int videoStream(const AVFormatContext *f, int which) {
    if (which >= 0) {
        for (unsigned i = 0; i < f->nb_streams; ++i) if (f->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && !which--) return int(i);
        return -1;
    }
    const int i = av_find_best_stream(const_cast<AVFormatContext *>(f), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    // Обложка песни — не видео
    return i >= 0 && f->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC ? -1 : i;
}
std::int64_t zeroOf(const AVFormatContext *f, const AVStream *s) {
    return f->start_time == AV_NOPTS_VALUE ? (s->start_time == AV_NOPTS_VALUE ? 0 : s->start_time)
                                           : av_rescale_q(f->start_time, AVRational{1, AV_TIME_BASE}, s->time_base);
}
std::string tag(const AVDictionary *d, const char *k) {
    const AVDictionaryEntry *e = av_dict_get(d, k, nullptr, 0);
    return e ? e->value : "";
}
bool isStill(const AVFormatContext *f) {
    const std::string n = f->iformat->name;
    return (n == "image2" || n.ends_with("_pipe")) && f->nb_streams == 1 && n != "gif_pipe";
}
}  // namespace

Matrix guessMatrix(int w, int h) { return w >= 1280 || h > 576 ? Matrix::Bt709 : Matrix::Bt601; }

Frame::Frame(AVFrame *f, std::shared_ptr<std::atomic<int>> live) {
    if (live) ++*live;
    m_f = {f, [live](AVFrame *p) { av_frame_free(&p); if (live) --*live; }};
}
bool Frame::onGpu() const { return m_f && m_f->format == AV_PIX_FMT_D3D11; }
Frame Frame::toCpu() const {
    if (!onGpu()) return *this;
    FramePtr f(av_frame_alloc());
    if (!f || av_hwframe_transfer_data(f.get(), m_f.get(), 0) < 0) return {};
    av_frame_copy_props(f.get(), m_f.get());
    Frame r(f.release());
    r.index = index;
    r.damaged = damaged;
    return r;
}

std::size_t Frame::bytes() const {
    if (!m_f) return 0;
    if (!onGpu()) { std::size_t n = 0; for (const AVBufferRef *b : m_f->buf) if (b) n += b->size; return n; }
    D3D11_TEXTURE2D_DESC d;
    reinterpret_cast<ID3D11Texture2D *>(m_f->data[0])->GetDesc(&d);
    return std::size_t(d.Width) * d.Height * 3 / 2 * (d.Format == DXGI_FORMAT_NV12 ? 1 : 2);
}
Spare::~Spare() { clear(); }
void Spare::clear() {
    std::vector<ID3D11Texture2D *> old;
    { std::lock_guard g(lock); old.swap(list); }
    for (auto *t : old) t->Release();
}
ID3D11Texture2D *Spare::take(const D3D11_TEXTURE2D_DESC &d) {
    std::lock_guard g(lock);
    for (auto i = list.begin(); i != list.end(); ++i) {
        D3D11_TEXTURE2D_DESC x;
        (*i)->GetDesc(&x);
        if (x.Width != d.Width || x.Height != d.Height || x.Format != d.Format) continue;
        auto *t = *i;
        list.erase(i);
        return t;
    }
    return nullptr;
}
void Spare::give(ID3D11Texture2D *t) {
    { std::lock_guard g(lock); if (list.size() < kMost) { list.push_back(t); return; } }
    t->Release();
}

Frame Frame::own(const std::shared_ptr<Spare> &spare) const {
    if (mine) return *this;
    if (!onGpu()) { Frame r = *this; r.mine = true; return r; }
    auto *from = reinterpret_cast<ID3D11Texture2D *>(m_f->data[0]);
    D3D11_TEXTURE2D_DESC d;
    from->GetDesc(&d);
    d.ArraySize = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    d.CPUAccessFlags = d.MiscFlags = 0;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> to;
    from->GetDevice(&device);
    device->GetImmediateContext(&context);     // защищён от одновременных вызовов: см. Reader::open
    if (spare) to.Attach(spare->take(d));
    if (!to && FAILED(device->CreateTexture2D(&d, nullptr, &to))) return {};
    context->CopySubresourceRegion(to.Get(), 0, 0, 0, 0, from, UINT(reinterpret_cast<std::intptr_t>(m_f->data[1])), nullptr);
    context->Flush();                          // иначе декодер ждёт этот кадр: на паузе экран очередь не подтолкнёт
    FramePtr f(av_frame_alloc());
    if (!f || av_frame_copy_props(f.get(), m_f.get()) < 0) return {};
    f->format = AV_PIX_FMT_D3D11;
    f->width = m_f->width;
    f->height = m_f->height;
    auto keep = std::make_unique<std::shared_ptr<Spare>>(spare);
    f->buf[0] = av_buffer_create(reinterpret_cast<std::uint8_t *>(to.Get()), 1, [](void *o, std::uint8_t *p) {
        const std::unique_ptr<std::shared_ptr<Spare>> s(static_cast<std::shared_ptr<Spare> *>(o));
        auto *t = reinterpret_cast<ID3D11Texture2D *>(p);
        if (*s) (*s)->give(t); else t->Release();
    }, keep.get(), 0);
    if (!f->buf[0]) return {};
    keep.release();
    f->data[0] = reinterpret_cast<std::uint8_t *>(to.Detach());
    Frame r(f.release());
    r.index = index;
    r.damaged = damaged;
    r.mine = true;
    if (mask) if (const Frame m = mask->own(spare)) r.mask = std::make_shared<const Frame>(m); else return {};
    return r;
}

// Обычное чтение не даёт стереть файл, пока он открыт; лёгкие копии держать нельзя: это кэш
struct Loose {
    HANDLE file = INVALID_HANDLE_VALUE;
    AVIOContext *io = nullptr;
    ~Loose() { if (io) { av_freep(&io->buffer); avio_context_free(&io); } if (file != INVALID_HANDLE_VALUE) CloseHandle(file); }
    bool open(const std::filesystem::path &p) {
        file = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        auto *buffer = static_cast<unsigned char *>(av_malloc(1 << 16));
        io = buffer ? avio_alloc_context(buffer, 1 << 16, 0, this, read, nullptr, seek) : nullptr;
        if (!io) av_free(buffer);
        return io;
    }
    static int read(void *p, std::uint8_t *to, int n) {
        DWORD got = 0;
        if (!ReadFile(static_cast<Loose *>(p)->file, to, DWORD(n), &got, nullptr)) return AVERROR(EIO);
        return got ? int(got) : AVERROR_EOF;
    }
    static std::int64_t seek(void *p, std::int64_t to, int how) {
        LARGE_INTEGER a, r;
        if (how & AVSEEK_SIZE) return GetFileSizeEx(static_cast<Loose *>(p)->file, &r) ? r.QuadPart : AVERROR(EIO);
        a.QuadPart = to;
        how &= ~AVSEEK_FORCE;
        return SetFilePointerEx(static_cast<Loose *>(p)->file, a, &r, how == SEEK_CUR ? FILE_CURRENT : how == SEEK_END ? FILE_END : FILE_BEGIN) ? r.QuadPart : AVERROR(EIO);
    }
};

struct Reader::Impl {
    Loose own;                         // раньше format: закрывается после него
    std::filesystem::path file;
    ComPtr<ID3D11Device> device;
    FormatPtr format;
    CodecPtr codec;
    PacketPtr packet{av_packet_alloc()};
    Info info;
    std::string said;
    int stream = -1;
    bool gpu = false, gpuFailed = false;
    std::shared_ptr<const core::FrameIndex> index;
    int count = 0, surfaces = 0;
    std::shared_ptr<std::atomic<int>> live = std::make_shared<std::atomic<int>>(0);
    bool full = false;                 // не хватило памяти
    std::intptr_t round = 1;           // номер перехода: стоит на каждом пакете и приходит с кадром

    int out = -1;                      // номер последнего отданного декодером кадра, −1 — после перехода
    std::int64_t aim = INT64_MIN;      // время нужного кадра: раньше него лишнее не раскодируем
    int from = -1;                     // с какого опорного кадра читаем
    std::int64_t sent = INT64_MIN;     // dts последнего отданного декодеру пакета
    bool drained = false, atEnd = false;
    Frame last, ahead;                 // последний отданный и прочитанный лишним
    bool searching = false;            // ищем замену испорченному кадру


    AVStream *av() const { return format->streams[stream]; }
    void describe();
    Fail openCodec(bool useGpu);
    bool seek(int key);
    bool feed(const std::stop_token &stop);
    Frame next(const std::stop_token &stop);
    static AVPixelFormat pick(AVCodecContext *c, const AVPixelFormat *list);
};

// Декодер предлагает, в каком виде отдать кадры. Берём память видеокарты, которую сразу понимает шейдер.
AVPixelFormat Reader::Impl::pick(AVCodecContext *c, const AVPixelFormat *list) {
    auto *d = static_cast<Impl *>(c->opaque);
    for (const AVPixelFormat *p = list; *p != AV_PIX_FMT_NONE; ++p) {
        if (*p != AV_PIX_FMT_D3D11 || !c->hw_device_ctx) continue;
        for (const UINT bind : {UINT(D3D11_BIND_DECODER | D3D11_BIND_SHADER_RESOURCE), UINT(D3D11_BIND_DECODER)}) {
            AVBufferRef *frames = nullptr;
            if (avcodec_get_hw_frames_parameters(c, c->hw_device_ctx, AV_PIX_FMT_D3D11, &frames) < 0) break;
            auto *f = reinterpret_cast<AVHWFramesContext *>(frames->data);
            static_cast<AVD3D11VAFramesContext *>(f->hwctx)->BindFlags = bind;
            if (f->initial_pool_size) f->initial_pool_size += kHold + 3;   // отданные наружу и свои: последний, лишний, текущий
            if (av_hwframe_ctx_init(frames) >= 0) {
                av_buffer_unref(&c->hw_frames_ctx);
                c->hw_frames_ctx = frames;
                d->gpu = true;
                d->surfaces = f->initial_pool_size;
                return AV_PIX_FMT_D3D11;
            }
            av_buffer_unref(&frames);
        }
    }
    d->gpu = false;
    d->gpuFailed = c->hw_device_ctx != nullptr;
    for (const AVPixelFormat *p = list; *p != AV_PIX_FMT_NONE; ++p)
        if (!(av_pix_fmt_desc_get(*p)->flags & AV_PIX_FMT_FLAG_HWACCEL)) return *p;
    return AV_PIX_FMT_NONE;
}

void Reader::Impl::describe() {
    info = {};
    info.container = format->iformat->name;
    const bool picture = isStill(format.get());        // и у ряда картинок цвет — как у картинки
    std::error_code ec;
    info.still = picture && !std::filesystem::is_directory(file, ec);
    info.comment = tag(format->metadata, "comment");
    if (format->duration != AV_NOPTS_VALUE) info.duration = flicks(format->duration, {1, AV_TIME_BASE});
    const std::int64_t zero = format->start_time == AV_NOPTS_VALUE ? 0 : format->start_time;
    for (unsigned i = 0; i < format->nb_streams; ++i) {
        const AVStream *s = format->streams[i];
        const AVCodecParameters *p = s->codecpar;
        if (p->codec_type == AVMEDIA_TYPE_SUBTITLE) {
            const AVCodecID c = p->codec_id;
            const bool text = c == AV_CODEC_ID_SUBRIP || c == AV_CODEC_ID_SRT || c == AV_CODEC_ID_TEXT || c == AV_CODEC_ID_MOV_TEXT || c == AV_CODEC_ID_WEBVTT || c == AV_CODEC_ID_ASS;
            if (text || c == AV_CODEC_ID_HDMV_PGS_SUBTITLE || c == AV_CODEC_ID_DVD_SUBTITLE || c == AV_CODEC_ID_DVB_SUBTITLE || c == AV_CODEC_ID_XSUB)
                info.subs.push_back({int(i), text, c == AV_CODEC_ID_ASS, tag(s->metadata, "language"), tag(s->metadata, "title")});
        }
        if (p->codec_type != AVMEDIA_TYPE_AUDIO) continue;
        AudioTrack a;
        a.stream = int(i);
        a.channels = p->ch_layout.nb_channels;
        a.rate = p->sample_rate;
        a.codec = avcodec_get_name(p->codec_id);
        a.language = tag(s->metadata, "language");
        a.title = tag(s->metadata, "title");
        if (s->start_time != AV_NOPTS_VALUE) a.start = flicks(s->start_time, s->time_base) - flicks(zero, {1, AV_TIME_BASE});
        a.duration = s->duration != AV_NOPTS_VALUE ? flicks(s->duration, s->time_base) : info.duration;
        info.audio.push_back(std::move(a));
    }
    if (stream < 0) return;
    AVStream *s = av();
    const AVCodecParameters *p = s->codecpar;
    info.video = true;
    info.codec = avcodec_get_name(p->codec_id);
    info.width = p->width;
    info.height = p->height;
    const AVRational fps = av_guess_frame_rate(format.get(), s, nullptr);
    if (fps.num > 0 && fps.den > 0) { info.fpsNum = fps.num; info.fpsDen = fps.den; }
    const AVPixFmtDescriptor *fmt = av_pix_fmt_desc_get(AVPixelFormat(p->format));
    if (fmt) info.bits = fmt->comp[0].depth;
    // У WebM прозрачность лежит отдельно и в виде кадра не видна
    info.alpha = (fmt && fmt->flags & AV_PIX_FMT_FLAG_ALPHA) || tag(s->metadata, "alpha_mode") == "1";
    info.interlaced = p->field_order != AV_FIELD_PROGRESSIVE && p->field_order != AV_FIELD_UNKNOWN;

    Color &c = info.color;
    const bool rgb = p->color_space == AVCOL_SPC_RGB || (fmt && fmt->flags & (AV_PIX_FMT_FLAG_RGB | AV_PIX_FMT_FLAG_PAL));
    switch (p->color_space) {
    case AVCOL_SPC_BT709: c.matrix = Matrix::Bt709; break;
    case AVCOL_SPC_BT470BG: case AVCOL_SPC_SMPTE170M: case AVCOL_SPC_FCC: c.matrix = Matrix::Bt601; break;
    case AVCOL_SPC_BT2020_NCL: case AVCOL_SPC_BT2020_CL: c.matrix = Matrix::Bt2020; break;
    default: c.matrix = picture ? Matrix::Bt601 : guessMatrix(p->width, p->height);   // JPEG всегда BT.601
    }
    if (rgb) c.matrix = Matrix::Rgb;
    const std::string name = fmt ? fmt->name : "";
    c.full = rgb || p->color_range == AVCOL_RANGE_JPEG || name.starts_with("yuvj") || (picture && p->color_range == AVCOL_RANGE_UNSPECIFIED);
    c.curve = p->color_trc == AVCOL_TRC_SMPTE2084 ? Curve::Pq : p->color_trc == AVCOL_TRC_ARIB_STD_B67 ? Curve::Hlg : Curve::Sdr;
    c.wide = p->color_primaries == AVCOL_PRI_BT2020 || (p->color_primaries == AVCOL_PRI_UNSPECIFIED && c.matrix == Matrix::Bt2020);

    if (const AVPacketSideData *m = av_packet_side_data_get(p->coded_side_data, p->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX)) {
        std::int32_t v[9];
        memcpy(v, m->data, std::min(sizeof v, size_t(m->size)));
        if (double(v[0]) * v[4] - double(v[1]) * v[3] < 0) { info.mirror = true; v[0] = -v[0]; v[1] = -v[1]; }  // отражение — до поворота
        const double a = -av_display_rotation_get(v);
        if (!std::isnan(a)) info.turn = (int(std::lround(a / 90)) * 90 % 360 + 360) % 360;
    }
    const AVRational sar = av_guess_sample_aspect_ratio(format.get(), s, nullptr);
    int w = p->width, h = p->height;
    if (sar.num > 0 && sar.den > 0 && sar.num != sar.den) {      // растягиваем, а не сжимаем: точки не теряются
        if (sar.num > sar.den) w = int(av_rescale(w, sar.num, sar.den)); else h = int(av_rescale(h, sar.den, sar.num));
    }
    if (info.turn % 180) std::swap(w, h);
    info.showWidth = w;
    info.showHeight = h;
}

Fail Reader::Impl::openCodec(bool useGpu) {
    codec.reset();
    gpu = false;
    const AVCodecParameters *p = av()->codecpar;
    const AVCodec *c = nullptr;
    const bool webm = p->codec_id == AV_CODEC_ID_VP8 || p->codec_id == AV_CODEC_ID_VP9;
    if (webm && info.alpha) {          // прозрачность умеет только libvpx
        c = avcodec_find_decoder_by_name(p->codec_id == AV_CODEC_ID_VP9 ? "libvpx-vp9" : "libvpx");
        useGpu = false;
    } else if (p->codec_id == AV_CODEC_ID_AV1) c = avcodec_find_decoder_by_name(useGpu ? "av1" : "libdav1d");
    if (!c) c = avcodec_find_decoder(p->codec_id);
    if (!c) return Fail::NoDecoder;
    codec.reset(avcodec_alloc_context3(c));
    if (!codec || avcodec_parameters_to_context(codec.get(), p) < 0) return Fail::Broken;
    codec->pkt_timebase = av()->time_base;
    codec->opaque = this;
    codec->thread_count = 0;
    codec->flags |= AV_CODEC_FLAG_COPY_OPAQUE;
    if (useGpu) {
        bool can = false;
        for (int i = 0; const AVCodecHWConfig *h = avcodec_get_hw_config(c, i); ++i)
            can = can || (h->pix_fmt == AV_PIX_FMT_D3D11 && h->methods & AV_CODEC_HW_CONFIG_METHOD_HW_FRAMES_CTX);
        BufferPtr hw(can ? av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA) : nullptr);
        if (hw) {
            auto *ctx = static_cast<AVD3D11VADeviceContext *>(reinterpret_cast<AVHWDeviceContext *>(hw->data)->hwctx);
            ctx->device = device.Get();
            ctx->device->AddRef();
            // Замок тот же, что у потока видеокарты: порции команд не перемешиваются
            ComPtr<ID3D11Multithread> mt;
            if (SUCCEEDED(device.As(&mt))) {
                mt->SetMultithreadProtected(TRUE);
                ctx->lock = [](void *x) { static_cast<ID3D11Multithread *>(x)->Enter(); };
                ctx->unlock = [](void *x) { static_cast<ID3D11Multithread *>(x)->Leave(); };
                ctx->lock_ctx = mt.Get();                  // живёт вместе с устройством
            }
            if (av_hwdevice_ctx_init(hw.get()) >= 0) {
                codec->hw_device_ctx = av_buffer_ref(hw.get());
                codec->get_format = pick;
                codec->thread_count = 1;                   // считает видеокарта, потоки только добавят задержку
            }
        }
        if (!codec->hw_device_ctx) {
            gpuFailed = true;
            return openCodec(false);
        }
    }
    const int e = avcodec_open2(codec.get(), c, nullptr);
    if (e < 0) {
        said = errorText(e);
        if (useGpu) { gpuFailed = true; return openCodec(false); }
        return Fail::NoDecoder;
    }
    out = from = -1;
    sent = INT64_MIN;
    drained = atEnd = false;
    last = ahead = {};
    return Fail::None;
}

// Встаёт на опорный кадр: первым декодер получит именно его пакет
bool Reader::Impl::seek(int k) {
    const auto &key = index->key(k);
    AVStream *s = av();
    ahead = {};
    out = -1;
    drained = atEnd = false;
    sent = INT64_MIN;
    avcodec_flush_buffers(codec.get());
    ++round;
    const std::int64_t want = key.dts != AV_NOPTS_VALUE ? key.dts : key.pts;
    const auto same = [&](const AVPacket *p) { return p->pts == key.pts; };
    const auto late = [&](const AVPacket *p) { const std::int64_t d = p->dts != AV_NOPTS_VALUE ? p->dts : p->pts; return d != AV_NOPTS_VALUE && d > want; };
    // Каждый формат ищет по-своему (по времени чтения или показа), поэтому проверяем, куда попали,
    // и при промахе встаём раньше; в крайнем случае — с начала файла
    std::int64_t step = 0;
    for (int attempt = 0; attempt < 6; ++attempt) {
        const std::int64_t to = attempt == 0 ? std::max(key.pts, want) : attempt == 1 ? want : want - (step += step + av_rescale_q(1, {1, 1}, s->time_base));
        int e = info.still ? -1 : attempt < 5 ? av_seek_frame(format.get(), stream, to, AVSEEK_FLAG_BACKWARD) : -1;
        if (e < 0 && attempt < 5 && k) continue;
        // Картинку проще открыть заново: перехода у неё нет, а крупный JPG после «перехода в начало» не читался
        if (e < 0 && !info.still) e = avformat_seek_file(format.get(), stream, INT64_MIN, s->start_time == AV_NOPTS_VALUE ? 0 : s->start_time, INT64_MAX, AVSEEK_FLAG_BACKWARD);
        if (e < 0 && !info.still) e = av_seek_frame(format.get(), -1, 0, AVSEEK_FLAG_BYTE);
        if (e < 0) {                                       // файл без перехода
            FormatPtr f;
            if (openFile(file, f, nullptr) < 0) return false;
            format = std::move(f);
            s = av();
            for (unsigned i = 0; i < format->nb_streams; ++i) format->streams[i]->discard = int(i) == stream ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
        }
        for (;;) {
            av_packet_unref(packet.get());
            if (av_read_frame(format.get(), packet.get()) < 0) break;
            if (packet->stream_index != stream) continue;
            if (packet->pts == AV_NOPTS_VALUE) packet->pts = packet->dts != AV_NOPTS_VALUE ? packet->dts : key.pts;
            if (same(packet.get())) {
                from = k;
                sent = want;
                codec->skip_frame = AVDISCARD_DEFAULT;
                packet->opaque = reinterpret_cast<void *>(round);
                if (const int bad = avcodec_send_packet(codec.get(), packet.get()); bad < 0) said = errorText(bad);
                return true;
            }
            if (late(packet.get())) break;
        }
    }
    return false;
}

bool Reader::Impl::feed(const std::stop_token &stop) {
    while (!stop.stop_requested()) {
        av_packet_unref(packet.get());
        const int e = av_read_frame(format.get(), packet.get());
        if (e < 0) {
            if (atEnd) return false;
            atEnd = true;
            avcodec_send_packet(codec.get(), nullptr);
            return true;
        }
        if (packet->stream_index != stream) continue;
        if (packet->dts != AV_NOPTS_VALUE) sent = packet->dts; else if (packet->pts != AV_NOPTS_VALUE) sent = std::max(sent, packet->pts);
        packet->opaque = reinterpret_cast<void *>(round);
        // По дороге к нужному кадру те, на которые другие не опираются, можно не раскодировать
        const std::int64_t shown = packet->pts != AV_NOPTS_VALUE ? packet->pts : packet->dts;
        codec->skip_frame = shown != AV_NOPTS_VALUE && shown < aim ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
        // Испорченный пакет декодер не берёт — идём дальше, кадр останется помеченным
        if (const int bad = avcodec_send_packet(codec.get(), packet.get()); bad < 0) {
            said = errorText(bad);
            if (bad == AVERROR(ENOMEM)) { full = true; return false; }
        }
        return true;
    }
    return false;
}

Frame Reader::Impl::next(const std::stop_token &stop) {
    int errors = 0;
    for (;;) {
        FramePtr f(av_frame_alloc());
        const int e = avcodec_receive_frame(codec.get(), f.get());
        if (e == 0) {
            ++count;
            // Декодер H.265 после перехода отдаёт кадр, оставшийся от конца файла (FFmpeg 9.1): такой не наш
            if (f->opaque && f->opaque != reinterpret_cast<void *>(round)) continue;
            std::int64_t pts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
            if (index->size() == 1) pts = index->pts(0);
            const int i = index->find(pts);
            if (i < 0) continue;                           // скрытый кадр: нужен был только декодеру
            if (f->flags & AV_FRAME_FLAG_INTERLACED) info.interlaced = true;
            Frame r(f.release(), gpu ? live : nullptr);
            r.index = i;
            r.damaged = r.av()->flags & AV_FRAME_FLAG_CORRUPT || r.av()->decode_error_flags;
            return r;
        }
        if (e != AVERROR(EAGAIN)) {
            if (e == AVERROR_EOF) { drained = true; return {}; }
            said = errorText(e);
            if (e == AVERROR(ENOMEM)) { full = true; return {}; }
            if (gpu && !count) return {};                  // видеокарта взялась, но не справилась
            // Файл кончился, а в декодере ещё лежат хорошие кадры: испорченный их не отменяет
            if (atEnd && ++errors < 100 && !stop.stop_requested()) continue;
        }
        if (!feed(stop)) return {};
    }
}

Reader::Reader() : d(std::make_unique<Impl>()) { av_log_set_level(AV_LOG_QUIET); }
Reader::~Reader() = default;
const Info &Reader::info() const { return d->info; }
bool Reader::onGpu() const { return d->gpu; }
std::string Reader::decoder() const { return d->codec ? std::string(d->codec->codec->name) + (d->gpu ? ", видеокарта" : ", процессор") : ""; }
std::string Reader::detail() const { return d->said; }
int Reader::surfaces() const { return d->gpu ? d->surfaces : 0; }
int Reader::decoded() const { return d->count; }

Fail Reader::open(const std::filesystem::path &file, ID3D11Device *device, int video, bool loose) {
    d = std::make_unique<Impl>();
    d->file = file;
    d->device = device;
    if (std::error_code ec; loose && !std::filesystem::is_directory(file, ec) && !d->own.open(file)) return Fail::NotFound;
    if (const int e = openFile(file, d->format, nullptr, d->own.io); e < 0) { d->said = errorText(e); return failOf(e); }
    d->stream = videoStream(d->format.get(), video);
    d->describe();
    if (d->stream < 0) return d->info.audio.empty() ? Fail::NotMedia : Fail::NoVideo;
    for (unsigned i = 0; i < d->format->nb_streams; ++i) d->format->streams[i]->discard = int(i) == d->stream ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
    return d->openCodec(device && !d->info.still);
}

void Reader::setIndex(std::shared_ptr<const core::FrameIndex> index) {
    d->index = std::move(index);
    d->out = d->from = -1;
    d->last = d->ahead = {};
}

Frame Reader::read(int i, std::stop_token stop) {
    if (!d->codec || !d->index || i < 0 || i >= d->index->size()) return {};
    if (d->last && d->last.index == i) return d->last;
    const core::FrameIndex &x = *d->index;
    d->full = false;
    d->aim = x.pts(i);
    if (d->gpu) {
        const int own = (d->ahead ? 1 : 0) + (d->last && d->last.alone() ? 1 : 0);
        if (*d->live - own >= kHold) { d->said = "снаружи держат слишком много кадров"; return {}; }
    }
    for (int attempt = 0; attempt < 3; ++attempt) {
        // Дальше по файлу без перехода: кадр ещё впереди, а его опорный уже прочитан или вот-вот будет
        const int k = x.keyOf(i);
        const bool on = d->from >= 0 && !d->drained && i > d->out && k >= d->from &&
                        (k == d->from || i - d->out <= 2 || x.key(k).dts <= d->sent);
        Frame before;                                      // ближайший прошлый: пригодится, если нужный испорчен
        if (on && d->ahead && d->ahead.index > i) before = d->last;
        else {
            if (!on && !d->seek(k)) break;
            if (on) before = d->last;
            Frame f = std::exchange(d->ahead, {});
            for (; !stop.stop_requested(); f = {}) {
                if (!f) f = d->next(stop);
                if (!f || f.index >= i) break;
                d->out = f.index;
                before = std::move(f);
            }
            if (d->full) {                                 // следующий вызов начнёт с опорного кадра
                d->from = d->out = -1;
                d->last = d->ahead = {};
                return {};
            }
            if (stop.stop_requested()) { d->ahead = f; return {}; }
            if (!d->gpu && d->codec->hw_device_ctx) {      // видеокарта такого не читает
                if (d->openCodec(false) != Fail::None) break;
                continue;
            }
            if (f && f.index == i) { d->out = i; return d->last = f; }
            if (!f && d->gpu && !d->count) {
                d->gpuFailed = true;
                if (d->openCodec(false) != Fail::None) break;
                continue;
            }
            // Декодер кончил раньше времени: споткнулся о прошлый кадр. Нужный ещё может читаться со своего опорного
            if (!f && d->drained && d->from != k) continue;
            d->ahead = f;
        }
        // Кадра в файле нет: испорчен. Отдаём соседний, просмотр не останавливается
        if (!before && !d->searching) {
            d->searching = true;
            const Frame after = d->ahead;
            for (int j = i - 1; j >= 0 && j >= i - 8 && !before && !stop.stop_requested(); --j) before = read(j, stop);
            d->searching = false;
            if (!before) before = after;
        }
        if (!before) break;
        before.damaged = true;
        d->last = before;
        d->last.index = i;
        d->out = std::max(d->out, i);
        return d->last;
    }
    return {};
}

namespace {
// В MP4 и MOV всё о кадрах лежит в одной таблице, а сами кадры для указателя не нужны. FFmpeg же читает их с диска.
// Подставной файл: после таблицы отвечает «прочитано», не трогая диск, — часовая запись готова сразу.
struct Skipper {
    AVIOContext *in = nullptr, *io = nullptr;
    std::int64_t size = 0, at = 0;
    bool skip = false;
    ~Skipper() {
        if (io) { av_freep(&io->buffer); avio_context_free(&io); }
        avio_closep(&in);
    }
    static int read(void *p, std::uint8_t *to, int n) {
        auto *s = static_cast<Skipper *>(p);
        if (!s->skip) return avio_read_partial(s->in, to, n);
        const auto k = std::min<std::int64_t>(n, s->size - s->at);
        s->at += std::max<std::int64_t>(k, 0);
        return k > 0 ? int(k) : AVERROR_EOF;
    }
    static std::int64_t seek(void *p, std::int64_t to, int how) {
        auto *s = static_cast<Skipper *>(p);
        if (how & AVSEEK_SIZE) return s->size;
        if (!s->skip) return avio_seek(s->in, to, how);
        how &= ~AVSEEK_FORCE;
        return s->at = how == SEEK_CUR ? s->at + to : how == SEEK_END ? s->size + to : to;
    }
};
// Таблица полная: в файле есть moov и нет кусков moof, у которых таблицы свои
bool wholeTable(AVIOContext *io, std::int64_t size) {
    bool table = false;
    std::int64_t at = 0;
    for (int n = 0; n < 1000 && at + 8 <= size; ++n) {
        if (avio_seek(io, at, SEEK_SET) < 0) return false;
        std::uint64_t len = avio_rb32(io);
        const std::uint32_t type = avio_rb32(io);
        if (len == 1) len = avio_rb64(io);
        if (type == 0x6d6f6f66 || avio_feof(io)) return false;      // moof
        if (type == 0x6d6f6f76) table = true;                       // moov
        if (len == 0) return table;                                 // до конца файла
        if (len < 8 || len > std::uint64_t(size - at)) return false; // обрыв
        at += std::int64_t(len);
    }
    return table && at + 8 > size;
}
bool openTable(const std::filesystem::path &file, Skipper &s, FormatPtr &out) {
    AVDictionary *o = nullptr;
    av_dict_set(&o, "protocol_whitelist", "file", 0);
    const int e = avio_open2(&s.in, ("file:" + core::toUtf8(file)).c_str(), AVIO_FLAG_READ, nullptr, &o);
    av_dict_free(&o);
    if (e < 0 || (s.size = avio_size(s.in)) <= 0 || !wholeTable(s.in, s.size) || avio_seek(s.in, 0, SEEK_SET) < 0) return false;
    auto *buffer = static_cast<unsigned char *>(av_malloc(1 << 16));
    s.io = buffer ? avio_alloc_context(buffer, 1 << 16, 0, &s, Skipper::read, nullptr, Skipper::seek) : nullptr;
    if (!s.io) { av_free(buffer); return false; }
    AVFormatContext *f = avformat_alloc_context();
    if (!f) return false;
    f->pb = s.io;
    // Без разбора содержимого: оно потом пустое, и опорные кадры потерялись бы. Метки есть в самой таблице
    f->flags |= AVFMT_FLAG_CUSTOM_IO | AVFMT_FLAG_NOPARSE;
    if (avformat_open_input(&f, nullptr, av_find_input_format("mov"), nullptr) < 0) return false;
    out.reset(f);
    if (avformat_find_stream_info(f, nullptr) < 0) return false;
    s.at = avio_seek(s.in, 0, SEEK_CUR);
    s.skip = true;
    return true;
}
}  // namespace

Fail indexFile(const std::filesystem::path &file, core::FrameIndex &out, std::stop_token stop, const std::function<void(double)> &progress, bool table, int video) {
    av_log_set_level(AV_LOG_QUIET);
    if (std::error_code ec; table && std::filesystem::is_directory(file, ec)) {      // ряд картинок: читать их для этого незачем
        const auto run = core::framesIn(file);
        if (!run) return Fail::NotMedia;
        std::vector<core::Packet> all;
        for (std::int64_t i = 0; i < run->count; ++i) all.push_back({i, i, 1, true, false});
        out = core::FrameIndex::build(all, 1, core::kFrameRate, 0);
        if (progress) progress(1);
        return Fail::None;
    }
    Skipper skipper;                               // живёт дольше файла
    FormatPtr f;
    if (!table || !openTable(file, skipper, f)) {
        f.reset();
        if (const int e = openFile(file, f, &stop); e < 0) return failOf(e);
    }
    const int v = videoStream(f.get(), video);
    if (v < 0) return Fail::NoVideo;
    for (unsigned i = 0; i < f->nb_streams; ++i) f->streams[i]->discard = int(i) == v ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
    const AVStream *s = f->streams[v];
    const std::int64_t zero = zeroOf(f.get(), s), size = f->pb ? avio_size(f->pb) : 0;
    PacketPtr p(av_packet_alloc());
    std::vector<core::Packet> all;
    std::int64_t next = 0;
    const std::int64_t step = std::max<std::int64_t>(1, s->avg_frame_rate.num > 0 ? av_rescale_q(1, av_inv_q(s->avg_frame_rate), s->time_base) : 1);
    for (;; av_packet_unref(p.get())) {
        if (stop.stop_requested()) return Fail::Stopped;
        if (av_read_frame(f.get(), p.get()) < 0) break;
        if (p->stream_index != v) continue;
        core::Packet q;
        q.dts = p->dts;
        q.pts = p->pts != AV_NOPTS_VALUE ? p->pts : p->dts != AV_NOPTS_VALUE ? p->dts : next;
        q.duration = p->duration;
        q.key = p->flags & AV_PKT_FLAG_KEY;
        q.hidden = p->flags & AV_PKT_FLAG_DISCARD;
        next = q.pts + (q.duration > 0 ? q.duration : step);
        all.push_back(q);
        if (progress && size > 0 && all.size() % 512 == 0 && p->pos > 0) progress(std::min(1., double(p->pos) / double(size)));
    }
    if (stop.stop_requested()) return Fail::Stopped;
    out = core::FrameIndex::build(all, s->time_base.num, s->time_base.den, zero);
    if (progress) progress(1);
    return out.empty() ? Fail::Broken : Fail::None;
}

}  // namespace media
