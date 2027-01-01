#pragma once
// Маленький JSON для файла проекта и журнала: порядок полей сохраняется, числа не теряют точности.
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace core {

class Json {
public:
    using Array = std::vector<Json>;
    using Object = std::vector<std::pair<std::string, Json>>;
    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool v) : m_v(v) {}
    Json(std::int64_t v) : m_v(v) {}
    Json(int v) : m_v(std::int64_t(v)) {}
    Json(double v) : m_v(v) {}
    Json(std::string v) : m_v(std::move(v)) {}
    Json(const char *v) : m_v(std::string(v)) {}
    Json(Array v) : m_v(std::move(v)) {}
    Json(Object v) : m_v(std::move(v)) {}

    bool isNull() const { return m_v.index() == 0; }
    bool isObject() const { return std::holds_alternative<Object>(m_v); }
    bool isArray() const { return std::holds_alternative<Array>(m_v); }
    bool isString() const { return std::holds_alternative<std::string>(m_v); }
    bool toBool(bool def = false) const;
    std::int64_t toInt(std::int64_t def = 0) const;
    double toDouble(double def = 0) const;
    const std::string &toString() const;      // не строка — пустая
    const Array &array() const;               // не список — пустой
    const Object &object() const;
    const Json &operator[](std::string_view key) const;  // нет поля — null
    void set(std::string key, Json v);        // добавляет поле в конец

    bool identical(const Json &o) const;      // то же самое до поля и порядка; быстрее, чем сравнивать dump()
    std::string dump() const;
    void dump(std::string &out) const;
    static bool parse(std::string_view text, Json &out);

private:
    std::variant<std::monostate, bool, std::int64_t, double, std::string, Array, Object> m_v;
};

}  // namespace core
