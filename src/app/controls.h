#pragma once
// Кнопки и поля по листам WinKit и WinKit2. Из них собираются все окна программы.
#include "motion.h"
#include "popup.h"
#include "theme.h"
#include <QAbstractButton>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPointer>
#include <QSlider>
#include <QWheelEvent>
#include <array>
#include <functional>
#include <optional>

// Состояние, нарисованное без мыши и клавиатуры, — для сверки с листом макета
enum class Look { Auto, Normal, Hover, Down, Focus, Disabled };

// Общее для всех: выбор с клавиатуры виден обводкой, мышь его не вызывает
class Control : public QAbstractButton {
public:
    explicit Control(QWidget *parent = nullptr);
    void setLook(Look l) { m_look = l; update(); }
    // Функции ещё нет: серая, с подсказкой «Ещё не готово»
    void setNotReady();

protected:
    bool hot() const { return m_look == Look::Hover || (m_look == Look::Auto && isEnabled() && m_hover && !isDown()); }
    bool down() const { return m_look == Look::Down || (m_look == Look::Auto && isEnabled() && isDown()); }
    bool ring() const { return m_look == Look::Focus || (m_look == Look::Auto && m_keyFocus && hasFocus()); }
    bool dim() const { return m_look == Look::Disabled || (m_look == Look::Auto && !isEnabled()); }
    double glow() { return m_glow.follow(this, hot() ? 1 : 0, 120); }      // подсветка под мышью: 0…1, звать из рисования
    void checkHover() { m_hover = rect().contains(mapFromGlobal(QCursor::pos())); update(); }
    bool event(QEvent *e) override;
    void focusInEvent(QFocusEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    Look m_look = Look::Auto;
    motion::Glide m_glow;
    bool m_hover = false, m_keyFocus = false;
};

// Обводка выходит за край кнопки, поэтому её рисует родитель поверх своих детей
class RingOverlay;

class Button : public Control {
public:
    enum Kind { Primary, Normal, Tool, Link, Menu, Tab, Window, Close, Play, Stop };   // Stop — красная: остановить запись
    Button(Kind kind, const QString &text, const QString &icon = {}, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }
    void setIconSize(qreal s) { m_iconSize = s; }
    void setBright() { m_bright = true; update(); }            // ярко-синяя: только «Рендер»
    void setKind(Kind k) { m_kind = k; updateGeometry(); update(); }
    void setIconName(const QString &n) {
        if (n == m_icon) return;
        if (m_kind == Play && !m_icon.isEmpty()) { m_wasIcon = m_icon; m_swap = !m_swap; }      // пуск и пауза сменяются плавно
        m_icon = n;
        updateGeometry();
        update();
    }
    void setColor(const QColor &c) { m_color = c; update(); }  // свой цвет значка или текста
    void setIconColor(const QColor &c) { m_iconColor = c; update(); }   // значок не того цвета, что слова
    void setFill(const QColor &c) { m_fill = c; }              // свой фон вместо обычного
    void setCorners(bool left, bool right) { m_left = left; m_right = right; }
    void setPadding(int left, int right) { m_padL = left; m_padR = right; updateGeometry(); }
    void setFontSize(qreal px, int weight) { m_px = px; m_weight = weight; updateGeometry(); }
    void setGap(int g) { m_gap = g; }
    void setIconRight() { m_iconRight = true; }       // значок после текста
    void setRadius(int r) { m_radius = r; }
    // Меню забирает мышь себе, и кнопка не узнаёт, что мышь ушла, — проверяем сами
    void setOpen(bool on) { m_open = on; checkHover(); }  // открыто меню этой кнопки
    void setPopup(bool on) { m_popup = on; update(); }         // открыто своё окошко: синяя обводка
    void setPart(double p) { if (p != m_part) { m_part = p; update(); } }      // ход прямо в кнопке: 0…1, меньше нуля — нет
    double part() const { return m_part; }
    void setNativeState(bool hover, bool press);      // кнопки окна: мышь ведёт Windows

protected:
    void paintEvent(QPaintEvent *) override;

private:
    Kind m_kind;
    struct Paint { QColor back, ink; };
    Paint paint(bool hover, bool press) const;
    QString m_icon, m_wasIcon;
    bool m_swap = false;
    motion::Glide m_shine, m_press, m_turn;
    qreal m_iconSize = 16, m_px = 13;
    int m_weight = 400, m_padL = 10, m_padR = 10, m_gap = 6, m_radius = 5;
    QColor m_color, m_iconColor, m_fill;
    bool m_left = true, m_right = true, m_iconRight = false, m_open = false, m_popup = false, m_nHover = false, m_nDown = false;
    bool m_bright = false;
    double m_part = -1;
};

class Switch : public Control {
public:
    explicit Switch(const QString &name, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {m_eye ? 20 : 26, m_eye ? 20 : 16}; }
    void nextCheckState() override;
    void setEye() { m_eye = true; updateGeometry(); update(); }        // глазик: видно — не видно, у эффектов

protected:
    void paintEvent(QPaintEvent *) override;

private:
    bool m_eye = false;
    motion::Glide m_move;
};

// Подложка вкладок: под выбранной — светлая плашка, она переезжает
class TabPlate : public QWidget {
public:
    TabPlate(QList<Button *> tabs, QWidget *parent) : QWidget(parent), m_tabs(std::move(tabs)) { setAttribute(Qt::WA_TransparentForMouseEvents); lower(); }
    void setTabs(const QList<Button *> &t) { m_tabs = t; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QList<Button *> m_tabs;
    int m_at = -1;
    QRectF m_from, m_now;
    motion::Glide m_move;
};

class CheckBox : public Control {
public:
    explicit CheckBox(const QString &text, QWidget *parent = nullptr);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;
};

class ColorButton : public Control {
public:
    ColorButton(const QString &name, const QColor &c, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {28, 28}; }
    void setColor(const QColor &c) { m_color = c; update(); }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QColor m_color;
};

// Список: показывает выбранное, по щелчку открывает меню
class ComboBox : public Control {
public:
    ComboBox(const QString &name, const QStringList &items, int current = 0, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {60, 28}; }
    int current() const { return m_current; }
    QString currentText() const { return m_items.value(m_current); }
    void setCurrent(int i);
    void setCurrentQuiet(int i) { m_current = i; update(); }  // показать значение, onChange не зовётся
    void setItems(const QStringList &items, int current) { m_items = items; m_current = current; update(); }  // onChange не зовётся
    const QStringList &items() const { return m_items; }
    void setFill(const QColor &c) { m_fill = c; }
    void setOpen(bool on) { m_open = on; update(); }           // открыто своё окошко: синяя обводка
    // Показать не из списка («237 %»); lit — подсветить
    void setShown(const QString &text, int current, bool lit) { m_shown = text; m_current = current; m_lit = lit; update(); }
    QString shown() const { return m_shown.isEmpty() ? currentText() : m_shown; }
    std::function<QList<MenuItem>()> more;     // пункты после списка
    std::function<bool(int)> can;              // какие пункты можно выбрать; пусто — все
    std::function<void(int)> onOver;           // мышь над пунктом меню; −1 — меню закрылось
    std::function<void()> onOpen;              // открывает своё окошко вместо меню
    std::function<void(int)> onStep;           // стрелки, если список не свой
    std::function<void(int)> onChange;

protected:
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *e) override;
    void wheelEvent(QWheelEvent *e) override { e->ignore(); }

private:
    void open();
    QStringList m_items;
    int m_current;
    QColor m_fill;
    QString m_shown;
    bool m_lit = false, m_open = false;
};

// Переключатель из нескольких слов: «Верх», «Центр», «Низ»
class Segmented : public Control {
public:
    Segmented(const QString &name, const QStringList &items, int current = 0, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    int current() const { return m_current; }
    void setCurrent(int i);
    void setCurrentQuiet(int i) { m_current = i; update(); }
    void setItemEnabled(int i, bool on) { m_enabled[i] = on; update(); }
    bool itemEnabled(int i) const { return m_enabled[i]; }
    void setDot(int i, const QColor &c) { m_dot = i; m_dotColor = c; update(); }      // точка перед словом
    const QStringList &items() const { return m_items; }
    std::function<void(int)> onChange;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    QList<QRectF> cells() const;
    int at(const QPointF &p) const;
    int m_dot = -1;
    QColor m_dotColor;
    QStringList m_items;
    QList<bool> m_enabled;
    int m_current, m_hot = -1;
    motion::Glide m_move;
};

class Slider : public QSlider {
public:
    explicit Slider(const QString &name, int value = 0, int max = 100, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {72, 28}; }
    QSize minimumSizeHint() const override { return {24, 16}; }
    void setLook(Look l) { m_look = l; update(); }
    void setGray(bool on) { m_gray = on; }  // громкость дорожек: серая дорожка
    void setNotReady();
    std::function<void()> onTwice;          // двойной щелчок: вернуть обычное

protected:
    void mouseDoubleClickEvent(QMouseEvent *e) override { if (e->button() == Qt::LeftButton && onTwice) onTwice(); else mousePressEvent(e); }
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *e) override;
    void focusInEvent(QFocusEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override { e->ignore(); }

private:
    int valueAt(qreal x) const;
    Look m_look = Look::Auto;
    bool m_hover = false, m_keyFocus = false, m_gray = false;
    motion::Glide m_big, m_halo;
};

// Поле на несколько строк рисует на нём: буквы без цветной каймы, как везде
class GrayViewport : public QWidget {
protected:
    void initPainter(QPainter *p) const override { QWidget::initPainter(p); p->setOpacity(theme::kGrayText); }
};

// Поле с текстом; NumberField — то же по центру и на сером
class TextField : public QLineEdit {
public:
    explicit TextField(const QString &name, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {120, 28}; }
    void setLook(Look l) { m_look = l; update(); }
    void setError(const QString &why);  // красная обводка, причина — в подсказке
    bool hasError() const { return m_error; }
    void setNotReady();
    void setFill(const QColor &c) { m_fill = c; update(); }    // свой фон вместо обычного

protected:
    void initPainter(QPainter *p) const override { QLineEdit::initPainter(p); p->setOpacity(theme::kGrayText); }
    void paintEvent(QPaintEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    bool event(QEvent *e) override;
    bool m_number = false;

private:
    Look m_look = Look::Auto;
    QColor m_fill;
    bool m_hover = false, m_error = false;
};

// Вырезать, Копировать, Вставить, Выделить всё; пустое — серое
void editMenu(QWidget *of, const QPoint &global, const std::array<std::function<void()>, 4> &run, const QList<MenuItem> &first = {});
void editMenu(class QTextEdit *e, const QPoint &global);

class NumberField : public TextField {
public:
    NumberField(const QString &name, double value, double min, double max, int decimals = 0, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {46, 28}; }
    double value() const { return m_value; }
    void setValue(double v);  // вне пределов берётся ближайшее допустимое
    void setMixed();          // у выбранных разные значения: «—»
    void setQuiet(double v);  // показать, onChange не зовётся; пока в поле печатают — не трогать
    void setUnit(const QString &u) { m_unit = u; show(); }     // «дБ»: виден, пока поле не правят
    void setStep(double s) { m_step = s; }                     // ▲ и ▼
    void setLimits(double min, double max) { m_min = min; m_max = max; }
    void setPlus(bool on) { m_plus = on; show(); }             // «+12»
    void commit();            // записать напечатанное
    void setUsual(double v) { m_usual = v; }                   // «Вернуть обычное» в меню правой кнопки
    int held() const { return m_held; }                        // меняют стрелкой: номер нажатия, пока её держат; 0 — набрали
    std::function<void(double)> onChange;

protected:
    void contextMenuEvent(QContextMenuEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void focusInEvent(QFocusEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;

private:
    void show();
    double m_value, m_min, m_max;
    int m_decimals;
    double m_step = 1;
    QString m_unit;
    bool m_mixed = false, m_plus = false;
    int m_held = 0;
    std::optional<double> m_usual;
    QString m_shown;                           // что показали сами: другое — напечатали
};

class ListRow : public Control {
public:
    explicit ListRow(const QString &text, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {124, 28}; }

protected:
    void paintEvent(QPaintEvent *) override;
};

// Ход задачи: доля от 0 до 1; меньше нуля — срок неизвестен
class ProgressBar : public QWidget {
public:
    explicit ProgressBar(double value, QWidget *parent = nullptr);
    void setValue(double v);
    QSize sizeHint() const override { return {180, 4}; }

protected:
    void paintEvent(QPaintEvent *) override;
    void timerEvent(QTimerEvent *) override;

private:
    double m_value, m_phase = .5;
    int m_timer = 0;
};

// Текст с точным размером и цветом; elide — обрезать многоточием
class Label : public QWidget {
public:
    Label(const QString &text, qreal px = 13, int weight = 400, QRgb color = theme::kText, QWidget *parent = nullptr);
    void setText(const QString &t);
    QString text() const { return m_text; }
    void setAlignment(Qt::Alignment a) { m_align = a; update(); }
    void setWrap(qreal lineHeight);  // перенос по словам, высота строки в долях размера
    void setElide(bool on) { m_elide = on; }
    void setBold(int first) { m_bold = first; }                // первые буквы — жирные; только с переносом
    void setColor(QRgb c) { m_color = c; update(); }
    void setFor(QAbstractButton *b) { m_for = b; }             // щелчок по слову нажимает выключатель рядом
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return m_wrap > 0 ? QSize(0, 0) : m_elide ? QSize(0, sizeHint().height()) : sizeHint(); }
    bool hasHeightForWidth() const override { return m_wrap > 0; }
    int heightForWidth(int w) const override;
    void drawWrapped(QPainter &p, const QPointF &at, int width) const;  // тот же текст прямо на чужой странице

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override { if (!m_for || e->button() != Qt::LeftButton) e->ignore(); }
    void mouseReleaseEvent(QMouseEvent *e) override { if (m_for && m_for->isEnabled() && e->button() == Qt::LeftButton && rect().contains(e->position().toPoint())) m_for->click(); else e->ignore(); }

private:
    QPointer<QAbstractButton> m_for;
    qreal layoutText(class QTextLayout &l, int width) const;
    QString m_text;
    QFont m_font;
    qreal m_px, m_wrap = 0;
    QRgb m_color;
    Qt::Alignment m_align = Qt::AlignLeft | Qt::AlignVCenter;
    bool m_elide = false;
    int m_bold = 0;
};
