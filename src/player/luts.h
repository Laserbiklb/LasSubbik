#pragma once
// Таблицы цвета .cube: читаются своим потоком, рисование их не ждёт.
#include "effects.h"
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace player {

class Luts {
public:
    // ready зовётся из потока чтения: таблица готова
    Luts(ID3D11Device *device, std::function<void()> ready);
    ~Luts();
    enum class State { Reading, Works, Missing, Broken };
    State get(const std::string &path, std::shared_ptr<const engine::Lut> &out);
    void forget();                                         // файлы могли смениться; не ждёт

private:
    struct Slot { State state = State::Reading; std::shared_ptr<const engine::Lut> lut; };
    void run(std::stop_token stop);
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    std::function<void()> m_ready;
    std::mutex m_lock;
    std::condition_variable_any m_wake;
    std::map<std::string, Slot> m_slots;
    std::vector<std::string> m_todo;
    int m_age = 0;
    std::jthread m_thread;
};

}  // namespace player
