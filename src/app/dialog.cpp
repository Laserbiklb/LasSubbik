#include "dialog.h"
#include "popup.h"
#include <QCloseEvent>
#include <QKeyEvent>
#include <QMouseEvent>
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
        setGeometry(QRect(owner->mapToGlobal(QPoint()), owner->size()));
    }

protected:
    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(rect(), QColor(0, 0, 0, 140)); }
};
}  // namespace

Dialog::Dialog(QWidget *owner, const QString &title, int width)
    : QWidget(owner, Qt::Dialog | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_DeleteOnClose);
    setFocusPolicy(Qt::StrongFocus);
    setWindowTitle(title);
    resize(width + 2 * kMargin, 200 + 2 * kMargin);
    m_title = new Label(title, 15, 600, kText, this);
    m_title->setElide(true);
    m_title->setGeometry(kMargin + 20, kMargin, width - 20 - 32 - 8 - 8, kHeader);
    m_title->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_close = new Button(Button::Tool, {}, QStringLiteral("x"), this);
    m_close->setAccessibleName(tx("window.close"));
    m_close->setToolTip(tx("window.close"));
    m_close->setGeometry(kMargin + width - 8 - 32, kMargin + 9, 32, 28);
    connect(m_close, &QAbstractButton::clicked, this, &QWidget::close);
}

void Dialog::openAt(const QPoint &p, bool dark, bool modal) {
    QWidget *o = parentWidget();
    if (dark) { m_dark = new Dark(o); m_dark->show(); }
    if (modal) setWindowModality(Qt::ApplicationModal);
    move(o->mapToGlobal(p) - QPoint(kMargin, kMargin));
    show();
    raise();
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
    delete m_dark;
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

Question::Question(QWidget *owner, const QString &title, const QString &text, const QList<Answer> &answers, const QString &check)
    : Dialog(owner, title, 440), m_answers(answers) {
    const QRect b = body();
    int y = b.top() + kHeader + 4;
    m_text = new Label(text, 13, 400, kSoftText, this);
    m_text->setWrap(1.5);
    m_text->setGeometry(b.left() + 20, y, b.width() - 40, m_text->heightForWidth(b.width() - 40));
    y += m_text->height();
    if (!check.isEmpty()) {
        m_check = new CheckBox(check, this);
        m_check->setGeometry(b.left() + 20, y + 14, m_check->sizeHint().width(), 26);
        y += 40;
    }
    y += 18;
    int x = b.right() + 1 - 20;
    for (int i = int(answers.size()) - 1; i >= 0; --i) {
        const bool blue = i == answers.size() - 1;
        auto *w = new Button(blue ? Button::Primary : Button::Normal, answers[i].text, {}, this);
        if (blue) w->setFontSize(13, 600);
        else { w->setFill(QColor(kDialogButton)); w->setPadding(11, 11); }
        const int bw = w->sizeHint().width();
        w->setGeometry(x - bw, y, bw, 28);
        x -= bw + 8;
        connect(w, &QAbstractButton::clicked, this, [this, i] { answer(i); });
        m_buttons.prepend(w);
    }
    setBodyHeight(y + 28 + 18 - b.top());
    connect(this, &Dialog::closed, this, [this] { if (onCancel) QTimer::singleShot(0, parentWidget(), std::exchange(onCancel, {})); });
}

void Question::ask() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * 270 / 768.), qMax(0, o.height() - b.height()))}, true, true);
}

void Question::answer(int i) {
    if (const auto run = m_answers[i].run) {
        onCancel = {};
        // Сначала окошко закроется, потом само действие: оно может задать следующий вопрос
        QTimer::singleShot(0, parentWidget(), [run, on = checked()] { run(on); });
    }
    close();
}

void Question::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        auto *f = dynamic_cast<Button *>(focusWidget());
        const auto at = m_buttons.indexOf(f);
        answer(at < 0 ? int(m_buttons.size()) - 1 : int(at));
    } else
        Dialog::keyPressEvent(e);
}
