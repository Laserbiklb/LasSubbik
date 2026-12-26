#pragma once
// Текст с картинки: PP-OCRv6 находит строки и читает каждую
#include "bench.h"
#include "reading.h"

namespace neuro {

class Eyes {
public:
    explicit Eyes(std::filesystem::path folder) : m_folder(std::move(folder)) {}
    void load(Room &r) const;
    std::vector<core::Cell> find(Room &r, const core::Dots &s) const;         // только где — без чтения
    std::vector<core::ReadLine> read(Room &r, const core::Dots &s, double sure) const;
    std::vector<core::ReadLine> read(Room &r, const core::Dots &s, const std::vector<core::Cell> &where, double sure) const;      // строки уже найдены

private:
    const std::filesystem::path m_folder;
    mutable core::Letters m_letters;
};

// Чем читать: настоящая нейросеть или подставная в автотесте
struct Sight {
    std::function<void(Room &)> load;
    std::function<std::vector<core::ReadLine>(Room &, const core::Dots &, double sure)> read;
    std::function<std::vector<core::Cell>(Room &, const core::Dots &)> find;       // только рамки строк
    std::function<std::vector<core::ReadLine>(Room &, const core::Dots &, const std::vector<core::Cell> &where, double sure)> said;       // прочитать найденные
};
Sight realSight(const std::filesystem::path &folder);

}  // namespace neuro
