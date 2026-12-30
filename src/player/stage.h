#pragma once
// Просмотр: кадр проекта на этот миг. Рисует поток видеокарты, время даёт звук.
#include "baker.h"
#include "engine.h"
#include "caption.h"
#include "ink.h"
#include "masks.h"
#include "markplace.h"
#include "compose.h"
#include "stack.h"
#include "compound.h"
#include "feed.h"
#include "fills.h"
#include "paints.h"
#include "join.h"
#include "luts.h"
#include "picture.h"
#include "sequence.h"
#include "render.h"
#include <atomic>
#include <dxgi1_4.h>
#include <optional>
#include <set>

namespace player {

class Stage : public engine::Painter {
public:
    explicit Stage(std::filesystem::path cache = {}) : m_own(std::move(cache)), m_indexes(m_own) {}
    explicit Stage(Indexes &shared) : m_indexes(shared), m_plain(true) {}   // собирает кадры в стороне: без запаса кадров у курсора
    Stage(const Stage &) = delete;
    ~Stage() override;
    Indexes &indexes() { return m_indexes; }

    // Кэш собранных кадров на диске; changed — поменялись полоски на линейке. Один раз, до первого проекта
    void keepFrames(std::function<void()> changed) { m_baker = std::make_unique<Baker>(m_indexes, [this] { ready(); }, std::move(changed)); }
    void dropFrames() { std::lock_guard g(m_painting); m_baker.reset(); }   // из потока окна
    Baker *baker() { return m_baker.get(); }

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

    // Что ложится поверх холста: надписи и водяной знак. У сборщика в стороне сначала — ничего
    struct Over { bool captions = true, mark = true, below = true, inside = true, sunk = true; bool operator==(const Over &) const = default; };      // below и sunk — то же, но под картинками и вторым видео
    void setOver(Over o) { { std::lock_guard g(m_lock); m_over = o; } ready(); }
    void reread(std::set<std::string> files);              // эти файлы на диске другие: настоящие пути
    void refresh() { ready(); }                            // нарисовать заново: сменились шрифты

    // Лёгкие копии: путь файла → путь копии. Работают и на ходу, и на паузе, но на паузе следом встаёт кадр оригинала.
    // Новые берутся, когда просмотр стоит
    using Lights = std::map<std::string, std::filesystem::path>;
    void setLights(Lights l) { { std::lock_guard g(m_lock); m_lights = std::make_shared<const Lights>(std::move(l)); } ready(); }
    // Файл стабильно не успевает читаться, и копия помогла бы. По разу на файл; зовётся из потока видеокарты
    void setHeavy(std::function<void(const core::Id &media)> f) { std::lock_guard g(m_readyLock); m_onHeavy = std::move(f); }

    // Видеопамять: сколько Windows отдаёт программе и сколько занято. Мало — по порядку: меньше кадров у курсора,
    // потом лёгкая копия для самого тяжёлого файла. О каждом шаге — один раз на проект; зовётся из потока видеокарты
    struct Memory { std::uint64_t budget = 0, used = 0; };
    std::function<Memory()> memory;                        // автотест подставляет своё до первого кадра
    enum class Tight { Less, Copy };
    void setTight(std::function<void(Tight, const core::Id &media)> f) { std::lock_guard g(m_readyLock); m_onTight = std::move(f); }
    std::size_t room() const { return m_room; }

    // «Стереть». Просмотр на паузе досчитывает кадр под курсором, рендер — каждый; остальные берут готовое, а чего нет, закрывают размытием.
    // strict — без готового кадр не точный: такому не место в кэше собранных кадров
    void setStrict() { m_strict = true; }
    std::vector<std::string> lacks() const { return m_lacks; }     // каких кусков не хватило последнему кадру; из потока рисования
    std::string trouble() const;                           // рендер: нейросеть не справилась, ждать нечего
    bool filling() const;

    // Черновое качество — только на ходу и при быстром проходе; остановились — кадр полный
    enum class Quality { Auto, Full, Half, Quarter };
    void setQuality(Quality q) { std::lock_guard g(m_lock); m_quality = q; }

    // Примерка анимаций на паузе: надписи играют, время ролика стоит. ms — сколько прошло; пусто — кончилась
    struct Demo { letters::Demo what; std::function<double()> ms; };
    void setDemo(std::shared_ptr<const Demo> d) { std::lock_guard g(m_lock); m_demo = std::move(d); }

    // less — во сколько раз мельче последний кадр; spent — сколько его собирала видеокарта, мс
    struct Stats { int shown = 0, late = 0; std::int64_t frame = -1; bool exact = false; int less = 1; double spent = -1; int baked = 0, light = 0; };   // baked — показано из кэша, light — клипов на этом кадре из копии
   
    Stats stats() const { std::lock_guard g(m_lock); return m_stats; }
    void clearStats() { std::lock_guard g(m_lock); m_stats = {}; }

    // Рендер: каждый кадр полный и точный, холст — сразу в размере ролика. Один раз, до первого кадра; только у сцены в стороне
    struct Film { core::RenderFrame frame; core::Grid grid{30, 1}; bool clear = false; };      // clear — прозрачный фон
    // inside — реплики внутри составных клипов: в ролике «без субтитров» их тоже нет, а для «Стереть» они часть видео
    void setFilm(Film f, bool captions, bool inside = true) { m_film = f; std::lock_guard g(m_lock); m_over = {captions, true, captions, inside, true}; }
    // Кадр сетки ролика вместе с надписями и полями. Ложь — что-то ещё читается: ждать ready и звать снова
    bool film(ID3D11Device *device, ID3D11DeviceContext *context, std::int64_t frame, engine::Composer::Image &out);
    // Испорченные кадры исходников, попавшие в ролик: файл и номер кадра в нём; вместо каждого показан соседний
    using Hurt = std::set<std::pair<core::Id, int>>;
    const Hurt &hurt() const { return *m_hurt; }
    bool painting() const { return m_paints; }             // сейчас рисует просмотр: рендер уступает

    void paint(ID3D11Device *device, ID3D11DeviceContext *context, ID3D11RenderTargetView *target, const D3D11_RECT &frame, double at) override;
    void again(ID3D11RenderTargetView *target, const D3D11_RECT &frame) override;
    void lost() override;
    void setPainted(std::function<void()> f);              // кадр собран заново: второму экрану пора; из потока видеокарты, не ждать
    int nested() const;                                    // для проверок: сколько сцен внутри
    // Для проверок: собранный кадр, 8 бит, как на экране
    engine::Composer::Image last() const { return m_canvas; }
    engine::Composer *composer() { return m_composer.get(); }

private:
    void clean(std::stop_token stop);
    std::function<void()> m_painted;
    struct Open {                                          // открытый клип
        std::unique_ptr<Feed> feed;
        std::unique_ptr<Feed> full;                        // пауза, а клип идёт из копии: сам файл
        // Составной клип: его содержимое собирает своя сцена на прозрачный холст; image — этот холст, index — его номер
        std::unique_ptr<Stage> nest;
        std::shared_ptr<const core::Project> content;
        std::uint64_t version = 0;                         // к какой версии проекта относится content и clip
        std::shared_ptr<const core::Clip> from, clip;      // внутри составного: каким клип видится снаружи, и из чего это посчитано
        std::string path;
        std::filesystem::path light;
        bool rough = false;                                // image — из копии
        double ran = 0, since = 0;                         // успевает ли читаться: по две секунды
        int at = 1, seen = 0, missed = 0, bad = 0;
        engine::Composer::Image image;                     // показанный кадр в рабочем цвете
        int index = -1, less = 1;
        engine::Composer::Image ready;                     // он же с эффектами
        std::vector<core::EffectNow> effects;
        bool whole = false;                                // все таблицы цвета были на месте
        double used = 0;
        // Оформление картинки: прозрачность — один раз на файл, контур — пока обрезка та же
        std::vector<float> alpha;
        int wide = 0, high = 0;
        engine::Captions::Figure figure;
    };
    const engine::Captions::Figure &figure(Open &o, const core::Placement &at);
    bool baked(std::int64_t frame, bool running, const core::Project &p, const core::Grid &grid);   // показан кадр из кэша
    void compose(const core::Project &p, std::int64_t frame, const core::Grid &grid, bool running, bool moving, int less);
    int level(Quality q, bool running, double budget);     // во сколько раз мельче собирать
    void ready() { std::lock_guard g(m_readyLock); if (m_ready) m_ready(); }
    std::mutex m_readyLock;
    std::function<void()> m_ready;
    Bad m_onBad;
    std::function<void(const core::Id &)> m_onHeavy;
    std::function<void(Tight, const core::Id &)> m_onTight;
    Open &open(const core::Layer &l);
    // Внутри составного: какие клипы снаружи, от ролика внутрь. Файл читается по времени ролика — с учётом всех скоростей
    struct Outer { std::vector<std::shared_ptr<const core::Clip>> chain; std::int64_t frame = 0; };
    void relook();
    void reopen(const std::set<std::string> &files);
    Stage &nest(Open &o, const core::Layer &l, const core::Project &p);
    std::int64_t gather(Open &o, const core::Layer &l, const core::Project &p, std::int64_t frame, const core::Grid &grid, bool running, bool moving, int less, std::size_t room);   // номер холста
    void warm(const core::Layer &l, const core::Project &p, std::int64_t frame, const core::Grid &grid);      // открыть заранее: этот кадр покажут скоро
    Feed::View view(Open &o, const core::Layer &l, const core::Grid &grid, std::int64_t frame, bool running, std::size_t room);
    std::int64_t rootFrame(std::int64_t frame, const core::Grid &grid) const;
    void evict();
    Memory ask();
    void squeeze();                                        // следит за видеопамятью, раз в полсекунды
    void judge(Open &o, const core::Id &media, bool late, int less);
    Luts::State lut(const core::Project &p, const core::Effect &e, std::shared_ptr<const engine::Lut> &out);
    bool effects(Open &o, const core::Project &p, std::vector<core::EffectNow> list);   // ложь — таблица цвета ещё читается
    void close(Open &o);
    void reset();                                          // под m_painting
    void closeAll();                                       // под m_painting
    void drop() { if (m_forget.exchange(false)) { closeAll(); if (m_luts) m_luts->forget(); m_bad.clear(); m_told.clear(); m_saidLess = false; m_auto = 1; } }

    void begin(ID3D11Device *device, ID3D11DeviceContext *context);
    void renew(const core::Project &p, std::uint64_t version);     // проект или шрифты сменились — что устарело
    // Часы, по которым клип «давно не на экране». У рендера — время ролика: он бежит быстрее настоящего
    double clock() const { return m_filmMs >= 0 ? m_filmMs : engine::nowMs(); }
    std::optional<Film> m_film;
    std::shared_ptr<Hurt> m_hurt = std::make_shared<Hurt>();   // у сцен внутри — тот же
    std::atomic<bool> m_paints{false};
    double m_filmMs = -1;
    Indexes m_own;
    Indexes &m_indexes;
    const bool m_plain = false;
    Outer m_outer;                                         // не пусто — это сцена внутри составного
    // Рендер: на холсте уже надписи; холст собран в этом кадре; он же кадр клипа; менялся ли в этом кадре и в прошлом
    bool m_spent = false, m_fresh = false, m_sole = false, m_changed = false, m_lately = false;
    std::int64_t m_made = 0;                               // сколько холстов собрано
    std::vector<std::unique_ptr<Stage>> m_oldNests;        // закрываются в стороне, как и файлы
    mutable std::mutex m_lock;                             // задания окна
    core::Project m_project;
    std::uint64_t m_version = 1;
    std::int64_t m_time = 0;
    bool m_moving = false;
    std::function<std::int64_t()> m_now;
    double m_rate = 1;                                     // скорость просмотра
    Stats m_stats;
    Quality m_quality = Quality::Auto;
    std::shared_ptr<const Demo> m_demo;
    Over m_over{!m_plain, !m_plain};
    std::shared_ptr<const Lights> m_lights = std::make_shared<const Lights>();

    std::mutex m_painting;                                 // рисование и закрытие всех файлов — по очереди; окно его не берёт
    std::atomic<bool> m_forget{false};

    // Только для потока видеокарты и того, кто взял m_painting
    ID3D11Device *m_device = nullptr;
    std::shared_ptr<engine::Composer> m_composer;          // у сцен внутри — тот же
    std::shared_ptr<engine::Captions> m_captions;          // и надписи — общие с внутренними
    std::shared_ptr<engine::Inks> m_inks;                  // и рисунки
    std::shared_ptr<engine::Masks> m_veils;                // и маски
    std::shared_ptr<media::Pictures> m_pictures;
    std::shared_ptr<Luts> m_luts;
    std::map<core::Id, Open> m_open;
    engine::Composer::Image m_canvas;
    // Надписи ролика ложатся поверх холста прямо на экран, в его точках; внутри составного — на его холст
    void captions(const core::Project &p, std::int64_t time);   // какие видны сейчас
    // Какие надписи: их дорожка между from (не входит) и to, счёт сверху вниз. По умолчанию — те, что не ушли под маску
    void write(ID3D11RenderTargetView *target, const D3D11_RECT &frame, double from, double to);
    // Поверх холста: надписи и водяной знак на своём месте между ними
    void overlay(const core::Project &p, std::int64_t time, const Over &over, ID3D11RenderTargetView *target, const D3D11_RECT &frame);
    bool markSunk() const { return m_mark.seen() && m_markLane >= m_seam; }        // над знаком что-то есть: он лежит на холсте
    double m_markLane = core::kOnTop;
    bool m_sunk = true;
    // Каким знак лёг на холст: угол, едет ли за маской, время (если меняется) и примерка анимации
    struct Marked { bool on = false; int corner = -1; bool rides = false; std::int64_t at = -1; bool operator==(const Marked &) const = default; };
    Marked m_markDrawn;
    void writeMark(const core::Project &p, std::int64_t time, ID3D11RenderTargetView *target, const D3D11_RECT &frame);
    std::vector<std::shared_ptr<const core::Cue>> m_cues, m_cuesDrawn;
    std::vector<letters::Shown> m_shown;
    std::vector<double> m_lanes;                           // дорожки этих надписей
    // Над надписями бывают картинки, рисунки, видео и маски: такие надписи ложатся на холст под них. m_seam — дорожка самого верхнего, что есть на кадре
    struct Laid { engine::Masks::Cut cut; engine::Masks::Patch patch; std::size_t after = 0; double order = 0; bool operator==(const Laid &) const = default; };
    std::vector<Laid> m_laidDrawn;
    std::vector<core::MaskNow> m_masks;                    // маски этого кадра, снизу вверх
    double m_seam = 1e300;
    bool m_inside = true;                                  // реплики внутри составных — рисовать
    std::optional<core::Grid> m_gridNow;                   // сетка, по которой собирается кадр: у ролика она своя
    int m_worked = 0;                                      // сколько файлов уже читалось, когда считали формы масок
    std::set<std::string> m_reread;                        // эти файлы сменились на диске
    bool m_below = true;                                   // «Без субтитров» — и под масками их нет
    letters::CueTimes m_times;
    core::WaterMark m_mark;                                // водяной знак: сначала поверх всего, внутри составных его нет
    std::uint64_t m_cuesOf = 0;
    int m_fontsSeen = -1;                                  // какими шрифтами нарисовано
    std::int64_t m_cuesAt = -1, m_cuesDrawnAt = -1;        // время, на которое посчитаны надписи и с которым лежат на холсте
    bool m_cuesMove = false;                               // среди видимых есть меняющиеся со временем
    std::shared_ptr<const Demo> m_demoNow;
    int m_wide = 0, m_tall = 0;                            // кадр проекта
    struct Drawn { core::Id clip; int index = -1, less = 1; bool rough = false; core::Placement place; std::string look; core::Motion motion; std::vector<core::EffectNow> effects; bool whole = true; int join = -1; double part = 0; std::optional<core::Ride> lean{}; bool operator==(const Drawn &) const = default; };
    // Готовые куски для масок этого кадра. Ложь — кусок ещё читается с диска или считается для ролика
    bool patches(const core::Project &p, const core::Grid &grid, std::int64_t frame, bool running, std::vector<engine::Masks::Patch> &out);
    struct Lack { std::vector<Fills::Order> orders; std::vector<std::string> codes; };      // чего не хватает; codes — все куски кадра по порядку масок
    Lack fillsAt(const core::Project &p, const core::Grid &grid, std::int64_t frame, const std::vector<core::MaskNow> &masks, const std::vector<char> &skip = {}) const;     // skip — этим «Быстро» не нужно
    std::vector<core::MaskNow> masksOn(const core::Project &p, const core::Grid &grid, std::int64_t frame) const;      // форма — того кадра, на котором стоит видео
    core::MaskBox boxOf(const core::Project &p, const core::Grid &grid, std::int64_t time, const core::MaskNow &m, double w, double h) const;
    bool m_strict = false, m_counts = false;               // m_counts — сам просмотр, а не сцена в стороне
    std::vector<std::string> m_lacks;
    std::unique_ptr<Fills::Seat> m_seat;
    // «Хорошо»: группы и куски этой версии проекта — общие с внутренними сценами
    std::shared_ptr<core::PaintPlans> m_plans;
    std::uint64_t m_plansOf = 0;
    std::unique_ptr<Paints::Seat> m_paintSeat;
    bool m_paintWait = false;                              // рендер ждёт куска
    struct Mixed { std::vector<core::PixelsPtr> from; core::PixelsPtr dots; };
    std::map<core::Id, Mixed> m_mixed;                     // перекрытие двух кусков: на стоящем кадре — одна и та же картинка
    std::vector<std::pair<engine::Composer::Image, engine::Place>> m_outs;       // видео и картинки кадра: когда он меньше окна, видно и то, что за краем
    bool m_far = false;                                    // кадр меньше окна
    void outside(ID3D11RenderTargetView *target, const D3D11_RECT &frame);
    std::vector<Drawn> m_drawn;                            // из чего собран холст
    struct Inked { std::shared_ptr<const core::Strokes> strokes; std::size_t after = 0; double order = 0; bool operator==(const Inked &) const = default; };    // после скольких клипов снизу
    std::vector<Inked> m_inkedDrawn;
    // Рисунок, который едет за маской, переведённый: пока она стоит — тот же самый
    struct Rode { std::shared_ptr<const core::Strokes> own, seen; core::Ride drive; };
    std::map<core::Id, Rode> m_rode;
    // Замедленное видео повторяет кадры: пока стоит кадр, стоит и маска над ним
    std::int64_t held(const core::Project &p, const core::Grid &grid, std::int64_t time, double order) const;
    std::optional<core::Ride> ride(const core::Project &p, const core::Json &bind, std::int64_t time) const;
    std::vector<std::shared_ptr<const core::Drawing>> m_drawings;  // рисунки этого кадра, снизу вверх
    std::size_t m_room = 0, m_most = 0;                    // память под кадры у курсора и клипов, идущих назад: сейчас и в обычное время
    static constexpr std::size_t kLeast = std::size_t(64) << 20;
    double m_asked = 0, m_squeezed = 0, m_easy = 0;        // когда спрашивали о памяти, сжимались, стало свободно
    bool m_saidLess = false, m_short = false;
    Microsoft::WRL::ComPtr<IDXGIAdapter3> m_adapter;
    std::int64_t m_frame = -1;
    std::shared_ptr<const Lights> m_use;                   // копии и ход на этот кадр
    bool m_running = false;
    int m_light = 0;
    std::vector<core::Id> m_told;                          // о ком уже сказали, что тяжёлый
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
    bool m_stored = false;                                 // на холсте кадр из кэша
    double m_ran = 0;                                      // когда пошло
    std::vector<double> m_slow;                            // опоздания за последнюю секунду
    std::vector<core::Id> m_bad;                           // о ком уже сказали

    // Закрытие файла ждёт его поток чтения, поэтому идёт в стороне
    std::mutex m_trashLock;
    std::condition_variable_any m_trashWake;
    std::vector<std::unique_ptr<Feed>> m_trash;
    std::jthread m_cleaner{[this](std::stop_token s) { clean(s); }};
    std::unique_ptr<Baker> m_baker;                        // последним: он пользуется остальным
};

}  // namespace player
