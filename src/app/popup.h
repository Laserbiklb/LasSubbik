#pragma once
// Всплывающие окошки: меню, подсказка, список. Тень и скругление рисуем сами,
// поэтому на Windows 10 и 11 они одинаковы.
#include "theme.h"
#include <QPointer>
#include <QWidget>
#include <functional>

// Картинка тени во всё окошко: поле margin вокруг, сдвиг вниз down
QPixmap softShadow(const QSize &size, qreal dpr, qreal radius, int margin, int down, int alpha, qreal soft);

class Popup : public QWidget {
    Q_OBJECT
public:
    // Скругление, поля под тень, цвет
    explicit Popup(QWidget *parent, Qt::WindowFlags type = Qt::Popup);
    static constexpr int kShadow = 24;  // поле вокруг под тень
    QRect body() const { return rect().adjusted(kShadow, kShadow, -kShadow, -kShadow); }
    void placeBody(const QPoint &topLeft) { move(topLeft - QPoint(kShadow, kShadow)); }
    static void pressed(QWidget *button);            // эту кнопку нажали: откроется окошко — оно её
    static bool closedBy(const QMouseEvent *e, const QWidget *button);      // это же нажатие только что закрыло всплывающее окно
    void setBodySize(const QSize &s) { resize(s + QSize(2 * kShadow, 2 * kShadow)); }

    void setVisible(bool on) override;               // проступает и гаснет
    void setAside(bool on) { m_aside = on; setVisible(!on); }       // спрятать на время: окно не закрыто

signals:
    void closed();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;
    bool m_plain = false;                      // исчезнуть сразу, без следа: сейчас будет снимок экрана
    QPoint m_from;                             // откуда подъезжает, когда появляется
    QPointer<QWidget> m_opener;                // какая кнопка открыла
    qreal m_radius = 8;
    QColor m_back{0x2d, 0x2d, 0x2d}, m_edge{theme::kPopupEdge};

private:
    QPixmap m_shadow;
    bool m_aside = false;
};

struct MenuItem {
    QString text, right;  // справа — клавиша или пояснение
    bool enabled = true, checked = false;
    std::function<void()> run;
    std::function<QList<MenuItem>()> sub;  // подменю
    int subWidth = 0;                      // его наименьшая ширина
    QString hint;                          // почему пункт серый
    bool line = false;                     // разделитель
    std::function<void(QPainter &, const QRectF &, const QColor &)> picture;   // значок перед словами, 18×18
    std::function<void(QPainter &, const QRectF &, const QColor &)> words;     // вместо слов: имя шрифта им самим
    std::function<void(const QPoint &)> other;                                 // правая кнопка по пункту; меню к этому времени закрыто
    std::function<void()> over;            // стал выбранным: мышь или стрелки
    static MenuItem separator() { MenuItem m; m.line = true; return m; }
};

class Menu : public Popup {
    Q_OBJECT
public:
    explicit Menu(QWidget *parent = nullptr);
    void add(const MenuItem &m) { m_items << m; }
    void set(const QList<MenuItem> &m) { m_items = m; }
    void setMinWidth(int w) { m_minWidth = w; }
    void setChecks(bool on) { m_checks = on; }  // оставить место под галочки у всех пунктов
    // Не помещается вниз — открывается вверх от otherY
    void popupAt(const QPoint &pos, int otherY = kNoOther);
    static constexpr int kNoOther = -1000000;  // на мониторе выше главного координаты бывают и меньше нуля
    // Мышь вне меню при открытом меню: строка меню переключается наведением
    std::function<void(const QPoint &)> onOutsideMove;
    std::function<void(int)> onSideKey;  // стрелки влево и вправо в строке меню

    const QList<MenuItem> &items() const { return m_items; }
    Menu *subMenu() const { return m_sub; }
    QRect itemRect(int i) const;
    int current() const { return m_current; }
    void setCurrent(int i, bool openSub = false);
    void trigger(int i);

protected:
    void paintEvent(QPaintEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void hideEvent(QHideEvent *e) override;
    void timerEvent(QTimerEvent *e) override;

private:
    int at(const QPoint &p) const;
    void step(int d);
    void openSub(int i, bool selectFirst);
    void closeSub();
    void closeAll();
    QList<MenuItem> m_items;
    QPointer<Menu> m_sub, m_parentMenu;
    void scrollTo(int y);
    QPoint m_openAt;                           // где была мышь, когда меню открылось
    QPoint m_home;                             // куда поставлено
    int m_current = -1, m_subOf = -1, m_minWidth = 0, m_timer = 0, m_scroll = 0, m_most = 0;
    bool m_armed = false;
    bool m_checks = false;
};

// Подсказка под мышью: слова и серым нынешняя клавиша. Клавиша берётся из свойства «key».
class Tooltips : public QObject {
public:
    explicit Tooltips(QObject *parent);
    static void setKey(QWidget *w, const QString &key) { w->setProperty("key", key); }
    static void hideNow();
    static QWidget *shown();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
};
