#pragma once
// «Записать озвучку»: микрофон, дорожка, клип. Пока идёт запись, править проект нельзя.
#include "dialog.h"
#include "recorder.h"
#include "recordplace.h"
#include <QObject>
#include <QTimer>
#include <deque>

class Player;
class Settings;
class Workspace;
class Messages;
class Question;

class VoiceOver : public QObject {
    Q_OBJECT
public:
    VoiceOver(QWidget *window, Player &player, Workspace &workspace, Messages &messages, Settings &settings);
    ~VoiceOver() override;
    static std::function<std::unique_ptr<sound::Input>()> makeInput;   // автотест ставит своего

    void toggle();                            // Ctrl+R и кнопка
    void stop(std::function<void()> then = {});   // дописать и поставить клип; then — когда готово
    bool active() const { return m_state != State::Idle; }     // открывается, идёт или дописывается
    bool rolling() const { return m_state == State::Rolling; }
    double seconds() const;                   // сколько уже записано
    bool canStart() const;                    // есть куда выводить звук
    bool refuse();                            // идёт запись — плашка «сначала остановите»; правда — нельзя
    void later(std::function<void()> f);      // сейчас или сразу после записи: итоги начатого раньше
    void rescue();                            // проект открыт: нет ли записи, оборванной сбоем
    static void forget(const core::fs::path &data);   // «Не нужно»: и оборванные записи тоже
    std::function<bool()> blocked;            // сейчас писать нельзя: идёт рендер
    std::function<core::Id()> current;        // текущая звуковая дорожка: на неё и пишем
    std::function<void(const core::Id &clip, const core::Id &track)> onPut;      // записанное встало клипом
    std::function<void()> onStart;            // запись пошла: открыть «Звук»
    std::function<void(const QString &)> openUrl;
    Question *question() const { return m_question; }

    // Что рисовать на таймлайне, пока идёт запись
    const core::RecordPlace &place() const { return m_place; }
    std::shared_ptr<const std::vector<float>> peaks() const { return m_peaks; }
    static constexpr double kPeak = .04;      // одна громкость — за столько секунд

signals:
    void heard();                             // новые громкости
    void changed();                           // началась, кончилась, прошла секунда

private:
    enum class State { Idle, Opening, Rolling, Closing };
    void begin();
    void opened(sound::Input::Trouble t, const std::string &why);
    void ended(sound::Recorder::End why);
    void finished(std::optional<sound::Recording> r, const core::RecordPlace &place);
    bool put(const sound::Recording &r, const core::RecordPlace &place);
    void set(State s);
    void tell(const char *title, const QString &detail = {});
    QWidget *m_window;
    Player &m_player;
    Workspace &m_workspace;
    Messages &m_messages;
    Settings &m_settings;
    State m_state = State::Idle;
    std::shared_ptr<sound::Recorder> m_recorder;
    core::RecordPlace m_place;
    core::Id m_last;                          // куда писали в прошлый раз
    int m_turn = 0;
    std::shared_ptr<std::vector<float>> m_peaks;
    QTimer m_draw;
    QTimer m_tick, m_look;                    // look — не появилось ли устройство вывода, не пропало ли
    bool m_could = false;
    std::vector<std::function<void()>> m_then;
    std::deque<std::function<void()>> m_later;
    QPointer<Question> m_question;
};
