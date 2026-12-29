#pragma once
// Окна разовых эффектов: листы WinOne и WinOneAll. Модальные: «Послушать», «Отмена», «Применить».
#include "dialog.h"
#include "edits.h"
#include "transport.h"
#include <QTimer>
#include <functional>
#include <memory>

QString oneName(core::SoundEdit t);                // «Усилить»

// «Послушать»: свой вывод звука, просмотр в это время стоит
class OneListen : public QObject {
public:
    explicit OneListen(QObject *parent);
    void play(const core::Project &p, std::shared_ptr<sound::EditStore> store, std::int64_t from, std::int64_t to, double volume);
    void stop();
    bool playing() const { return m_transport && m_transport->playing(); }
    std::function<void()> onEnd;

private:
    std::unique_ptr<sound::Transport> m_transport;
    QTimer m_look;
    std::int64_t m_to = 0;
};

class OneWindow : public Dialog {
public:
    OneWindow(QWidget *owner, const core::EditStep &step, bool part);
    void open();
    void setLevels(const core::EditLevels &l);     // измерено: число по умолчанию у «Усилить», тишина
    void setPlaying(bool on);
    void setBusy(double part);                     // готовится: 0…1; меньше нуля — нет
    const core::EditStep &step() const { return m_step; }
    Button *applyButton() const { return m_apply; }
    Button *listenButton() const { return m_listen; }
    NumberField *field(const QString &name) const;
    Switch *option() const { return m_switch; }
    QString about() const { return m_about->text(); }
    std::function<void(const core::EditStep &)> onListen, onApply;
    std::function<void()> onStop;                  // смена чисел и «Стоп»

protected:
    void closeEvent(QCloseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    struct Line { Label *name; Slider *slider; NumberField *field; int setting; };
    void addLine(const char *name, int setting, const char *unit, double step, int decimals);
    void changed();
    void arrange();
    bool m_touched = false;                    // число уже меняли рукой
    core::EditStep m_step;
    const bool m_part;
    std::optional<core::EditLevels> m_levels;
    Label *m_about, *m_switchText = nullptr;
    QList<Line> m_lines;
    Switch *m_switch = nullptr;                    // «Разрешить перегруз» или «Выровнять волну по центру»
    Button *m_listen, *m_cancel, *m_apply;
    ProgressBar *m_bar;
    bool m_playing = false;
};
