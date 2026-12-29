#pragma once
// Окошко «Где звучит» и «Чей голос»: две вкладки с плитками, под ними «Сила», «Помехи» или «Далеко». Листы SoundWhere и SoundWho.
#include "controls.h"
#include "popup.h"
#include "soundplace.h"

QString placeWords(core::Place p);                             // «За стеной»
QString placeTip(core::Place p);                               // полное имя: «Громкоговоритель»
QString voiceWords(core::Whose v);

class PlaceTile;

class PlacePopup : public Popup {
public:
    enum Tab { Where, Who };
    struct Now {
        std::optional<core::PlaceUse> place;                   // пусто — у выбранных разное
        std::optional<core::VoiceUse> voice;
        bool clip = true;                                      // у дорожки «Как у дорожки» не бывает
        bool trackPlace = false, trackVoice = false;           // у дорожки что-то выбрано
        bool who = true;                                       // «Чей голос» есть только у голоса
    };
    PlacePopup(QWidget *parent, const Now &now, Tab tab);
    void openAt(QWidget *box);
    void setNow(const Now &n);                                 // после правки или отмены
    std::function<void(Tab)> onTab;
    std::function<void(const core::PlaceUse &, bool live)> onPlace;
    std::function<void(const core::VoiceUse &, bool live)> onVoice;
    std::function<void(const core::PlaceUse &)> onTryPlace;    // мышь над плиткой
    std::function<void(const core::VoiceUse &)> onTryVoice;
    std::function<void()> onPlay;                              // пробел: пуск и пауза, окошко остаётся
    std::function<void()> onTryEnd, onTune, onScene;           // ушла; «Тонкая настройка…»; «Как в сцене…»
    // Для проверок
    Segmented *tabs() const { return m_tabs; }
    QList<PlaceTile *> tiles() const { return m_tiles; }
    PlaceTile *tile(const QString &name) const;
    Slider *slider(int i) const { return m_line[i].slider; }   // 0 — «Сила», 1 — «Помехи» или «Далеко»
    NumberField *field(int i) const { return m_line[i].field; }
    Button *tune() const { return m_tune; }

protected:
    void paintEvent(QPaintEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    Tab tab() const { return m_now.who ? Tab(m_tabs->current()) : Where; }
    void build();
    void place();
    void show_();
    void send(int line, int value, bool live);
    Now m_now;
    QPoint m_box;
    Segmented *m_tabs;
    Label *m_title;
    QList<PlaceTile *> m_tiles;
    struct Line { Label *name; Slider *slider; NumberField *field; } m_line[2];
    Button *m_tune;
    int m_rule = 0;                                            // черта под плитками
};

class PlaceTile : public Control {
public:
    PlaceTile(int kind, const QString &icon, const QString &name, const QString &tip, QWidget *parent);
    int kind() const { return m_kind; }
    void setOn(bool on) { m_on = on; update(); }
    bool on() const { return m_on; }
    std::function<void(bool)> onOver;

protected:
    void paintEvent(QPaintEvent *) override;
    void enterEvent(QEnterEvent *e) override { Control::enterEvent(e); if (onOver && isEnabled()) onOver(true); }
    void leaveEvent(QEvent *e) override { Control::leaveEvent(e); if (onOver && isEnabled()) onOver(false); }

private:
    const int m_kind;
    const QString m_icon;
    bool m_on = false;
};
