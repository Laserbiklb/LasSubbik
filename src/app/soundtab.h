#pragma once
// Вкладка «Звук»: слева дорожки и общий выход, справа — настройки выбранного. Листы Sound*.
#include "board.h"
#include "meter.h"
#include "placepopup.h"
#include "popup.h"
#include "settings.h"
#include "soundpick.h"
#include "tabs.h"
#include "transport.h"
#include <QBoxLayout>
#include <QJsonArray>
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <utility>

// Полоса дорожки или общего выхода: имя, громкость, «только эта», динамик и ползунок; уровень двух каналов — внутри ползунка
class SoundStrip : public QWidget {
public:
    explicit SoundStrip(bool output, QWidget *parent = nullptr);
    void set(const core::Track &t, bool picked);
    void setHeard(bool on) { if (on != m_heard) { m_heard = on; update(); } }          // не слышна: сама выключена или слушают другую
    void setOutput(double volume, bool picked);
    void setLoudness(const std::optional<double> &lufs);       // общий выход: «−14,2 LUFS»
    bool step(double left, double right, double seconds, bool playing);    // ложь — погас
    QString text() const;                                      // «−2 дБ»
    QString loudness() const;                                  // «−14,2 LUFS»
    double level() const { return m_needle[0].level(); }
    void setLetter(bool on) { m_letter = on; update(); }       // «S» вместо наушников: включён «Профи»
    QSize sizeHint() const override { return {200, kHigh}; }
    static constexpr int kHigh = 49, kSlide = 28;              // kSlide — от верха до ползунка
    QRect muteRect() const { return button(Mute); }
    QRect soloRect() const { return button(Solo); }
    std::function<void()> onPick, onMute;
    std::function<void(Qt::KeyboardModifiers)> onSolo;
    std::function<void(double db, bool drop)> onVolume;
    std::function<void(double by)> onStep;                     // колесо, дБ
    std::function<bool()> refuse;
    std::function<void(const QPoint &)> onMenu;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    void leaveEvent(QEvent *) override { m_over = None; m_wheel = false; update(); }

private:
    enum Part { None, Name, Solo, Mute, Slide, Value };
    QRect valueRect() const;                                   // число громкости: щёлкнули — вписывают своё
    void askValue();
    QPointer<NumberField> m_field;
    Part at(const QPoint &p) const;
    QRect button(Part p) const;
    const bool m_output;
    QString m_name;
    double m_volume = 1, m_live = 0, m_place = 0;
    bool m_letter = false, m_muted = false, m_solo = false, m_picked = false, m_drag = false, m_wheel = false, m_heard = true;
    std::optional<double> m_lufs;
    int m_lastX = 0;
    Part m_over = None, m_down = None;
    std::array<sound::Needle, 2> m_needle;
};

void setVoice(core::Project &p, const core::SoundPick &pick, const core::VoiceUse &u);      // клипам или дорожке

class SoundTab : public Board {
public:
    SoundTab(SidePanel &left, SidePanel &right, Settings &settings, QObject *parent);
    // Проект или выбор изменились
    void show(const core::Project &p, const core::SoundPick &pick);
    const core::SoundPick &pick() const { return m_pick; }
    void heard(const sound::Heard &h, double seconds, bool playing);
    void setMeasured(const std::optional<double> &lufs, double truePeak, bool part);     // «Измерить весь ролик»; part — отрезок I–O
    void setStreams(const std::string &path, QStringList names, int channels);           // дорожки внутри файла

    std::function<void(const core::SoundPick &)> onPick;
    std::function<void(const std::vector<core::Id> &clips, bool track)> onSplit;           // «Отделить голос от музыки»
    std::function<std::optional<double>(const core::Media &, int stream)> speechIn;      // какая часть файла — речь, для «Что в звуке»
    void refresh() { show(core::Project(m_project), core::SoundPick(m_pick)); }          // «Профи» включили, нашлась речь
    QString hint() const;                                      // строка внизу окна
    std::function<void()> onMeasure;
    // «Где звучит» и «Чей голос»: примерить на слух, перестать, открыть «Высоту голоса», послушать стык
    std::function<void(const core::Project &, const core::SoundPick &)> onTry;
    std::function<void()> onTryEnd, onHint;                    // onHint — строка внизу окна другая
    std::function<void(const core::SoundPick &)> onTune, onScene, onBetter;                       // onScene — «Подогнать под сцену», onBetter — «Улучшить голос»
    std::function<void(const core::Id &left)> onHearJoint;
    std::function<bool()> seen;                                // видна ли вкладка: нет — новое ждёт wake(), впустую панель не строится
    void wake() { if (std::exchange(m_stale, false)) show(core::Project(m_project), core::SoundPick(m_pick)); }
    void setBetterOpen(bool on);                               // окно «Улучшить голос» открыто
    void setBettering(double part);
    void setSplitting(double part) { if (part != m_splitting) { m_splitting = part; renew(); } }      // «Отделить голос» считается, 0…1; −1 — нет
    std::function<void()> onPlay;                            // идёт чистка: 0…1; меньше нуля — нет
    // Плагины VST3: меню (добавить — add), что с каждым и «Попробовать снова»
    std::function<QList<MenuItem>(std::function<void(const core::PluginUse &)> add)> pluginMenu;
    std::function<void()> onSearchPlugins;
    std::function<QString(const core::Id &owner, int id)> plugTrouble;                   // пусто — работает
    std::function<void(const core::Id &owner, int id)> onRetry;
    void plugsChanged() { buildRight(); }
    std::function<void(const core::Id &owner, int id)> onOpenFx;                         // окно эффекта
    std::function<void(const core::Media &)> onStreams;        // узнать, что внутри файла

    // Для проверок
    QList<SoundStrip *> strips() const { return m_strips; }
    SoundStrip *output() const { return m_output; }
    QString title() const { return m_title; }
    std::optional<core::SoundKind> content() const;            // «Что в звуке» у выбранного; пусто — разное
    PlacePopup *placePopup() const { return m_places; }

private:
    class EffectRow;
    void buildLeft();
    void buildRight() override;
    QHBoxLayout *head(QBoxLayout *v, bool clip, bool locked);
    void buttons(QBoxLayout *v, bool locked);                  // то, что нужно этому звуку
    void ducking(QBoxLayout *v);
    QBoxLayout *sections(QBoxLayout *v);
    bool openDetails() const;
    void effects(QBoxLayout *v, const core::Id &owner);
    void oneEar(QBoxLayout *v, bool locked);
    void clipPage(QBoxLayout *v);
    void trackPage(QBoxLayout *v);
    void outputPage(QBoxLayout *v);
    void jointPage(QBoxLayout *v);
    PlacePopup::Now placeNow() const;
    void openPlaces(ComboBox *box, PlacePopup::Tab tab);
    std::string signature() const;                             // то же — строить заново не нужно

    core::SoundPick m_pick;
    bool m_stale = false;
    void renew() { if (!m_stale) fill(); }
    QWidget *m_left, *m_list, *m_empty, *m_tracksBox = nullptr;
    QList<SoundStrip *> m_strips;
    std::vector<core::Id> m_tracks;
    SoundStrip *m_output;
    QString m_title;
    std::string m_built;
    struct Inside { QStringList names; int channels = 0; };
    std::map<std::string, Inside> m_inside;
    std::set<std::string> m_asked;
    std::optional<double> m_whole;
    double m_peak = 0;
    double m_shownAt = 0;
    struct Whole { std::optional<double> lufs; double peak; bool part; };
    std::optional<Whole> m_measured;
    std::vector<std::function<void()>> m_numbers;              // «С начала», «Пик»
    QPointer<PlacePopup> m_places;
    double m_bettering = -1, m_splitting = -1;
    bool m_betterOpen = false;
    std::map<core::Id, core::Id> m_leads;                      // «Тише под речь» выключили: под кого было
};
