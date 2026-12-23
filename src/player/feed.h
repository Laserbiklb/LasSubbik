#pragma once
// Кадры одного клипа для просмотра: свой поток читает файл вперёд, окно и видеокарта не ждут.
#include "reader.h"
#include <d3d11.h>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <wrl/client.h>

namespace player {

// Указатели кадров: строятся один раз на файл, хранятся в кэше
class Indexes {
public:
    explicit Indexes(std::filesystem::path cache = {}) : m_cache(std::move(cache)) {}
    // Другая папка кэша; make зовётся перед первой записью: папка создаётся, только когда есть что положить
    void setCache(std::filesystem::path cache, std::function<void()> make) { std::lock_guard g(m_lock); m_cache = std::move(cache); m_make = std::move(make); }
    // Ждёт, пока построится; пусто — файл не читается. Звать из своего потока
    std::shared_ptr<const core::FrameIndex> get(const std::filesystem::path &file, std::stop_token stop = {}, const std::function<void(double)> &progress = {},
                                                media::Fail *why = nullptr);

private:
    struct Slot { std::mutex lock; std::shared_ptr<const core::FrameIndex> index; std::string stamp; };
    std::filesystem::path m_cache;
    std::function<void()> m_make;
    std::mutex m_lock;
    std::map<std::filesystem::path, std::shared_ptr<Slot>> m_slots;
};

class Feed {
public:
    // ready зовётся из потока чтения: пришёл новый кадр
    Feed(std::filesystem::path file, Indexes &indexes, ID3D11Device *device, std::function<void()> ready);
    ~Feed();

    enum class State { Opening, Works, Bad };
    State state() const;
    media::Info info() const;
    // Какой кадр виден в этот миг файла; −1 — указателя ещё нет
    int at(std::int64_t time) const;
    // Нужен этот кадр; ahead — и следующие за ним
    void want(int i, bool ahead);
    void wantTime(std::int64_t time, bool ahead);
    struct Set { media::Frame frame, before, after; explicit operator bool() const { return bool(frame); } };
    // Exact — только этот кадр; Late — если не успел, самый свежий из прошлых; Near — ближайший с любой стороны
    enum Pick { Exact, Late, Near };
    Set take(int i, Pick pick) const;
    std::string detail() const;

private:
    void run(std::stop_token stop);
    std::vector<int> wanted() const;           // под замком: что держать, по важности
    const std::filesystem::path m_file;
    Indexes &m_indexes;
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    std::function<void()> m_ready;
    mutable std::mutex m_lock;
    std::condition_variable_any m_wake;
    State m_state = State::Opening;
    std::shared_ptr<const core::FrameIndex> m_index;
    media::Info m_info;
    std::string m_detail;
    std::vector<media::Frame> m_have;
    std::vector<int> m_failed;                 // не прочитались совсем
    int m_want = 0;
    std::int64_t m_time = 0;                   // просили до того, как готов указатель
    bool m_ahead = false;
    int m_reading = -1, m_fresh = -1;          // читается; прочитан последним
    std::stop_source m_cancel;                 // то, что читается, больше не нужно
    std::jthread m_thread;
};

}  // namespace player
