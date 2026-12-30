#include "motion.h"
#include "theme.h"
#include <QScrollArea>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLayout>
#include <QPainter>
#include <QPointer>
#include <QScrollBar>
#include <QTimer>
#include <cmath>
#include <cstring>
#include <vector>
#include <windows.h>

namespace motion {
namespace {
bool g_allowed = false, g_wanted = true;

// Одни часы на всё: пока ничего не едет, они стоят
class Clock : public QTimer {
public:
    struct Job { QPointer<QObject> owner; double since; int ms; std::function<void(double)> step; };
    struct Paint { QPointer<QWidget> who; double until; };
    Clock() {
        setInterval(8);
        setTimerType(Qt::PreciseTimer);
        callOnTimeout(this, [this] { tick(); });
    }
    void add(Job j) { m_jobs.push_back(std::move(j)); if (!isActive()) start(); }
    void paint(QWidget *w, double until) {
        for (Paint &p : m_paints) if (p.who == w) { p.until = std::max(p.until, until); return; }
        m_paints.push_back({w, until});
        if (!isActive()) start();
    }

private:
    void tick() {
        const double t = nowMs();
        for (Paint &p : m_paints) if (p.who) p.who->update();
        std::erase_if(m_paints, [t](const Paint &p) { return !p.who || t >= p.until; });
        // Дело может завести новое или удалить хозяина — поэтому по номеру и с копией
        for (std::size_t i = 0, n = m_jobs.size(); i < n; ++i) {
            if (!m_jobs[i].owner) continue;
            const double k = std::min(1., (t - m_jobs[i].since) / m_jobs[i].ms);
            const auto step = m_jobs[i].step;
            if (k >= 1) m_jobs[i].owner = nullptr;
            step(k);
        }
        std::erase_if(m_jobs, [](const Job &j) { return !j.owner; });
        if (m_jobs.empty() && m_paints.empty()) stop();
    }
    std::vector<Job> m_jobs;
    std::vector<Paint> m_paints;
};
Clock &clock() { static QPointer<Clock> c; if (!c) { c = new Clock; c->setParent(qApp); } return *c; }

// Непрозрачный лист поверх панели на время движения; мышь проходит к настоящим кнопкам под ним
class Sheet : public QWidget {
public:
    Sheet(QWidget *over, int ms, std::function<void(QPainter &, double)> draw) : QWidget(over), m_draw(std::move(draw)) {
        setObjectName(QStringLiteral("motionSheet"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_OpaquePaintEvent);               // под листом ничего не перерисовывается
        setGeometry(over->rect());
        show();
        raise();
        run(this, ms, [this](double k) { m_k = ease(k); if (k >= 1) { hide(); deleteLater(); } else update(); });
    }

protected:
    void paintEvent(QPaintEvent *) override { QPainter p(this); p.fillRect(rect(), QColor(theme::kPanel)); m_draw(p, m_k); }

private:
    std::function<void(QPainter &, double)> m_draw;
    double m_k = 0;
};
void dropSheet(QWidget *over) { for (QObject *o : over->children()) if (o->objectName() == u"motionSheet") { static_cast<QWidget *>(o)->hide(); o->setObjectName({}); o->deleteLater(); } }

// Отпечаток закрытого окошка
class Print : public QWidget {
public:
    Print(QWidget *owner, const QPixmap &p) : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus), m_print(p) {
        setObjectName(QStringLiteral("motionPrint"));
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_QuitOnClose, false);
    }

protected:
    void paintEvent(QPaintEvent *) override { QPainter(this).drawPixmap(0, 0, m_print); }

private:
    QPixmap m_print;
};

// Только что поставленные строки Qt покажет чуть позже — показываем сейчас, иначе отпечаток панели выходит пустым
void settleAll(QWidget *view) {
    for (QWidget *w : view->findChildren<QWidget *>()) if (!w->isWindow() && w->isHidden() && !w->testAttribute(Qt::WA_WState_ExplicitShowHide)) w->show();
    for (QWidget *w : view->findChildren<QWidget *>()) if (w->layout() && !w->isHidden()) { w->layout()->invalidate(); w->layout()->activate(); }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
}
int highOf(const QScrollArea *a) { return a->widget() ? a->widget()->sizeHint().height() : 0; }
}  // namespace

void allow(bool on) { g_allowed = on; }
void set(bool on) { g_wanted = on; }
bool on() { return g_allowed && g_wanted; }
double nowMs() { static const QElapsedTimer t = [] { QElapsedTimer e; e.start(); return e; }(); return double(t.nsecsElapsed()) / 1e6; }
double ease(double k) { const double left = 1 - std::clamp(k, 0., 1.); return 1 - left * left * left; }

void run(QObject *owner, int ms, std::function<void(double)> step) {
    if (!on() || ms <= 0) return step(1);
    clock().add({owner, nowMs(), ms, std::move(step)});
}

double Glide::now() const { return m_from + (m_to - m_from) * ease((nowMs() - m_since) / m_ms); }

double Glide::follow(QWidget *w, double target, int ms) {
    if (m_fresh || !on()) { if (m_fresh || target != m_to || moving()) jump(target); return m_to; }
    if (target != m_to) {
        m_from = now();
        m_to = target;
        m_ms = std::max(1, ms);
        clock().paint(w, nowMs() + m_ms + 1);
        m_since = nowMs();
        return m_from;                             // первый кадр — ещё на прежнем месте
    }
    return now();
}

QColor mix(const QColor &a, const QColor &b, double k) {
    if (k <= 0) return a;
    if (k >= 1) return b;
    // Прозрачный цвет берёт оттенок другого: иначе по дороге темнеет
    const QColor x = a.alpha() ? a : QColor(b.red(), b.green(), b.blue(), 0), y = b.alpha() ? b : QColor(a.red(), a.green(), a.blue(), 0);
    const auto m = [k](int p, int q) { return int(std::lround(p + (q - p) * k)); };
    return {m(x.red(), y.red()), m(x.green(), y.green()), m(x.blue(), y.blue()), m(x.alpha(), y.alpha())};
}

void appear(QWidget *w, const QPoint &from) {
    if (!on()) return;
    const int no = w->property("motionNo").toInt() + 1;
    w->setProperty("motionNo", no);
    const QPoint home = w->pos();
    w->setWindowOpacity(0);
    w->move(home + from);
    // Окошко подвинули — дальше его место не трогаем
    run(w, 130, [w, home, from, no, last = home + from, mine = true](double k) mutable {
        if (w->property("motionNo").toInt() != no) return;
        const double e = ease(k);
        w->setWindowOpacity(k >= 1 ? 1 : e);
        mine = mine && w->pos() == last;
        if (!mine) return;
        last = home + QPoint(int(std::lround(from.x() * (1 - e))), int(std::lround(from.y() * (1 - e))));
        if (last != w->pos()) w->move(last);
    });
}

void leave(QWidget *w) {
    QWidget *owner = w->parentWidget() ? w->parentWidget()->window() : nullptr;
    if (!on() || !owner || !owner->isVisible() || !w->isVisible() || !IsWindowVisible(HWND(w->winId()))) return;      // программа свёрнута — и гаснуть нечему
    const double was = w->windowOpacity();
    auto *p = new Print(owner, w->grab());
    p->setGeometry(w->geometry());
    p->setWindowOpacity(was);
    p->show();
    run(p, 100, [p, was](double k) { if (k >= 1) { p->hide(); p->deleteLater(); } else p->setWindowOpacity(was * (1 - k)); });
}

void fadeAway(QWidget *w) {
    if (!on() || !w->isVisible()) { delete w; return; }
    w->setProperty("motionNo", w->property("motionNo").toInt() + 1);      // проступание прекращается
    w->setObjectName({});
    const HWND h = HWND(w->winId());
    SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) | WS_EX_TRANSPARENT);
    const double was = w->windowOpacity();
    run(w, 120, [w, was](double k) { if (k >= 1) { w->hide(); w->deleteLater(); } else w->setWindowOpacity(was * (1 - k)); });
}

void hush(QWidget *window) { for (QWidget *w : window->findChildren<QWidget *>(QStringLiteral("motionSheet"))) dropSheet(w->parentWidget()); }

void arrive(QWidget *panel) {
    if (!on() || !panel->isVisible()) return;
    dropSheet(panel);
    settleAll(panel);
    new Sheet(panel, 170, [all = panel->grab()](QPainter &p, double k) { p.setOpacity(k); p.drawPixmap(QPointF(0, 6 * (1 - k)), all); });
}

Flow::Flow(QWidget *page, const QString &section) : m_section(section) {
    if (!on() || !page) return;
    for (QWidget *w = page; w && !m_area; w = w->parentWidget()) m_area = qobject_cast<QScrollArea *>(w);
    if (!m_area || !m_area->isVisible()) { m_area = nullptr; return; }
    dropSheet(m_area->viewport());
    m_before = m_area->viewport()->grab();
    m_high = highOf(m_area);
    m_at = m_area->verticalScrollBar()->value();
}

Flow::~Flow() {
    if (!m_area) return;
    QWidget *view = m_area->viewport();
    settleAll(view);
    const int more = highOf(m_area) - m_high;
    if (!more || m_area->verticalScrollBar()->value() != m_at || std::abs(m_before.deviceIndependentSize().height() - view->height()) > 1) return;
    const QPixmap after = view->grab();
    int y = -1;
    if (!m_section.isEmpty()) for (const QWidget *w : view->findChildren<QWidget *>()) if (w->property("section").toString() == m_section && w->isVisible()) y = std::max(y, w->mapTo(view, QPoint(0, w->height())).y());
    if (y < 0) {                                   // где началась разница, там и раздвигать
        const QImage a = m_before.toImage(), b = after.toImage();
        // Смотрим левую часть: справа с полосой прокрутки всё чуть сдвигается
        const int all = std::min(a.height(), b.height());
        const std::size_t wide = std::size_t(std::min(a.width(), b.width())) * 6 / 10 * std::size_t(a.depth() / 8);
        int row = 0;
        while (row < all && !std::memcmp(a.constScanLine(row), b.constScanLine(row), wide)) ++row;
        y = int(row / after.devicePixelRatio());
    }
    if (y >= view->height()) return;
    new Sheet(view, 170, [before = m_before, after, y, more, size = view->size()](QPainter &p, double k) {
        const double room = std::abs(more) * (more > 0 ? k : 1 - k);          // сколько сейчас занимает то, что раскрывается
        const QPixmap &part = more > 0 ? after : before, &rest = more > 0 ? before : after;
        const double z = after.devicePixelRatio();
        const auto from = [z](const QPixmap &m, double top, double h) { return std::pair(QRectF(0, top, m.width() / z, h), QRectF(0, top * z, m.width(), h * z)); };
        const auto top = from(after, 0, y);
        p.drawPixmap(top.first, after, top.second);
        const auto mid = from(part, y, room);
        p.setOpacity(more > 0 ? k : 1 - k);
        p.drawPixmap(mid.first, part, mid.second);
        p.setOpacity(1);
        const auto low = from(rest, y, size.height() - y);
        p.drawPixmap(low.first.translated(0, room), rest, low.second);
    });
}
}  // namespace motion
