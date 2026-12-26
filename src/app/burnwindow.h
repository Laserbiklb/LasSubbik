#pragma once
// Окно «Найти вшитые субтитры»: где искать, чем закрыть, создавать ли реплики. Листы WinBurn, WinBurnArea, WinBurnMask.
#include "burned.h"
#include "dialog.h"
#include "settings.h"

struct BurnSetup {
    enum Where { Half, Whole, Box } where = Half;
    core::BurnedLook look;
};

class BurnWindow : public Dialog {
public:
    BurnWindow(QWidget *owner, Settings &settings, const BurnSetup &now);
    void open();
    const BurnSetup &setup() const { return m_setup; }
    void setBoxed(bool on) { m_boxed = on; check(); }          // место обведено
    std::function<void()> onWhere;                 // выбрали, где искать
    std::function<void()> onRun;                   // окно закрывает тот, кто слушает
    std::function<bool()> onEscape;                // правда — Esc уже сработал, окно остаётся

    Segmented *where() const { return m_where; }
    Segmented *way() const { return m_way; }
    Slider *slider() const { return m_slider; }
    NumberField *number() const { return m_number; }
    ColorButton *color() const { return m_color; }
    CheckBox *cues() const { return m_cues; }
    QString note() const { return m_note->text(); }
    Button *okButton() const { return m_ok; }
    Button *cancelButton() const { return m_cancel; }

protected:
    void keyPressEvent(QKeyEvent *e) override;

private:
    void place();
    void check();
    Settings &m_settings;
    BurnSetup m_setup;
    bool m_boxed = false;
    Label *m_names[4], *m_note;
    Segmented *m_where, *m_way;
    Slider *m_slider;
    NumberField *m_number;
    ColorButton *m_color;
    CheckBox *m_cues;
    Button *m_ok, *m_cancel;
};
