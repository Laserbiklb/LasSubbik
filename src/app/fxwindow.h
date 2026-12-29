#pragma once
// Окна звуковых эффектов: листы WinFxEq, WinFxComp, WinFxNoise, WinFxSmall. Немодальные, по одному на эффект.
#include "dialog.h"
#include "settings.h"
#include "soundfx.h"
#include "project.h"
#include <QTimer>
#include <functional>

// Свои наборы: общие для всех проектов, лежат в настройках программы
namespace fxsets {
QStringList names(const Settings &s, core::SoundFx t);
QStringList names(const Settings &s, const core::SoundEffect &e);            // и у плагина
bool use(const Settings &s, core::SoundEffect &e, const QString &name);      // ложь — такого нет
void save(Settings &s, const core::SoundEffect &e, const QString &name);
void drop(Settings &s, const core::SoundEffect &e, const QString &name);
QString nameOf(const Settings &s, const core::SoundEffect &e);               // какой набор сейчас; пусто — «Свои настройки»
QStringList usual(core::SoundFx t);                                          // встроенные, по порядку core::SoundSet
bool useUsual(core::SoundEffect &e, const QString &name);
}

// Спросить имя набора
class NameDialog : public Dialog {
public:
    NameDialog(QWidget *owner, const QString &title, const QString &field);
    void ask();
    TextField *field() const { return m_field; }
    Button *okButton() const { return m_ok; }
    std::function<void(const QString &)> onName;

private:
    TextField *m_field;
    Button *m_ok, *m_cancel;
};

class FxWindow : public Dialog {
public:
    // Что нужно окну снаружи
    struct Links {
        Settings &settings;
        std::function<void(const core::SoundEffect &)> live;                 // пока тянут
        std::function<void(const core::SoundEffect &, bool toggled)> edit;   // отпустили — шаг
        std::function<void(const char *command)> command;                    // пробел, отмена, сохранение — главному окну
        std::function<bool()> playing;
        std::function<void(bool on)> learn;                                  // «Запомнить шум»: начать и закончить
        std::function<void(const QString &title, const QString &text)> say;
    };
    FxWindow(QWidget *owner, const core::SoundEffect &e, const QString &place, Links l);
    ~FxWindow() override;
    void open();
    void update(const core::SoundEffect &e);                                 // отмена и правки со стороны
    void squeeze(double db) { m_most = qMax(m_most, db); }                   // «Сжатие сейчас»
    void setLearning(bool on);
    void setDelay(double ms);                                                // плагин: «задержка 5 мс»; меньше нуля — ещё загружается
    QPoint under() const;                                                    // куда поставить окно плагина: точки экрана, настоящие
    std::function<void()> onMoved, onClosed;
    bool learning() const { return m_learning; }
    const core::SoundEffect &effect() const { return m_e; }
    // Для проверок
    ComboBox *setBox() const { return m_set; }
    Switch *onSwitch() const { return m_on; }
    Button *moreButton() const { return m_more; }
    Button *learnButton() const { return m_learn; }
    NumberField *field(const QString &name) const;
    QWidget *graph() const { return m_graph; }
    Segmented *bands() const { return m_bands; }
    QList<MenuItem> setsMenu();
    NameDialog *nameDialog() const { return m_name; }

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void paintEvent(QPaintEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    void closeEvent(QCloseEvent *e) override;
    void resizeEvent(QResizeEvent *) override { arrange(); }
    void moveEvent(QMoveEvent *) override { if (onMoved) onMoved(); }

private:
    class Graph;
    class Curve;
    class Noise;
    struct Line { QWidget *name; Slider *slider; NumberField *field; int setting; bool show = true; };
    void addLine(const char *name, int setting, const char *unit, double step, int decimals, bool log = false);
    void arrange();
    void fill();
    void set(int setting, double value, bool done);
    void done() { if (m_l.edit) m_l.edit(m_e, false); }
    void showBand();
    core::SoundEffect m_e;
    Links m_l;
    Label *m_place = nullptr, *m_about = nullptr, *m_onText = nullptr;
    ComboBox *m_set;
    Button *m_more;
    Switch *m_on;
    QList<Line> m_lines;
    QWidget *m_graph = nullptr;
    Segmented *m_bands = nullptr;
    int m_band = 3;
    Label *m_now = nullptr, *m_nowText = nullptr;                            // компрессор
    ProgressBar *m_bar = nullptr;
    double m_most = 0;
    QTimer m_tick;
    Label *m_delay = nullptr;                                                // плагин
    Label *m_step[2]{}, *m_state = nullptr;                                  // шумодав
    Button *m_learn = nullptr;
    bool m_learning = false, m_wasPlaying = false;
    QPointer<NameDialog> m_name;
};
