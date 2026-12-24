#pragma once
// Свои файлы WAV: 32 бита с плавающей запятой. Больше 4 ГБ — RF64. Файл годен и посреди записи: длина берётся по размеру.
#include "files.h"
#include <cstdint>
#include <filesystem>
#include <memory>

namespace sound {

class WavWriter {
public:
    WavWriter() = default;
    ~WavWriter() { close(); }
    WavWriter(const WavWriter &) = delete;
    WavWriter &operator=(const WavWriter &) = delete;
    core::Error create(const std::filesystem::path &file, int rate, int channels);   // занятое имя — ошибка
    core::Error add(const float *s, std::int64_t frames);
    core::Error header();                          // записать нынешнюю длину
    core::Error close();                           // с длиной и до диска
    std::int64_t frames() const { return m_frames; }
    bool isOpen() const { return m_file != nullptr; }

private:
    void *m_file = nullptr;
    int m_rate = 0, m_channels = 0;
    std::int64_t m_frames = 0;
};

class WavFile {                                    // читать можно из нескольких потоков; файл при этом можно и удалить
public:
    static std::shared_ptr<WavFile> open(const std::filesystem::path &file);   // пусто — не наш или испорчен
    ~WavFile();
    WavFile(const WavFile &) = delete;
    WavFile &operator=(const WavFile &) = delete;
    int rate() const { return m_rate; }
    int channels() const { return m_channels; }
    std::int64_t frames() const { return m_frames; }
    bool read(std::int64_t from, float *out, std::int64_t frames) const;       // внутри файла

private:
    WavFile() = default;
    void *m_file = nullptr;
    int m_rate = 0, m_channels = 0;
    std::int64_t m_frames = 0;
};

}  // namespace sound
