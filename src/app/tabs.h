#pragma once
#include "controls.h"
#include <QWidget>
// Пять вкладок: что слева и что справа. Пока проекта нет — их пустой вид.
enum class Tab { Subs, Clean, Decor, Sound };
inline constexpr int kTabs = 4;
QString tabName(Tab t);
QString tabHint(Tab t);
QWidget *leftPage(Tab t);
QWidget *rightPage(Tab t);

// «Записать озвучку» во вкладке «Звук»; во время записи — красная «Остановить, 0:07»
class RecordButton : public Button {
public:
    explicit RecordButton(QWidget *parent);
    void setRecording(bool on, double seconds);
};

// Боковая панель: страницы вкладок, прокрутка, если не помещаются
class SidePanel : public QWidget {
public:
    explicit SidePanel(bool left, QWidget *parent = nullptr);
    void setTab(Tab t);
    QWidget *page(Tab t) const;               // содержимое вкладки

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;

private:
    void fitSides();
    class QScrollArea *m_pages[kTabs]{};
    Tab m_tab = Tab::Subs;
};
