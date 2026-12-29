#include "film.h"
#include "ff.h"
#include "original.h"
#include "outside.h"
#include "picture.h"
#include "stage.h"
#include "tape.h"
extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
}
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace render {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using core::RenderCodec;
using core::RenderMaker;
using media::BufferPtr;

namespace {
struct FileDeleter { void operator()(std::FILE *f) const { std::fclose(f); } };
struct OutDeleter { void operator()(AVFormatContext *f) const { if (f->pb) avio_closep(&f->pb); avformat_free_context(f); } };

// Как подаются кадры и насколько простые настройки. Не вышло первое — пробуется следующее
struct Way { bool direct = true, simple = false; };

bool prores(RenderCodec c) { return c == RenderCodec::ProRes422 || c == RenderCodec::ProRes4444; }
std::string encoderName(RenderMaker m, RenderCodec c, bool quick = false) {
    if (m == RenderMaker::Cpu) return c == RenderCodec::Av1 ? "libsvtav1" : c == RenderCodec::Vp9 ? "libvpx-vp9" : c == RenderCodec::ProRes422 ? quick ? "prores_aw" : "prores_ks" : c == RenderCodec::ProRes4444 ? "prores_ks" : "";
    if (core::renderCpuOnly(c)) return "";
    return std::string(c == RenderCodec::H264 ? "h264" : c == RenderCodec::H265 ? "hevc" : "av1") + (m == RenderMaker::Nvenc ? "_nvenc" : m == RenderMaker::Amf ? "_amf" : "_qsv");
}

BufferPtr cardOf(ID3D11Device *device) {
    BufferPtr hw(av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA));
    if (!hw) return {};
    auto *ctx = static_cast<AVD3D11VADeviceContext *>(reinterpret_cast<AVHWDeviceContext *>(hw->data)->hwctx);
    ctx->device = device;
    device->AddRef();
    ComPtr<ID3D11Multithread> mt;
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&mt)))) {
        mt->SetMultithreadProtected(TRUE);
        ctx->lock = [](void *x) { static_cast<ID3D11Multithread *>(x)->Enter(); };
        ctx->unlock = [](void *x) { static_cast<ID3D11Multithread *>(x)->Leave(); };
        ctx->lock_ctx = mt.Get();                          // живёт вместе с устройством
    }
    return av_hwdevice_ctx_init(hw.get()) >= 0 ? std::move(hw) : BufferPtr();
}

class Coder {
public:
    // out пусто — только проверить, что открывается
    int open(const core::RenderSetup &s, RenderMaker maker, const Way &way, int w, int h, AVRational rate, std::int64_t simpleRate, ID3D11Device *device, bool global) {
        // У Intel сжимает отдельный блок: в разы быстрее, и сборке кадра не мешает. Старые так умеют не всё
        if (maker == RenderMaker::Qsv) if (const int e = begin(s, maker, way, w, h, rate, simpleRate, device, global, true); e >= 0) return e;
        return begin(s, maker, way, w, h, rate, simpleRate, device, global, false);
    }
    int begin(const core::RenderSetup &s, RenderMaker maker, const Way &way, int w, int h, AVRational rate, std::int64_t simpleRate, ID3D11Device *device, bool global, bool apart) {
        const std::string name = encoderName(maker, s.codec, s.quick);
        const AVCodec *c = name.empty() ? nullptr : avcodec_find_encoder_by_name(name.c_str());
        if (!c) return AVERROR_ENCODER_NOT_FOUND;
        codec.reset(avcodec_alloc_context3(c));
        if (!codec) return AVERROR(ENOMEM);
        AVCodecContext *k = codec.get();
        const bool cpu = maker == RenderMaker::Cpu;
        ten = s.ten || prores(s.codec);
        const bool clear = s.clear && core::renderCanClear(s.box, s.codec);
        direct = way.direct && !cpu;
        k->width = w;
        k->height = h;
        k->sample_aspect_ratio = {1, 1};
        k->time_base = av_inv_q(rate);
        k->framerate = rate;
        k->gop_size = std::max(1, int(std::lround(2 * av_q2d(rate))));
        k->max_b_frames = 0;
        k->color_range = AVCOL_RANGE_MPEG;
        k->colorspace = AVCOL_SPC_BT709;
        k->color_primaries = AVCOL_PRI_BT709;
        k->color_trc = AVCOL_TRC_BT709;
        k->chroma_sample_location = AVCHROMA_LOC_LEFT;
        const AVPixelFormat plain = ten ? AV_PIX_FMT_P010 : AV_PIX_FMT_NV12;
        k->pix_fmt = s.codec == RenderCodec::ProRes422 ? AV_PIX_FMT_YUV422P10 : s.codec == RenderCodec::ProRes4444 ? clear ? AV_PIX_FMT_YUVA444P10 : AV_PIX_FMT_YUV444P10
                     : cpu && clear ? AV_PIX_FMT_YUVA420P : cpu ? ten ? AV_PIX_FMT_YUV420P10 : AV_PIX_FMT_YUV420P : plain;
        if (global) k->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if (direct) if (const int e = surfaces(maker, plain, device); e < 0) return e;
        const std::string q = std::to_string(core::renderNumber(maker, s.codec, s.quality));
        AVDictionary *o = nullptr;
        const auto set = [&](const char *a, const std::string &b) { av_dict_set(&o, a, b.c_str(), 0); };
        if (s.codec == RenderCodec::H264) set("profile", "high");
        if (s.codec == RenderCodec::H265) set("profile", ten ? "main10" : "main");
        if (way.simple) k->bit_rate = simpleRate;
        else switch (maker) {
        case RenderMaker::Nvenc:
            set("preset", s.quick ? "p1" : "p4");
            set("rc", "vbr");
            set("cq", q);
            set("forced-idr", "1");
            k->bit_rate = 0;
            // Без своего предела NVENC берёт скрытый, около 10–18 Мбит/с для 1080p: «Высокое» выходило как «Обычное».
            // 60 Мбит/с на 1080p30 качеству не мешают, а уровень H.264 остаётся обычным, 4.1
            k->rc_max_rate = std::clamp(std::int64_t(60e6 * w * h * av_q2d(rate) / (1920. * 1080 * 30)), std::int64_t(20'000'000), std::int64_t(400'000'000));
            k->rc_buffer_size = int(k->rc_max_rate * 2);
            break;
        case RenderMaker::Amf:
            set("quality", s.quick ? "speed" : "balanced");
            set("rc", "cqp");
            set("qp_i", q);
            set("qp_p", q);
            set("forced_idr", "1");
            if (ten) set("bitdepth", "10");
            break;
        case RenderMaker::Qsv:
            set("preset", s.quick ? "veryfast" : "medium");
            if (apart) set("low_power", "1");
            if (s.codec != RenderCodec::Av1) set("forced_idr", "1");
            k->global_quality = core::renderNumber(maker, s.codec, s.quality);
            k->bit_rate = 0;
            break;
        case RenderMaker::Cpu:
            k->thread_count = std::clamp(int(std::thread::hardware_concurrency()), 1, 16);
            if (prores(s.codec)) {
                set("profile", s.codec == RenderCodec::ProRes4444 ? "4" : s.quality == core::RenderQuality::High ? "3" : s.quality == core::RenderQuality::Usual ? "2" : "1");
                set("vendor", "apl0");
                break;
            }
            set("crf", q);
            k->bit_rate = 0;
            if (s.codec == RenderCodec::Av1) set("preset", s.quick ? "9" : "6");
            else {
                set("deadline", "good");
                set("cpu-used", s.quick ? "4" : "2");
                set("row-mt", "1");
                if (clear) set("auto-alt-ref", "0");       // иначе libvpx прозрачность не пишет
            }
            break;
        }
        const int e = avcodec_open2(k, c, &o);
        av_dict_free(&o);
        return e;
    }
    // Пустой кадр для видеокарты: в него рисует шейдер
    int blank(media::FramePtr &f) {
        f.reset(av_frame_alloc());
        if (!f) return AVERROR(ENOMEM);
        const int e = av_hwframe_get_buffer(m_card.get(), f.get(), 0);
        f->width = codec->width;
        f->height = codec->height;
        return e;
    }
    // Куда рисовать этот кадр
    std::pair<ID3D11Texture2D *, UINT> sheet(const AVFrame *f) const {
        if (m_sheet) return {m_sheet.Get(), 0};
        return {reinterpret_cast<ID3D11Texture2D *>(f->data[0]), UINT(reinterpret_cast<std::intptr_t>(f->data[1]))};
    }
    // Кадр видеокарты в том виде, в каком его ждёт кодировщик
    int ready(media::FramePtr &f, ID3D11DeviceContext *context) {
        if (!m_own) return 0;
        context->CopySubresourceRegion(reinterpret_cast<ID3D11Texture2D *>(f->data[0]), UINT(reinterpret_cast<std::intptr_t>(f->data[1])), 0, 0, 0, m_sheet.Get(), 0, nullptr);
        context->Flush();
        media::FramePtr x(av_frame_alloc());
        if (!x) return AVERROR(ENOMEM);
        x->format = AV_PIX_FMT_QSV;
        x->hw_frames_ctx = av_buffer_ref(m_own.get());
        if (const int e = av_hwframe_map(x.get(), f.get(), AV_HWFRAME_MAP_DIRECT | AV_HWFRAME_MAP_READ); e < 0) return e;
        x->width = codec->width;
        x->height = codec->height;
        f = std::move(x);
        return 0;
    }
    media::CodecPtr codec;
    bool direct = false, ten = false;

private:
    int surfaces(RenderMaker maker, AVPixelFormat inside, ID3D11Device *device) {
        const BufferPtr card = cardOf(device);
        if (!card) return AVERROR_EXTERNAL;
        m_card.reset(av_hwframe_ctx_alloc(card.get()));
        if (!m_card) return AVERROR(ENOMEM);
        const bool intel = maker == RenderMaker::Qsv;
        auto *f = reinterpret_cast<AVHWFramesContext *>(m_card->data);
        f->format = AV_PIX_FMT_D3D11;
        f->sw_format = inside;
        f->width = intel ? FFALIGN(codec->width, 16) : codec->width;
        f->height = intel ? FFALIGN(codec->height, 16) : codec->height;
        f->initial_pool_size = intel ? 24 : 0;             // Intel берёт только готовый набор
        // Рисовать в набор Intel не даёт (больше двух кадров не создаёт): рисуем в свой и копируем — внутри видеокарты
        static_cast<AVD3D11VAFramesContext *>(f->hwctx)->BindFlags = intel ? D3D11_BIND_DECODER : D3D11_BIND_RENDER_TARGET;
        if (intel) {
            const CD3D11_TEXTURE2D_DESC d(inside == AV_PIX_FMT_P010 ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12, UINT(f->width), UINT(f->height), 1, 1, D3D11_BIND_RENDER_TARGET);
            if (FAILED(device->CreateTexture2D(&d, nullptr, &m_sheet))) return AVERROR_EXTERNAL;
        }
        if (const int e = av_hwframe_ctx_init(m_card.get()); e < 0) return e;
        if (!intel) {
            codec->pix_fmt = AV_PIX_FMT_D3D11;
            codec->sw_pix_fmt = inside;
            codec->hw_frames_ctx = av_buffer_ref(m_card.get());
            return 0;
        }
        AVBufferRef *x = nullptr;
        if (const int e = av_hwdevice_ctx_create_derived(&x, AV_HWDEVICE_TYPE_QSV, card.get(), 0); e < 0) return e;
        const BufferPtr own(x);
        x = nullptr;
        if (const int e = av_hwframe_ctx_create_derived(&x, AV_PIX_FMT_QSV, own.get(), m_card.get(), AV_HWFRAME_MAP_DIRECT); e < 0) return e;
        m_own.reset(x);
        codec->pix_fmt = AV_PIX_FMT_QSV;
        codec->sw_pix_fmt = inside;
        codec->hw_frames_ctx = av_buffer_ref(x);
        return 0;
    }
    BufferPtr m_card, m_own;
    ComPtr<ID3D11Texture2D> m_sheet;
};

// H.264 и H.265 на процессоре — в отдельной программе
bool outer(RenderMaker m, RenderCodec c) { return m == RenderMaker::Cpu && (c == RenderCodec::H264 || c == RenderCodec::H265); }

class Writer {
public:
    // given — кадры уже сжаты, это их описание: кодировщик не нужен
    int open(const FilmJob &job, RenderMaker maker, const Way &way, const std::stop_token &stop, const AVCodecParameters *given = nullptr) {
        m_given = given;
        disk = false;
        m_stop = stop;
        static constexpr const char *kFormats[] = {"mp4", "mov", "matroska", "webm"};
        AVFormatContext *f = nullptr;
        int e = avformat_alloc_output_context2(&f, nullptr, kFormats[int(job.setup.box)], ("file:" + core::toUtf8(job.to)).c_str());   // имя нужно и потом: оглавление переносится в начало
        if (e < 0) return e;
        m_out.reset(f);
        // Остановка действует и пока файл дописывается: оглавление гигабайтного файла переносится в начало долго
        f->interrupt_callback = {[](void *x) { return int(static_cast<Writer *>(x)->m_stop.stop_requested()); }, this};
        const AVRational rate{int(job.clock.num), int(job.clock.den)};
        core::RenderJob guess{job.setup, job.frame, job.clock};
        const auto simple = std::int64_t(std::max(100000., core::renderVideoBytes(guess) * 8 / guess.seconds()));
        if (given) {}
        else if (outer(maker, job.setup.codec)) {
            away = std::make_unique<Outside>();
            if (e = away->open(job.coder, job.setup, job.frame.w, job.frame.h, rate, stop); e < 0) return e;
        } else if (e = coder.open(job.setup, maker, way, job.frame.w, job.frame.h, rate, simple, job.device, f->oformat->flags & AVFMT_GLOBALHEADER); e < 0) return e;
        m_stream = avformat_new_stream(f, nullptr);
        if (!m_stream) return AVERROR(ENOMEM);
        m_base = m_stream->time_base = av_inv_q(rate);
        m_stream->avg_frame_rate = m_stream->r_frame_rate = rate;
        m_stream->sample_aspect_ratio = {1, 1};
        if (!away && !given) if (e = avcodec_parameters_from_context(m_stream->codecpar, coder.codec.get()); e < 0) return e;
        if (!job.sound.empty()) if (e = addSound(job); e < 0) return e;
        m_apple = job.setup.box == core::RenderBox::Mp4 || job.setup.box == core::RenderBox::Mov;
        m_hevc = job.setup.codec == RenderCodec::H265;
        disk = true;
        if (e = avio_open2(&f->pb, f->url, AVIO_FLAG_WRITE, &f->interrupt_callback, nullptr); e < 0) return e;
        if (!away && !given) return begin();
        disk = false;                                      // начало файла — с первым сжатым кадром: до него описания видео нет
        return 0;
    }
    AVPixelFormat format() const { return away ? away->format() : coder.codec->pix_fmt; }
    int gop() const { return away ? away->gop() : coder.codec->gop_size; }
    int send(AVFrame *f) {
        if (away) {
            if (const int e = f ? away->send(f) : away->finish(); e < 0) return e;
            while (const media::PacketPtr p = away->next(!f)) if (const int e = arrived(p.get()); e < 0) return e;
            return f ? 0 : away->result();
        }
        int e = avcodec_send_frame(coder.codec.get(), f);
        if (e < 0) return e;
        return drain(coder.codec.get(), m_stream, &written);
    }
    // Звук догоняет картинку: в файле они лежат рядом
    int soundTo(std::int64_t sample) {
        if (away || m_given) { if (!m_begun) return 0; if (sample < m_samples) sample = core::scaled(written, m_base.num * std::int64_t(48000), m_base.den); }
        while (m_codec && m_sent < std::min(sample, m_samples)) {
            const int n = int(std::min<std::int64_t>(m_codec->frame_size > 0 ? m_codec->frame_size : 4096, m_samples - m_sent));
            m_part.resize(std::size_t(n) * 2);
            const auto quiet = std::size_t(std::clamp<std::int64_t>(m_lead - m_sent, 0, n)), rest = std::size_t(n) - quiet;      // на обложке — тишина
            std::fill_n(m_part.begin(), quiet * 2, 0.f);
            if (std::fread(m_part.data() + quiet * 2, 8, rest, m_file.get()) != rest) { disk = true; return AVERROR(EIO); }
            media::FramePtr f(av_frame_alloc());
            if (!f) return AVERROR(ENOMEM);
            f->format = m_codec->sample_fmt;
            f->nb_samples = n;
            f->sample_rate = m_codec->sample_rate;
            if (int e = av_channel_layout_copy(&f->ch_layout, &m_codec->ch_layout); e < 0 || (e = av_frame_get_buffer(f.get(), 0)) < 0) return e;
            for (std::size_t i = 0; i < std::size_t(n); ++i) for (std::size_t c = 0; c < 2; ++c) {
                const float v = m_part[i * 2 + c];
                if (f->format == AV_SAMPLE_FMT_FLTP) reinterpret_cast<float *>(f->data[c])[i] = v;
                else if (f->format == AV_SAMPLE_FMT_FLT) reinterpret_cast<float *>(f->data[0])[i * 2 + c] = v;
                else reinterpret_cast<std::int32_t *>(f->data[0])[i * 2 + c] = std::int32_t(std::lround(std::clamp(double(v), -1., 8388607 / 8388608.) * 8388608)) * 256;
            }
            f->pts = m_sent;
            m_sent += n;
            if (const int e = avcodec_send_frame(m_codec.get(), f.get()); e < 0) return e;
            if (const int e = drain(m_codec.get(), m_voice, nullptr); e < 0) return e;
        }
        return 0;
    }
    int close() {
        if (!m_given) if (const int e = send(nullptr); e < 0) return e;
        if (const int e = soundTo(m_samples); e < 0) return e;
        if (m_codec) {
            if (const int e = avcodec_send_frame(m_codec.get(), nullptr); e < 0) return e;
            if (const int e = drain(m_codec.get(), m_voice, nullptr); e < 0) return e;
        }
        disk = true;
        if (const int e = av_write_trailer(m_out.get()); e < 0) return e;
        return avio_closep(&m_out->pb);                    // здесь видно, что место кончилось
    }
    Coder coder;
    std::unique_ptr<Outside> away;                         // кодирует отдельная программа
    std::function<void(std::int64_t)> told;                // она отстаёт на десятки кадров: готово то, что вернулось
    std::int64_t written = 0;
    bool disk = false;                                     // последняя ошибка — от записи, а не от кодировщика

    int arrived(AVPacket *p) {
        if (m_stop.stop_requested()) return AVERROR_EXIT;
        if (!m_begun) {
            AVCodecParameters *c = m_stream->codecpar;
            if (const int e = avcodec_parameters_copy(c, m_given ? m_given : away->about()); e < 0) return e;
            c->codec_tag = 0;
            c->format = m_given ? m_given->format : int(away->format());
            av_packet_side_data_free(&c->coded_side_data, &c->nb_coded_side_data);
            c->sample_aspect_ratio = {1, 1};
            c->color_range = AVCOL_RANGE_MPEG;
            c->color_space = AVCOL_SPC_BT709;
            c->color_primaries = AVCOL_PRI_BT709;
            c->color_trc = AVCOL_TRC_BT709;
            c->chroma_location = AVCHROMA_LOC_LEFT;
            if (!m_apple) m_out->avoid_negative_ts = AVFMT_AVOID_NEG_TS_DISABLED;        // в MKV порядка записи нет, а сдвигать показ незачем
            if (const int e = begin(); e < 0) return e;
        }
        av_packet_rescale_ts(p, m_base, m_stream->time_base);
        p->stream_index = m_stream->index;
        p->pos = -1;
        if (const int e = av_interleaved_write_frame(m_out.get(), p); e < 0) { disk = true; return e; }
        ++written;
        if (told) told(written);
        return soundTo(0);
    }
private:
    int begin() {
        AVDictionary *o = nullptr;
        if (m_apple) {
            if (m_hevc) m_stream->codecpar->codec_tag = MKTAG('h', 'v', 'c', '1');
            av_dict_set(&o, "movflags", "+faststart", 0);
        }
        disk = true;
        const int e = avformat_write_header(m_out.get(), &o);
        av_dict_free(&o);
        m_begun = e >= 0;
        return e < 0 ? e : 0;
    }
    int drain(AVCodecContext *k, AVStream *s, std::int64_t *count) {
        for (;;) {
            int e = avcodec_receive_packet(k, m_packet.get());
            if (e == AVERROR(EAGAIN) || e == AVERROR_EOF) return 0;
            if (e < 0) return e;
            if (m_stop.stop_requested()) return AVERROR_EXIT;
            if (count && m_packet->duration <= 0) m_packet->duration = 1;
            av_packet_rescale_ts(m_packet.get(), k->time_base, s->time_base);
            m_packet->stream_index = s->index;
            if (e = av_interleaved_write_frame(m_out.get(), m_packet.get()); e < 0) { disk = true; return e; }
            if (count) ++*count;
        }
    }
    int addSound(const FilmJob &job) {
        using core::RenderSound;
        const RenderSound kind = job.setup.sound;
        std::FILE *file = nullptr;
        disk = true;
        if (_wfopen_s(&file, job.sound.c_str(), L"rb")) return AVERROR(EIO);
        disk = false;
        m_file.reset(file);
        m_lead = job.cover.empty() ? 0 : std::int64_t(std::llround(48000. * double(job.clock.den) / double(job.clock.num)));
        m_samples = m_lead + job.samples;
        const AVCodec *c = avcodec_find_encoder_by_name(kind == RenderSound::Aac ? "aac" : kind == RenderSound::Opus ? "libopus" : "pcm_s24le");
        if (!c) return AVERROR_ENCODER_NOT_FOUND;
        m_codec.reset(avcodec_alloc_context3(c));
        if (!m_codec) return AVERROR(ENOMEM);
        AVCodecContext *k = m_codec.get();
        k->sample_rate = 48000;
        k->time_base = {1, 48000};
        k->sample_fmt = kind == RenderSound::Aac ? AV_SAMPLE_FMT_FLTP : kind == RenderSound::Opus ? AV_SAMPLE_FMT_FLT : AV_SAMPLE_FMT_S32;
        if (kind != RenderSound::Plain) k->bit_rate = core::renderSoundRate(kind);
        else k->bits_per_raw_sample = 24;
        av_channel_layout_default(&k->ch_layout, 2);
        if (m_out->oformat->flags & AVFMT_GLOBALHEADER) k->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if (const int e = avcodec_open2(k, c, nullptr); e < 0) return e;
        m_voice = avformat_new_stream(m_out.get(), nullptr);
        if (!m_voice) return AVERROR(ENOMEM);
        m_voice->time_base = k->time_base;
        return avcodec_parameters_from_context(m_voice->codecpar, k);
    }
    media::CodecPtr m_codec;                               // звук
    std::unique_ptr<std::FILE, FileDeleter> m_file;
    std::vector<float> m_part;
    std::int64_t m_samples = 0, m_sent = 0, m_lead = 0;
    std::stop_token m_stop;
    const AVCodecParameters *m_given = nullptr;
    AVRational m_base{1, 30};
    bool m_begun = false, m_apple = false, m_hevc = false;
    AVStream *m_voice = nullptr;
    std::unique_ptr<AVFormatContext, OutDeleter> m_out;
    AVStream *m_stream = nullptr;
    media::PacketPtr m_packet{av_packet_alloc()};
};

// Плоскости из памяти видеокарты — в кадр кодировщика
int copied(AVPixelFormat format, int width, int height, media::FramePtr &f, const std::uint8_t *y, std::size_t yPitch, const std::uint8_t *uv, std::size_t uvPitch, const std::uint8_t *veil, std::size_t veilPitch) {
    f.reset(av_frame_alloc());
    if (!f) return AVERROR(ENOMEM);
    f->format = format;
    f->width = width;
    f->height = height;
    if (const int e = av_frame_get_buffer(f.get(), 0); e < 0) return e;
    const int w = f->width, h = f->height;
    const auto row = [&](int p, int r) { return f->data[p] + std::ptrdiff_t(r) * f->linesize[p]; };
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(format);
    const bool pairs = format == AV_PIX_FMT_NV12 || format == AV_PIX_FMT_P010, wide = d->comp[0].depth > 8;
    const int cw = w >> d->log2_chroma_w, ch = h >> d->log2_chroma_h;
    const auto split = [&]<class T>(T, int shift) {        // плоскости по отдельности: так ждут кодировщики процессора
        for (int r = 0; r < h; ++r) {
            const auto *from = reinterpret_cast<const T *>(y + std::size_t(r) * yPitch);
            auto *to = reinterpret_cast<T *>(row(0, r));
            for (int x = 0; x < w; ++x) to[x] = T(from[x] >> shift);
        }
        for (int r = 0; veil && f->data[3] && r < h; ++r) {
            const auto *from = reinterpret_cast<const T *>(veil + std::size_t(r) * veilPitch);
            auto *to = reinterpret_cast<T *>(row(3, r));
            for (int x = 0; x < w; ++x) to[x] = T(from[x] >> shift);
        }
        for (int r = 0; r < ch; ++r) {
            const auto *from = reinterpret_cast<const T *>(uv + std::size_t(r) * uvPitch);
            auto *a = reinterpret_cast<T *>(row(1, r)), *b = reinterpret_cast<T *>(row(2, r));
            for (int x = 0; x < cw; ++x) { a[x] = T(from[x * 2] >> shift); b[x] = T(from[x * 2 + 1] >> shift); }
        }
    };
    if (!pairs) { if (wide) split(std::uint16_t(), 6); else split(std::uint8_t(), 0); }
    else {
        const std::size_t line = std::size_t(w) * (wide ? 2 : 1);
        for (int r = 0; r < h; ++r) std::memcpy(row(0, r), y + std::size_t(r) * yPitch, line);
        for (int r = 0; r < h / 2; ++r) std::memcpy(row(1, r), uv + std::size_t(r) * uvPitch, line);
    }
    return 0;
}

// Сцена, которая ждёт свои кадры
struct Set {
    Set(const FilmJob &job) : stage(*job.indexes) {
        const core::Grid grid = core::renderGrid(job.clock, first);
        stage.setFilm({job.frame, grid, job.setup.clear}, job.setup.subs, job.setup.subs);
        stage.setHooks([this] { { std::lock_guard g(lock); fresh = true; } wake.notify_all(); }, [this](const core::Id &media, bool) { suspects.push_back(media); });
        stage.setProject(job.project);
    }
    ~Set() { stage.setHooks({}, {}); }
    FilmFail frame(const FilmJob &job, std::int64_t n, engine::Composer::Image &out, const std::stop_token &stop) {
        for (double end = engine::nowMs() + 30000;;) {
            { std::lock_guard g(lock); fresh = false; }
            const std::size_t hurt = stage.hurt().size();
            const bool done = stage.film(job.device, job.context, first + n, out);
            if (stage.hurt().size() != hurt) for (const auto &h : stage.hurt()) if (std::find(suspects.begin(), suspects.end(), h.first) == suspects.end()) suspects.push_back(h.first);
            for (const core::Id &m : std::exchange(suspects, {})) if (job.lost && job.lost(m)) { source = m; return FilmFail::Source; }
            if (done) return FilmFail::None;
            if (stop.stop_requested()) return FilmFail::Stopped;
            if (job.device->GetDeviceRemovedReason() != S_OK) return FilmFail::Device;
            if (why = stage.trouble(); !why.empty()) return FilmFail::Erase;
            if (stage.filling()) end = engine::nowMs() + 30000;        // «Стереть» на процессоре считает кадр и полминуты
            if (engine::nowMs() > end) return FilmFail::Stuck;
            job.context->Flush();
            std::unique_lock g(lock);
            wake.wait_for(g, stop, std::chrono::milliseconds(20), [&] { return fresh; });
        }
    }
    std::vector<core::Id> suspects;                        // из потока рендера: сцена зовёт, пока собирает кадр
    core::Id source;
    std::string why;
    player::Stage stage;
    std::int64_t first = 0;
    std::mutex lock;
    std::condition_variable_any wake;
    bool fresh = false;
};

// Обложка целиком в кадре ролика: по центру, поля чёрные, у прозрачного ролика — прозрачные
engine::Composer::Image coverOf(const FilmJob &job, engine::Composer &composer) {
    media::Reader reader;
    media::Pictures pictures(job.device, job.context);
    auto index = std::make_shared<core::FrameIndex>();
    if (media::indexFile(job.cover, *index) != media::Fail::None || reader.open(job.cover) != media::Fail::None) return {};
    reader.setIndex(index);
    const media::Frame f = reader.read(0);
    if (!f || f.damaged) return {};
    const auto pic = composer.convert(pictures.make(f, reader.info()));
    const int w = job.frame.w, h = job.frame.h, pw = reader.info().showWidth, ph = reader.info().showHeight;
    if (!pic || pw <= 0 || ph <= 0) return {};
    const double k = std::min(double(w) / pw, double(h) / ph);
    const int cw = std::clamp(int(std::lround(pw * k)), 1, w), ch = std::clamp(int(std::lround(ph * k)), 1, h);
    const auto part = composer.canvas(cw, ch, job.setup.clear), whole = composer.canvas(w, h, job.setup.clear);
    if (!part || !whole) return {};
    engine::Place at;
    at.size = engine::fillSize(pw, ph, cw, ch);
    composer.add(part, pic, at);
    job.context->CopySubresourceRegion(whole.texture.Get(), 0, UINT((w - cw) / 2), UINT((h - ch) / 2), 0, part.texture.Get(), 0, nullptr);
    return whole;
}

FilmResult attempt(const FilmJob &job, RenderMaker maker, const Way &way, bool &unfit, const std::stop_token &stop) {
    FilmResult r;
    r.encoder = outer(maker, job.setup.codec) ? job.setup.codec == RenderCodec::H264 ? "libx264" : "libx265" : encoderName(maker, job.setup.codec, job.setup.quick);
    r.direct = way.direct && maker != RenderMaker::Cpu;
    unfit = false;
    Writer out;
    const auto failed = [&](int e) {
        r.detail = media::errorText(e);
        if (out.away) if (const std::string s = out.away->said(); !s.empty()) r.detail += ": " + s;
        if (stop.stop_requested()) { r.fail = FilmFail::Stopped; return r; }
        const bool gone = job.device->GetDeviceRemovedReason() != S_OK;
        r.fail = gone ? FilmFail::Device : e == AVERROR(ENOSPC) ? FilmFail::Full : out.disk ? FilmFail::Disk : FilmFail::Encoder;
        unfit = r.fail == FilmFail::Encoder && !out.written;
        return r;
    };
    if (const int e = out.open(job, maker, way, stop); e < 0) return failed(e);
    if (out.away) out.told = job.progress;
    const AVPixelFormat shape = out.format();
    const AVPixFmtDescriptor *about = out.coder.direct ? nullptr : av_pix_fmt_desc_get(shape);
    const bool ten = about ? about->comp[0].depth > 8 : out.coder.ten, veiled = about && about->flags & AV_PIX_FMT_FLAG_ALPHA;
    using Chroma = engine::Composer::Chroma;
    const Chroma chroma = !about || about->log2_chroma_h ? Chroma::Half : about->log2_chroma_w ? Chroma::Wide : Chroma::Full;
    Set set(job);
    const auto over = [&](FilmFail f) { r.fail = f; r.source = set.source; if (f == FilmFail::Erase) r.detail = set.why; return r; };
    std::array<engine::Composer::Packed, 3> ring;          // видеокарта работает, пока процессор кодирует прошлые
    std::int64_t sent = 0, taken = 0;
    int code = 0;
    media::FramePtr frame;
    double since = engine::nowMs();
    const auto spend = [&](double &to) { const double t = engine::nowMs(); to += t - since; since = t; };
    const auto put = [&](std::int64_t n) {
        spend(r.spent.hand);
        frame->pts = n;
        // Опорный — ровно каждые две секунды, а не «не реже»; SVT-AV1 ставит их сам
        const int gop = out.gop();
        frame->pict_type = n % gop || r.encoder == "libsvtav1" ? AV_PICTURE_TYPE_NONE : AV_PICTURE_TYPE_I;
        frame->color_range = AVCOL_RANGE_MPEG;
        frame->colorspace = AVCOL_SPC_BT709;
        frame->color_primaries = AVCOL_PRI_BT709;
        frame->color_trc = AVCOL_TRC_BT709;
        frame->chroma_location = AVCHROMA_LOC_LEFT;
        if (job.peek && !out.coder.direct) job.peek(*frame);
        code = out.send(frame.get());
        if (code >= 0) code = out.soundTo(core::scaled(n + 1, job.clock.den * 48000, job.clock.num));
        if (code >= 0 && job.progress && !out.away) job.progress(n + 1);
        spend(r.spent.code);
        return code >= 0;
    };
    const auto take = [&] {
        const auto &p = ring[std::size_t(taken % std::int64_t(ring.size()))];
        const bool ok = set.stage.composer()->unpack(p, [&](const std::uint8_t *y, std::size_t yp, const std::uint8_t *uv, std::size_t uvp, const std::uint8_t *a, std::size_t ap) {
            code = copied(shape, job.frame.w, job.frame.h, frame, y, yp, uv, uvp, a, ap);
        });
        if (!ok && code >= 0) code = AVERROR_EXTERNAL;
        return code >= 0 && put(taken++);
    };
    const std::int64_t lead = job.cover.empty() ? 0 : 1, all = job.all();
    for (std::int64_t n = 0; n < all; ++n) {
        while (job.wait && job.wait() && !stop.stop_requested()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (stop.stop_requested()) return over(FilmFail::Stopped);
        engine::Composer::Image image;
        if (const FilmFail f = set.frame(job, job.from + std::max<std::int64_t>(0, n - lead), image, stop); f != FilmFail::None) return over(f);
        engine::Composer &composer = *set.stage.composer();
        spend(r.spent.frame);
        if (n < lead && !(image = coverOf(job, composer))) { r.noCover = true; r.fail = FilmFail::Encoder; return r; }
        if (out.coder.direct) {
            if (code = out.coder.blank(frame); code < 0) return failed(code);
            const auto [sheet, slice] = out.coder.sheet(frame.get());
            if (!composer.film(image, sheet, slice, out.coder.ten)) return failed(AVERROR_EXTERNAL);
            if (code = out.coder.ready(frame, job.context); code < 0) return failed(code);
            if (!put(n)) return failed(code);
            continue;
        }
        if (!composer.pack(image, veiled, ring[std::size_t(sent++ % std::int64_t(ring.size()))], ten, true, chroma, veiled)) return failed(AVERROR_EXTERNAL);
        if (sent - taken == std::int64_t(ring.size()) && !take()) return failed(code);
    }
    while (taken < sent) if (!take()) return failed(code);
    if (code = out.close(); code < 0) return failed(code);
    spend(r.spent.code);
    r.frames = out.written;
    for (const auto &h : set.stage.hurt()) ++r.damaged[h.first];
    if (r.frames != all) { r.fail = FilmFail::Encoder; r.detail = "кадров не столько"; }
    return r;
}

bool opens(const core::RenderSetup &s, RenderMaker maker, int w, int h, ID3D11Device *device) {
    Coder c;
    if (c.open(s, maker, {true, false}, w, h, {30, 1}, 0, device, true) >= 0) return true;
    Coder d;
    return d.open(s, maker, {false, false}, w, h, {30, 1}, 0, device, true) >= 0;
}
}  // namespace

FilmResult makeFilm(const FilmJob &asked, std::stop_token stop) {
    FilmJob job = asked;
    bool noCover = false;
    av_log_set_level(AV_LOG_QUIET);
    const bool cpu = job.setup.cpu || core::renderCpuOnly(job.setup.codec);
    const RenderMaker maker = cpu ? RenderMaker::Cpu : makerOf(job.device);
    FilmResult r;
    const auto erase = [&] { std::error_code ec; fs::remove(job.to, ec); };
    if (outer(maker, job.setup.codec) ? job.coder.empty() : encoderName(maker, job.setup.codec).empty()) { r.fail = FilmFail::NoMaker; return r; }
    int ease = 0;
    for (const Way &way : {Way{true, false}, Way{false, false}, Way{false, true}}) {
        if (cpu && (way.direct || way.simple)) continue;   // процессору упрощать нечего
        bool unfit = false;
        r = attempt(job, maker, way, unfit, stop);
        if (r.noCover) {                                   // обложка не читается — ролик будет без неё
            noCover = true;
            job.cover.clear();
            erase();
            r = attempt(job, maker, way, unfit, stop);
        }
        r.noCover = noCover;
        r.ease = ease++;
        std::error_code ec;
        const auto size = fs::file_size(job.to, ec);
        r.bytes = ec ? 0 : size;
        if (r.fail == FilmFail::None) return r;
        erase();
        if (!unfit) return r;
    }
    r.fail = FilmFail::NoMaker;
    return r;
}

// Точка в точку, во всех плоскостях
static bool alike(const media::Frame &a, const media::Frame &b) {
    if (!a || !b || a.damaged || b.damaged) return false;
    const AVFrame *x = a.av(), *y = b.av();
    if (x->format != y->format || x->width != y->width || x->height != y->height) return false;
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(AVPixelFormat(x->format));
    for (int k = 0; k < av_pix_fmt_count_planes(AVPixelFormat(x->format)); ++k) {
        const int line = av_image_get_linesize(AVPixelFormat(x->format), x->width, k), h = k == 1 || k == 2 ? AV_CEIL_RSHIFT(x->height, d->log2_chroma_h) : x->height;
        for (int r = 0; r < h; ++r) if (std::memcmp(x->data[k] + std::ptrdiff_t(r) * x->linesize[k], y->data[k] + std::ptrdiff_t(r) * y->linesize[k], std::size_t(line))) return false;
    }
    return true;
}

// Сжатые кадры одного или нескольких файлов подряд — в один
static FilmResult copyOnce(const FilmJob &job, const std::vector<Original> &parts, std::stop_token stop) {
    FilmResult r;
    r.encoder = "copy";
    const auto over = [&](FilmFail f, std::string why) {
        r.fail = stop.stop_requested() ? FilmFail::Stopped : f;
        r.detail = std::move(why);
        return r;
    };
    std::int64_t all = 0;
    for (const Original &x : parts) all += x.frames;
    if (parts.empty()) return over(FilmFail::Encoder, "нечего писать");
    {
        Tape head(parts[0].file, stop);                    // описание видео берётся из первого
        if (!head) return over(FilmFail::Encoder, "файл не открылся");
        const AVCodecParameters *given = head.stream()->codecpar;
        Writer out;
        const auto bad = [&](int e) { return over(e == AVERROR(ENOSPC) ? FilmFail::Full : out.disk ? FilmFail::Disk : FilmFail::Encoder, media::errorText(e)); };
        if (const int e = out.open(job, RenderMaker::Cpu, {}, stop, given); e < 0) return bad(e);
        out.told = job.progress;
        // Время чтения идёт подряд и начинается раньше показа ровно настолько, чтобы кадр был прочитан до него.
        // Насколько — видно по первым кадрам; понадобится больше — обычный рендер
        std::int64_t early = std::max(0, given->video_delay), count = 0, before = 0;
        std::vector<media::PacketPtr> first;
        const auto put = [&](AVPacket *p) { p->dts -= early; return p->dts > p->pts ? AVERROR_INVALIDDATA : out.arrived(p); };
        const auto flush = [&] {
            for (const auto &p : first) early = std::max(early, p->dts - p->pts);
            for (const auto &p : first) if (const int e = put(p.get()); e < 0) return e;
            first.clear();
            return 0;
        };
        for (const Original &from : parts) {
            Tape tape(from.file, stop);
            if (!tape || !tape.seek(from.index->key(from.index->keyOf(from.first)))) return over(FilmFail::Encoder, "опорный кадр не нашёлся");
            const AVCodecParameters *c = tape.stream()->codecpar;
            // Настройки кодировщика лежат в описании: другие — и кадры дальше не прочитать
            if (c->codec_id != given->codec_id || c->width != given->width || c->height != given->height || c->format != given->format || c->extradata_size != given->extradata_size ||
                (c->extradata_size && std::memcmp(c->extradata, given->extradata, std::size_t(c->extradata_size)))) return over(FilmFail::Encoder, "участки сжаты по-разному");
            const std::int64_t begins = from.index->pts(from.first);
            std::vector<bool> have(std::size_t(from.frames), false);
            for (std::int64_t done = 0; done < from.frames; ++done) {
                media::PacketPtr p = tape.next();
                while (p && p->pts < begins) p = tape.next();      // показывались до начала ролика
                if (!p) return over(FilmFail::Encoder, "исходник кончился раньше");
                if (stop.stop_requested()) return over(FilmFail::Stopped, {});
                const std::int64_t n = std::int64_t(from.index->find(p->pts)) - from.first;
                if (n < 0 || n >= from.frames || have[std::size_t(n)] || p->flags & (AV_PKT_FLAG_DISCARD | AV_PKT_FLAG_CORRUPT) || av_packet_get_side_data(p.get(), AV_PKT_DATA_NEW_EXTRADATA, nullptr))
                    return over(FilmFail::Encoder, "кадры исходника идут не так");
                have[std::size_t(n)] = true;
                p->pts = before + n;
                p->dts = count++;
                p->duration = 1;
                p->flags &= AV_PKT_FLAG_KEY;
                if (count <= 250) { first.push_back(std::move(p)); if (count == 250) if (const int e = flush(); e < 0) return bad(e); }
                else if (const int e = put(p.get()); e < 0) return bad(e);
            }
            before += from.frames;
        }
        if (const int e = flush(); e < 0) return bad(e);
        if (const int e = out.close(); e < 0) return bad(e);
        r.frames = out.written;
    }
    std::error_code ec;
    r.bytes = fs::file_size(job.to, ec);
    // Столько же кадров, и первый у каждого — тот самый, точка в точку. У склеенных — и последний: кадр перед стыком
    auto index = std::make_shared<core::FrameIndex>();
    if (media::indexFile(job.to, *index, stop) != media::Fail::None || index->size() != all) return over(FilmFail::Encoder, "кадров не столько");
    media::Reader now;
    if (now.open(job.to) != media::Fail::None) return over(FilmFail::Encoder, "готовое не читается");
    now.setIndex(index);
    std::int64_t at = 0;
    for (const Original &x : parts) {
        media::Reader was;
        if (was.open(x.file) != media::Fail::None) return over(FilmFail::Encoder, "исходник не читается");
        was.setIndex(x.index);
        if (!alike(was.read(x.first, stop), now.read(int(at), stop))) return over(FilmFail::Encoder, "первый кадр другой");
        if (parts.size() > 1 && x.frames > 1 && !alike(was.read(int(x.first + x.frames - 1), stop), now.read(int(at + x.frames - 1), stop))) return over(FilmFail::Encoder, "кадр перед стыком другой");
        at += x.frames;
    }
    return r;
}

static FilmResult copyAll(const FilmJob &job, const std::vector<Original> &parts, std::stop_token stop) {
    FilmResult r = copyOnce(job, parts, stop);
    if (r.fail == FilmFail::None) return r;
    std::error_code ec;                                    // здесь файл уже закрыт
    const auto size = fs::file_size(job.to, ec);
    r.bytes = ec ? 0 : size;
    fs::remove(job.to, ec);
    return r;
}

FilmResult copyFilm(const FilmJob &job, const Original &from, std::stop_token stop) {
    av_log_set_level(AV_LOG_QUIET);
    return copyAll(job, {from}, stop);
}

FilmResult glueFilm(const FilmJob &job, const std::vector<fs::path> &pieces, std::stop_token stop) {
    av_log_set_level(AV_LOG_QUIET);
    std::vector<Original> parts;
    std::int64_t all = 0;
    for (const fs::path &p : pieces) {
        auto index = std::make_shared<core::FrameIndex>();
        FilmResult r;
        if (media::indexFile(p, *index, stop) != media::Fail::None || !index->size()) { r.fail = stop.stop_requested() ? FilmFail::Stopped : FilmFail::Encoder; r.detail = "участок не читается"; return r; }
        all += index->size();
        parts.push_back({p, index, 0, index->size(), 0});
    }
    if (all != job.all()) { FilmResult r; r.fail = FilmFail::Encoder; r.detail = "в участках кадров не столько"; return r; }
    return copyAll(job, parts, stop);
}

bool cpuCan(RenderCodec c) { return !encoderName(RenderMaker::Cpu, c).empty(); }

RenderMaker makerOf(ID3D11Device *device) {
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC d{};
    if (!device || FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&d))) return RenderMaker::Cpu;
    return d.VendorId == 0x10DE ? RenderMaker::Nvenc : d.VendorId == 0x1002 ? RenderMaker::Amf : d.VendorId == 0x8086 ? RenderMaker::Qsv : RenderMaker::Cpu;
}

core::RenderCan canOf(ID3D11Device *device) {
    av_log_set_level(AV_LOG_QUIET);
    core::RenderCan can;
    can.maker = makerOf(device);
    if (can.maker == RenderMaker::Cpu) return can;
    for (const auto &[codec, one] : {std::pair{RenderCodec::H264, &can.h264}, {RenderCodec::H265, &can.h265}, {RenderCodec::Av1, &can.av1}}) {
        core::RenderSetup s;
        s.codec = codec;
        one->on = opens(s, can.maker, 1280, 720, device);
        if (!one->on) continue;
        one->most = 1920;
        for (const int side : {8192, 4096, 2560}) if (opens(s, can.maker, side, side / 16 * 9, device)) { one->most = side; break; }
        s.ten = codec != RenderCodec::H264;
        one->ten = s.ten && opens(s, can.maker, 1280, 720, device);
    }
    return can;
}

}  // namespace render
