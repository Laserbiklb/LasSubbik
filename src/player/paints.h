#pragma once
// «Стереть», «Хорошо»: счёт кусков. Просмотр сам ничего не ждёт — куски считаются в фоне, ближние к курсору раньше;
// рендеру, кадру и обложке недостающее считается вне очереди. Что за куски — core/paintgroups, где лежат — core/paintshelf.
#include "paintgroups.h"
#include "paintshelf.h"
#include "shooter.h"
#include <list>

namespace player {

class Paints {
public:
    // Кадры участка и дыры на них → те же кадры с дорисованным. Не справилась — бросает
    using Net = std::function<std::vector<core::Pixels>(const std::vector<core::Pixels> &, const std::vector<core::Hole> &, std::stop_token)>;
    // «Максимум»: те же кадры и дыры и посчитанное «Хорошо» → доработанное
    using Best = std::function<std::vector<core::Pixels>(const std::vector<core::Pixels> &, const std::vector<core::Hole> &, const std::vector<core::Pixels> &, std::stop_token)>;
    explicit Paints(Indexes &indexes);
    ~Paints();
    Paints(const Paints &) = delete;
    void stop();                                           // до того, как не станет indexes: счёт кончен, готовое ещё отдаётся
    core::PaintShelf &shelf() { return m_shelf; }

    void setNet(Net n);                                    // пусто — нейросеть не скачана
    void setBest(Best n);                                  // пусто — нет или не для этой видеокарты: вместо «Максимума» — «Хорошо»
    bool best() const { std::lock_guard g(m_lock); return m_best && !m_bestBroken; }
    bool bestBroken() const { std::lock_guard g(m_lock); return m_bestBroken; }
    bool able() const { std::lock_guard g(m_lock); return m_net && !m_broken; }
    bool missing() const { std::lock_guard g(m_lock); return !m_net && !m_broken; }
    bool failed(const std::string &code) const { std::lock_guard g(m_lock); return m_failed.contains(code); }
    // Зовутся из чужих потоков; ставятся до первой сцены
    std::function<void(const std::string &why)> onBroken;  // не справилась: до конца сеанса вместо «Хорошо» — «Быстро»
    std::function<void(const std::string &why)> onBestBroken;                  // «Максимум» не справился: дальше — «Хорошо»
    std::function<void(bool best)> onAsked;                // просмотру понадобилась, а её нет
    std::function<void()> onChanged;                       // сменилось что-то в state() или spans()
    std::function<void()> onFree;                          // фон уступил: нейросеть можно выгрузить

    struct Order { std::shared_ptr<core::PaintPlans> plans; std::shared_ptr<const core::PaintPlan> plan; int group = 0, part = 0; std::string code; bool best = false; };      // code — того, что получится; у «Максимума» — PaintPlan::bestCode
    // Место одной сцены
    class Seat {
    public:
        Seat(std::shared_ptr<Paints> all, std::function<void()> ready);
        ~Seat();
        void want(std::vector<core::PaintShelf::Key> keys);
        void order(std::vector<Order> list, ID3D11Device *shown);      // нужно сейчас, вне очереди; новый список вместо прежнего
    private:
        const std::shared_ptr<Paints> m_all;
    };

    // ---- фон
    void setProject(const core::Project &p);               // ролик целиком; пустой — считать нечего
    void setCursor(const core::Id &at, std::int64_t time); // at — внутри какого составного открыт таймлайн
    void setPlaying(bool on);                              // начатый кусок досчитается, новых нет
    void setHold(bool on);                                 // видеокарта нужна другим: начатое бросить
    void setCard(ID3D11Device *shown);
    void refuse();                                         // «Остановить»: до следующей правки
    struct State { int left = 0; bool working = false; bool operator==(const State &) const = default; };
    State state() const;
    struct Span { std::int64_t from = 0, to = 0; bool ready = false; bool operator==(const Span &) const = default; };     // флики, время того таймлайна, где лежит маска
    using Spans = std::map<core::Id, std::vector<Span>>;
    std::shared_ptr<const Spans> spans() const { std::lock_guard g(m_lock); return m_spans; }
    std::optional<std::set<std::string>> needed() const;   // отпечатки всего, что нужно ролику; пусто — ещё не сосчитаны
    // Сколько точек осталось посчитать «Хорошо» за отрезок ролика, для прикидки рендера; план ещё не готов — по прежнему
    // best — сколько из них ещё и дорабатывать «Максимумом»
    double work(std::int64_t from, std::int64_t to, bool best = false) const;
    std::string stamp(const std::string &path);
    double calm = 2000;                                    // мс тишины после правки

private:
    struct Job { Order order; core::Id at; std::int64_t from = 0, to = 0; std::vector<std::pair<std::int64_t, std::int64_t>> seen; };     // seen — когда составной виден в самом ролике
    void came();
    void plan(std::stop_token stop);
    void run(std::stop_token stop);
    void check();                                          // под замком: нужно ли ещё то, что считается
    std::optional<Order> next();                           // под замком
    enum class Whose { All, Own, Others };
    std::optional<Order> urgent(Whose w = Whose::All) const;                   // под замком
    enum class Did { Done, Left, Failed };
    Did count(const Order &o, Shooter &shooter, std::stop_token stop, int depth);
    std::vector<core::Pixels> ask(const std::vector<core::Pixels> &frames, const std::vector<core::Hole> &holes, std::stop_token stop);
    void changed() { if (onChanged) onChanged(); }

    Indexes &m_indexes;
    mutable std::mutex m_lock;
    std::condition_variable_any m_wake;
    Net m_net;
    bool m_broken = false;
    Best m_best;
    bool m_bestBroken = false;
    int m_size = core::kPaintPiece;                        // сколько кадров нейросеть тянет за раз
    std::set<std::string> m_failed, m_refused, m_needed;
    std::map<std::string, std::pair<std::string, double>> m_stamps;
    core::Project m_project;
    int m_version = 0, m_planned = -1, m_marked = -1;      // m_marked — для какого состава полки нарисованы полоски
    std::vector<Job> m_jobs;
    std::shared_ptr<const Spans> m_spans = std::make_shared<const Spans>();
    core::Id m_at;
    std::int64_t m_cursor = 0;
    bool m_playing = false, m_hold = false, m_working = false, m_carded = false;
    double m_since = 0;
    LUID m_card{};
    std::vector<std::string> m_doing;                      // стопкой: внутри составного — своё
    bool m_aside = false;                                  // считается фоновый кусок
    std::stop_source m_job;
    // Только для своего потока
    std::shared_ptr<const core::PaintPlan> m_shotOf;
    std::uint64_t m_shots = 0;
    std::string m_priorOf;                                 // «Хорошо» последнего куска «Максимума»: прервали — второй раз не считать
    std::vector<core::Pixels> m_prior;

    std::mutex m_seatLock;
    struct Place { std::function<void()> ready; std::vector<core::PaintShelf::Key> want; };
    std::map<const Seat *, Place> m_seats;
    std::map<const Seat *, std::vector<Order>> m_orders;   // под m_lock
    std::set<const Seat *> m_own;                          // сцены самого счёта: внутри составного нужно своё
    core::PaintShelf m_shelf;                              // её поток зовёт came
    std::jthread m_planner, m_worker;
};

}  // namespace player
