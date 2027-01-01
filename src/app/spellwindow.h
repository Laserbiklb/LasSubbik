#pragma once
// Окно «Проверка текста»: ошибки всех реплик по очереди. Листы WinSpell и WinSpellDone. Работать не мешает.
#include "checker.h"
#include "dialog.h"
#include <QAbstractScrollArea>
#include <map>

struct SpellRow { core::Id cue; int number = 0; std::string text; core::Slip slip; bool locked = false; };

class SpellRows : public QAbstractScrollArea {            // список ошибок
public:
    static constexpr int kRow = 34, kPad = 5, kMost = 6;
    explicit SpellRows(QWidget *parent);
    void set(const std::vector<SpellRow> *rows, int current);
    std::function<void(int)> onPick;
    QString lineAt(int i) const;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void resizeEvent(QResizeEvent *) override { range(); }
    bool viewportEvent(QEvent *e) override;

private:
    void range();
    int rowAt(const QPoint &p) const;
    const std::vector<SpellRow> *m_rows = nullptr;
    int m_current = -1, m_hover = -1;
};

class SpellWindow : public Dialog {
public:
    SpellWindow(QWidget *owner, TextCheck &check);
    void open();
    void refresh();                                        // реплики, проверка или словарь изменились
    void setDoing(const QString &s);                       // «LanguageTool · часть 1 из 2»; пусто — не проверяет
    void setStopped(bool on) { m_stopped = on; }           // проверку остановили

    std::function<std::map<core::Id, int>()> number;       // номера реплик в списке; кого нет — тех не показываем
    std::function<bool(const core::Id &)> locked;
    std::function<void(const core::Id &)> onPick;          // перейти к реплике
    std::function<bool(const SpellRow &, const std::string &)> onFix;      // ложь — там уже другое
    std::function<void(const QString &)> onRemember;
    std::function<void()> onAgain;

    // Для проверок
    const std::vector<SpellRow> &rows() const { return m_rows; }
    int current() const { return m_now; }
    SpellRows *list() const { return m_list; }
    QList<Button *> options() const { return m_options; }
    Button *skipButton() const { return m_skip; }
    Button *rememberButton() const { return m_remember; }
    Button *againButton() const { return m_again; }
    Button *readyButton() const { return m_ready; }
    QString headline() const { return m_big->isHidden() ? QString() : m_big->text(); }
    QString under() const { return m_small->text(); }
    QString phrase() const;
    QString left() const { return m_left->text(); }

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void paintEvent(QPaintEvent *e) override;

private:
    void pick(int i, bool go);
    void fix(const std::string &with);
    void skip();
    void lay();
    TextCheck &m_check;
    std::vector<SpellRow> m_rows;
    int m_now = -1;
    bool m_opened = false, m_mine = false, m_worked = false, m_stopped = false;          // worked — что-то исправлено или запомнено; mine — нажали здесь: перейти к следующей ошибке
    QString m_doing;
    int m_listHigh = 0, m_midHigh = 0;                     // только растут: кнопки не прыгают под мышью
    QRect m_phraseAt;
    SpellRows *m_list;
    Label *m_why, *m_left, *m_big, *m_small, *m_note;
    QList<Button *> m_options;
    Button *m_skip, *m_remember, *m_again, *m_ready;
};
