#pragma once
#include <QWidget>
// Пять вкладок: что слева и что справа. Пока проекта нет — их пустой вид.
enum class Tab { Subs, Clean, Decor, Sound, Pro };
inline constexpr int kTabs = 5;
QString tabName(Tab t);
QString tabHint(Tab t);
QWidget *leftPage(Tab t);
QWidget *rightPage(Tab t);

// Боковая панель: страницы вкладок, прокрутка, если не помещаются
class SidePanel : public QWidget {
public:
    explicit SidePanel(bool left, QWidget *parent = nullptr);
    void setTab(Tab t);

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;

private:
    class QScrollArea *m_pages[kTabs]{};
    Tab m_tab = Tab::Subs;
};
