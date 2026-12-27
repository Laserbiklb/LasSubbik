#include "flac.h"
#include "ff.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace media {
namespace {
struct Memory { std::string data; std::size_t at = 0; };       // файл в памяти: в конце FLAC дописывает своё начало
int write(void *o, const std::uint8_t *b, int n) {
    auto &m = *static_cast<Memory *>(o);
    if (m.data.size() < m.at + std::size_t(n)) m.data.resize(m.at + std::size_t(n));
    std::memcpy(m.data.data() + m.at, b, std::size_t(n));
    m.at += std::size_t(n);
    return n;
}
std::int64_t seek(void *o, std::int64_t to, int how) {
    auto &m = *static_cast<Memory *>(o);
    if (how & AVSEEK_SIZE) return std::int64_t(m.data.size());
    const std::int64_t base = how == SEEK_SET ? 0 : how == SEEK_CUR ? std::int64_t(m.at) : std::int64_t(m.data.size());
    if (base + to < 0) return AVERROR(EINVAL);
    m.at = std::size_t(base + to);
    return base + to;
}
struct Out {
    AVFormatContext *f = nullptr;
    AVIOContext *io = nullptr;
    ~Out() { if (f) avformat_free_context(f); if (io) { av_freep(&io->buffer); avio_context_free(&io); } }
};
}  // namespace

std::string flacOf(std::int64_t count, const std::function<std::vector<float>(std::int64_t, std::int64_t)> &read, std::stop_token stop) {
    constexpr std::int64_t kOnce = 10 * 16000;
    Memory m;
    Out o;
    const AVCodec *c = avcodec_find_encoder(AV_CODEC_ID_FLAC);
    if (!c || count <= 0 || avformat_alloc_output_context2(&o.f, nullptr, "flac", nullptr) < 0) return {};
    auto *buffer = static_cast<std::uint8_t *>(av_malloc(1 << 16));
    if (!buffer) return {};
    o.io = avio_alloc_context(buffer, 1 << 16, 1, &m, nullptr, write, seek);
    if (!o.io) { av_free(buffer); return {}; }
    o.f->pb = o.io;
    CodecPtr k(avcodec_alloc_context3(c));
    if (!k) return {};
    k->sample_rate = 16000;
    k->sample_fmt = AV_SAMPLE_FMT_S16;
    k->time_base = {1, 16000};
    av_channel_layout_default(&k->ch_layout, 1);
    if (avcodec_open2(k.get(), c, nullptr) < 0) return {};
    AVStream *s = avformat_new_stream(o.f, nullptr);
    if (!s || avcodec_parameters_from_context(s->codecpar, k.get()) < 0 || avformat_write_header(o.f, nullptr) < 0) return {};
    PacketPtr packet(av_packet_alloc());
    const auto drain = [&] {
        for (;;) {
            const int e = avcodec_receive_packet(k.get(), packet.get());
            if (e == AVERROR(EAGAIN) || e == AVERROR_EOF) return true;
            if (e < 0) return false;
            av_packet_rescale_ts(packet.get(), k->time_base, s->time_base);
            packet->stream_index = 0;
            if (av_interleaved_write_frame(o.f, packet.get()) < 0) return false;
        }
    };
    const int size = std::max(1, k->frame_size);
    std::vector<float> have;
    std::int64_t sent = 0;
    for (std::int64_t at = 0; at < count;) {
        if (stop.stop_requested()) return {};
        const auto x = read(at, std::min(count, at + kOnce));
        if (x.empty()) return {};
        at += std::int64_t(x.size());
        have.insert(have.end(), x.begin(), x.end());
        std::size_t used = 0;
        while (have.size() - used >= std::size_t(size) || (at >= count && used < have.size())) {
            const int n = int(std::min(have.size() - used, std::size_t(size)));
            FramePtr f(av_frame_alloc());
            if (!f) return {};
            f->format = AV_SAMPLE_FMT_S16;
            f->nb_samples = n;
            f->sample_rate = 16000;
            av_channel_layout_default(&f->ch_layout, 1);
            if (av_frame_get_buffer(f.get(), 0) < 0) return {};
            auto *to = reinterpret_cast<std::int16_t *>(f->data[0]);
            for (int i = 0; i < n; ++i) to[i] = std::int16_t(std::lround(std::clamp(double(have[used + std::size_t(i)]), -1., 1.) * 32767));
            f->pts = sent;
            sent += n;
            used += std::size_t(n);
            if (avcodec_send_frame(k.get(), f.get()) < 0 || !drain()) return {};
        }
        have.erase(have.begin(), have.begin() + std::ptrdiff_t(used));
    }
    if (avcodec_send_frame(k.get(), nullptr) < 0 || !drain() || av_write_trailer(o.f) < 0) return {};
    avio_flush(o.io);
    return std::move(m.data);
}

bool flacFile(const std::filesystem::path &file, std::int64_t count, const std::function<bool(std::int64_t, float *, int)> &read, std::stop_token stop) {
    const std::u8string u = file.u8string();
    const std::string name(u.begin(), u.end());
    struct File {
        AVFormatContext *f = nullptr;
        ~File() { if (f) { if (f->pb) avio_closep(&f->pb); avformat_free_context(f); } }
    };
    const auto make = [&] {
        File o;
        const AVCodec *c = avcodec_find_encoder(AV_CODEC_ID_FLAC);
        if (!c || count <= 0 || avformat_alloc_output_context2(&o.f, nullptr, "flac", nullptr) < 0) return false;
        CodecPtr k(avcodec_alloc_context3(c));
        if (!k) return false;
        k->sample_rate = 48000;
        k->sample_fmt = AV_SAMPLE_FMT_S32;                 // в старших 24 битах
        k->bits_per_raw_sample = 24;
        k->time_base = {1, 48000};
        av_channel_layout_default(&k->ch_layout, 2);
        if (avcodec_open2(k.get(), c, nullptr) < 0) return false;
        AVStream *s = avformat_new_stream(o.f, nullptr);
        if (!s || avcodec_parameters_from_context(s->codecpar, k.get()) < 0 || avio_open(&o.f->pb, name.c_str(), AVIO_FLAG_WRITE) < 0 || avformat_write_header(o.f, nullptr) < 0) return false;
        PacketPtr packet(av_packet_alloc());
        const auto drain = [&] {
            for (;;) {
                const int e = avcodec_receive_packet(k.get(), packet.get());
                if (e == AVERROR(EAGAIN) || e == AVERROR_EOF) return true;
                if (e < 0) return false;
                av_packet_rescale_ts(packet.get(), k->time_base, s->time_base);
                packet->stream_index = 0;
                if (av_interleaved_write_frame(o.f, packet.get()) < 0) return false;
            }
        };
        const int size = k->frame_size > 0 ? k->frame_size : 4096;
        std::vector<float> have(std::size_t(size) * 2);
        for (std::int64_t at = 0; at < count;) {
            const int n = int(std::min<std::int64_t>(size, count - at));
            if (stop.stop_requested() || !read(at, have.data(), n)) return false;
            FramePtr f(av_frame_alloc());
            if (!f) return false;
            f->format = AV_SAMPLE_FMT_S32;
            f->nb_samples = n;
            f->sample_rate = 48000;
            av_channel_layout_default(&f->ch_layout, 2);
            if (av_frame_get_buffer(f.get(), 0) < 0) return false;
            auto *to = reinterpret_cast<std::int32_t *>(f->data[0]);
            for (std::size_t i = 0; i < std::size_t(n) * 2; ++i) to[i] = std::int32_t(std::clamp<std::int64_t>(std::llround(double(have[i]) * 8388608), -8388608, 8388607)) * 256;
            f->pts = at;
            at += n;
            if (avcodec_send_frame(k.get(), f.get()) < 0 || !drain()) return false;
        }
        return avcodec_send_frame(k.get(), nullptr) >= 0 && drain() && av_write_trailer(o.f) >= 0 && avio_closep(&o.f->pb) >= 0;
    };
    if (make()) return true;
    std::error_code ec;
    std::filesystem::remove(file, ec);
    return false;
}
}  // namespace media
