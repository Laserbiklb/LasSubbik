#pragma once
// Время на экране и деления линейки.
#include <string>
#include <vector>

namespace core {

// «00:32.480», от часа — «1:02:03.480»
std::string formatTime(double seconds);
// Подпись деления: «00:12», при мелком шаге «00:12.500»
std::string formatMark(double seconds, double step);

struct Mark {
    double seconds;
    double x;  // от левого края линейки
};
// Шаг делений: круглое число секунд, чтобы подписи не слипались
double markStep(double pxPerSecond, double minGap);
std::vector<Mark> marks(double startSecond, double pxPerSecond, double width, double minGap = 90);

}  // namespace core
