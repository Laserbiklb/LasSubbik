#include "lightcopy.h"
#include "files.h"
#include <d3d11.h>
#include <dxgi.h>
#include "ff.h"
#include "picture.h"
extern "C" {
#include <libavutil/pixdesc.h>
}
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <thread>

namespace media {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace {
constexpr const char *kTag = "LasSubbik light 1 ";
constexpr int kKeys = 15;                                  // опорный кадр — каждые 15: переход и ход назад быстрые

struct OutDeleter { void operator()(AVFormatContext *f) const { if (f->pb) avio_closep(&f->pb); avformat_free_context(f); } };

struct Track {
    CodecPtr codec;
    AVStream *stream = nullptr;
};

class Writer {
public:
    int open(const fs::path &file, const std::string &encoder, int w, int h, AVRational rate, const std::string &comment, bool alpha) {
        AVFormatContext *f = nullptr;
        int e = avformat_alloc_output_context2(&f, nullptr, "mp4", nullptr);
        if (e < 0) return e;
        m_out.reset(f);
        av_dict_set(&f->metadata, "comment", comment.c_str(), 0);
        for (int i = 0; i < (alpha ? 2 : 1); ++i) if (e = add(encoder, w, h, rate); e < 0) return e;
        m_tracks[0].stream->disposition = AV_DISPOSITION_DEFAULT;
        if (e = avio_open(&f->pb, ("file:" + core::toUtf8(file)).c_str(), AVIO_FLAG_WRITE); e < 0) return e;
        return avformat_write_header(f, nullptr);
    }
    // y и uv — плоскости NV12; у маски uv пусто: цвет ровный серый
    int put(int track, std::int64_t n, const std::uint8_t *y, std::size_t yPitch, const std::uint8_t *uv, std::size_t uvPitch) {
        Track &t = m_tracks[std::size_t(track)];
        FramePtr f(av_frame_alloc());
        if (!f) return AVERROR(ENOMEM);
        f->format = t.codec->pix_fmt;
        f->width = t.codec->width;
        f->height = t.codec->height;
        if (const int e = av_frame_get_buffer(f.get(), 0); e < 0) return e;
        const int w = f->width, h = f->height;
        for (int r = 0; r < h; ++r) std::memcpy(f->data[0] + std::ptrdiff_t(r) * f->linesize[0], y + std::size_t(r) * yPitch, std::size_t(w));
        const bool planar = f->format == AV_PIX_FMT_YUV420P;
        for (int r = 0; r < h / 2; ++r) {
            std::uint8_t *a = f->data[1] + std::ptrdiff_t(r) * f->linesize[1], *b = planar ? f->data[2] + std::ptrdiff_t(r) * f->linesize[2] : nullptr;
            const std::uint8_t *from = uv ? uv + std::size_t(r) * uvPitch : nullptr;
            if (!from) { std::memset(a, 128, std::size_t(planar ? w / 2 : w)); if (b) std::memset(b, 128, std::size_t(w / 2)); }
            else if (!planar) std::memcpy(a, from, std::size_t(w));
            else for (int x = 0; x < w / 2; ++x) { a[x] = from[x * 2]; b[x] = from[x * 2 + 1]; }
        }
        f->pts = n;
        f->pict_type = n % kKeys ? AV_PICTURE_TYPE_NONE : AV_PICTURE_TYPE_I;
        return push(t, f.get());
    }
    int close() {
        for (Track &t : m_tracks) if (t.codec) if (const int e = push(t, nullptr); e < 0) return e;
        if (const int e = av_write_trailer(m_out.get()); e < 0) return e;
        return avio_closep(&m_out->pb);                    // здесь видно, что место кончилось
    }
    int written() const { return m_written; }

private:
    int add(const std::string &name, int w, int h, AVRational rate) {
        const AVCodec *c = avcodec_find_encoder_by_name(name.c_str());
        if (!c) return AVERROR_ENCODER_NOT_FOUND;
        CodecPtr k(avcodec_alloc_context3(c));
        if (!k) return AVERROR(ENOMEM);
        k->width = w;
        k->height = h;
        k->pix_fmt = name == "libopenh264" ? AV_PIX_FMT_YUV420P : AV_PIX_FMT_NV12;
        k->time_base = av_inv_q(rate);
        k->framerate = rate;
        k->gop_size = kKeys;
        k->max_b_frames = 0;
        k->color_range = AVCOL_RANGE_MPEG;
        k->colorspace = AVCOL_SPC_BT709;
        k->color_primaries = AVCOL_PRI_BT709;
        k->color_trc = AVCOL_TRC_BT709;
        k->chroma_sample_location = AVCHROMA_LOC_LEFT;
        const double size = double(w) * h / (1920. * 1080);
        k->bit_rate = std::int64_t(14e6 * std::clamp(size, .1, 1.));
        AVDictionary *o = nullptr;
        if (name == "h264_nvenc") {
            for (const auto &[a, b] : {std::pair{"preset", "p4"}, {"rc", "vbr"}, {"cq", "23"}, {"forced-idr", "1"}, {"no-scenecut", "1"}}) av_dict_set(&o, a, b, 0);
            k->bit_rate = 0;
        } else if (name == "h264_qsv") {
            k->global_quality = 23;
            k->bit_rate = 0;
            for (const auto &[a, b] : {std::pair{"preset", "faster"}, {"forced_idr", "1"}}) av_dict_set(&o, a, b, 0);
        } else if (name == "h264_amf") {
            for (const auto &[a, b] : {std::pair{"quality", "balanced"}, {"rc", "cqp"}, {"qp_i", "21"}, {"qp_p", "23"}, {"forced_idr", "1"}}) av_dict_set(&o, a, b, 0);
        } else if (name == "h264_mf") av_dict_set(&o, "hw_encoding", "1", 0);
        else k->thread_count = std::max(1, int(std::thread::hardware_concurrency()) / 2);
        if (m_out->oformat->flags & AVFMT_GLOBALHEADER) k->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        const int e = avcodec_open2(k.get(), c, &o);
        av_dict_free(&o);
        if (e < 0) return e;
        AVStream *s = avformat_new_stream(m_out.get(), nullptr);
        if (!s) return AVERROR(ENOMEM);
        s->time_base = k->time_base;
        s->avg_frame_rate = rate;
        if (const int r = avcodec_parameters_from_context(s->codecpar, k.get()); r < 0) return r;
        m_tracks[std::size_t(m_count++)] = {std::move(k), s};
        return 0;
    }
    int push(Track &t, const AVFrame *f) {
        int e = avcodec_send_frame(t.codec.get(), f);
        if (e < 0) return e;
        for (;;) {
            e = avcodec_receive_packet(t.codec.get(), m_packet.get());
            if (e == AVERROR(EAGAIN) || e == AVERROR_EOF) return 0;
            if (e < 0) return e;
            if (m_packet->duration <= 0) m_packet->duration = 1;
            av_packet_rescale_ts(m_packet.get(), t.codec->time_base, t.stream->time_base);
            m_packet->stream_index = t.stream->index;
            if (e = av_interleaved_write_frame(m_out.get(), m_packet.get()); e < 0) return e;
            ++m_written;
        }
    }
    std::unique_ptr<AVFormatContext, OutDeleter> m_out;
    std::array<Track, 2> m_tracks;
    int m_count = 0, m_written = 0;
    PacketPtr m_packet{av_packet_alloc()};
};

UINT vendor(ID3D11Device *device) {
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC d{};
    return SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&d)) ? d.VendorId : 0;
}

LightResult attempt(const LightJob &job, const fs::path &part, const std::string &encoder, bool &unfit, std::stop_token stop) {
    LightResult r;
    r.encoder = encoder;
    unfit = false;
    const auto failed = [&](int e, Fail f) { r.detail = errorText(e); r.full = e == AVERROR(ENOSPC); r.fail = f; return r; };
    Reader reader;
    if (r.fail = reader.open(job.from, job.device); r.fail != Fail::None) { r.detail = reader.detail(); return r; }
    reader.setIndex(job.index);
    const Info info = reader.info();
    lightSize(info, job.less, r.w, r.h);
    const AVRational rate = info.fpsNum > 0 && info.fpsDen > 0 && info.fpsNum < 1000000 && double(info.fpsNum) / double(info.fpsDen) <= 240
        ? AVRational{int(info.fpsNum), int(info.fpsDen)} : AVRational{30, 1};
    char comment[64];
    std::snprintf(comment, sizeof comment, "%s%d %d %d", kTag, info.showWidth, info.showHeight, int(info.alpha));
    Writer out;
    if (const int e = out.open(part, encoder, r.w, r.h, rate, comment, info.alpha); e < 0) { unfit = e != AVERROR(ENOSPC); return failed(e, Fail::Broken); }

    engine::Composer composer(job.device, job.context);
    Pictures pictures(job.device, job.context);
    // Большую картинку сначала усредняем вдвое: так в разы быстрее, а мельче копии она не станет
    const double scale = double(r.w) / std::max(1, info.showWidth);
    const int less = scale <= .25 * 1.001 ? 4 : scale <= .5 * 1.001 ? 2 : 1;
    std::array<engine::Composer::Packed, 3> ring;          // видеокарта работает, пока процессор кодирует прошлые
    const int count = job.index->size();
    int sent = 0, taken = 0, code = 0;
    const auto take = [&] {
        const bool ok = composer.unpack(ring[std::size_t(taken) % ring.size()], [&](const std::uint8_t *y, std::size_t yp, const std::uint8_t *uv, std::size_t uvp, const std::uint8_t *a, std::size_t ap) {
            code = out.put(0, taken, y, yp, uv, uvp);
            if (code >= 0 && a) code = out.put(1, taken, a, ap, nullptr, 0);
        });
        ++taken;
        return ok && code >= 0;
    };
    const auto broke = [&] { unfit = code < 0 && code != AVERROR(ENOSPC) && !out.written(); return failed(code < 0 ? code : AVERROR_EXTERNAL, Fail::Broken); };
    Frame before, now, after;
    engine::Composer::Image image;
    double told = -1;
    for (int i = 0; i < count; ++i) {
        while (job.wait && job.wait() && !stop.stop_requested()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (stop.stop_requested()) { r.fail = Fail::Stopped; return r; }
        before = std::move(now);
        now = after ? std::move(after) : reader.read(i, stop);
        after = {};
        if (reader.info().interlaced && i + 1 < count) after = reader.read(i + 1, stop);
        // Кадр не прочитался — на его месте прошлый: номера не съезжают
        if (now) if (auto x = composer.convert(pictures.make(now, reader.info(), before, after), less)) image = std::move(x);
        const auto canvas = composer.canvas(r.w, r.h, true);
        if (!canvas) return failed(AVERROR(ENOMEM), Fail::Broken);
        if (image) {
            composer.add(canvas, image);
        }
        if (!composer.pack(canvas, info.alpha, ring[std::size_t(sent++) % ring.size()])) return failed(AVERROR_EXTERNAL, Fail::Broken);
        if (sent - taken == int(ring.size()) && !take()) return broke();
        if (const double p = double(i) / count; job.progress && p - told > .001) job.progress(told = p);
    }
    while (taken < sent) if (!take()) return broke();
    if (code = out.close(); code < 0) return broke();
    return r;
}
}  // namespace

bool lightTag(const Info &i, LightTag &out) {
    int a = 0;
    if (!i.comment.starts_with(kTag)) return false;
    std::istringstream s(i.comment.substr(std::strlen(kTag)));
    if (!(s >> out.showWidth >> out.showHeight >> a)) return false;
    out.alpha = a != 0;
    return out.showWidth > 0 && out.showHeight > 0;
}

bool lightHelps(const Info &i, const core::FrameIndex &x, bool onGpu) {
    if (i.still || !i.video || x.size() < 2) return false;
    const auto points = std::int64_t(i.width) * i.height;
    if (points > 1920 * 1200) return true;
    if (points <= 640 * 480) return false;
    if (i.codec != "h264" || i.bits > 8 || i.interlaced || i.alpha) return true;
    return (!onGpu && points > 1280 * 720) || x.size() > x.keys() * 60;
}

void lightSize(const Info &i, int less, int &w, int &h) {
    const double a = std::max(1, i.showWidth), b = std::max(1, i.showHeight), most = less * 16 / 9.;
    const double k = std::min({1., less / std::min(a, b), most / std::max(a, b)});
    const auto even = [](double v) { return std::max(2, int(std::lround(v / 2)) * 2); };
    // Кодировщики видеокарт не берут совсем маленькое
    w = std::max(160, even(a * k));
    h = std::max(160, even(b * k));
}

LightResult makeLight(const LightJob &job, std::stop_token stop) {
    av_log_set_level(AV_LOG_QUIET);
    std::vector<std::string> list;
    if (!job.encoder.empty()) list = {job.encoder};
    else {
        const UINT v = vendor(job.device);
        if (v == 0x10DE) list.push_back("h264_nvenc");
        if (v == 0x8086) list.push_back("h264_qsv");
        if (v == 0x1002) list.push_back("h264_amf");
        list.push_back("h264_mf");
        list.push_back("libopenh264");
    }
    fs::path part = job.to;
    part += L".part";
    std::error_code ec;
    LightResult r;
    for (const std::string &e : list) {
        bool unfit = false;
        r = attempt(job, part, e, unfit, stop);
        if (r.fail == Fail::None) {
            // Проверяем сами: кадров столько же и опорные на месте
            core::FrameIndex x;
            if (indexFile(part, x, stop) != Fail::None || x.size() != job.index->size()) { r.fail = stop.stop_requested() ? Fail::Stopped : Fail::Broken; r.detail = "кадров не столько"; unfit = true; }
            else if (fs::rename(part, job.to, ec); ec) { r.fail = Fail::Busy; r.detail = ec.message(); }
        }
        if (r.fail == Fail::None || r.fail == Fail::Stopped || !unfit) break;
    }
    if (r.fail != Fail::None) fs::remove(part, ec);
    return r;
}

}  // namespace media
