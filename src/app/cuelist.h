#pragma once
// Список реплик во вкладке «Субтитры»: все реплики по времени, выбор общий с таймлайном. Лист TabSubs.
// Рисуются только видимые строки, поэтому десятки тысяч реплик не тормозят.
#include "arrange.h"
#include "checker.h"
#include "cueeditor.h"
#include "popup.h"
#include "project.h"
#include "sequence.h"
#include <QAbstractScrollArea>
#include <QElapsedTimer>
#include <QTextLayout>
#include <QTimer>
#include <functional>
#include <map>
#include <set>

class CueList : public QAbstractScrollArea {
public:
    explicit CueList(QWidget *parent = nullptr);
    struct Look { bool frames = false, original = true, motion = true; };     // время кадрами; английский под переводом; плавно
    // other — открыт другой проект: ничего не подсвечивается
    void show(const core::Project &p, const Look &look, bool other);
    void setPicked(const core::Picked &picked, const core::Id &current);
    int count() const { return int(m_rows.size()); }
    core::Id current() const { return m_current; }

    std::function<void(const core::Picked &, const core::Id &current)> onPick;     // щёлкнули: выделить и показать эту реплику
    std::function<QList<MenuItem>(const core::Id &)> menu, menuUnder;          // menuUnder — правая кнопка по английской строке
    // Правка: раскрытая строка. Текст и время пишет окно
    void edit(const core::Id &id, bool time = false);          // time — сразу в поле «Начало»
    void editOriginal(const core::Id &id);                     // только английский текст; его нет — поле пустое
    CueEditor *editor() const { return m_editor; }
    void finish(bool write);                                   // закрыть строку; write — записать напечатанное
    void writeText();                                          // записать, строка остаётся
    std::function<void()> onLetters;                           // в поле выделили другие буквы
    std::function<QList<MenuItem>()> who;                      // «Кто говорит»: щелчок по имени в раскрытой строке
    std::function<bool(const core::Id &, const core::RichText &)> onText;      // ложь — писать нечего
    std::function<void(const core::Id &, const QString &)> onOriginal;         // английский текст поправили; пусто — убрали
    std::function<QString(const core::Id &, std::int64_t start, std::int64_t end)> onTime;
    std::function<void(const QString &)> onBad;                // почему время не записано
    std::function<void(const core::Id &, const core::RichText &)> onLive;      // печатают: показать на видео, шага нет. Без номера — вернуть как было
    void toEdge(bool last, bool shift);                        // Home и End
    std::function<void()> onBegin;                             // правку вот-вот откроют
    std::function<bool(const QWidget *)> keeps;                // куда можно щёлкнуть, не закрывая правку
    std::function<void()> onEditing;                           // открыли или закрыли

    void setSpelling(TextCheck *t) { m_spelling = t; }         // подчёркивать ошибки
    std::function<void(const core::Id &, std::size_t byte)> onSplit;           // «Разделить здесь» из поля
    std::function<void(const QString &)> onRemember;           // «Это не ошибка»
    int numberOf(const core::Id &id) const { return rowOf(id) + 1; }
    std::map<core::Id, int> numbers() const { std::map<core::Id, int> r; for (int i = 0; i < count(); ++i) r.emplace(idAt(i), i + 1); return r; }      // всех сразу
    std::vector<TextCheck::Line> lines() const { std::vector<TextCheck::Line> r; r.reserve(m_rows.size()); for (const Row &x : m_rows) r.push_back({x.cue->id, x.cue->text}); return r; }

    // Для проверок
    QString textAt(int row) const { return QString::fromStdString(m_rows[std::size_t(row)].cue->text); }
    QString timeAt(int row) const { return time(m_rows[std::size_t(row)]); }
    QRect timeRect(int row);                                   // время у строки, с запасом для мыши
    int tintAt(int row) const { return m_rows[std::size_t(row)].tint; }        // цвет персонажа; −1 — нет
    QRect rectAt(int row);                                     // на экране списка
    core::Id idAt(int row) const { return m_rows[std::size_t(row)].cue->id; }

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    bool viewportEvent(QEvent *e) override;
    bool event(QEvent *e) override;
    void focusInEvent(QFocusEvent *e) override { m_byMouse = e->reason() == Qt::MouseFocusReason; QAbstractScrollArea::focusInEvent(e); }   // раньше focusChanged
    void scrollContentsBy(int, int) override { placeEditor(); viewport()->update(); }

private:
    struct Row { std::shared_ptr<const core::Cue> cue; bool locked = false; int height = 0; double order = 0; bool foreign = false; int tint = -1; };       // height 0 — ещё не измерена; foreign — есть английский, и он другой
    static constexpr std::size_t kFew = 64;
    core::Project m_of;                                        // какой проект показан: по нему видно, что изменилось
    int width() const { return viewport()->width() - 2 * kSide - kBar - kGap; }
    bool under(const Row &r) const { return m_look.original && r.foreign; }        // есть вторая строка с английским
    QString time(const Row &r) const;
    int timeWide(const Row &r) const;
    void lay(QTextLayout &l, const Row &r, int wide, bool draw) const;
    int measure(Row &r) const;                                 // высота; считается один раз
    void place();                                              // верх каждой строки и длина прокрутки
    int rowAt(int y) const;
    int tops(int row) const { return m_top[std::size_t(row)]; }
    void pick(int row, Qt::KeyboardModifiers m, bool keep = false);
    void bring(int row);
    int rowOf(const core::Id &id) const;
    void placeEditor();
    void showWho();                                            // имя персонажа в раскрытой строке
    std::map<core::Id, std::pair<QString, int>> m_people;      // имя и цвет
    QPointer<CueEditor> m_editor;
    TextCheck *m_spelling = nullptr;
    bool m_closing = false, m_byMouse = false;
    bool onUnder(int row, int y);                              // y — на экране списка
    bool m_pressedUnder = false;                               // щелчок пришёлся на английскую строку
    core::Id m_pressed;                                        // строка под первым щелчком
    static constexpr int kSide = 8, kBar = 3, kGap = 9, kPad = 4;
    std::vector<Row> m_rows;
    std::vector<int> m_top;
    Look m_look;
    core::Grid m_grid{30, 1};
    core::Picked m_picked;
    core::Id m_current, m_from;                                // from — откуда выделяют подряд
    int m_wide = 0, m_hover = -1;
    std::set<core::Id> m_fresh;                                // только что появились или изменились: светлеют и гаснут
    QElapsedTimer m_freshAt;
    std::size_t m_next = 0;                                    // какую строку домеривать следующей
    QElapsedTimer m_laid;                                      // когда раскладывали в прошлый раз
    int guess(const Row &r) const;                             // высота на глаз, пока строка не измерена
    QTimer m_fade, m_rest;                                     // rest — домерить невидимые, пока окно свободно
};
