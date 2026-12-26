#pragma once
// Текст в номера меток нейросети и обратно: словарь Qwen (tokenizer.json).
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace hear {

class Tokens {
public:
    explicit Tokens(const std::filesystem::path &file);    // файл испорчен — бросает std::runtime_error
    // Обычный текст: служебные слова вида <|im_end|> внутри него значат только буквы
    std::vector<std::int64_t> encode(std::string_view text) const;
    std::string decode(const std::vector<std::int64_t> &ids) const;        // служебные метки пропускаются
    std::int64_t special(const std::string &name) const;   // нет такой — бросает

private:
    void merge(std::string_view word, std::vector<std::int64_t> &out) const;
    std::unordered_map<std::string, std::int64_t> m_ids, m_special;
    std::vector<std::string> m_words;              // номер — байты
    std::unordered_map<std::uint64_t, std::pair<int, std::int64_t>> m_pairs;       // две метки — очередь и что выйдет
    std::int64_t m_byte[256];
};
std::vector<std::string> splitWords(const std::u32string &text);       // куски, внутри которых метки сливаются; нужны автотесту

}  // namespace hear
