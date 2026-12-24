#pragma once
// Папка кадров как одно видео: «кадр_0001.png», «кадр_0002.png»… В проекте такое видео — путь к самой папке.
#include "files.h"
#include <optional>
#include <string>
#include <vector>

namespace core {

struct FrameRun {
    std::string prefix, suffix;                    // до номера и после него, вместе с расширением
    int digits = 0;                                // знаков в номере; 0 — без нулей впереди
    std::int64_t first = 0, count = 0;
    std::string name(std::int64_t i) const;        // имя кадра по счёту, с нуля
};
// Самый длинный непрерывный ряд картинок среди этих имён; меньше двух — пусто
std::optional<FrameRun> frameRun(const std::vector<std::string> &names);
// Ряд кадров в папке; не папка или кадров с номерами в ней нет — пусто
std::optional<FrameRun> framesIn(const fs::path &folder);
// Своей частоты у картинок нет: читаются по 25 в секунду, а на таймлайн встают кадр в кадр
inline constexpr int kFrameRate = 25;

// Файл или папка кадров целиком: заменили хоть один кадр — отметка другая
struct FileMark { std::uint64_t size = 0; std::int64_t time = 0; std::string text() const; };
std::optional<FileMark> stampOf(const fs::path &p);           // нет на месте — пусто
std::string printOf(const fs::path &p);                    // короткий отпечаток: у папки — по первому кадру

}  // namespace core
