#pragma once
// Постоянный номер объекта проекта
#include <compare>
#include <cstdint>
#include <string>
#include <string_view>

namespace core {

struct Id {
    std::uint64_t a = 0, b = 0;
    auto operator<=>(const Id &) const = default;
    explicit operator bool() const { return a || b; }
    std::string text() const;                 // 32 знака
    static Id parse(std::string_view s);      // не разобрано — пустой
    static Id make();                         // новый постоянный номер
};

}  // namespace core
