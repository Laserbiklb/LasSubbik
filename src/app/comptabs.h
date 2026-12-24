#pragma once
// Вкладки над линейкой: «Весь ролик» и открытые составные клипы. Лист WinCompOpen.
#include "controls.h"
#include "project.h"
#include <vector>

class CompTabs : public QWidget {
public:
    static constexpr int kHeight = 28;
    explicit CompTabs(QWidget *parent) : QWidget(parent) { setMouseTracking(true); }
    struct Tab { core::Id id; QString name; bool operator==(const Tab &) const = default; };      // пустой id — весь ролик
    void set(std::vector<Tab> tabs, const core::Id &now);
    const std::vector<Tab> &tabs() const { return m_tabs; }
    core::Id now() const { return m_now; }
    QRect place(int i) const;
    QRect cross(int i) const;                                  // у «Весь ролик» крестика нет
    std::function<void(const core::Id &)> onOpen, onClose;

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override { m_hot = -1; m_crossHot = false; update(); }
    bool event(QEvent *e) override;

private:
    int at(const QPoint &p) const;
    std::vector<Tab> m_tabs;
    core::Id m_now;
    int m_hot = -1;
    bool m_crossHot = false;
};
