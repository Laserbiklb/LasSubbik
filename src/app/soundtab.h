#pragma once
// Вкладка «Звук»: слева дорожки и общий выход, справа — настройки выбранного. Листы TabSound, TabSoundClip, AllSound, StSoundEmpty.
#include "controls.h"
#include "meter.h"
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

// Полоса дорожки или общего выхода: имя, громкость, S, динамик, ползунок, два столбика уровня
class SoundStrip : public QWidget {
public:
    explicit SoundStrip(bool output, QWidget *parent = nullptr);
    void set(const core::Track &t, bool picked);
    void setOutput(double volume, bool picked);
    void setLoudness(const std::optional<double> &lufs);       // общий выход: «−14,2 LUFS»
    bool step(double left, double right, double seconds, bool playing);    // ложь — погас
    QString text() const;                                      // «−2 дБ» или «−14,2 LUFS»
    double level() const { return m_needle[0].level(); }
    QSize sizeHint() const override { return {200, 64}; }
    static constexpr int kSlide = 32;                          // от верха до полосы ползунка, с запасом на мышь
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
    void leaveEvent(QEvent *) override { m_over = None; m_wheel = false; update(); }

private:
    enum Part { None, Name, Solo, Mute, Slide, Meter };
    Part at(const QPoint &p) const;
    QRect button(Part p) const;
    const bool m_output;
    QString m_name;
    double m_volume = 1, m_live = 0, m_place = 0;
    bool m_muted = false, m_solo = false, m_picked = false, m_drag = false, m_wheel = false;
    std::optional<double> m_lufs;
    int m_lastX = 0;
    Part m_over = None, m_down = None;
    std::array<sound::Needle, 2> m_needle;
};

class SoundTab : public QObject {
public:
    SoundTab(SidePanel &left, SidePanel &right, Settings &settings, QObject *parent);
    // Проект или выбор изменились
    void show(const core::Project &p, const core::SoundPick &pick);
    const core::SoundPick &pick() const { return m_pick; }
    void heard(const sound::Heard &h, double seconds, bool playing);
    void setMeasured(const std::optional<double> &lufs, double truePeak, bool part);     // «Измерить весь ролик»; part — отрезок I–O
    void setStreams(const std::string &path, QStringList names, int channels);           // дорожки внутри файла

    std::function<void(const core::SoundPick &)> onPick;
    std::function<void(core::Project, const QString &title, const QString &merge)> onEdit;
    std::function<void(const core::Project &)> onLive;         // пока тянут
    std::function<bool()> refuse;
    std::function<void()> onMusic, onMeasure;
    std::function<void(const std::vector<core::Id> &clips)> onFit;                       // «Громкость −14»
    // Плагины VST3: меню (добавить — add), что с каждым и «Попробовать снова»
    std::function<QList<MenuItem>(std::function<void(const core::PluginUse &)> add)> pluginMenu;
    std::function<void()> onSearchPlugins;
    std::function<QString(const core::Id &owner, int id)> plugTrouble;                   // пусто — работает
    std::function<void(const core::Id &owner, int id)> onRetry;
    void plugsChanged() { buildRight(); }
    std::function<void(const core::Id &owner, int id)> onOpenFx;                         // окно эффекта
    std::function<void(const core::Media &)> onStreams;        // узнать, что внутри файла
    std::function<void(const QString &title, const QString &text)> say;

    // Для проверок
    QList<SoundStrip *> strips() const { return m_strips; }
    SoundStrip *output() const { return m_output; }
    QWidget *right() const { return m_right; }
    QString title() const { return m_title; }
    template <class T> T *control(const QString &name) const { for (QWidget *x : m_right->findChildren<QWidget *>()) if (T *w = dynamic_cast<T *>(x); w && w->accessibleName() == name && w->isVisibleTo(m_right)) return w; return nullptr; }
    void openSection(const QString &key, bool on);

private:
    class Section;
    class EffectRow;
    void buildLeft();
    void buildRight();
    void fill();                                               // значения в уже стоящие поля
    void edit(const char *title, const std::function<void(core::Project &)> &f, const QString &merge = {});
    void live(const std::function<void(core::Project &)> &f);
    QHBoxLayout *line(QBoxLayout *v, const QString &name);
    // Ползунок и поле: число одно, вид разный. read — число из проекта, пусто — у выбранных разные
    struct Range { double min, max, step; int decimals; QString unit; std::function<double(double)> place, value; };      // place — доля 0…1
    void amount(QBoxLayout *v, const QString &name, const Range &r, const char *title, std::function<std::optional<double>(const core::Project &)> read, std::function<void(core::Project &, double)> write, int wide = 58, const QString &tip = {});
    QBoxLayout *section(QBoxLayout *v, const QString &key, const QString &name, std::function<QString(const core::Project &)> right);     // пусто — закрыт
    void improve(QBoxLayout *v);
    void effects(QBoxLayout *v, const QString &key, const QString &name, const core::Id &owner);
    void clipPage(QBoxLayout *v);
    void trackPage(QBoxLayout *v);
    void outputPage(QBoxLayout *v);
    std::string signature() const;                             // то же — строить заново не нужно

    Settings &m_settings;
    core::Project m_project;
    core::SoundPick m_pick;
    QWidget *m_left, *m_list, *m_empty, *m_right, *m_body = nullptr;
    QList<SoundStrip *> m_strips;
    std::vector<core::Id> m_tracks;
    SoundStrip *m_output;
    QString m_title;
    std::string m_built;
    std::vector<std::function<void()>> m_fill;
    struct Inside { QStringList names; int channels = 0; };
    std::map<std::string, Inside> m_inside;
    std::set<std::string> m_asked;
    std::optional<double> m_now, m_whole;
    double m_peak = 0;
    double m_shownAt = 0;
    struct Whole { std::optional<double> lufs; double peak; bool part; };
    std::optional<Whole> m_measured;
    std::vector<std::function<void()>> m_numbers;              // «Сейчас», «С начала», «Пик»
    int m_turn = 0;
};
