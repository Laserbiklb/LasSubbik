#include "sound.h"
#include "ff.h"
extern "C" {
#include <libswresample/swresample.h>
}
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace media {
namespace {
struct SwrDeleter { void operator()(SwrContext *s) const { swr_free(&s); } };
constexpr std::int64_t kWarm = kRate / 10;     // столько после перехода сжатый звук ещё неточен
constexpr std::int64_t kNear = kRate * 2;      // ближе — дочитать быстрее, чем искать
}  // namespace

struct Sound::Impl {
    FormatPtr format;
    CodecPtr codec;
    PacketPtr packet{av_packet_alloc()};
    FramePtr frame{av_frame_alloc()};
    std::unique_ptr<SwrContext, SwrDeleter> swr;
    std::stop_token stop;
    std::string detail;
    int stream = -1, number = 0, seeks = 0;
    bool center = false;
    // Во что настроен пересчёт
    AVChannelLayout layout{};
    int rate = 0, sampleFormat = -1;
    bool mono = false;
    int unit = 1;                              // столько входных отсчётов — целое число выходных

    bool started = false, ended = false;       // место в файле известно; прочитан до конца
    std::int64_t next = 0;                     // номер следующего входного отсчёта от нуля файла
    std::int64_t gridAt = 0;                   // контейнер хранит время грубо: пакеты стоят по этой сетке
    int gridStep = 0;
    int counted = 0;                           // кадров от начала файла, для сетки

    std::int64_t known = 0;                    // раньше этого места не читали
    std::int64_t at = 0;                       // место первого отсчёта запаса
    std::vector<float> have;                   // запас, парами
    // Начало файла хранится готовым: переход в начало мгновенный, а у сжатого звука ещё и точный —
    // пометка, сколько отсчётов обрезать, после перехода теряется
    std::int64_t headAt = 0, headEnd = INT64_MIN;
    std::vector<float> head;
    std::filesystem::path file;

    ~Impl() { av_channel_layout_uninit(&layout); }
    std::int64_t end() const { return at + std::int64_t(have.size() / 2); }

    std::int64_t zero(AVRational tb) const { return format->start_time == AV_NOPTS_VALUE ? 0 : av_rescale_q(format->start_time, {1, AV_TIME_BASE}, tb); }

    // Начали с нового места: пересчёт — с чистого листа
    void fresh() { started = false; swr.reset(); }

    void push(std::int64_t to, const float *p, int n) {  // отсчёты с места to; пропуск — тишина
        if (have.empty()) at = to;
        if (to < end()) { const auto skip = std::min<std::int64_t>(end() - to, n); p += skip * 2; n -= int(skip); to += skip; }
        if (n <= 0) return;
        if (to - end() > kRate) { have.clear(); at = to; }
        else have.resize(have.size() + std::size_t(to - end()) * 2);
        have.insert(have.end(), p, p + std::size_t(n) * 2);
    }

    std::int64_t outAt = 0;                    // место следующего отсчёта из пересчёта
    std::vector<float> tmp;
    void convert(const std::uint8_t *const *in, int n) {
        const int room = std::max(0, swr_get_out_samples(swr.get(), n)) + 16;
        tmp.resize(std::size_t(room) * 2);
        std::uint8_t *out[1]{reinterpret_cast<std::uint8_t *>(tmp.data())};
        const int got = swr_convert(swr.get(), out, room, const_cast<const std::uint8_t **>(in), n);
        if (got <= 0) return;
        if (mono) for (int i = got; i--;) tmp[std::size_t(i) * 2] = tmp[std::size_t(i) * 2 + 1] = tmp[std::size_t(i)];
        push(outAt, tmp.data(), got);
        outAt += got;
    }
    void drain() { if (swr) { convert(nullptr, 0); swr.reset(); } }

    bool tune(const AVFrame *f) {
        if (swr && rate == f->sample_rate && sampleFormat == f->format && !av_channel_layout_compare(&layout, &f->ch_layout)) return true;
        drain();
        started = false;
        rate = f->sample_rate;
        sampleFormat = f->format;
        av_channel_layout_uninit(&layout);
        if (f->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default(&layout, f->ch_layout.nb_channels);
        else av_channel_layout_copy(&layout, &f->ch_layout);
        mono = f->ch_layout.nb_channels == 1;  // моно — в оба уха той же громкости
        AVChannelLayout out = mono ? AVChannelLayout(AV_CHANNEL_LAYOUT_MONO) : AVChannelLayout(AV_CHANNEL_LAYOUT_STEREO);
        SwrContext *s = nullptr;
        if (swr_alloc_set_opts2(&s, &out, AV_SAMPLE_FMT_FLT, kRate, &layout, AVSampleFormat(f->format), rate, 0, nullptr) < 0) return false;
        swr.reset(s);
        av_opt_set_int(s, "filter_size", 64, 0);
        av_opt_set_double(s, "cutoff", .97, 0);
        if (const int place = av_channel_layout_index_from_channel(&layout, AV_CHAN_FRONT_CENTER); center && !mono && place >= 0) {
            std::vector<double> take(std::size_t(layout.nb_channels) * 2);   // центр — в оба уха, прочего не слышно
            take[std::size_t(place)] = take[std::size_t(place + layout.nb_channels)] = 1;
            swr_set_matrix(s, take.data(), layout.nb_channels);
        }
        if (const int e = swr_init(s); e < 0) { detail = errorText(e); swr.reset(); return false; }
        unit = rate / std::gcd(rate, kRate);
        // Сбились с сетки из-за другой раскладки: следующую не угадываем
        av_channel_layout_uninit(&layout);
        av_channel_layout_copy(&layout, &f->ch_layout);
        return true;
    }

    void take(const AVFrame *f) {
        if (f->nb_samples <= 0 || f->sample_rate <= 0) return;
        if (!tune(f)) return;
        const AVStream *s = format->streams[stream];
        const AVRational tb = s->time_base;
        const std::int64_t pts = f->pts != AV_NOPTS_VALUE ? f->pts : f->best_effort_timestamp;
        std::int64_t place = next;
        if (pts != AV_NOPTS_VALUE) {
            place = av_rescale_q(pts - zero(tb), tb, {1, rate});
            const bool coarse = std::int64_t(tb.num) * rate > tb.den;
            if (coarse && gridStep > 0 && !started) {
                const std::int64_t k = std::llround(double(place - gridAt) / gridStep), g = gridAt + k * gridStep;
                if (std::llabs(g - place) <= rate / 900) place = g;
            }
            // Время пакетов дрожит на доли миллисекунды — звук от этого не рвётся
            if (started && std::llabs(place - next) <= std::max<std::int64_t>(rate / 100, tb.num * std::int64_t(rate) / tb.den + 1)) place = next;
        } else if (!started && counted) return;
        const std::uint8_t *in[AV_NUM_DATA_POINTERS * 8]{};
        const bool planar = av_sample_fmt_is_planar(AVSampleFormat(f->format));
        const int channels = f->ch_layout.nb_channels, bytes = av_get_bytes_per_sample(AVSampleFormat(f->format));
        if (planar && channels > int(std::size(in))) return;
        for (int i = 0; i < (planar ? channels : 1); ++i) in[i] = f->extended_data[i];
        int n = f->nb_samples;
        std::int64_t from = place;
        if (!started || place != next) {
            if (started) { drain(); if (!tune(f)) return; }
            // Пересчёт начинается там, где входной и выходной отсчёты совпадают: иначе после каждого
            // перехода звук сдвигался бы на долю отсчёта
            std::int64_t skip = unit <= 8192 ? (unit - from % unit) % unit : 0;
            if (skip >= n) { next = place + n; if (!started) return; started = false; return; }
            for (auto &p : in) if (p) p += skip * bytes * (planar ? 1 : channels);
            from += skip;
            n -= int(skip);
            outAt = core::scaled(from, kRate, rate);
            if (!started) known = std::max(known, outAt);
            started = true;
        }
        convert(in, n);
        next = place + f->nb_samples;
    }

    // Следующий кусок файла; ложь — конец или остановлено
    bool more() {
        if (ended) return false;
        for (;;) {
            int e = avcodec_receive_frame(codec.get(), frame.get());
            if (!e) {
                const bool begin = counted >= 0 && counted < 3;
                take(frame.get());
                if (begin) {
                    ++counted;
                    if (counted == 1) gridAt = next;
                    if (counted == 2) gridStep = frame->nb_samples;
                    if (counted == 3 && gridStep != frame->nb_samples) gridStep = 0;
                }
                av_frame_unref(frame.get());
                return true;
            }
            if (e == AVERROR_EOF) { drain(); ended = true; return false; }
            if (stop.stop_requested()) return false;
            e = av_read_frame(format.get(), packet.get());
            if (e < 0) {
                if (stop.stop_requested()) return false;
                if (e != AVERROR_EOF) detail = errorText(e);
                avcodec_send_packet(codec.get(), nullptr);
                continue;
            }
            if (packet->stream_index == stream) avcodec_send_packet(codec.get(), packet.get());  // испорченный пакет пропускается
            av_packet_unref(packet.get());
        }
    }

    void clear() {
        avcodec_flush_buffers(codec.get());
        fresh();
        have.clear();
        ended = false;
        next = 0;
    }

    bool seek(std::int64_t to) {
        ++seeks;
        const bool ogg = !std::strcmp(format->iformat->name, "ogg");   // в последнем куске OGG время неверное: заходим издалека
        for (const std::int64_t back : {std::int64_t(kRate / 4), std::int64_t(kRate), std::int64_t(kRate) * 5, std::int64_t(-1)}) {
            const std::int64_t goal = to - (ogg && back > 0 ? std::max<std::int64_t>(back, kRate * 2) : back);
            if (back < 0 || goal <= 0) return restart();
            clear();
            counted = -1;
            const AVStream *s = format->streams[stream];
            const std::int64_t first = s->start_time == AV_NOPTS_VALUE ? 0 : s->start_time;
            const std::int64_t ts = zero(s->time_base) + av_rescale_q(goal, {1, kRate}, s->time_base);
            if (ts <= first) return restart();
            int e = avformat_seek_file(format.get(), stream, INT64_MIN, ts, ts, 0);
            if (e < 0) e = av_seek_frame(format.get(), stream, ts, AVSEEK_FLAG_BACKWARD);
            if (e < 0) continue;
            known = INT64_MIN / 2;
            while (!started && more()) {}
            if (stop.stop_requested()) return false;
            if (!started) continue;                // за концом ничего не нашлось — ищем раньше
            known = outAtFirst() + kWarm;
            if (known <= to) return true;
        }
        return true;
    }
    // Открыть заново и читать с начала
    bool restart() {
        have.clear();
        fresh();
        ended = false;
        next = 0;
        counted = 0;
        codec.reset();
        if (const int e = begin(); e < 0) { detail = errorText(e); ended = true; }
        known = INT64_MIN / 2;                 // раньше начала — тишина
        return !stop.stop_requested();
    }
    int begin() {
        if (const int e = openFile(file, format, &stop); e < 0) return e;
        AVFormatContext *f = format.get();
        for (unsigned i = 0, n = 0; stream < 0 && number > 0 && i < f->nb_streams; ++i)
            if (f->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && int(++n) == number) stream = int(i);
        if (stream < 0) stream = av_find_best_stream(f, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        if (stream < 0 || stream >= int(f->nb_streams) || f->streams[stream]->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) return AVERROR_STREAM_NOT_FOUND;
        for (unsigned i = 0; i < f->nb_streams; ++i) f->streams[i]->discard = int(i) == stream ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
        const AVCodec *c = avcodec_find_decoder(f->streams[stream]->codecpar->codec_id);
        if (!c) return AVERROR_DECODER_NOT_FOUND;
        codec.reset(avcodec_alloc_context3(c));
        avcodec_parameters_to_context(codec.get(), f->streams[stream]->codecpar);
        codec->pkt_timebase = f->streams[stream]->time_base;
        return std::min(0, avcodec_open2(codec.get(), c, nullptr));
    }
    std::int64_t outAtFirst() const { return have.empty() ? outAt : at; }
};

Sound::Sound() : d(std::make_unique<Impl>()) { av_log_set_level(AV_LOG_QUIET); }
Sound::~Sound() = default;
std::string Sound::detail() const { return d->detail; }
int Sound::seeks() const { return d->seeks; }

Fail Sound::open(const std::filesystem::path &file, int number, bool center) {
    d = std::make_unique<Impl>();
    d->file = file;
    d->number = number;
    d->center = center;
    if (const int e = d->begin(); e < 0) {
        d->detail = errorText(e);
        d->codec.reset();
        return e == AVERROR_STREAM_NOT_FOUND ? Fail::NoSound : e == AVERROR_DECODER_NOT_FOUND || d->format ? Fail::NoDecoder : failOf(e);
    }
    while ((!d->started || d->end() < d->at + kRate) && d->more()) {}
    if (!d->started && d->have.empty()) return Fail::Broken;
    d->known = INT64_MIN / 2;
    d->head = d->have;
    d->headAt = d->at;
    d->headEnd = d->end();
    return Fail::None;
}

bool Sound::read(std::int64_t from, float *out, int count, std::stop_token stop) {
    std::fill_n(out, std::size_t(count) * 2, 0.f);
    if (!d->codec || count <= 0) return true;
    d->stop = stop;
    const std::int64_t to = from + count;
    const bool past = d->ended && from >= d->end();
    const bool jump = !past && (from < d->known || from > d->end() + kNear);
    if (jump && from < d->headEnd) {
        const std::int64_t a = std::max(from, d->headAt), b = std::min(to, d->headEnd);
        if (a < b) std::memcpy(out + (a - from) * 2, d->head.data() + (a - d->headAt) * 2, std::size_t(b - a) * 2 * sizeof(float));
        return to <= d->headEnd || read(d->headEnd, out + (d->headEnd - from) * 2, int(to - d->headEnd), stop);
    }
    if (jump)
        if (!d->seek(from)) { d->known = INT64_MAX; return false; }
    while (d->have.empty() || d->end() < to) {
        // Прочитанное раньше нужного места не копим
        if (const std::int64_t old = std::min(from, d->end()) - d->at; !d->have.empty() && old > kRate) {
            d->have.erase(d->have.begin(), d->have.begin() + std::ptrdiff_t(old * 2));
            d->at += old;
            d->known = d->at;
        }
        if (!d->more()) break;
    }
    if (stop.stop_requested()) { d->known = INT64_MAX; return false; }  // оборвано посередине: дальше — с поиска
    const std::int64_t a = std::max(from, d->at), b = std::min(to, d->end());
    if (!d->have.empty() && a < b) std::memcpy(out + (a - from) * 2, d->have.data() + (a - d->at) * 2, std::size_t(b - a) * 2 * sizeof(float));
    d->stop = {};
    return true;
}

}  // namespace media
