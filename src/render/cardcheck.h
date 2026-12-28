#pragma once
// «Проверить мою видеокарту»: пробные кадры рисует видеокарта и процессор, кадры сравниваются по точкам.
// Глава «Ядро», «Разные видеокарты»: норма — отличие не больше 1–2 единиц из 255. Своих файлов и проекта не трогает.
#include "project.h"
#include <windows.h>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace render {

enum class CardPart { Picture, Letters, Masks, Write, Read };          // картинка с эффектами, надписи, маски и рисунки, запись видео, чтение видео
inline constexpr int kCardParts = 5;
enum class CardSays { Same, Differs, Cannot };                          // Cannot — этого видеокарта не умеет: делает процессор, не ошибка
struct CardPartResult {
    CardPart part = CardPart::Picture;
    CardSays says = CardSays::Same;
    double off = 0, far_ = 0;                                          // среднее отличие, 0–255; доля точек с отличием больше четырёх, %
    std::string why;                                                   // для отчёта
};
struct CardResult {
    std::string card;                                                  // имя видеокарты
    std::vector<CardPartResult> parts;
    bool good() const;
};
// Все видеокарты компьютера. temp — папка для пробной картинки и ролика, за собой убирает. Ждёт до конца: звать из своего потока
std::vector<CardResult> checkCards(const std::filesystem::path &temp, const std::function<void(double part)> &progress, std::stop_token stop);

// ---- для проверок
core::Project cardScene(CardPart part, const std::filesystem::path &picture);
bool cardPicture(const std::filesystem::path &to);                     // пробная картинка .bmp
struct Shot { int w = 0, h = 0; std::vector<float> dots; explicit operator bool() const { return !dots.empty(); } };     // R, G, B, A по точкам
Shot cardShot(const core::Project &p, const LUID *card, const std::filesystem::path &temp, std::stop_token stop);          // пусто в card — процессор
CardPartResult compare(CardPart part, const Shot &card, const Shot &sample);

}  // namespace render
