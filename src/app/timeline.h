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
    void setTab(Tab t);  // «Ставить ключи при каждой правке» — только в «Чистке кадра» и «Профи»
    QRect gripPlace() const;  // где появляется полоска отрыва: между инструментами и временем
    Button *fullButton() const { return m_full; }
    void setPlayer(Player &p, Settings &s);
    void setFrames(bool on);                  // время кадрами
    TextField *timeField() const { return m_field; }  // «перейти ко времени»; пусто — закрыто
    void openTime();
    Button *playButton() const { return m_play; }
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
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void arrange();
    QList<Button *> m_tools;
    QList<QPair<Button *, QString>> m_withKey;
    Button *m_keys, *m_prev, *m_play, *m_next, *m_full;
    Label *m_time, *m_length;
    ComboBox *m_zoom, *m_speed;
    Slider *m_volume;
    int m_lineX = 0, m_spkX = -1;
    void refreshTime();
    void closeTime();
    Player *m_player = nullptr;
    QPointer<TextField> m_field;
    bool m_frames = false;
};

// Таймлайн целиком: полоса инструментов, названия дорожек, линейка с дорожками, прокрутка
class TimelinePanel : public QWidget {
public:
    TimelinePanel(engine::Engine &engine, Commands &commands, QWidget *parent = nullptr);
    ToolStrip *strip() const { return m_strip; }
    EngineView *view() const { return m_view; }
    void setCursor(double seconds);           // красный курсор
    void setStripes(std::vector<engine::TimelineScene::Stripe> s);   // кэш собранных кадров на линейке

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
