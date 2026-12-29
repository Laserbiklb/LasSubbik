#pragma once
#include "commands.h"
#include "controls.h"
#include "engineview.h"
#include "player.h"
#include "tabs.h"

// Полоса инструментов: слева инструменты, посередине пуск и время, справа масштаб и громкость
class ToolStrip : public QWidget {
public:
    ToolStrip(Commands &commands, QWidget *parent);
    void setTab(Tab t);
    RecordButton *mic() const { return m_mic; }               // «Записать голос»
    void setPenBar(QWidget *bar) { m_penBar = bar; bar->hide(); }
    void setPencil(bool on);                  // карандаш: вместо остального — его полоска
    QRect gripPlace() const;  // где появляется полоска отрыва: между инструментами и временем
    Button *fullButton() const { return m_full; }
    void setPlayer(Player &p, Settings &s);
    void setTool(int i);                      // 0 — «Курсор», 1 — «Обрезка»
    void setVolume(int percent);
    int m_loud = 0;                           // громкость до выключения значком
    void setMagnet(bool on);                  // магнит включён — синий
    void setMaskKeys(bool on) { if (on != m_maskKeys) { m_maskKeys = on; setTab(m_tab); } }      // у выбранной маски есть точки движения: кнопка видна
    void setKeys(bool on);     // «Ставить точку при каждой правке»: включена — кнопка красная и видна на всех вкладках
    void setFrames(bool on);                  // время кадрами
    TextField *timeField() const { return m_field; }  // «перейти ко времени»; пусто — закрыто
    void openTime();
    Button *playButton() const { return m_play; }
    Slider *zoomSlider() const { return m_near; }
    ComboBox *zoomBox() const { return m_zoom; }
    ComboBox *speedBox() const { return m_speed; }
    Slider *volume() const { return m_volume; }
    QString lengthText() const { return m_length->text(); }
    std::function<void()> onBadTime;          // введённое не разобрано
    QString timeText() const { return m_time->text(); }
    QRect counter() const { return m_time->geometry(); }
    std::function<void()> onCounter;          // правая кнопка по счётчику
    void updateKeys(Commands &commands);

protected:
    void resizeEvent(QResizeEvent *) override { arrange(); }
    void paintEvent(QPaintEvent *) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void arrange();
    QList<Button *> m_tools;
    QList<QPair<Button *, QString>> m_withKey;
    Button *m_keys, *m_prev, *m_play, *m_next, *m_full;
    Label *m_time, *m_length;
    ComboBox *m_zoom, *m_speed;
    Slider *m_volume, *m_near;                // m_near — приближение кадра, 100–1200 %
    QWidget *m_penBar = nullptr;
    bool m_pencil = false;
    int m_lineX = 0, m_spkX = -1;
    void refreshTime();
    void closeTime();
    Player *m_player = nullptr;
    QPointer<TextField> m_field;
    bool m_frames = false, m_recording = false, m_maskKeys = false;
    Tab m_tab = Tab::Subs;
    RecordButton *m_mic;
};
