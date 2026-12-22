#pragma once
// Горячие клавиши. Клавиша — код Windows (VK), поэтому работает в любой раскладке: «М» — это V.
#include <string>
#include <vector>

namespace core {

struct Key {
    int vk = 0;
    bool ctrl = false, shift = false, alt = false;
    bool operator==(const Key &) const = default;
};

Key parseKey(const std::string &text);    // «Ctrl+Shift+Z»; не разобрано — vk = 0
std::string keyText(const Key &key);

// Где сейчас курсор ввода
enum class Focus { None, Control, Text, Number };

// true — клавиша остаётся полю или кнопке, команду не запускать
bool keyBelongsToField(const Key &key, Focus focus);

}  // namespace core
