#pragma once
// Таблица слов нейросети: строка чисел на каждую метку. Берётся прямо с диска — ни видеопамять, ни память программы не занимает.
#include <cstdint>
#include <filesystem>
#include <vector>

namespace neuro {

class Rows {
public:
    explicit Rows(const std::filesystem::path &onnx);      // самая большая таблица половинной точности; нет такой — std::runtime_error
    ~Rows();
    Rows(const Rows &) = delete;
    Rows &operator=(const Rows &) = delete;
    int width() const { return m_width; }
    std::int64_t count() const { return m_count; }
    void copy(std::int64_t row, float *to) const;          // чужой номер — std::runtime_error

private:
    void *m_file, *m_map = nullptr;
    const std::uint8_t *m_view = nullptr;
    const std::uint8_t *m_table = nullptr;
    int m_width = 0;
    std::int64_t m_count = 0;
};

}  // namespace neuro
