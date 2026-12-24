#pragma once
// Общее для чтения видео и звука: своё для FFmpeg, наружу не выходит.
#include "files.h"
#include "frames.h"
#include "reader.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avstring.h>
#include <libavutil/opt.h>
}

namespace media {

struct FormatDeleter { void operator()(AVFormatContext *f) const { avformat_close_input(&f); } };
struct CodecDeleter { void operator()(AVCodecContext *c) const { avcodec_free_context(&c); } };
struct PacketDeleter { void operator()(AVPacket *p) const { av_packet_free(&p); } };
struct FrameDeleter { void operator()(AVFrame *f) const { av_frame_free(&f); } };
struct BufferDeleter { void operator()(AVBufferRef *b) const { av_buffer_unref(&b); } };
using FormatPtr = std::unique_ptr<AVFormatContext, FormatDeleter>;
using CodecPtr = std::unique_ptr<AVCodecContext, CodecDeleter>;
using PacketPtr = std::unique_ptr<AVPacket, PacketDeleter>;
using FramePtr = std::unique_ptr<AVFrame, FrameDeleter>;
using BufferPtr = std::unique_ptr<AVBufferRef, BufferDeleter>;

inline std::string errorText(int e) {
    char s[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(e, s, sizeof s);
    return s;
}
inline Fail failOf(int e) {
    if (e == AVERROR(ENOENT)) return Fail::NotFound;
    if (e == AVERROR(EACCES) || e == AVERROR(EPERM) || e == AVERROR(EBUSY)) return Fail::Busy;
    if (e == AVERROR_EXIT) return Fail::Stopped;
    return Fail::NotMedia;
}
inline int interrupted(void *p) { return static_cast<const std::stop_token *>(p)->stop_requested(); }

inline int openFile(const std::filesystem::path &file, FormatPtr &out, const std::stop_token *stop, AVIOContext *own = nullptr) {
    // Только этот файл: плейлисты и «подключи соседний адрес» внутри чужого файла не выполняются
    AVFormatContext *f = avformat_alloc_context();
    if (!f) return AVERROR(ENOMEM);
    if (stop) f->interrupt_callback = {interrupted, const_cast<std::stop_token *>(stop)};
    if (own) { f->pb = own; f->flags |= AVFMT_FLAG_CUSTOM_IO; }
    f->flags |= AVFMT_FLAG_GENPTS;                // в .mpg и .vob время записано не у каждого кадра: остальное считает FFmpeg
    AVDictionary *o = nullptr;
    av_dict_set(&o, "protocol_whitelist", "file", 0);
    std::string name = "file:" + core::toUtf8(file);
    const AVInputFormat *as = nullptr;
    if (std::error_code ec; std::filesystem::is_directory(file, ec)) {       // папка кадров — одно видео
        const auto run = core::framesIn(file);
        if (!run) { av_dict_free(&o); avformat_free_context(f); return AVERROR_INVALIDDATA; }
        const auto plain = [](const std::string &s) { std::string r; for (const char c : s) r += c == '%' ? "%%" : std::string(1, c); return r; };
        name = plain(name) + "/" + plain(run->prefix) + (run->digits ? "%0" + std::to_string(run->digits) + "d" : "%d") + plain(run->suffix);
        as = av_find_input_format("image2");
        av_dict_set(&o, "pattern_type", "sequence", 0);
        av_dict_set_int(&o, "start_number", run->first, 0);
        av_dict_set_int(&o, "start_number_range", 1, 0);
        av_dict_set_int(&o, "framerate", core::kFrameRate, 0);
    } else av_dict_set(&o, "pattern_type", "none", 0);     // «кадр%d.png» — имя одной картинки, а не шаблон
    int e = avformat_open_input(&f, name.c_str(), as, &o);
    av_dict_free(&o);
    if (e < 0) return e;                          // контекст уже освобождён
    out.reset(f);
    for (const char *n : {"hls", "dash", "concat", "sdp", "rtsp"})
        if (av_match_name(n, f->iformat->name)) return AVERROR_INVALIDDATA;
    e = avformat_find_stream_info(f, nullptr);
    return e < 0 ? e : 0;
}
inline std::int64_t flicks(std::int64_t v, AVRational tb) { return core::scaled(v, tb.num * core::kFlicks, tb.den); }

}  // namespace media
