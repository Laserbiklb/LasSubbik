#pragma once
#include "commands.h"
#include "controls.h"
#include "engineview.h"
#include "tabs.h"

// Полоса инструментов: слева инструменты, посередине пуск и время, справа масштаб и громкость
class ToolStrip : public QWidget {
public:
    ToolStrip(Commands &commands, QWidget *parent);
    void setTab(Tab t);  // «Ставить ключи при каждой правке» — только в «Чистке кадра» и «Профи»
    QRect gripPlace() const;  // где появляется полоска отрыва: между инструментами и временем
    Button *fullButton() const { return m_full; }
    void setFrames(bool on);                  // время кадрами
    QString timeText() const { return m_time->text(); }
    QRect counter() const { return m_time->geometry(); }
    std::function<void()> onCounter;          // правая кнопка по счётчику
    void updateKeys(Commands &commands);

protected:
    void resizeEvent(QResizeEvent *) override { arrange(); }
    void paintEvent(QPaintEvent *) override;
    void contextMenuEvent(QContextMenuEvent *e) override;

private:
    void arrange();
    QList<Button *> m_tools;
    QList<QPair<Button *, QString>> m_withKey;
    Button *m_keys, *m_prev, *m_play, *m_next, *m_full;
    Label *m_time, *m_length;
    ComboBox *m_zoom, *m_speed;
    Slider *m_volume;
    int m_lineX = 0, m_spkX = -1;
};

// Таймлайн целиком: полоса инструментов, названия дорожек, линейка с дорожками, прокрутка
class TimelinePanel : public QWidget {
public:
    TimelinePanel(engine::Engine &engine, Commands &commands, QWidget *parent = nullptr);
    ToolStrip *strip() const { return m_strip; }
    EngineView *view() const { return m_view; }

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *e) override;

private:
    void updateScene();
    ToolStrip *m_strip;
    EngineView *m_view;
    Button *m_addTrack, *m_fit;
    Slider *m_scale;
};
