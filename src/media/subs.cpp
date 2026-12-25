#include "subs.h"
#include "ff.h"

namespace media {
namespace {
// Субтитры .vtt внутри .mp4 лежат коробками: vttc — реплика, payl — её текст, vtte — тишина
std::string boxed(std::string_view s) {
    std::string r;
    while (s.size() >= 8) {
        std::size_t n = 0;
        for (int i = 0; i < 4; ++i) n = n << 8 | static_cast<unsigned char>(s[std::size_t(i)]);
        if (n < 8 || n > s.size()) break;
        const std::string_view type = s.substr(4, 4), in = s.substr(8, n - 8);
        if (type == "vttc") { const std::string t = boxed(in); if (!r.empty() && !t.empty()) r += '\n'; r += t; }
        else if (type == "payl") r += in;
        s.remove_prefix(n);
    }
    return r;
}
}  // namespace

Fail readSubs(const std::filesystem::path &file, int stream, RawTrack &out, std::stop_token stop, const std::function<void(double)> &part) {
    out = {};
    FormatPtr f;
    if (const int e = openFile(file, f, &stop); e < 0) return stop.stop_requested() ? Fail::Stopped : failOf(e);
    if (stream < 0 || stream >= int(f->nb_streams) || f->streams[stream]->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE) return Fail::NotMedia;
    const AVStream *s = f->streams[stream];
    for (unsigned i = 0; i < f->nb_streams; ++i) if (int(i) != stream) f->streams[i]->discard = AVDISCARD_ALL;
    const AVCodecParameters *p = s->codecpar;
    out.kind = p->codec_id == AV_CODEC_ID_ASS ? core::RawKind::Ass : p->codec_id == AV_CODEC_ID_WEBVTT ? core::RawKind::Vtt : p->codec_id == AV_CODEC_ID_MOV_TEXT ? core::RawKind::Mov : core::RawKind::Srt;
    const bool boxes = p->codec_tag == MKTAG('w', 'v', 't', 't');
    if (out.kind == core::RawKind::Ass && p->extradata) out.header.assign(reinterpret_cast<const char *>(p->extradata), std::size_t(p->extradata_size));
    // Ноль — начало картинки; картинки нет — начало файла
    std::int64_t zero = f->start_time == AV_NOPTS_VALUE ? 0 : flicks(f->start_time, {1, AV_TIME_BASE});
    if (const int v = av_find_best_stream(f.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0); v >= 0 && f->streams[v]->start_time != AV_NOPTS_VALUE) zero = flicks(f->streams[v]->start_time, f->streams[v]->time_base);
    const auto ms = [](std::int64_t t) { constexpr std::int64_t k = core::kFlicks / 1000; return (t >= 0 ? t + k / 2 : t - k / 2) / k; };
    const std::int64_t size = f->pb ? avio_size(f->pb) : 0;
    PacketPtr k(av_packet_alloc());
    if (!k) return Fail::NotMedia;
    for (;;) {
        if (stop.stop_requested()) return Fail::Stopped;
        const int e = av_read_frame(f.get(), k.get());
        if (e < 0) {                               // оборванный файл — то, что успели
            if (stop.stop_requested()) return Fail::Stopped;
            if (e != AVERROR_EOF && out.cues.empty()) return Fail::Broken;
            break;
        }
        if (part && size > 0) part(std::clamp(double(avio_tell(f->pb)) / double(size), 0., 1.));
        if (k->stream_index == stream && k->size > 0 && k->pts != AV_NOPTS_VALUE) {
            const std::string_view bytes(reinterpret_cast<const char *>(k->data), std::size_t(k->size));
            const std::int64_t a = flicks(k->pts, s->time_base) - zero;
            out.cues.push_back({ms(a), k->duration > 0 ? std::max<std::int64_t>(1, ms(a + flicks(k->duration, s->time_base)) - ms(a)) : 0, boxes ? boxed(bytes) : std::string(bytes)});
        }
        av_packet_unref(k.get());
    }
    if (part) part(1);                             // у .mp4 реплики могут лежать в начале
    return Fail::None;
}

}  // namespace media
