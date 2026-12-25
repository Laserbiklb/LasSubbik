#pragma once
// «Компьютер выключится через 60 с»: поверх всех окон Windows, ответа не ждёт
#include "dialog.h"
#include <QTimer>

class OffWindow : public Dialog {
public:
    OffWindow(const QString &title, int seconds);
    void ask();
    int left() const { return m_left; }
    QString text() const { return m_text->text(); }
    Button *stayButton() const { return m_stay; }
    std::function<void()> onTime;              // время вышло
    std::function<void()> onStay;              // «Не выключать», Esc или крестик

protected:
    void closeEvent(QCloseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    void tick();
    Label *m_text;
    Button *m_stay;
    QTimer m_timer;
    int m_left;
    bool m_over = false;
};

bool turnOffComputer();                        // как из «Пуска»: программам дают закрыться самим
