#pragma once
// Просмотр в окне: курсор времени, пуск и стоп, шаг, приближение кадра, громкость.
// Время ведёт звук, кадры рисует движок; окно здесь никого не ждёт.
#include "engineview.h"
#include "settings.h"
#include "stage.h"
#include "strips.h"
#include "transport.h"
#include <QCursor>
#include <QElapsedTimer>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <optional>
#include <set>

class Player : public QObject {
    Q_OBJECT
public:
    Player(EngineView *view, Settings &settings, QObject *parent);
    ~Player() override;
    static std::function<std::unique_ptr<sound::Output>()> makeOutput;  // автотест ставит беззвучный

    // Другой проект — курсор в начало, кадр целиком
    void setProject(const core::Project &p, const core::Id &id);
    bool empty() const { return m_end <= 0; }
    bool playing() const { return m_playing; }
    std::int64_t cursor() const { return m_cursor; }   // красный курсор
    std::int64_t stopped() const { return m_stoppedAt; }     // где звук остановился в прошлый раз, хотя курсор мог вернуться
    std::int64_t place() const;                        // что на экране: во время воспроизведения — бегущая линия
    std::int64_t end() const { return m_end; }
    core::Grid grid() const { return m_grid; }

    void toggle(bool here);                            // пробел и кнопка; here — Enter: пауза на месте
    void playPart(std::int64_t from, std::int64_t to, std::int64_t back);              // сыграть этот кусок один раз и встать на back
    void pause();                                      // остановить на месте
    void stop();                                       // как второй пробел
    void step(int direction, int vk = 0);              // vk держат — быстрый проход
    void go(std::int64_t to, bool sound);              // во время воспроизведения продолжает оттуда
    bool goTo(const QString &text);                    // поле «перейти ко времени»; ложь — не разобрано
    // Курсор тянут мышью: видео ждёт, показывает кадр под ним, а отпустили — играет дальше оттуда. Ложь — нельзя, идёт запись
    bool grabCursor();
    void dragCursor(std::int64_t to, bool exact = false);     // exact — магнит: точно туда, а не на кадр
    void dropCursor();
    // Правка мышью ещё не закончена: просмотр уже по новой версии; at — показать этот миг, курсор стоит
    void reread(const std::vector<core::Id> &media);
    void showLive(const core::Project &p, std::optional<std::int64_t> at = {});
    bool returns() const { return m_return || m_recording; }    // после остановки курсор вернётся: бегущая линия отдельно
    std::function<double()> clock() const;             // секунда, которую слышно сейчас; из любого потока
    std::set<core::Id> missing() const { return m_missing; }   // файлы, которых нет на месте
    // Запись озвучки: ролик идёт со звуком на 1×, останавливает её только VoiceOver. Место начала — recordFrom
    void record();
    void recordEnd();                                  // курсор — туда, где запись началась
    bool recording() const { return m_recording; }
    std::int64_t recordFrom() const { return m_back; }
    void setVolume(int percent);
    void setSpeed(double rate);                // скорость просмотра; на готовое видео не влияет
    void setQuality(const QString &q);         // auto, full, half, quarter: только на ходу, на паузе кадр полный
    double speed() const { return m_transport->rate(); }

    const core::Zoom &zoom() const { return m_zoom; }
    void peek(std::optional<std::int64_t> t);          // показать другой кадр, курсор стоит на месте; пусто — снова кадр курсора
    bool showing() const { return m_showing; }         // показывают правку, пока тянут: проект ещё прежний
    void setZoom(double k);                            // вокруг середины
    void setZoom(const core::Zoom &z);
    void setRounded(bool on) { m_rounded = on; updateScene(); }        // углы кадра скруглены; на весь экран — нет

    // Примерка анимаций надписей на паузе; length — мс
    void playDemo(const letters::Demo &d, double length);
    void stopDemo();
    bool demo() const { return m_demo.isActive(); }

    QSize pixels() const;                              // окно в точках экрана
    core::Rect frameRect() const;                      // где в нём кадр
    void setGrips(const std::optional<engine::PreviewScene::Grips> &g);     // рамка выбранного видео
    // Мышь по кадру, точки экрана: вкладка «Профи» двигает ею видео. press: ложь — не её дело
    struct FrameMouse {
        std::function<bool(const QPointF &, Qt::KeyboardModifiers)> press;
        std::function<bool(const QPointF &)> twice;                                 // двойной щелчок; ложь — обычное нажатие
        std::function<bool(const QPointF &, const QPoint &global)> menu;            // правая кнопка
        std::function<bool(const QPointF &, Qt::KeyboardModifiers)> pressRight;     // ею тоже ведут: ластик маски; ложь — меню
        std::function<bool(double turn, Qt::KeyboardModifiers)> wheel;              // правда — колесо занято: в полном экране это громкость
        std::function<void()> leave;
        std::function<void(const QPointF &, Qt::KeyboardModifiers)> pull;
        std::function<void(const QPointF &)> drop;
        std::function<std::optional<QCursor>(const QPointF &, Qt::KeyboardModifiers)> over;
    } frameMouse;

    double pressure() const { return m_pressure; }              // нажим пера планшета; у мыши — 1
    void keysChanged();                                        // нажали или отпустили Ctrl, Shift, Alt: курсор другой сразу, без движения мыши
    player::Stage &stage() { return *m_stage; }
    std::shared_ptr<player::Stage> stagePtr() const { return m_stage; }
    std::vector<player::Span> stored() const { return m_stage->baker()->spans(); }
    // Где лежат собранные кадры; make создаёт папку проекта
    void setStore(const std::filesystem::path &folder, std::function<void()> make, std::uint64_t limit) { m_stage->baker()->bank().setFolder(folder, std::move(make), limit); }
    // Где лежит звук после разовых эффектов: папка данных проекта
    void setEdits(const std::filesystem::path &folder, std::function<void()> make) { m_edits->setFolder(folder, std::move(make)); }
    std::shared_ptr<sound::EditStore> edits() const { return m_edits; }
    std::shared_ptr<strips::Store> strips() const { return m_strips; }        // миниатюры и волна для таймлайна
    void setStripsView(EngineView *timeline);          // где их рисуют
    std::shared_ptr<sound::SpeechStore> speech() const { return m_speech; }     // где говорят, для «Тише под речь»
    void setStoreLimit(std::uint64_t limit) { m_stage->baker()->bank().setLimit(limit); }
    sound::Transport &transport() { return *m_transport; }
    std::function<bool(int vk)> isDown;                // держат ли клавишу; автотест подменяет

signals:
    void recordStop();                                 // пробел, пуск, Enter во время записи
    void recordRefused();                              // перемотка и другое, чего сейчас нельзя
    void pressed();                                    // нажали на кадр мимо всего
    void moved();                                      // курсор, бегущая линия, длина
    void stateChanged();                               // пошло или встало
    void zoomChanged();
    void speedChanged();
    void storedChanged();                              // готовы кадры кэша: полоски на линейке
    void editsChanged();                               // досчитан звук после разового эффекта
    void speechFound();                                // нашлась речь или искать не вышло
    void badFile(const QString &path, bool missing);
    void memoryTight();                                // видеопамяти мало: кадров наготове меньше
    void memoryHeavy(const core::Id &media);           // и этого мало: помогла бы лёгкая копия
    void plugTurned(const core::Id &owner, int id, const std::shared_ptr<const core::PluginUse> &use);   // покрутили ручку в окне плагина
    void plugState(const core::Id &owner, int id, sound::PlugState state, const QString &why);
    void plugClosed(const core::Id &owner, int id, bool byHand);
    void plugLate(const core::Id &owner, int id);      // кусок звука прошёл мимо плагина
    void heavyFile(const core::Id &media);             // не успевает читаться, помогла бы лёгкая копия

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void start(std::int64_t from);
    void runStage();
    void halt();
    void tick();
    void place(std::int64_t t, bool moving = false, bool exact = false, bool far = false);     // far — можно и дальше конца ролика
    void updateScene();
    core::Rect map() const;
    void mapTo(const QPointF &px);
    void overAt(const QPointF &px, Qt::KeyboardModifiers k);
    void bad(const core::Id &media, bool missing);

    EngineView *m_view;
    double m_pressure = 1;
    Settings &m_settings;
    std::shared_ptr<player::Stage> m_stage;
    std::shared_ptr<sound::Transport> m_transport;
    std::shared_ptr<sound::EditStore> m_edits = std::make_shared<sound::EditStore>();
    std::shared_ptr<sound::SpeechStore> m_speech = std::make_shared<sound::SpeechStore>(m_edits);
    std::shared_ptr<strips::Store> m_strips;
    core::Project m_project;
    core::Id m_id;
    std::atomic<int> m_opened{0};                      // который проект по счёту
    core::Grid m_grid{30, 1};
    static constexpr std::int64_t kFarthest = 24 * 3600 * core::kFlicks;      // дальше суток курсор не уводят
    std::int64_t m_cursor = 0, m_back = 0, m_end = 0;
    bool m_showing = false;                        // идёт показ того, что ещё не правка
    std::int64_t m_until = INT64_MAX;                  // играется кусок: где остановиться
    bool m_playing = false, m_return = true, m_recording = false;
    const std::shared_ptr<std::atomic<bool>> m_busy = std::make_shared<std::atomic<bool>>(false);    // играет: тяжёлое в стороне ждёт
    bool m_grab = false, m_resume = false;             // курсор держат мышью; до этого играло
    double m_rateBefore = 1;
    QTimer m_tick, m_hold;
    QTimer m_demo;                                     // примерка анимаций
    QElapsedTimer m_demoClock;
    double m_demoEnd = 0;
    QElapsedTimer m_held;
    int m_holdKey = 0, m_holdStep = 0;
    std::optional<std::int64_t> m_peek;                // какой кадр подсмотрен
    std::optional<engine::PreviewScene::Grips> m_grips;
    bool m_rounded = true;
    core::Zoom m_zoom;
    std::optional<QPointF> m_drag;                     // средняя кнопка: где была мышь
    bool m_mapDrag = false, m_frameDrag = false;
    Qt::MouseButton m_dragButton = Qt::LeftButton;             // какой кнопкой ведут по кадру
    QSet<QString> m_bad;
    std::int64_t m_stoppedAt = 0;
    std::set<core::Id> m_missing;
};
