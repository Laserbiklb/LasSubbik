#include "dialog.h"
#include "popup.h"
#include <array>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScreen>
#include <QTimer>
#include <windows.h>
#include <windowsx.h>

using namespace theme;

namespace {
constexpr QRgb kBody = 0xff272727, kEdge = 0xff464646, kDialogButton = 0xff3d3d3d, kSoftText = 0xffd2d2d2;

// Затемнение всего окна программы
class Dark : public QWidget {
public:
    explicit Dark(QWidget *owner) : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        // Вопрос поверх другого окошка затемняет всё окно программы, а не прямоугольник с тенью окошка
        setObjectName(QStringLiteral("dark"));
        QWidget *top = owner;
        while (top->parentWidget()) top = top->parentWidget()->window();
        const auto place = [](QWidget *w) { return QRect(w->mapToGlobal(QPoint()), w->size()); };
        QRect all = top->isMinimized() ? QRect() : place(top);
        const auto *d = dynamic_cast<Dialog *>(owner);
        const QRect own = d ? d->body().translated(owner->mapToGlobal(QPoint())) : place(owner);
        if (d && top == owner) all = own;
        setGeometry(all.united(own));
        m_parts = {all.translated(-pos()), own.translated(-pos())};  // окошко могли увести за край программы
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        for (const QRect &r : QRegion(m_parts[0]) + m_parts[1]) p.fillRect(r, QColor(0, 0, 0, 140));
    }

private:
    std::array<QRect, 2> m_parts;
};
}  // namespace

Dialog::Dialog(QWidget *owner, const QString &title, int width)
    : QWidget(owner, (owner ? Qt::Dialog : Qt::Window) | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_DeleteOnClose);
    setFocusPolicy(Qt::StrongFocus);
    setWindowTitle(title);
    resize(width + 2 * kMargin, 200 + 2 * kMargin);
    m_title = new Label(title, 15, 600, kText, this);
    m_title->setElide(true);
    m_title->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_close = new Button(Button::Tool, {}, QStringLiteral("x"), this);
    m_close->setAccessibleName(tx("window.close"));
    m_close->setToolTip(tx("window.close"));
    connect(m_close, &QAbstractButton::clicked, this, &QWidget::close);
    setBodyWidth(width);
}

void Dialog::setBodyWidth(int w) {
    resize(w + 2 * kMargin, height());
    m_title->setGeometry(kMargin + m_side, kMargin, w - m_side - 32 - 8 - 8 - (m_extra ? 32 : 0), kHeader);
    m_close->setGeometry(kMargin + w - 8 - 32, kMargin + 9, 32, 28);
    if (m_extra) m_extra->setGeometry(kMargin + w - 8 - 64, kMargin + 9, 32, 28);
}

Button *Dialog::addHeaderButton(const QString &icon, const QString &name) {
    m_extra = new Button(Button::Tool, {}, icon, this);
    m_extra->setAccessibleName(name);
    m_extra->setToolTip(name);
    setBodyWidth(body().width());
    return m_extra;
}

void Dialog::setVisible(bool on) {
    if (on != isVisible() && parentWidget()) { if (on) motion::appear(this, {0, 8}); else motion::leave(this); }
    QWidget::setVisible(on);
}

void Dialog::openAt(const QPoint &p, bool dark, bool modal) {
    QWidget *o = parentWidget();
    if (!o) {
        // Окно само по себе: программа упала. Встаёт поверх остальных, но клавиатуру у чужого окна не отнимает
        const QRect a = QGuiApplication::primaryScreen()->availableGeometry();
        move(a.center() - QPoint(width() / 2, height() / 2));
        show();
        const HWND h = HWND(winId());
        SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        // Держится сверху 3 секунды: окно, открывшееся в тот же миг, иначе закрывает его, и сбой не заметить
        QTimer::singleShot(3000, this, [h] { SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); });
        raise();
        activateWindow();
        setFocus();
        return;
    }
    if (dark) { m_dark = new Dark(o); motion::appear(m_dark, {}); m_dark->show(); }
    if (modal) setWindowModality(Qt::ApplicationModal);
    move(o->mapToGlobal(p) - QPoint(kMargin, kMargin));
    show();
    raise();
    if (testAttribute(Qt::WA_ShowWithoutActivating)) return;
    activateWindow();
    setFocus();  // обводка появляется только после Tab
}

void Dialog::paintEvent(QPaintEvent *) {
    const qreal dpr = devicePixelRatioF();
    if (m_shadow.deviceIndependentSize().toSize() != size() || m_shadow.devicePixelRatio() != dpr)
        m_shadow = softShadow(size(), dpr, 10, kMargin, 24, 166, 24);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.drawPixmap(0, 0, m_shadow);
    round(p, QRectF(body()).adjusted(-1, -1, 1, 1), 11, QColor(kEdge));
    round(p, body(), 10, QColor(kBody));
}

void Dialog::closeEvent(QCloseEvent *e) {
    if (m_dark) motion::fadeAway(m_dark);
    m_dark = nullptr;
    // Сначала окно программы снова впереди, потом закрываемся: иначе Windows покажет чужое окно
    if (isActiveWindow() && parentWidget()) parentWidget()->activateWindow();
    e->accept();
    emit closed();
}

void Dialog::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Escape) close();
    else QWidget::keyPressEvent(e);
}

void Dialog::mousePressEvent(QMouseEvent *e) {
    const QPoint p = e->position().toPoint();
    m_dragging = e->button() == Qt::LeftButton && QRect(body().topLeft(), QSize(body().width(), kHeader)).contains(p);
    m_grab = p;
    if (focusWidget()) focusWidget()->clearFocus();
}

void Dialog::mouseMoveEvent(QMouseEvent *e) {
    if (m_dragging && e->buttons() & Qt::LeftButton) move(e->globalPosition().toPoint() - m_grab);
}

bool Dialog::nativeEvent(const QByteArray &type, void *message, qintptr *result) {
    const MSG *m = static_cast<MSG *>(message);
    if (m->message == WM_NCHITTEST) {
        // Поле с тенью мышь не ловит: щелчок достаётся окну под ним
        POINT p{GET_X_LPARAM(m->lParam), GET_Y_LPARAM(m->lParam)};
        ScreenToClient(m->hwnd, &p);
        if (!body().contains((QPointF(p.x, p.y) / devicePixelRatioF()).toPoint())) { *result = HTTRANSPARENT; return true; }
    }
    return QWidget::nativeEvent(type, message, result);
}

// ---------------------------------------------------------------- Question

Question::Question(QWidget *owner, const QString &title, const QString &text, const QList<Answer> &answers, const QString &check, const Extra &extra)
    : Dialog(owner, title, extra.left.text.isEmpty() ? 440 : 460), m_answers(answers) {
    m_text = new Label(text, 13, 400, kSoftText, this);
    m_text->setWrap(1.5);
    if (!check.isEmpty()) m_check = new CheckBox(check, this);
    if (!extra.details.isEmpty()) {
        m_more = new Button(Button::Link, tx("error.more"), QStringLiteral("dn"), this);
        m_more->setIconSize(14);
        m_more->setIconRight();
        m_more->setPadding(0, 0);
        m_more->setGap(5);
        m_details = new Label(extra.details, 12.5, 400, kSoftText, this);
        m_details->setWrap(1.45);
        m_details->hide();
        m_copy = new Button(Button::Link, tx("copy"), {}, this);
        m_copy->setPadding(0, 0);
        m_copy->hide();
        connect(m_more, &QAbstractButton::clicked, this, [this] { m_details->setVisible(m_details->isHidden()); m_copy->setVisible(!m_details->isHidden()); arrange(); });
        connect(m_copy, &QAbstractButton::clicked, this, [this] { QApplication::clipboard()->setText(m_details->text()); m_copy->setText(tx("copied")); arrange(); });
    }
    const auto plain = [this](const QString &t) { auto *b = new Button(Button::Normal, t, {}, this); b->setFill(QColor(kDialogButton)); b->setPadding(11, 11); return b; };
    if (!extra.left.text.isEmpty()) {
        m_leftButton = plain(extra.left.text);
        connect(m_leftButton, &QAbstractButton::clicked, this, [this, run = extra.left.run] { if (run) run(checked()); });
    }
    const int titleNeed = int(textWidth(title, inter(15, 600))) + 20 + 32 + 8 + 8 + 2;  // длинный заголовок виден целиком
    int need = 40 + (m_leftButton ? m_leftButton->sizeHint().width() + 8 : 0);
    for (int i = 0; i < answers.size(); ++i) {
        Button *w;
        if (i == answers.size() - 1) { w = new Button(Button::Primary, answers[i].text, {}, this); w->setFontSize(13, 600); }
        else w = plain(answers[i].text);
        connect(w, &QAbstractButton::clicked, this, [this, i] { answer(i); });
        m_buttons << w;
        need += w->sizeHint().width() + 8;
    }
    need = qMax(need - 8, titleNeed);
    if (need > body().width()) setBodyWidth(need);
    arrange();
    connect(this, &Dialog::closed, this, [this] { if (onCancel) QTimer::singleShot(0, parentWidget() ? static_cast<QObject *>(parentWidget()) : qApp, std::exchange(onCancel, {})); });
}

void Question::arrange() {
    const QRect b = body();
    int y = b.top() + kHeader + 4;
    m_text->setGeometry(b.left() + 20, y, b.width() - 40, m_text->heightForWidth(b.width() - 40));
    y += m_text->height();
    if (m_check) {
        m_check->setGeometry(b.left() + 20, y + 14, m_check->sizeHint().width(), 26);
        y += 40;
    }
    if (m_more) {
        m_more->setGeometry(b.left() + 20, y + 14, m_more->sizeHint().width(), 17);
        y += 14 + 17;
        if (!m_details->isHidden()) {
            const int h = m_details->heightForWidth(b.width() - 64);
            m_details->setGeometry(b.left() + 32, y + 8 + 9, b.width() - 64, h);
            m_copy->setGeometry(b.left() + 20, y + 8 + h + 18 + 6, m_copy->sizeHint().width(), 20);
            y += 8 + h + 18 + 26;
        }
    }
    y += 18;
    if (m_leftButton) m_leftButton->setGeometry(b.left() + 20, y, m_leftButton->sizeHint().width(), 28);
    int x = b.right() + 1 - 20;
    for (int i = int(m_buttons.size()) - 1; i >= 0; --i) {
        const int bw = m_buttons[i]->sizeHint().width();
        m_buttons[i]->setGeometry(x - bw, y, bw, 28);
        x -= bw + 8;
    }
    setBodyHeight(y + 28 + 18 - b.top());
    update();
}

void Question::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    if (!m_details || m_details->isHidden()) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    round(p, m_details->geometry().adjusted(-12, -9, 12, 9), 6, QColor(kTop));
}

void Question::ask() {
    if (!parentWidget()) return openAt({}, false, false);
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * 270 / 768.), qMax(0, o.height() - b.height()))}, true, true);
}

void Question::answer(int i) {
    if (const auto run = m_answers[i].run) {
        onCancel = {};
        // Сначала окошко закроется, потом само действие: оно может задать следующий вопрос
        QTimer::singleShot(0, parentWidget() ? static_cast<QObject *>(parentWidget()) : qApp, [run, on = checked()] { run(on); });
    }
    close();
}

void Question::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        if (e->isAutoRepeat()) return;                     // Enter держали ещё до вопроса
        auto *f = dynamic_cast<Button *>(focusWidget());
        const auto at = m_buttons.indexOf(f);
        answer(at < 0 ? int(m_buttons.size()) - 1 : int(at));
    } else
        Dialog::keyPressEvent(e);
}
