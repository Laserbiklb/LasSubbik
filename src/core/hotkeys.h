#pragma once
// Клавиши команд: обычные и свои. Одна клавиша — у одной команды, у команды — до двух. Хранится только отличие от обычных.
#include "keys.h"
#include <map>

namespace core {

int plainVk(int vk);                          // цифровой блок — те же цифры и знаки
bool keyAllowed(const Key &k);                // Esc, Tab, F2, F10, Alt+стрелки и клавиши Windows назначить нельзя

class KeyMap {
public:
    static constexpr std::size_t kSlots = 2;
    using Saved = std::map<std::string, std::vector<std::string>>;
    void add(const std::string &id, std::vector<Key> usual);
    const std::vector<Key> &keys(const std::string &id) const;
    bool changed(const std::string &id) const;
    bool anyChanged() const;
    std::string owner(const Key &k) const;    // чья клавиша; пусто — ничья
    // Клавиша переходит сюда. Возвращает команду, у которой её забрали
    std::string assign(const std::string &id, std::size_t slot, const Key &k);
    void clear(const std::string &id, std::size_t slot);
    std::vector<std::pair<Key, std::string>> reset(const std::string &id);  // какие клавиши и у кого забраны
    void resetAll();
    Saved saved() const;
    void load(const Saved &s);                // незнакомые команды и запрещённые клавиши пропускаются
    int changedCount() const;

private:
    struct Item { std::string id; std::vector<Key> usual, now; };
    Item *find(const std::string &id);
    const Item *find(const std::string &id) const { return const_cast<KeyMap *>(this)->find(id); }
    std::string take(const Key &k, const std::string &except);
    std::vector<Item> m_all;
};

}  // namespace core
