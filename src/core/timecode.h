#pragma once
// Время на экране и деления линейки.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace core {

// «00:32.480», от часа — «1:02:03.480»
std::string formatTime(double seconds);
std::string fileTime(double seconds);              // для имени файла: «01-23-400», от часа — «1-01-23-400»
// Подпись деления: «00:12», при мелком шаге «00:12.500»
std::string formatMark(double seconds, double step);

// «1:23.5», «0:01:23», «83», «+5», «−2,5», «120к» — номер кадра. seconds или frame, relative — от нынешнего места
struct TimeInput {
    double seconds = 0;
    long long frame = -1;
    int relative = 0;              // −1 или +1
};
std::optional<TimeInput> parseTime(std::string_view s);

struct Mark {
    double seconds;
    double x;  // от левого края линейки
};
// Шаг делений: круглое число секунд, чтобы подписи не слипались
double markStep(double pxPerSecond, double minGap);
std::vector<Mark> marks(double startSecond, double pxPerSecond, double width, double minGap = 90);

}  // namespace core
