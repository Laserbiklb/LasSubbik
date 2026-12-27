#pragma once
// Язык, на котором программа говорит с помощником нейросетей. Одинаков по обе стороны трубы.
//   LasSubbik2Neuro.exe --net откуда куда стоп
// Вопрос: номер команды, длина, тело. Ответ: итог, длина, тело; у неудачи тело — её текст.
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace neuro {

inline constexpr std::int64_t kVoiceWindows = 32, kVoicePrints = 4;         // «Кто говорит»: окон за раз; отпечатков из одного окна за раз

// Cuda — подключить дополнение CUDA из папки: ответ 1 или 0 и причина
enum class Order : std::uint32_t { Cards = 1, Load, Run, Drop, Unload,
                                   Talk, Ask, Read, Write,
                                   Steps, Cuda };         // разговорные модели: загрузить, задать вопрос, прочитать его кусок, писать ответ
enum class Answer : std::uint32_t { Ok, Failed, Memory, Lost, Stopped };     // Memory — не хватило памяти, Lost — видеокарта сбросилась
enum class Type : std::uint32_t { Float = 1, Half = 10, Int64 = 7, Int32 = 6, Bool = 9, Byte = 2 };   // номера — как в ONNX

inline std::size_t sizeOf(Type t) {
    switch (t) {
    case Type::Float: case Type::Int32: return 4;
    case Type::Half: return 2;
    case Type::Int64: return 8;
    case Type::Bool: case Type::Byte: return 1;
    }
    return 0;
}

class Writer {
public:
    std::vector<char> data;
    void raw(const void *p, std::size_t n) { if (n) { const std::size_t at = data.size(); data.resize(at + n); std::memcpy(data.data() + at, p, n); } }
    template <class T> void num(T v) { raw(&v, sizeof v); }
    void text(const std::string &s) { num(std::uint32_t(s.size())); raw(s.data(), s.size()); }
    void dims(const std::vector<std::int64_t> &d) { num(std::uint32_t(d.size())); raw(d.data(), d.size() * 8); }
};

// Читает с проверкой: за край не выйдет, что бы ни пришло
class Reader {
public:
    Reader(const char *p, std::size_t n) : m_p(p), m_left(n) {}
    const char *raw(std::uint64_t n) {
        if (n > m_left) throw std::runtime_error("оборванное сообщение");
        const char *r = m_p;
        m_p += n;
        m_left -= std::size_t(n);
        return r;
    }
    template <class T> T num() { T v; std::memcpy(&v, raw(sizeof v), sizeof v); return v; }
    std::string text() { const auto n = num<std::uint32_t>(); const char *p = raw(n); return {p, n}; }
    std::vector<std::int64_t> dims() {
        const auto n = num<std::uint32_t>();
        if (n > 16) throw std::runtime_error("слишком много измерений");
        std::vector<std::int64_t> d(n);
        if (n) std::memcpy(d.data(), raw(n * 8ull), n * 8ull);
        return d;
    }
    std::size_t left() const { return m_left; }

private:
    const char *m_p;
    std::size_t m_left;
};

// Сколько байт в таблице с такими сторонами; больше 8 ГБ или меньше нуля не бывает
inline std::uint64_t bytesOf(Type t, const std::vector<std::int64_t> &dims) {
    std::uint64_t n = sizeOf(t);
    if (!n) throw std::runtime_error("незнакомый вид чисел");
    for (const std::int64_t d : dims) {
        if (d < 0 || (d && n > (8ull << 30) / std::uint64_t(d))) throw std::runtime_error("неверный размер");
        n *= std::uint64_t(d);
    }
    return n;
}

}  // namespace neuro
