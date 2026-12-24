#pragma once
// Чтение звука: 48 кГц, стерео, 32 бита с плавающей запятой, с точностью до отсчёта на любом месте.
// Место считается от нуля файла — того же, что у кадров видео. Один Sound — один поток.
#include "reader.h"

namespace media {

inline constexpr int kRate = 48000;
inline constexpr std::int64_t kFlicksPerSample = core::kFlicks / kRate;   // делится без остатка

class Sound {
public:
    Sound();
    ~Sound();
    Sound(const Sound &) = delete;
    Sound &operator=(const Sound &) = delete;

    // number — какая по счёту звуковая дорожка файла, с 1; 0 или такой нет — главная.
    // center — только центральный канал, если он есть (5.1, 7.1); нет — как обычно
    Fail open(const std::filesystem::path &file, int number = 0, bool center = false);
    // count отсчётов с места from: лево, право, лево, право. Где звука нет — тишина. Ложь — остановлено
    bool read(std::int64_t from, float *out, int count, std::stop_token stop = {});
    std::string detail() const;
    int seeks() const;                 // сколько раз искали место: подряд — ни разу

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace media
