#pragma once
// Русский и английский словари Hunspell. Грузятся при первом слове; звать из одного потока за раз.
#include "spell.h"
#include <filesystem>
#include <memory>

namespace spell {

class Dictionary : public core::Speller {
public:
    explicit Dictionary(std::filesystem::path folder);
    ~Dictionary() override;
    bool knows(const std::string &word) override;          // словарь — по буквам слова; нет файла — любое слово верное
    std::vector<std::string> options(const std::string &word) override;
    bool works() const;                                    // файлы словарей на месте

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace spell
