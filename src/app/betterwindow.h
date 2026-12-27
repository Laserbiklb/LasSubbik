#pragma once
// Окно «Улучшить голос»: что нашлось, что исправить, каким сделать. Листы SoundImprove, SoundImproveMany, SoundImproveMore, SoundStates.
#include "better.h"
#include "fxwindow.h"
#include "project.h"
#include "settings.h"

QString styleWords(core::Style s);                             // «Диктор»
QString betterWords(const core::BetterUse &u);                 // то же или имя своего набора; поправили части — «…, изменён»
QString mannerWords(core::Manner m);

class BetterWindow : public Dialog {
public:
    struct Voice {
        core::Id clip;
        QString name;
        double seconds = 0;
        enum State { Listening, Ready, Silent, Lost } state = Listening;       // Silent — речи не слышно
        double part = 0;                                       // сколько прослушано
        core::BetterUse use;
        bool own = false;                                      // свой вариант, а не как у всех
        unsigned touched = 0;                                  // какие галочки человек менял сам
    };
    BetterWindow(QWidget *owner, Settings &settings, std::vector<Voice> voices, const core::BetterUse &all, const QString &what);
    void open(const QPoint &panel);
    void listened(const core::Id &clip, double part);
    void found(const core::Id &clip, Voice::State s, const core::BetterFound &f);        // прослушано; Listening — уже нашлось, но слушает дальше
    void setAdvice(core::Style s);                             // «советую «Диктор»»
    using Sizes = std::array<QString, 3>;
    void setModels(const Sizes &missing);                      // «Чем чистить»: размер того, что ещё не скачано; пусто — готово
    void setFast(bool on);                                     // есть CUDA: «Сильная» уже не «долго»
    core::Cleaner cleaner() const { return shown().cleaner; }  // выбранная у того, кто показан
    void setPlaying(bool on);
    void setPreparing(bool on);                                // «Готовлю чистый звук…»
    void setExisting(bool on);                                 // улучшение уже стоит: есть что убрать
    const std::vector<Voice> &voices() const { return m_voices; }
    core::BetterUse useOf(std::size_t i) const;                // что выйдет у этого голоса
    const core::BetterUse &all() const { return m_all; }
    int current() const { return m_now; }                      // −1 — «Все голоса»
    bool after() const { return m_which->current() == 1; }
    bool withFilm() const { return m_how->current() == 1; }
    std::function<void()> onChange, onPlay, onHow, onApply, onDrop, onModel, onSplit, onClosed;
    std::function<void(const char *command)> onCommand;
    std::function<void(const QString &title, const QString &text)> say;

    // Для проверок
    CheckBox *fix(const QString &name) const;                  // по надписи, только видимая
    QString amount(const QString &name) const;
    ComboBox *breathBox() const { return m_breath; }
    ComboBox *cleanerBox() const { return m_cleaner; }
    Button *moreButton() const { return m_more; }
    QWidget *styleButton(int i) const;      // 0…2
    QList<MenuItem> stylesMenu();
    Menu *setMenu(const QString &name);                        // правая кнопка по своему набору
    Slider *strength() const { return m_strength; }
    NumberField *field(const QString &name) const;
    Button *applyButton() const { return m_apply; }
    Button *dropButton() const { return m_drop; }
    Button *playButton() const { return m_play; }
    Button *modelButton() const { return m_load; }
    Button *likeAll() const { return m_like; }
    Segmented *which() const { return m_which; }
    ComboBox *how() const { return m_how; }
    QString note() const { return m_lead->isVisibleTo(this) ? m_lead->text() : QString(); }          // крупная строка состояния
    Button *splitButton() const { return m_split; }
    QString hint() const;                                      // строка внизу программы
    bool opened() const { return m_open; }
    QString advice() const { return m_advice->text(); }
    void pick(int voice);
    void setManner(int voice, core::Manner m);
    NameDialog *nameDialog() const { return m_name; }

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void closeEvent(QCloseEvent *e) override;

private:
    class StyleTile;
    enum Kind { Noise, Echo, Hum, Clipped, Hiss, Clicks, Loud, Breathing, kKinds };
    struct Row { CheckBox *box; Label *amount; };
    struct Line { Label *name; Slider *slider; NumberField *field; int core::BetterUse::*value; int most; };
    bool many() const { return m_voices.size() > 1; }
    core::BetterUse shown() const;                             // что показывать справа
    void change(const std::function<void(core::BetterUse &)> &f, bool done);
    void toggle(Kind k, bool on);
    bool has(Kind k) const;                                    // нашлось у выбранного
    QString words(Kind k, bool label) const;
    void applyStyle(core::Style s, const QString &own);
    void askName(const QString &title, const std::function<void(const QString &)> &run);
    void fill();
    void arrange();
    void layOut();
    void showNotes();
    static bool heard(const Voice &v) { return v.state == Voice::Ready || (v.state == Voice::Listening && v.use.found.speech); }
    QRect voiceRect(int i) const;                              // −1 — «Все голоса»
    QRect listRect() const;
    void scrollTo(int y);
    Settings &m_settings;
    std::vector<Voice> m_voices;
    core::BetterUse m_all;
    unsigned m_allTouched = 0;
    int m_now = 0;
    bool m_open = false, m_ready = true, m_was = false;
    core::Style m_adviceStyle = core::Style::Announcer;
    Sizes m_missing;
    QList<int> m_rules;
    QRect m_modelBox, m_track;
    int m_scroll = 0;                                          // список голосов, точки
    int m_tight = 0;                                           // 1 — строки плотнее, 2 — ещё и без «Каким сделать»
    bool m_noneThere = false, m_needThere = false, m_good = false, m_playing = false, m_other = false;
    QRect m_icon;
    int m_right = 0;                                           // где начинается правая часть
    Label *m_what, *m_title, *m_none, *m_doTitle, *m_advice, *m_note, *m_lead, *m_percent, *m_noStrength, *m_worse, *m_modelText, *m_modelSize, *m_ownText, *m_cleanerName, *m_hear, *m_strengthName;
    Button *m_more, *m_play, *m_apply, *m_drop, *m_load, *m_dots, *m_like, *m_split;
    std::array<Row, kKinds> m_rows{};
    ComboBox *m_breath, *m_cleaner, *m_how;
    QList<Line> m_lines;
    std::array<StyleTile *, 3> m_styles{};
    Slider *m_strength;
    NumberField *m_strengthField;
    Segmented *m_which;
    QPointer<NameDialog> m_name;
};
