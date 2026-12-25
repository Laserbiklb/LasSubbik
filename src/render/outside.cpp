#include "outside.h"
#include <algorithm>
#include <cmath>
extern "C" {
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
}

namespace render {
using core::RenderCodec;

namespace {
bool pipe(sound::Handle &read, sound::Handle &write, DWORD size) { return CreatePipe(&read.h, &write.h, nullptr, size) != 0; }
int heard(void *from, std::uint8_t *to, int size) {
    DWORD n = 0;
    if (!ReadFile(static_cast<HANDLE>(from), to, DWORD(size), &n, nullptr)) return GetLastError() == ERROR_BROKEN_PIPE ? AVERROR_EOF : AVERROR(EIO);
    return n ? int(n) : AVERROR_EOF;
}
}  // namespace

int Outside::open(const std::filesystem::path &exe, const core::RenderSetup &s, int w, int h, AVRational rate, std::stop_token stop) {
    const bool h265 = s.codec == RenderCodec::H265, ten = h265 && s.ten;
    m_format = ten ? AV_PIX_FMT_YUV420P10 : AV_PIX_FMT_YUV420P;
    m_base = av_inv_q(rate);
    m_gop = std::max(1, int(std::lround(2 * av_q2d(rate))));
    std::string a = "-hide_banner -nostdin -loglevel error -f rawvideo -pix_fmt " + std::string(av_get_pix_fmt_name(m_format));
    a += " -video_size " + std::to_string(w) + "x" + std::to_string(h) + " -framerate " + std::to_string(rate.num) + "/" + std::to_string(rate.den) + " -i pipe:0";
    // Кадры уже в нужном цвете: программа только ставит метки
    a += " -vf setparams=range=tv:color_primaries=bt709:color_trc=bt709:colorspace=bt709:chroma_location=left -fps_mode passthrough";
    a += h265 ? " -c:v libx265 -x265-params log-level=error:open-gop=0 -preset " + std::string(s.quick ? "superfast" : "medium") + " -profile:v " + (ten ? "main10" : "main")
              : " -c:v libx264 -preset " + std::string(s.quick ? "veryfast" : "slow") + " -profile:v high";
    a += " -crf " + std::to_string(core::renderNumber(core::RenderMaker::Cpu, s.codec, s.quality)) + " -g " + std::to_string(m_gop);
    a += " -force_key_frames \"expr:eq(mod(n," + std::to_string(m_gop) + "),0)\" -forced-idr 1 -flags +global_header -flush_packets 1 -f nut pipe:1";

    sound::Handle in, out, err;
    if (!pipe(in, m_in, 4 << 20) || !pipe(m_out, out, 1 << 20) || !pipe(m_err, err, 1 << 16)) return AVERROR(ENOMEM);
    m_process = sound::launch(exe.wstring(), std::wstring(a.begin(), a.end()), {in.h, out.h, err.h}, nullptr, BELOW_NORMAL_PRIORITY_CLASS, true);
    if (!m_process.h) return AVERROR_ENCODER_NOT_FOUND;
    m_ears = std::jthread([this] {
        char b[512];
        for (DWORD n = 0; ReadFile(m_err.h, b, sizeof b, &n, nullptr) && n;) {
            std::lock_guard g(m_lock);
            if (m_words.size() < 2000) m_words.append(b, n);
        }
    });
    m_reader = std::jthread([this] { listen(); });
    // Остановили, пока программа не берёт кадр, — закрывается она, и ожидание кончается само
    m_halt.emplace(stop, std::function<void()>([p = m_process.h] { TerminateProcess(p, 1); }));
    return 0;
}

Outside::~Outside() {
    m_halt.reset();
    if (m_process.h) TerminateProcess(m_process.h, 1);     // закончившейся это не вредит
    m_in.close();
    if (m_reader.joinable()) m_reader.join();
    if (m_ears.joinable()) m_ears.join();
    m_input.reset();
    if (m_io) { av_freep(&m_io->buffer); avio_context_free(&m_io); }
}

void Outside::listen() {
    int e = 0;
    AVFormatContext *f = avformat_alloc_context();
    auto *room = static_cast<std::uint8_t *>(av_malloc(1 << 16));
    m_io = room ? avio_alloc_context(room, 1 << 16, 0, m_out.h, heard, nullptr, nullptr) : nullptr;
    if (!f || !m_io) { avformat_free_context(f); if (!m_io) av_free(room); e = AVERROR(ENOMEM); }
    else {
        f->pb = m_io;
        f->flags |= AVFMT_FLAG_CUSTOM_IO;
        e = avformat_open_input(&f, nullptr, av_find_input_format("nut"), nullptr);      // при неудаче освобождает сама
        if (e >= 0) { m_input.reset(f); if (!f->nb_streams) e = AVERROR_INVALIDDATA; }
    }
    // NUT сдвигает показ, чтобы время записи не было меньше нуля, а само его у первых кадров теряет.
    // Первым приходит кадр 0: на сколько сдвинут он, на столько запись опережает показ; кадры идут ровно по одному
    std::int64_t shift = 0, n = 0;
    while (e >= 0) {
        media::PacketPtr p(av_packet_alloc());
        if (!p) { e = AVERROR(ENOMEM); break; }
        if (e = av_read_frame(m_input.get(), p.get()); e < 0) break;
        av_packet_rescale_ts(p.get(), m_input->streams[0]->time_base, m_base);
        if (!n) shift = p->pts;
        p->pts -= shift;
        p->dts = n++ - shift;
        p->duration = 1;
        { std::lock_guard g(m_lock); m_ready.push_back(std::move(p)); }
        m_wake.notify_all();
    }
    { std::lock_guard g(m_lock); m_over = true; m_code = e == AVERROR_EOF ? 0 : e; }
    m_wake.notify_all();
}

int Outside::send(const AVFrame *f) {
    const int size = av_image_get_buffer_size(AVPixelFormat(f->format), f->width, f->height, 1);
    if (size < 0) return size;
    m_room.resize(std::size_t(size));
    if (const int e = av_image_copy_to_buffer(m_room.data(), size, f->data, f->linesize, AVPixelFormat(f->format), f->width, f->height, 1); e < 0) return e;
    for (std::size_t at = 0; at < m_room.size();) {
        DWORD n = 0;
        if (!WriteFile(m_in.h, m_room.data() + at, DWORD(m_room.size() - at), &n, nullptr)) return AVERROR_EXTERNAL;
        at += n;
    }
    return 0;
}

int Outside::finish() { m_in.close(); return 0; }

media::PacketPtr Outside::next(bool wait) {
    std::unique_lock g(m_lock);
    if (wait) m_wake.wait(g, [&] { return m_over || !m_ready.empty(); });
    if (m_ready.empty()) return {};
    media::PacketPtr p = std::move(m_ready.front());
    m_ready.pop_front();
    return p;
}

int Outside::result() {
    { std::lock_guard g(m_lock); if (m_code) return m_code; }
    DWORD code = 1;
    if (WaitForSingleObject(m_process.h, 10000) != WAIT_OBJECT_0 || !GetExitCodeProcess(m_process.h, &code) || code) return AVERROR_EXTERNAL;
    return 0;
}

std::string Outside::said() { std::lock_guard g(m_lock); return m_words; }

}  // namespace render
