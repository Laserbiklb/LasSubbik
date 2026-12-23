#include "keys.h"
#include <algorithm>
#include <iterator>

namespace core {
namespace {
struct Name { int vk; const char *text; };
constexpr Name kNames[] = {
    {0x08, "Backspace"}, {0x09, "Tab"}, {0x0D, "Enter"}, {0x1B, "Esc"}, {0x20, "Space"},
    {0x21, "PageUp"}, {0x22, "PageDown"}, {0x23, "End"}, {0x24, "Home"},
    {0x25, "←"}, {0x26, "↑"}, {0x27, "→"}, {0x28, "↓"}, {0x2D, "Insert"}, {0x2E, "Delete"},
};
constexpr int kLeft = 0x25, kUp = 0x26, kRight = 0x27, kDown = 0x28;
bool oneOf(int vk, std::initializer_list<int> list) { return std::find(list.begin(), list.end(), vk) != list.end(); }
}  // namespace

Key parseKey(const std::string &text) {
    Key k;
    std::string s = text;
    auto take = [&](const std::string &p) { if (s.starts_with(p)) { s.erase(0, p.size()); return true; } return false; };
    for (bool more = true; more;) {
        more = false;
        if (take("Ctrl+")) k.ctrl = more = true;
        if (take("Shift+")) k.shift = more = true;
        if (take("Alt+")) k.alt = more = true;
    }
    if (s.size() == 1 && ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= '0' && s[0] <= '9'))) k.vk = s[0];
    else if (s.size() >= 2 && s.size() <= 3 && s[0] == 'F' && std::all_of(s.begin() + 1, s.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        const int n = std::stoi(s.substr(1));
        if (n >= 1 && n <= 24) k.vk = 0x70 + n - 1;
    } else if (s.size() >= 3 && s.size() <= 5 && s.starts_with("VK") && std::all_of(s.begin() + 2, s.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        if (const int n = std::stoi(s.substr(2)); n > 0 && n < 255) k.vk = n;
    } else
        for (const Name &n : kNames) if (s == n.text) k.vk = n.vk;
    return k.vk ? k : Key{};
}

std::string keyText(const Key &k) {
    std::string s;
    if (k.ctrl) s += "Ctrl+";
    if (k.shift) s += "Shift+";
    if (k.alt) s += "Alt+";
    if ((k.vk >= 'A' && k.vk <= 'Z') || (k.vk >= '0' && k.vk <= '9')) return s + char(k.vk);
    if (k.vk >= 0x70 && k.vk <= 0x87) return s + "F" + std::to_string(k.vk - 0x70 + 1);
    for (const Name &n : kNames) if (k.vk == n.vk) return s + n.text;
    // Ж, Ö, скобки: буква зависит от раскладки, а код клавиши — нет
    return k.vk > 0 && k.vk < 255 ? s + "VK" + std::to_string(k.vk) : std::string();
}

bool keyBelongsToField(const Key &k, Focus f) {
    if (f == Focus::None) return false;
    const bool fn = k.vk >= 0x70 && k.vk <= 0x7B;
    if (f == Focus::Control)  // кнопка или ползунок, выбранные с клавиатуры
        return !k.ctrl && !k.alt && oneOf(k.vk, {0x20, 0x0D, kLeft, kUp, kRight, kDown, 0x21, 0x22, 0x23, 0x24});
    if (fn) return false;
    if (!k.ctrl && !k.alt) return true;  // одиночные клавиши печатают
    if (k.alt && !k.ctrl) return oneOf(k.vk, {kLeft, kUp, kRight, kDown});
    if (k.alt && k.ctrl) return true;  // правый Alt (AltGr) печатает знак
    // Сочетания с Ctrl, которые принадлежат полю
    if (f == Focus::Number)  // отмена и повтор в поле с числом — шаг проекта
        return k.shift ? oneOf(k.vk, {kLeft, kRight, 0x23, 0x24}) : oneOf(k.vk, {'A', 'C', 'V', 'X', kLeft, kRight, 0x08, 0x2E, 0x23, 0x24});
    if (k.shift) return oneOf(k.vk, {'Z', 'X', kLeft, kRight, 0x23, 0x24});
    return oneOf(k.vk, {'A', 'C', 'V', 'X', 'Z', 'Y', 'B', 'I', 'U', kLeft, kRight, 0x08, 0x2E, 0x23, 0x24});
}

}  // namespace core
