#include "hotkeys.h"
#include <algorithm>

namespace core {

int plainVk(int vk) {
    if (vk >= 0x60 && vk <= 0x69) return '0' + vk - 0x60;
    switch (vk) {
    case 0x6B: return 0xBB;                   // +
    case 0x6D: return 0xBD;                   // −
    case 0x6E: return 0xBE;                   // точка
    case 0x6F: return 0xBF;                   // /
    default: return vk;
    }
}

bool keyAllowed(const Key &k) {
    const auto is = [&](std::initializer_list<int> l) { return std::find(l.begin(), l.end(), k.vk) != l.end(); };
    if (k.vk <= 0 || k.vk > 0xFE) return false;
    // Сами Ctrl, Shift, Alt, Windows, блокировки и клавиши ввода иероглифов
    if (is({0x10, 0x11, 0x12, 0x14, 0x5B, 0x5C, 0x5F, 0x90, 0x91, 0xE5, 0xE7}) || (k.vk >= 0xA0 && k.vk <= 0xA5) || (k.vk >= 0x15 && k.vk <= 0x1A) || k.vk < 0x08) return false;
    if (is({0x1B, 0x09, 0x79}) || (k.vk == 0x71 && !k.ctrl && !k.shift && !k.alt)) return false;
    if (k.alt && !k.ctrl && (is({0x20, 0x73}) || (k.vk >= 0x25 && k.vk <= 0x28))) return false;
    return true;
}

KeyMap::Item *KeyMap::find(const std::string &id) {
    for (Item &i : m_all) if (i.id == id) return &i;
    return nullptr;
}

void KeyMap::add(const std::string &id, std::vector<Key> usual) {
    if (usual.size() > kSlots) usual.resize(kSlots);
    m_all.push_back({id, usual, usual});
}

const std::vector<Key> &KeyMap::keys(const std::string &id) const {
    static const std::vector<Key> none;
    const Item *i = find(id);
    return i ? i->now : none;
}

bool KeyMap::changed(const std::string &id) const { const Item *i = find(id); return i && i->now != i->usual; }
bool KeyMap::anyChanged() const { return changedCount() > 0; }
int KeyMap::changedCount() const { return int(std::count_if(m_all.begin(), m_all.end(), [](const Item &i) { return i.now != i.usual; })); }

std::string KeyMap::owner(const Key &k) const {
    for (const Item &i : m_all) if (std::find(i.now.begin(), i.now.end(), k) != i.now.end()) return i.id;
    return {};
}

std::string KeyMap::take(const Key &k, const std::string &except) {
    for (Item &i : m_all) if (i.id != except && std::erase(i.now, k)) return i.id;
    return {};
}

std::string KeyMap::assign(const std::string &id, std::size_t slot, const Key &k) {
    Item *i = find(id);
    if (!i || slot >= kSlots || !keyAllowed(k)) return {};
    const std::string from = take(k, id);
    // Та же клавиша во второй ячейке этой же команды — меняем ячейки местами, вторая не нужна
    if (const auto at = std::find(i->now.begin(), i->now.end(), k); at != i->now.end()) {
        const std::size_t was = std::size_t(at - i->now.begin());
        if (was != slot && slot < i->now.size()) std::swap(i->now[was], i->now[slot]);
        return from;
    }
    if (slot < i->now.size()) i->now[slot] = k;
    else i->now.push_back(k);
    return from;
}

void KeyMap::clear(const std::string &id, std::size_t slot) {
    if (Item *i = find(id); i && slot < i->now.size()) i->now.erase(i->now.begin() + std::ptrdiff_t(slot));
}

std::vector<std::pair<Key, std::string>> KeyMap::reset(const std::string &id) {
    std::vector<std::pair<Key, std::string>> r;
    Item *i = find(id);
    if (!i) return r;
    for (const Key &k : i->usual) if (const std::string from = take(k, id); !from.empty()) r.emplace_back(k, from);
    i->now = i->usual;
    return r;
}

void KeyMap::resetAll() { for (Item &i : m_all) i.now = i.usual; }

KeyMap::Saved KeyMap::saved() const {
    Saved s;
    for (const Item &i : m_all) {
        if (i.now == i.usual) continue;
        auto &v = s[i.id];
        for (const Key &k : i.now) v.push_back(keyText(k));
    }
    return s;
}

void KeyMap::load(const Saved &s) {
    std::vector<Key> busy;
    const auto fresh = [&](const Key &k) { return std::find(busy.begin(), busy.end(), k) == busy.end(); };
    // Сначала клавиши, выбранные человеком: обычные команд из новых версий их не отнимают
    for (Item &i : m_all) {
        const auto at = s.find(i.id);
        if (at == s.end()) continue;
        i.now.clear();
        for (const std::string &t : at->second)
            if (const Key k = parseKey(t); keyAllowed(k) && i.now.size() < kSlots && fresh(k)) { i.now.push_back(k); busy.push_back(k); }
    }
    for (Item &i : m_all) {
        if (s.contains(i.id)) continue;
        i.now.clear();
        for (const Key &k : i.usual) if (fresh(k)) { i.now.push_back(k); busy.push_back(k); }
    }
}

}  // namespace core
