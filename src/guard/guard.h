#pragma once
// Запуск сторожа из программы. Ничего не ждёт: сторож поднимается в фоне.
#include "block.h"
#include <memory>

class Guard {
public:
    struct Options {
        std::wstring exe;                                // LasSubbik2Guard.exe
        std::wstring program, arguments;                 // запуск программы заново
        std::wstring data, settings;
        std::string app;
    };
    explicit Guard(const Options &o);
    ~Guard();                                            // программа закрылась сама
    GuardBlock *block() const { return m_map->get(); }
    const std::wstring &name() const { return m_name; }

private:
    std::wstring m_name;
    std::unique_ptr<GuardMap> m_map;
};
