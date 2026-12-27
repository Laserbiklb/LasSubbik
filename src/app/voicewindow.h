#pragma once
// Окно «Высота голоса»: числа набора «Чей голос». Лист SoundStates. Немодальное, одно.
#include "dialog.h"
#include "fxwindow.h"
#include "settings.h"
#include "soundplace.h"

class VoiceWindow : public Dialog {
public:
    struct Links {
        Settings &settings;
        std::function<void(const core::VoiceUse &)> live;      // пока тянут
        std::function<void(const core::VoiceUse &)> edit;      // отпустили — шаг
        std::function<void(const char *command)> command;      // пробел, отмена, сохранение — главному окну
        std::function<void(const QString &title, const QString &text)> say;
    };
    VoiceWindow(QWidget *owner, const core::VoiceUse &v, const QString &place, Links l);
    void open();
    void update(const core::VoiceUse &v);                      // отмена и правки со стороны
    // Для проверок
    NumberField *field(const QString &name) const;
    ComboBox *setBox() const { return m_set; }
    Switch *onSwitch() const { return m_on; }
    Switch *keepSwitch() const { return m_keep; }
    QList<MenuItem> setsMenu();
    NameDialog *nameDialog() const { return m_name; }

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void closeEvent(QCloseEvent *e) override;

private:
    struct Line { Label *name; Slider *slider; NumberField *field; std::function<double(const core::VoiceTune &)> read; double min, max; };
    void addLine(const char *name, const char *unit, double min, double max, double step, int decimals, std::function<double(const core::VoiceTune &)> read, std::function<void(core::VoiceTune &, double)> write);
    void change(const std::function<void(core::VoiceTune &)> &f, bool done);
    void fill();
    void arrange();
    core::VoiceTune tune() const { return m_v.changed ? m_v.tune : core::voiceSet(m_v.kind); }
    QStringList names() const;                                 // наборы программы, потом свои
    QString now() const;                                       // какой сейчас; пусто — свои настройки
    core::VoiceUse m_v;
    Links m_l;
    Label *m_place, *m_about, *m_onText, *m_keepText;
    ComboBox *m_set;
    Button *m_more;
    Switch *m_on, *m_keep;
    QList<Line> m_lines;
    QPointer<NameDialog> m_name;
};
