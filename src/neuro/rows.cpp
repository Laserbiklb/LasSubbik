#include "rows.h"
#include "bench.h"
#include <windows.h>

namespace neuro {
namespace {
// Запись protobuf: поле за полем, без копирования
struct Fields {
    const std::uint8_t *p, *end;
    std::uint64_t field = 0, number = 0;
    const std::uint8_t *data = nullptr;
    std::uint64_t size = 0;
    std::uint64_t varint() {
        std::uint64_t v = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (p >= end) break;
            const std::uint8_t b = *p++;
            v |= std::uint64_t(b & 127) << shift;
            if (b < 128) return v;
        }
        throw std::runtime_error("файл нейросети испорчен");
    }
    bool next() {
        if (p >= end) return false;
        const auto key = varint();
        field = key >> 3;
        data = nullptr;
        size = number = 0;
        switch (key & 7) {
        case 0: number = varint(); return true;
        case 1: size = 8; break;
        case 2: size = varint(); break;
        case 5: size = 4; break;
        default: throw std::runtime_error("файл нейросети испорчен");
        }
        if (size > std::uint64_t(end - p)) throw std::runtime_error("файл нейросети испорчен");
        data = p;
        p += size;
        return true;
    }
    Fields inside() const { return {data, data + size}; }
};
}  // namespace

Rows::Rows(const std::filesystem::path &onnx) : m_file(CreateFileW(onnx.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)) {
    const auto close = [&] {
        if (m_view) UnmapViewOfFile(m_view);
        if (m_map) CloseHandle(m_map);
        if (m_file != INVALID_HANDLE_VALUE) CloseHandle(m_file);
    };
    try {
        LARGE_INTEGER size{};
        if (m_file == INVALID_HANDLE_VALUE || !GetFileSizeEx(m_file, &size) || !size.QuadPart) throw std::runtime_error("таблица слов не открылась");
        m_map = CreateFileMappingW(m_file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        m_view = m_map ? static_cast<const std::uint8_t *>(MapViewOfFile(m_map, FILE_MAP_READ, 0, 0, 0)) : nullptr;
        if (!m_view) throw std::runtime_error("таблица слов не открылась");
        for (Fields model{m_view, m_view + size.QuadPart}; model.next();) {
            if (model.field != 7 || !model.data) continue;                 // граф
            for (Fields graph = model.inside(); graph.next();) {
                if (graph.field != 5 || !graph.data) continue;             // таблицы с весами
                std::vector<std::uint64_t> dims;
                std::uint64_t type = 0, bytes = 0;
                const std::uint8_t *raw = nullptr;
                for (Fields t = graph.inside(); t.next();) {
                    if (t.field == 1 && !t.data) dims.push_back(t.number);
                    else if (t.field == 1) for (Fields d = t.inside(); d.p < d.end;) dims.push_back(d.varint());
                    else if (t.field == 2) type = t.number;
                    else if (t.field == 9) { raw = t.data; bytes = t.size; }
                }
                if (type != 10 || !raw || dims.size() != 2 || !dims[0] || !dims[1] || dims[1] > 65536 || bytes / 2 / dims[1] != dims[0] || bytes % (2 * dims[1])) continue;
                if (std::int64_t(dims[0]) <= m_count) continue;
                m_table = raw;
                m_count = std::int64_t(dims[0]);
                m_width = int(dims[1]);
            }
        }
        if (!m_table) throw std::runtime_error("в файле нет таблицы слов");
    } catch (...) { close(); throw; }
}
Rows::~Rows() { UnmapViewOfFile(m_view); CloseHandle(m_map); CloseHandle(m_file); }

void Rows::copy(std::int64_t row, float *to) const {
    if (row < 0 || row >= m_count) throw std::runtime_error("в таблице нет такого слова");
    const std::uint8_t *p = m_table + row * m_width * 2;
    for (int i = 0; i < m_width; ++i) { std::uint16_t h; std::memcpy(&h, p + i * 2, 2); to[i] = fromHalf(h); }
}

}  // namespace neuro
