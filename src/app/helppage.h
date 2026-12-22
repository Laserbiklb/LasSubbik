#pragma once
// «Настройки → Помощь»: лист WinSetHelp. Гайд, обновления и проверка видеокарты пока серые.
#include "controls.h"

class HelpPage : public QWidget {
public:
    explicit HelpPage(QWidget *parent);
    std::function<void()> onReport, onComputer, onFolder;
    Button *reportButton() const { return m_report; }
    Button *computerButton() const { return m_computer; }
    Button *folderButton() const { return m_folder; }

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    struct Row { QString text, sub; QList<QWidget *> right; int top = 0, height = 44; bool first = false; };
    struct Card { QString title; int top = 0; QList<Row> rows; };
    QList<Card> m_cards;
    int m_end = 0;
    Button *m_report, *m_computer, *m_folder;
};
