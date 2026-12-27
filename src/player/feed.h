#pragma once
// Кадры одного клипа для просмотра: свой поток читает файл вперёд, окно и видеокарта не ждут.
#include "reader.h"
#include "speed.h"
#include <d3d11.h>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <wrl/client.h>

namespace player {

// Указатели кадров: строятся один раз на файл, хранятся в кэше
class Fills;
class Paints;

class Indexes {
public:
    std::shared_ptr<Fills> fills;          // «Стереть»: одно на просмотр, рендер и кадры в стороне; ставится до первого кадра
    std::shared_ptr<Paints> paints;        // «Стереть», «Хорошо»; остановить раньше, чем не станет этого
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
    // light — лёгкая копия: читается вместо файла, если подходит
    Feed(std::filesystem::path file, Indexes &indexes, ID3D11Device *device, std::function<void()> ready, std::filesystem::path light = {});
    ~Feed();

    enum class State { Opening, Works, Bad };
    State state() const;
    media::Info info() const;
    bool light() const { return m_isLight; }   // читается копия
    bool heavy() const { return m_heavy; }     // лёгкая копия ускорила бы
    // Где стоит клип и какой кадр проекта на экране. Читается этот кадр и те, что понадобятся следом, с учётом скорости.
    // На паузе держатся и кадры перед курсором: шаг назад мгновенный.
    // Назад — группами вперёд, показываются из памяти: room — сколько её можно занять
    struct View { std::shared_ptr<const core::Clip> clip; core::Grid grid{30, 1}; std::int64_t frame = 0; bool running = false; std::size_t room = 0;
                  std::int64_t from = 0, to = 0; };         // когда клип виден: в переходе — дольше самого клипа
    // Номер нужного кадра файла; −1 — указателя ещё нет
    int show(const View &v);
    void idle();                               // клипа на экране нет: память отдать, файл оставить открытым
    struct Set { media::Frame frame, before, after; explicit operator bool() const { return bool(frame); } };
    std::int64_t first(const core::Clip &c, const core::Grid &g, std::int64_t time) const { std::lock_guard l(m_lock); return m_index ? core::firstShown(c, *m_index, g, time) : time; }
    std::int64_t live(const core::Clip &c, std::int64_t time) const { std::lock_guard g(m_lock); return m_index ? core::liveTime(c, *m_index, time) : time; }
    // Exact — только этот кадр; Late — если не успел, последний из показанных раньше; Near — ближайший с любой стороны
    enum Pick { Exact, Late, Near };
    static int opened() { return s_opened; }   // для проверок: сколько раз файл открывали
    int decoded() const { return m_decoded; }  // сколько кадров раскодировано: видна лишняя работа
    Set take(int i, Pick pick) const;
    std::string detail() const;

private:
    void run(std::stop_token stop);
    // Под замком
    void follow();                             // что нужно этому месту клипа
    std::vector<int> wanted() const;           // что держать, по важности
    bool have(int i) const;                    // есть или прочитать нельзя
    void trim(std::vector<media::Frame> &old); // отдать всё, что не нужно, и запас
    int next();                                // что читать; −1 — пока ничего
    const std::filesystem::path m_file, m_light;
    std::atomic<bool> m_isLight{false}, m_heavy{false};
    std::shared_ptr<const core::FrameIndex> m_read;   // указатель того файла, который читается; номера кадров те же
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
    View m_view;
    std::vector<int> m_list{0};                // нужный кадр и следующие за ним, в порядке показа
    static constexpr std::size_t kAhead = 3, kStart = 16;
    static constexpr unsigned long kRest = 4;  // мс
    std::size_t m_ahead = 1;                   // из них — этот кадр и следующие; дальше — те, что перед курсором
    bool m_more = false;                       // дальше в клипе ещё есть кадры
    std::vector<int> m_part;                   // ход назад: кусок, который сейчас читается, вперёд по файлу
    static inline std::atomic<int> s_opened{0};
    std::size_t m_most = 360;                  // кадров в памяти, не больше
    std::atomic<int> m_decoded{0};
    std::shared_ptr<media::Spare> m_spare = std::make_shared<media::Spare>();
    int m_reading = -1, m_fresh = -1;          // читается; прочитан последним
    int m_owner = 0;                           // сколько раз файл переходил к другому клипу
    std::stop_source m_cancel;                 // то, что читается, больше не нужно
    std::jthread m_thread;
};

}  // namespace player
