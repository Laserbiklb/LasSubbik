#pragma once
// Вкладка «Профи»: слева — что видно на этом кадре, справа — место, обрезка и скорость выбранного видео.
// Листы TabProVid, TabProSpeed, StProEmpty, AllVideo; окошко скорости — WinSmall.
#include "board.h"
#include "arrange.h"
#include "keyrules.h"
#include "popup.h"
#include "sequence.h"
#include "speed.h"
#include "tabs.h"
#include "tracks.h"
#include <map>
#include <set>

// Строка списка «На этом кадре»
class FrameRow : public Control {
public:
    FrameRow(const QString &icon, const QString &name, const core::Id &id, const QString &right = {});
    void setPicked(bool on) { if (on != m_picked) { m_picked = on; update(); } }
    bool picked() const { return m_picked; }
    const core::Id &id() const { return m_id; }
    QSize sizeHint() const override { return {200, 27}; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    const QString m_icon, m_right;
    const core::Id m_id;
    bool m_picked = false;
};

// Ромб у числа: серый — ключей нет, жёлтый контур — есть на других кадрах, жёлтый полный — на этом
class KeyButton : public Control {
public:
    explicit KeyButton(const QString &name);
    void setMark(core::KeyMark m) { if (m != m_mark) { m_mark = m; update(); } }
    core::KeyMark mark() const { return m_mark; }
    QSize sizeHint() const override { return {14, 28}; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    core::KeyMark m_mark = core::KeyMark::None;
};

// Поле с длиной клипа: время или, если счётчик в кадрах, их число
class LengthField : public TextField {
public:
    LengthField(const QString &name, bool gray, QWidget *parent = nullptr);
    void set(const core::Grid &g, bool frames);
    void setLength(std::int64_t from, std::int64_t length);    // откуда клип — от этого зависит число кадров
    void setMixed();
    void setZero(bool on) { m_zero = on; }                     // ноль годится: поле с началом, а не с длиной
    std::optional<std::int64_t> read() const;                  // пусто — не разобрано
    void commit();                                             // записать напечатанное
    std::function<void(std::int64_t)> onChange;

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;

private:
    QString m_shown;
    core::Grid m_grid;
    std::int64_t m_from = 0, m_length = 0;
    bool m_frames = false, m_zero = false;
};

// «Скорость…» из меню правой кнопки: Enter записывает, Esc закрывает
class SpeedPopup : public Popup {
public:
    SpeedPopup(const core::Project &p, std::vector<core::Id> clips, bool frames, QWidget *parent);
    NumberField *speed() const { return m_speed; }
    LengthField *length() const { return m_length; }
    std::function<void(core::Speed)> onDone;

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
    void paintEvent(QPaintEvent *e) override;

private:
    void apply();
    const core::Project m_project;
    const std::vector<core::Id> m_clips;
    NumberField *m_speed;
    LengthField *m_length;
    std::optional<core::Speed> m_now;                          // точная скорость; пусто — у выбранных разная и её не меняли
};

QString keyName(const core::Cue &c, const std::string &row);    // «Толщина обводки», «Место»
QString keyName(const core::Mask &c, const std::string &row);   // «Место», «Углы»
QString keyName(const core::Clip &c, const std::string &row);   // как называется настройка с ключами: «Размер», «Размытие: Сила»
core::Speed speedOf(double shown);                             // «1,5» — 3/2

class ProTab : public Board {
public:
    ProTab(SidePanel &left, SidePanel &right, Settings &settings, QObject *parent);
    // rows — дорожки этого же проекта, picked — выделенное на таймлайне, at — что на экране
    void show(const core::Project &p, const core::Rows &rows, const core::Picked &picked, std::int64_t at);
    void setTime(std::int64_t at, const core::Rows &rows);
    const std::vector<core::Id> &clips() const { return m_clips; }      // выбранные видео
    std::function<double(const core::Id &media)> shape;        // ширина на высоту; 0 — ещё не известно
    void shapesChanged() { fill(); }
    class ProCue *cues = nullptr;                              // панель реплики: та же страница, когда выбраны реплики
    class ProPicture *pictures = nullptr;                      // и панель картинки
    bool onCues() const { return m_shown == Shown::Cues; }
    bool onPictures() const { return m_shown == Shown::Pictures; }
    const std::vector<core::Id> &images() const { return m_images; }           // выбранные картинки, если видео не выбрано
    core::Id taken;                                            // по какой реплике щёлкнули последней
    std::function<bool()> record;                              // «Запись ключей» включена

    std::function<void(const core::Id &)> onPick;
    std::function<void(const core::Id &)> onReplace;
    std::function<void(const core::Id &)> onCompound;          // «Открыть» у составного
    using Change = std::function<void(core::Pace &)>;
    std::function<void(const std::vector<core::Id> &, const Change &, bool drop, const QString &merge)> onPace;

    std::function<void(const core::Id &clip, int effect)> onPickColor;     // «Взять с видео»
    std::function<void(std::function<void(const core::Media &)> done)> onCube;    // выбрать файл цвета: done — когда он прочитан и годится
    std::function<bool(const core::Id &media)> lost;           // файла цвета нет на месте
    std::function<void(const core::Id &clip, const std::string &setting)> onCurve;     // щёлкнули по настройке с ключами
    std::function<std::string(const core::Id &clip)> curveOf;                          // чья кривая открыта у этого клипа или реплики; пусто — ничья
    void curveChanged();                                       // открыли или закрыли полоску: подсветить строку

    // Для проверок
    QList<FrameRow *> rows() const { return m_rows; }
    QList<FrameRow *> keyRows() const { return m_keyRows; }
    void openEffect(int id, bool on) { if (on) m_openFx.insert({m_clips.front(), id}); else m_openFx.erase({m_clips.front(), id}); buildRight(); }
    QString title() const { return m_title; }

private:
    void buildLeft(const core::Rows &rows);
    void buildRight() override;
    void place(QBoxLayout *v);
    void crop(QBoxLayout *v);
    void speed(QBoxLayout *v);
    void effects(QBoxLayout *v);
    void effect(QBoxLayout *v, const core::Effect &e, int index, int count);
    void addMenu(QWidget *under);
    void buildKeys();
    void changeFx(const char *title, const std::function<void(core::Clip &)> &f);
    bool recording() const { return record && record(); }
    KeyButton *keyButton(const QString &name, const std::string &row);
    std::string signature() const;
    std::int64_t at() const;                                   // время курсора, на кадре
    std::optional<double> same(const core::Project &p, const std::function<double(const core::Clip &)> &get) const;
    // Строка настройки с ромбом. row — имя в ключах, n — которое из его чисел, k — во сколько раз показанное больше хранимого
    struct Part { std::string row; int n = 0; double k = 1; std::function<double(const core::Clip &, double)> bound; };
    void setting(QBoxLayout *v, const QString &name, const Range &r, const char *title, const Part &part);
    bool frames() const;

    enum class Shown { Videos, Cues, Pictures };
    Shown m_shown = Shown::Videos;                             // чья панель справа
    std::vector<core::Id> m_images;
    core::Picked m_picked;
    std::vector<core::Id> m_clips;
    std::int64_t m_at = 0;
    QWidget *m_list;
    QList<FrameRow *> m_rows, m_keyRows;
    QWidget *m_keys;
    std::vector<std::pair<QString, int>> m_seenKeys;
    core::Id m_keysOf;                                         // чьи ключи в списке: клип или реплика
    std::vector<std::string> m_keyNames;                       // настройки этих строк
    std::set<std::pair<core::Id, int>> m_openFx;               // раскрытые эффекты; забываются вместе с программой
    std::optional<core::EffectCopy> m_copied;
    std::vector<std::pair<core::Id, QString>> m_seen;
    QString m_title;
    std::string m_built;
};
