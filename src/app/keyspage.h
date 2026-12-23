#pragma once
// «Настройки → Горячие клавиши»: лист WinSetKeys. Таблица всех команд, у каждой до двух клавиш.
#include "settingspages.h"

// Ячейка: клавиша, пустое место или «Нажмите клавишу…». Крестик виден при наведении
class KeyCell : public Control {
public:
    KeyCell(const QString &command, int slot, QWidget *parent);
    void setKey(const QString &label);
    void setListening(bool on) { m_listening = on; update(); }
    QRect cross() const { return {width() - 24, 0, 24, height()}; }
    const QString command;
    const int slot;
    std::function<void()> onClear;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override { Control::mouseMoveEvent(e); update(); }
    void keyPressEvent(QKeyEvent *e) override;

private:
    bool m_listening = false, m_onCross = false;
};

class KeysPage : public QWidget {
public:
    KeysPage(const SettingsLinks &l, QWidget *parent);
    ~KeysPage() override { stop(); }
    void refresh();
    void listen(KeyCell *c);
    void stop();                              // больше не ждём клавишу
    KeyCell *cell(const QString &command, int slot) const { return m_cells.value(command).value(slot); }
    Button *back(const QString &command) const { return m_back.value(command); }
    KeyCell *listening() const { return m_listening; }
    TextField *find() const { return m_find; }
    Button *allButton() const { return m_all; }
    QString note() const { return m_note->text(); }
    QStringList shown() const { return m_shown; }  // какие команды видны
    Question *question() const { return m_question; }
    ScrollPage *scroll() const { return m_scroll; }
    static QStringList listed();              // все команды таблицы

protected:
    void resizeEvent(QResizeEvent *) override { arrange(); }
    void hideEvent(QHideEvent *e) override { stop(); QWidget::hideEvent(e); }
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void arrange();
    void got(const core::Key &k, bool win);
    void tellNote(const QString &t);
    QString title(const QString &command) const;
    SettingsLinks m_l;
    ScrollPage *m_scroll;
    TextField *m_find;
    Button *m_all;
    Label *m_note;
    QHash<QString, QList<KeyCell *>> m_cells;
    QHash<QString, Button *> m_back;
    QStringList m_shown;
    QPointer<KeyCell> m_listening;
    QPointer<Question> m_question;
};
