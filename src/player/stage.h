#pragma once
// Просмотр: кадр проекта на этот миг. Рисует поток видеокарты, время даёт звук.
#include "engine.h"
#include "compose.h"
#include "feed.h"
#include "join.h"
#include "luts.h"
#include "picture.h"
#include "sequence.h"
#include <atomic>
#include <optional>

namespace player {

class Stage : public engine::Painter {
public:
    explicit Stage(std::filesystem::path cache = {}) : m_indexes(std::move(cache)) {}
    Stage(const Stage &) = delete;
    ~Stage() override;
    Indexes &indexes() { return m_indexes; }

    // Из окна
    void setProject(core::Project p);
    // Открыт другой проект: прежние файлы отпустить сразу, даже если просмотр скрыт и не рисуется
    void forget();
    // На паузе — этот кадр. moving — место быстро едет: показываются и кадры рядом, какие успели
    void show(std::int64_t time, bool moving = false);
    void run(std::function<std::int64_t()> now, double rate = 1);           // идёт воспроизведение: место на таймлайне в этот миг
    // Пришёл кадр, который ждали: перерисовать. Зовётся из чужих потоков; после setHooks({}, {}) — больше никогда
    // bad — файл не читается, по разу на файл
    using Bad = std::function<void(const core::Id &media, bool missing)>;
    void setHooks(std::function<void()> ready, Bad bad) { std::lock_guard g(m_readyLock); m_ready = std::move(ready); m_onBad = std::move(bad); }

    // Черновое качество — только на ходу и при быстром проходе; остановились — кадр полный
    enum class Quality { Auto, Full, Half, Quarter };
    void setQuality(Quality q) { std::lock_guard g(m_lock); m_quality = q; }

    // less — во сколько раз мельче последний кадр; spent — сколько его собирала видеокарта, мс
    struct Stats { int shown = 0, late = 0; std::int64_t frame = -1; bool exact = false; int less = 1; double spent = -1; };
    Stats stats() const { std::lock_guard g(m_lock); return m_stats; }
    void clearStats() { std::lock_guard g(m_lock); m_stats = {}; }

    void paint(ID3D11Device *device, ID3D11DeviceContext *context, ID3D11RenderTargetView *target, const D3D11_RECT &frame, double at) override;
    void again(ID3D11RenderTargetView *target, const D3D11_RECT &frame) override;
    void lost() override;
    // Для проверок: собранный кадр, 8 бит, как на экране
    engine::Composer::Image last() const { return m_canvas; }
    engine::Composer *composer() { return m_composer ? &*m_composer : nullptr; }

private:
    void clean(std::stop_token stop);
    struct Open {                                          // открытый клип
        std::unique_ptr<Feed> feed;
        std::string path;
        engine::Composer::Image image;                     // показанный кадр в рабочем цвете
        int index = -1, less = 1;
        engine::Composer::Image ready;                     // он же с эффектами
        std::vector<core::EffectNow> effects;
        bool whole = false;                                // все таблицы цвета были на месте
        double used = 0;
    };
    void compose(const core::Project &p, std::int64_t frame, const core::Grid &grid, bool running, bool moving, int less);
    int level(Quality q, bool running, double budget);     // во сколько раз мельче собирать
    void ready() { std::lock_guard g(m_readyLock); if (m_ready) m_ready(); }
    std::mutex m_readyLock;
    std::function<void()> m_ready;
    Bad m_onBad;
    Open &open(const core::Layer &l);
    Luts::State lut(const core::Project &p, const core::Effect &e, std::shared_ptr<const engine::Lut> &out);
    bool effects(Open &o, const core::Project &p, std::vector<core::EffectNow> list);   // ложь — таблица цвета ещё читается
    void close(Open &o);
    void reset();                                          // под m_painting
    void closeAll();                                       // под m_painting
    void drop() { if (m_forget.exchange(false)) { closeAll(); if (m_luts) m_luts->forget(); m_bad.clear(); m_auto = 1; } }

    Indexes m_indexes;
    mutable std::mutex m_lock;                             // задания окна
    core::Project m_project;
    std::uint64_t m_version = 1;
    std::int64_t m_time = 0;
    bool m_moving = false;
    std::function<std::int64_t()> m_now;
    double m_rate = 1;                                     // скорость просмотра
    Stats m_stats;
    Quality m_quality = Quality::Auto;

    std::mutex m_painting;                                 // рисование и закрытие всех файлов — по очереди; окно его не берёт
    std::atomic<bool> m_forget{false};

    // Только для потока видеокарты и того, кто взял m_painting
    ID3D11Device *m_device = nullptr;
    std::optional<engine::Composer> m_composer;
    std::optional<media::Pictures> m_pictures;
    std::unique_ptr<Luts> m_luts;
    std::map<core::Id, Open> m_open;
    engine::Composer::Image m_canvas;
    struct Drawn { core::Id clip; int index = -1, less = 1; core::Placement place; std::vector<core::EffectNow> effects; bool whole = true; int join = -1; double part = 0; bool operator==(const Drawn &) const = default; };
    std::vector<Drawn> m_drawn;                            // из чего собран холст
    std::size_t m_room = 0;                                // память под кадры клипов, идущих назад
    std::int64_t m_frame = -1;
    // «Авто»: помнит, какое качество тянет этот проект, и между пусками
    int m_auto = 1;
    std::vector<double> m_lates;                           // когда опаздывали кадры, мс
    bool m_raised = false;                                 // последним было повышение
    double m_since = 0, m_calm = 0, m_wait = 3000;         // качество сменилось; последнее опоздание; сколько ждать, прежде чем поднимать
    std::uint64_t m_seen = 0;
    std::vector<core::Layer> m_layers;
    std::int64_t m_layersAt = -1;
    std::int64_t m_end = 0;
    bool m_exact = false;
    std::vector<core::Id> m_bad;                           // о ком уже сказали

    // Закрытие файла ждёт его поток чтения, поэтому идёт в стороне
    std::mutex m_trashLock;
    std::condition_variable_any m_trashWake;
    std::vector<std::unique_ptr<Feed>> m_trash;
    std::jthread m_cleaner{[this](std::stop_token s) { clean(s); }};
};

}  // namespace player
