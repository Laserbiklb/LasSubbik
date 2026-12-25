#include "original.h"
#include "speed.h"
#include "tape.h"

namespace render {
using core::FrameIndex;

Tape::Tape(const std::filesystem::path &file, std::stop_token stop) : m_stop(std::move(stop)) {
    if (media::openFile(file, m_format, &m_stop) < 0) { m_format.reset(); return; }
    m_stream = av_find_best_stream(m_format.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    for (unsigned i = 0; i < m_format->nb_streams; ++i) m_format->streams[i]->discard = int(i) == m_stream ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
}

media::PacketPtr Tape::read() {
    for (;;) {
        media::PacketPtr p(av_packet_alloc());
        if (!p || av_read_frame(m_format.get(), p.get()) < 0) return {};
        if (p->stream_index == m_stream) return p;
    }
}

bool Tape::seek(const FrameIndex::Key &key) {
    // Не попали или проскочили — с самого начала
    for (int tries = 0; tries < 2; ++tries) {
        const std::int64_t to = tries ? INT64_MIN : key.dts != AV_NOPTS_VALUE ? key.dts : key.pts;
        if (avformat_seek_file(m_format.get(), m_stream, INT64_MIN, tries ? 0 : to, tries ? INT64_MAX : to, tries ? 0 : AVSEEK_FLAG_BACKWARD) < 0 && !tries) continue;
        for (int n = 0; n < 5000 || tries; ++n) {
            m_ahead = read();
            if (!m_ahead) break;
            if (m_ahead->pts == key.pts && m_ahead->flags & AV_PKT_FLAG_KEY) return true;
        }
    }
    return false;
}

media::PacketPtr Tape::next() { return m_ahead ? std::move(m_ahead) : read(); }

namespace {
// Файл кончается кадрами, которые показываются позже, — отрезать ровно по кадру нельзя.
// Всё до последнего опорного уже известно из указателя, читается только его группа
bool endsClean(Tape &t, const FrameIndex &x, int first, int count) {
    const int last = first + count - 1;
    const FrameIndex::Key &key = x.key(x.keyOf(last));
    const int at = std::max(first, x.find(key.pts));
    if (!t.seek(key)) return false;
    std::vector<std::int64_t> group;
    while (const media::PacketPtr p = t.next()) {
        if (!group.empty() && p->flags & AV_PKT_FLAG_KEY) break;
        if (group.size() > 5000) return false;
        group.push_back(p->pts);
    }
    // Кадры, которые лежат после опорного, а показываются до него
    const auto early = [&](std::int64_t pts) { return pts < key.pts; };
    std::int64_t taken = at - first;
    if (at > first) taken -= std::count_if(group.begin(), group.end(), early);
    for (const std::int64_t pts : group) {
        if (taken == count) return true;
        if (early(pts) && at == first) continue;           // с него ролик начинается: они не показываются
        if (pts > x.pts(last)) return false;
        ++taken;
    }
    return taken == count;
}
}  // namespace

std::optional<Original> originalOf(const core::Project &p, const core::RenderSetup &s, const core::RenderSpan &span, player::Indexes &indexes, std::stop_token stop) {
    const auto u = core::untouched(p, s, span);
    if (!u) return {};
    Original o;
    o.file = core::realPath(u->media.path);
    media::Reader reader;
    if (std::error_code ec; !std::filesystem::is_regular_file(o.file, ec) || reader.open(o.file) != media::Fail::None) return {};
    const media::Info &i = reader.info();
    const auto set = p.settings();
    const core::RenderFrame f = core::renderFrame(s.size, set->width, set->height);
    if (i.codec != (s.codec == core::RenderCodec::H264 ? "h264" : "hevc") || i.bits != 8 || i.alpha || i.still || i.interlaced || i.turn || i.mirror || !(i.color == media::Color{})
        || i.width != f.w || i.height != f.h || i.showWidth != f.w || i.showHeight != f.h) return {};
    o.index = indexes.get(o.file, stop);
    if (!o.index || o.index->empty()) return {};

    // Кадры ролика — кадры файла подряд, и стоят они ровно
    const FrameIndex &x = *o.index;
    const core::RenderClock clock = core::renderClock(p, s, span);
    o.frames = clock.frames;
    o.first = core::shownFrame(*u->clip, x, clock.time(0));
    if (o.first + o.frames > x.size() || x.key(x.keyOf(o.first)).pts != x.pts(o.first)) return {};
    for (std::int64_t n = 0; n < o.frames; ++n) {
        const int at = o.first + int(n);
        if (core::shownFrame(*u->clip, x, clock.time(n)) != at) return {};
        if (std::abs(x.time(at) - x.time(o.first) - (clock.time(n) - clock.from)) > core::kFlicks / 900) return {};      // MKV округляет до миллисекунды
    }
    Tape tape(o.file, stop);
    if (!tape || tape.stream()->codecpar->format != AV_PIX_FMT_YUV420P || !tape.stream()->codecpar->extradata_size || !endsClean(tape, x, o.first, int(o.frames))) return {};
    const double seconds = double(o.frames) * double(clock.den) / double(clock.num);
    if (const auto rate = tape.stream()->codecpar->bit_rate; rate > 0) o.bytes = double(rate) / 8 * seconds;
    else {
        std::error_code ec;
        double all = double(std::filesystem::file_size(o.file, ec));
        for (unsigned n = 0; n < tape.format()->nb_streams; ++n)
            if (const AVStream *a = tape.format()->streams[n]; a->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) all -= double(std::max<std::int64_t>(0, a->codecpar->bit_rate)) / 8 * double(x.duration()) / double(core::kFlicks);
        o.bytes = std::max(0., all) * double(o.frames) / x.size();
    }
    if (stop.stop_requested()) return {};
    return o;
}

}  // namespace render
