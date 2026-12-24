#pragma once
// Вкладка «Профи»: слева — что видно на этом кадре, справа — место, обрезка и скорость выбранного видео.
// Листы TabProVid, TabProSpeed, StProEmpty, AllVideo; окошко скорости — WinSmall.
#include "board.h"
#include "arrange.h"
#include "popup.h"
#include "sequence.h"
#include "speed.h"
#include "tabs.h"
#include "tracks.h"
#include <map>

// Строка списка «На этом кадре»
class FrameRow : public Control {
public:
    FrameRow(const QString &icon, const QString &name, const core::Id &id);
    void setPicked(bool on) { if (on != m_picked) { m_picked = on; update(); } }
    bool picked() const { return m_picked; }
    const core::Id &id() const { return m_id; }
    QSize sizeHint() const override { return {200, 27}; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    const QString m_icon;
    const core::Id m_id;
    bool m_picked = false;
};

// Поле с длиной клипа: время или, если счётчик в кадрах, их число
class LengthField : public TextField {
public:
    LengthField(const QString &name, bool gray, QWidget *parent = nullptr);
    void set(const core::Grid &g, bool frames);
    void setLength(std::int64_t from, std::int64_t length);    // откуда клип — от этого зависит число кадров
    void setMixed();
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
    bool m_frames = false;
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

    std::function<void(const core::Id &)> onPick;
    std::function<void(const core::Id &)> onReplace;
    using Change = std::function<void(core::Pace &)>;
    std::function<void(const std::vector<core::Id> &, const Change &, bool drop, const QString &merge)> onPace;

    // Для проверок
    QList<FrameRow *> rows() const { return m_rows; }
    QString title() const { return m_title; }

private:
    void buildLeft(const core::Rows &rows);
    void buildRight() override;
    void place(QBoxLayout *v);
    void crop(QBoxLayout *v);
    void speed(QBoxLayout *v);
    std::string signature() const;
    std::int64_t at(const core::Clip &c) const;                // время курсора, но не за краем клипа
    std::optional<double> same(const core::Project &p, const std::function<double(const core::Clip &)> &get) const;
    void setting(QBoxLayout *v, const char *name, const Range &r, const char *title, const std::function<double(const core::Placement &)> &get, const std::function<void(core::Project &, const core::Clip &, double)> &set);
    bool frames() const;

    core::Picked m_picked;
    std::vector<core::Id> m_clips;
    std::int64_t m_at = 0;
    QWidget *m_list;
    QList<FrameRow *> m_rows;
    std::vector<std::pair<core::Id, QString>> m_seen;
    QString m_title;
    std::string m_built;
};
