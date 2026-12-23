#pragma once
// Указатель кадров видео: точное время каждого кадра и откуда его читать.
// Без FFmpeg: собирается из списка пакетов файла, сохраняется в кэш.
#include "project.h"
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace core {

// a × b / c с округлением к ближайшему, без переполнения на длинных файлах; c > 0
std::int64_t scaled(std::int64_t a, std::int64_t b, std::int64_t c);

struct Packet {
    std::int64_t pts = 0, dts = 0, duration = 0;  // в единицах файла
    bool key = false;
    bool hidden = false;                          // нужен для чтения, но не показывается (правка MP4)
};

class FrameIndex {
public:
    // Пакеты — в порядке файла. num/den — единица времени файла, zero — где у файла ноль (в тех же единицах)
    static FrameIndex build(std::span<const Packet> packets, std::int64_t num, std::int64_t den, std::int64_t zero);

    int size() const { return int(m_pts.size()); }
    bool empty() const { return m_pts.empty(); }
    std::int64_t pts(int i) const { return m_pts[std::size_t(i)]; }
    std::int64_t time(int i) const;               // флики от нуля файла
    std::int64_t duration() const;                // конец последнего кадра
    // Кадр, который виден в этот миг: последний, чьё время не позже. Раньше первого — первый, пустой указатель — −1.
    int at(std::int64_t flicks) const;
    // Для хода назад: последний кадр, чьё время строго раньше
    int before(std::int64_t flicks) const;
    int find(std::int64_t pts) const;             // точно такой кадр или −1

    // Опорный кадр, с которого надо читать, чтобы получить этот
    struct Key { std::int64_t pts, dts; };
    int keyOf(int i) const { return m_key[std::size_t(i)]; }
    const Key &key(int k) const { return m_keys[std::size_t(k)]; }
    int keys() const { return int(m_keys.size()); }
    // Кадры стоят неровно (запись с телефона или экрана)
    bool variable() const;

    std::string save() const;
    static bool load(std::string_view data, FrameIndex &out);
    bool operator==(const FrameIndex &) const = default;

private:
    int last(std::int64_t flicks, bool strict) const;
    std::int64_t m_num = 1, m_den = 1, m_zero = 0, m_end = 0;
    std::vector<std::int64_t> m_pts;              // по порядку показа
    std::vector<std::int32_t> m_key;              // номер опорного кадра
    std::vector<Key> m_keys;                      // по порядку файла
};
inline bool operator==(const FrameIndex::Key &a, const FrameIndex::Key &b) { return a.pts == b.pts && a.dts == b.dts; }

}  // namespace core
