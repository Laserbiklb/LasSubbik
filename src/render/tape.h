#pragma once
// Чтение сжатых кадров подряд: своё для FFmpeg, окну не видно.
#include "ff.h"

namespace render {

// Сжатые кадры видео в порядке файла, начиная с опорного
class Tape {
public:
    Tape(const std::filesystem::path &file, std::stop_token stop);
    explicit operator bool() const { return m_stream >= 0; }
    const AVStream *stream() const { return m_format->streams[m_stream]; }
    const AVFormatContext *format() const { return m_format.get(); }
    bool seek(const core::FrameIndex::Key &key);           // следующий кадр — этот опорный
    media::PacketPtr next();                               // пусто — кончилось
private:
    media::PacketPtr read();
    const std::stop_token m_stop;
    media::FormatPtr m_format;
    media::PacketPtr m_ahead;
    int m_stream = -1;
};

}  // namespace render
