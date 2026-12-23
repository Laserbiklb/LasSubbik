#pragma once
// Контрольная сумма файла. На Windows считает сама Windows: быстрее, чем читается диск.
#include "files.h"
#include <functional>
#include <memory>

namespace core {

class Sha256 {
public:
    Sha256();
    ~Sha256();
    void add(const void *data, std::size_t size);
    std::string hex();                        // конец; дальше не добавлять

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

// step получает число прочитанных байтов, вернул false — остановка, сумма пустая
Error sha256File(const fs::path &p, std::string &hex, const std::function<bool(std::uint64_t)> &step = {});

}  // namespace core
