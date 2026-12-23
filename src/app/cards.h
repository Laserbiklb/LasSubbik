#pragma once
// Страница настроек из карточек: заголовок, строки с пояснением и кнопками справа. Размеры — с листов WinSetModels и WinSetDisk.
#include "controls.h"
#include <vector>

class CardPage : public QWidget {
public:
    struct Row {
        QString text, tech, sub, warn, error;  // tech — серым рядом, sub — под названием, warn — янтарным, error — красным
        QString value;                         // серым перед кнопками: «4 ГБ»
        int valueWidth = 0;
        QList<QWidget *> right;
        bool compact = false;                    // строка модели: ниже и мельче
        int fixed = 0;                           // своя высота строки: таблица клавиш
        int top = 0, height = 0, lines = 1;      // lines — во сколько строк встало пояснение
    };
    struct Card { QString title, note; QList<Row> rows; int top = 0, noteHeight = 0; };  // note без строк — просто текст
    explicit CardPage(QWidget *parent) : QWidget(parent) {}
    void set(QList<Card> cards);              // прежние кнопки удаляются, кроме закреплённых
    void pin(QWidget *w) { m_pinned << w; }
    void setFooter(QList<QWidget *> left, QList<QWidget *> right);
    void setValue(int card, int row, const QString &value) { m_cards[card].rows[row].value = value; update(); }
    const QList<Card> &cards() const { return m_cards; }
    int arrange(int width);                   // полная высота
    void setFooterHeight(int h) { m_footHeight = h; }

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override { arrange(width()); }

private:
    QList<Card> m_cards;
    QList<QWidget *> m_footLeft, m_footRight, m_pinned;
    int m_footHeight = 28 + 8;
};

Button *cardButton(const QString &text, QWidget *parent);  // серая кнопка карточки
