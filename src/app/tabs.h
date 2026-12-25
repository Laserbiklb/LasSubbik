#pragma once
#include "controls.h"
#include <QWidget>
// Пять вкладок: что слева и что справа. Пока проекта нет — их пустой вид.
enum class Tab { Subs, Clean, Decor, Sound, Pro };
inline constexpr int kTabs = 5;
QString tabName(Tab t);
QString tabHint(Tab t);
QWidget *leftPage(Tab t);
QWidget *rightPage(Tab t);

// «Записать озвучку» во вкладке «Звук»; во время записи — красная «Остановить, 0:07»
class RecordButton : public Button {
public:
    RecordButton();
    void setRecording(bool on, double seconds);
};

// Боковая панель: страницы вкладок, прокрутка, если не помещаются
class SidePanel : public QWidget {
public:
    explicit SidePanel(bool left, QWidget *parent = nullptr);
    void setTab(Tab t);
    QWidget *page(Tab t) const;               // содержимое вкладки
    Button *allSettings() const { return m_all; }     // «Все настройки» — в «Профи»
    RecordButton *recordButton() const;       // пусто — «Звук» ещё не открывали

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;

private:
    class QScrollArea *m_pages[kTabs]{};
    Tab m_tab = Tab::Subs;
    Button *m_all = nullptr;
};
