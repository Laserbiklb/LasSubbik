#pragma once
// Запись озвучки: микрофон → файл WAV, а место на таймлайне — то, что человек слышал в этот миг.
// Часы микрофона и вывода идут чуть по-разному: на длинной записи разница выравнивается.
#include "input.h"
#include "json.h"
#include "transport.h"
#include "wav.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>

namespace sound {

struct Recording {
    std::filesystem::path file;
    int rate = 48000, channels = 1;
    std::int64_t frames = 0;
    std::int64_t at = 0;                           // отсчёт таймлайна, 48 кГц
    double drift = 0;                              // насколько разошлись часы, мс
    bool straightened = false;                     // файл пересчитан по часам вывода
};

class Recorder {
public:
    // Asked — попросили; Reached — дошли до границы; остальное — беда, но записанное цело
    enum class End { Asked, Reached, Lost, Broken, Disk, NoOutput };
    struct Plan {
        std::filesystem::path file;                // занятое имя — ошибка; папка есть
        core::Json note;                           // что положить рядом на случай сбоя программы: дорожка и прочее
        std::wstring device;                       // пусто — как в Windows
        std::int64_t limit = INT64_MAX;            // отсчёт таймлайна, дальше которого писать нельзя
    };
    static constexpr std::uintmax_t kSpace = 500u << 20;       // меньше места на диске — не пишем

    Recorder(Transport &t, std::unique_ptr<Input> input);
    ~Recorder();
    // Открыть микрофон в стороне. Готов — onReady; всё — onEnd (после stop или само). Оба — из чужого потока
    void open(Plan plan);
    std::function<void(Input::Trouble t, const std::string &why)> onReady;     // Broken и why = "disk" или "file" — дело не в микрофоне
    std::function<void(End why)> onEnd;
    void roll(std::int64_t from);                  // пошло: место, раньше которого записанное не нужно, отсчёт таймлайна
    // Остановить и дописать файл. Пусто — вышло короче 0,1 с, файла нет
    std::optional<Recording> finish();
    std::int64_t frames() const { return m_frames; }           // уже записано
    float peak() { return m_peak.exchange(0); }                // самое громкое с прошлого вопроса

    static std::filesystem::path notePath(const std::filesystem::path &file);
    // После сбоя: дописанное по записке рядом с файлом. note — что туда положили
    static std::optional<Recording> rescue(const std::filesystem::path &file, core::Json &note);

private:
    struct Chunk { std::vector<float> s; double seconds; std::int64_t missed; };
    void run();
    void take(Chunk c);
    void release();                                // отложенное — в файл
    bool lay(const Chunk &c);                      // ложь — больше не пишем
    void remember();
    static bool straighten(const std::filesystem::path &file, Recording &r, double first, double last, std::int64_t between);
    static std::optional<Recording> complete(Recording r, double first, double last, std::int64_t between);
    void end(End why);
    Transport &m_transport;
    std::unique_ptr<Input> m_input;
    Plan m_plan;
    WavWriter m_file;
    std::mutex m_lock;
    std::condition_variable m_wake;
    std::deque<Chunk> m_queue;
    bool m_quit = false, m_rolling = false, m_opened = false;
    std::int64_t m_from = 0;
    std::atomic<std::int64_t> m_frames{0};
    std::atomic<float> m_peak{0};
    std::atomic<bool> m_ended{false};
    bool m_full = false;                           // больше не пишем: место кончилось или дальше другой клип. Пропал микрофон — пришедшее раньше дописывается
    // Только для пишущего потока, потом — для finish
    std::vector<Chunk> m_held;                     // карта вывода ещё не отвечает ровно: место неизвестно
    bool m_begun = false;
    double m_first = 0, m_last = 0;                // место первого отсчёта и начала последнего куска, 48 кГц
    std::int64_t m_between = 0;                    // записано между ними
    std::uint64_t m_noted = 0;
    std::thread m_thread;
};

}  // namespace sound
