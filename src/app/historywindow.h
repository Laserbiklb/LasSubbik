#pragma once
// «История»: лист WinHistory. Щелчок по шагу возвращает проект к нему.
#include "dialog.h"
#include "history.h"

class HistoryWindow : public Dialog {
public:
    explicit HistoryWindow(QWidget *owner);
    void refresh(const core::State &s);
    std::function<void(int)> onGo;            // сколько шагов оставить сделанными
    int rowAt(const QPoint &p) const;         // −1 — мимо; 0 — начало
    QRect rowRect(int row) const;
    int rows() const { return int(m_steps.size()) + 1; }

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    QRect listRect() const;
    int maxScroll() const;
    void show(int row);
    std::vector<core::StepPtr> m_steps;
    int m_pos = 0, m_hot = -1, m_scroll = 0, m_barAt = -1, m_barFrom = 0;
    Label *m_hint;
};
