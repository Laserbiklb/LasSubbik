#pragma once
// Готовит кадры для кэша: пока в программе тихо, собирает участки, которые не успевали играть, и кладёт на диск.
// Собирает тот же просмотр, что и на экране, но на своём устройстве, с самой низкой очередью к видеокарте.
#include "bank.h"
#include "feed.h"
#include "paintgroups.h"
#include <atomic>
#include <optional>
#include <set>

namespace player {

class Stage;

// Полоска на линейке таймлайна: участок ждёт счёта или готов. Время — флики
struct Span { std::int64_t from = 0, to = 0; bool ready = false; bool operator==(const Span &) const = default; };

// Своё устройство на той же видеокарте с самой низкой очередью: работа в стороне не мешает просмотру
bool quietDevice(const LUID &card, Microsoft::WRL::ComPtr<ID3D11Device> &device, Microsoft::WRL::ComPtr<ID3D11DeviceContext> &context);

class Baker {
public:
    // came — прочитан кадр, который ждали; changed — поменялись полоски. Зовутся из чужих потоков
    Baker(Indexes &indexes, std::function<void()> came, std::function<void()> changed);
    ~Baker();
    core::Bank &bank() { return m_bank; }

    void setProject(const core::Project &p);
    void reread(const std::set<std::string> &files);        // файлы на диске другие
    void replan();                                          // сменились шрифты: коды кадров считаются заново
    std::optional<LUID> card() const { std::lock_guard g(m_lock); return m_known ? std::optional(m_card) : std::nullopt; }
    void setCard(ID3D11Device *shown);                     // считать на той же видеокарте, что рисует просмотр
    // В программе что-то делают: счёт прерывается и начнётся снова через kCalm
    void touch(std::int64_t cursor, bool playing);
    // Эти клипы вместе не успевают играть
    void slow(std::vector<core::Id> clips);
    // Коды кадров начиная с этого; пустой — кадр в кэш не попадает. Не позже чем через миг после правки
    std::vector<std::string> codes(std::int64_t frame, int count) const;
    std::vector<Span> spans() const { std::lock_guard g(m_lock); return m_spans; }
    void setTight(bool on) { m_tight = on; }               // видеопамяти мало: не считать и свою отдать
    // Рядом делается лёгкая копия, больше нуля — счёт ждёт её: диск и процессор нужнее ей. Общее, потому что копия может пережить кэш
    std::shared_ptr<std::atomic<int>> held() const { return m_held; }
    bool busy() const { return m_busy; }                   // считает кадры

    static constexpr double kCalm = 2000;                  // мс
    static constexpr int kAhead = 120;                     // секунд вперёд от курсора готовится, не больше

private:
    struct Part { std::int64_t from = 0; std::vector<std::string> codes; };   // участок, для которого кэш нужен
    struct Task { std::int64_t frame = -1; std::string code; };
    void run(std::stop_token stop);
    void plan();                                           // какие участки нужны и коды их кадров
    std::vector<Task> todo();                              // чего не хватает, начиная от курсора
    void paintSpans();
    bool bake(const Task &t, std::stop_token stop);
    bool makeDevice();
    bool quiet() const;
    std::string stamp(const std::string &path);

    std::function<void()> m_changed;
    Indexes &m_indexes;

    mutable std::mutex m_lock;
    std::condition_variable_any m_wake;
    core::Bank m_bank;                                     // после m_wake: его потоки будят наш
    core::Project m_project;
    int m_version = 0, m_planned = -1;
    int m_age = -1;                                        // состав склада, по которому сделан план
    std::set<std::vector<core::Id>> m_slow;
    bool m_newSlow = false;
    std::shared_ptr<const std::vector<Part>> m_parts = std::make_shared<const std::vector<Part>>();        // целиком новый, поэтому читается без замка
    //                            // по порядку
    std::vector<Span> m_spans;
    std::shared_ptr<core::PaintPlans> m_paint;              // только для своего потока
    std::int64_t m_cursor = 0;
    bool m_playing = false;
    double m_touched = 0;
    LUID m_card{};
    bool m_known = false;

    // Только для своего потока
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_context;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_target;
    LUID m_made{};
    std::unique_ptr<Stage> m_stage;
    int m_shown = -1;                                      // какой проект у m_stage
    std::set<std::string> m_reread;            // файлы сменились на диске: своей сцене тоже открыть заново
    std::set<std::string> m_failed;
    std::map<std::string, std::vector<std::string>> m_unfilled;        // кадр — каких кусков «Стереть» ему не хватает
    std::map<std::string, std::string> m_stamps;
    std::int64_t m_limit = 0;                              // сколько кадров влезает
    int m_restTurn = 0;                                    // какая папка тогда была: с новой пробуем сразу
    double m_rest = 0;                                     // некуда писать: до этого времени не пробуем
    std::atomic<bool> m_busy{false}, m_ready{false}, m_tight{false};
    const std::shared_ptr<std::atomic<int>> m_held = std::make_shared<std::atomic<int>>(0);
    std::jthread m_thread;
};

}  // namespace player
