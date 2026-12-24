#pragma once
// Кэш собранных кадров на диске: кадр просмотра целиком, 10 бит, почти без потерь (framepack.h). Каждый кадр сжат сам по себе:
// читается с любого места и сразу несколькими потоками. Файл открывается только на время чтения и записи — чистке кэша ничто не мешает.
#include "files.h"
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace core {

// Точка — 32 бита: R, G, B по 10 бит, как DXGI_FORMAT_R10G10B10A2
struct Pixels { int w = 0, h = 0; std::vector<std::uint32_t> data; };
using PixelsPtr = std::shared_ptr<const Pixels>;

class Bank {
public:
    // ready зовётся из чужих потоков: прочитан кадр, который ждали
    explicit Bank(std::function<void()> ready = {});
    ~Bank();
    Bank(const Bank &) = delete;
    // Папка одного проекта; пусто — кэша нет. make зовётся перед первой записью. limit — сколько байтов можно занять
    void setFolder(fs::path folder, std::function<void()> make, std::uint64_t limit);
    void setLimit(std::uint64_t limit);
    std::uint64_t limit() const { std::lock_guard g(m_lock); return m_folder.empty() ? 0 : m_limit; }   // 0 — кэша нет

    bool has(const std::string &code) const;
    std::vector<char> which(const std::vector<std::string> &codes) const;   // то же сразу о многих
    std::uint64_t size() const { std::lock_guard g(m_lock); return m_size; }
    std::size_t count() const { std::lock_guard g(m_lock); return m_index.size(); }
    bool loading() const { std::lock_guard g(m_lock); return m_scan; }
    int turn() const { std::lock_guard g(m_lock); return m_turn; }          // которая по счёту папка
    int age() const { std::lock_guard g(m_lock); return m_age; }            // растёт, когда меняется состав

    // Что понадобится, по порядку; остальное из памяти уходит
    void want(std::vector<std::string> codes);
    PixelsPtr take(const std::string &code) const;                              // уже в памяти; пусто — ещё читается или нет

    // Звать из одного потока. Ложь — записать некуда
    bool put(const std::string &code, int w, int h, const void *rgb10, std::size_t pitch);
    std::uint64_t reserve = 10'000'000'000;                                 // столько на диске остаётся свободным

private:
    struct Place { int file = 0; std::uint64_t at = 0; };
    void run(std::stop_token stop, bool first);
    void scan(fs::path folder, int turn);
    PixelsPtr load(const fs::path &file, std::uint64_t at, const std::string &code, std::string &buffer);
    fs::path name(const fs::path &folder, int n) const;
    void forgetFile(int n);                                                 // под замком

    std::function<void()> m_ready;
    mutable std::mutex m_lock;
    std::condition_variable_any m_wake;
    fs::path m_folder;
    std::function<void()> m_make;
    std::uint64_t m_limit = 0, m_size = 0;
    std::map<std::string, Place> m_index;
    std::map<int, std::uint64_t> m_files;                                   // номер — размер; меньший номер старше
    int m_last = 0, m_open = 0;                                             // в какой файл пишем; 0 — нужен новый
    bool m_scan = false;
    int m_turn = 0, m_age = 0;                                              // какая по счёту папка
    std::vector<std::string> m_want;
    std::set<std::string> m_busy;
    std::map<std::string, PixelsPtr> m_have;
    std::vector<std::shared_ptr<Pixels>> m_spare;                           // память ушедших кадров: новая не заводится каждый раз
    std::string m_packed;                                                   // только для put
    std::vector<std::jthread> m_threads;
};

}  // namespace core
