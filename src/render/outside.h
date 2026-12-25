#pragma once
// x264 и x265 — в отдельной программе ffmpeg.exe (GPL): к ней идут готовые кадры, обратно — сжатое видео.
// Файл собираем сами: звук, обложка и ошибки диска — как у остальных кодировщиков.
#include "ff.h"
#include "helper.h"
#include "render.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>

namespace render {

class Outside {
public:
    Outside() = default;
    Outside(const Outside &) = delete;
    Outside &operator=(const Outside &) = delete;
    ~Outside();
    int open(const std::filesystem::path &exe, const core::RenderSetup &s, int w, int h, AVRational rate, std::stop_token stop);
    AVPixelFormat format() const { return m_format; }
    int gop() const { return m_gop; }
    int send(const AVFrame *f);                            // ждёт, пока программа примет кадр
    int finish();                                          // кадров больше не будет
    // Что уже сжато. wait — ждать следующего; пусто — пока нет или кончилось. Время — в кадрах ролика
    media::PacketPtr next(bool wait);
    int result();                                          // после последнего: всё ли дошло
    // Описание видео: известно, когда пришёл первый пакет
    const AVCodecParameters *about() const { return m_input ? m_input->streams[0]->codecpar : nullptr; }
    std::string said();                                    // на что программа пожаловалась

private:
    struct InputDeleter { void operator()(AVFormatContext *f) const { avformat_close_input(&f); } };
    void listen();
    sound::Handle m_process, m_in, m_out, m_err;
    AVPixelFormat m_format = AV_PIX_FMT_YUV420P;
    AVRational m_base{1, 30};
    int m_gop = 60;
    std::vector<std::uint8_t> m_room;
    AVIOContext *m_io = nullptr;
    std::unique_ptr<AVFormatContext, InputDeleter> m_input;
    std::mutex m_lock;
    std::condition_variable m_wake;
    std::deque<media::PacketPtr> m_ready;
    std::string m_words;
    bool m_over = false;
    int m_code = 0;
    std::jthread m_reader, m_ears;
    std::optional<std::stop_callback<std::function<void()>>> m_halt;
};

}  // namespace render
