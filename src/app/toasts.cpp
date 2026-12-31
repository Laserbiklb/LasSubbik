#include "toasts.h"
#include "layout.h"
#include <QApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QScrollArea>
#include <algorithm>

using namespace theme;

namespace {
qint64 ticks() {
    static const QElapsedTimer t = [] { QElapsedTimer e; e.start(); return e; }();
    return t.elapsed();
}
QString str(const std::u32string &s) { return QString::fromStdU32String(s); }

// Кружок со знаком: сведения, готово, ошибка
void badge(QPainter &p, const QRectF &r, core::MessageKind k) {
    const QColor c = k == core::MessageKind::Info ? QColor(0x3a, 0x66, 0xad) : k == core::MessageKind::Error ? QColor(0xa8, 0x41, 0x3d) : QColor(0x2c, 0x6b, 0x4c);
    round(p, r, r.width() / 2, c);
    if (k == core::MessageKind::Done) {
        p.setPen(QPen(QColor(kWhite), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        const QPointF o = r.center();
        p.drawPolyline(QPolygonF{o + QPointF(-3.5, .3), o + QPointF(-1, 2.8), o + QPointF(3.7, -2.4)});
    } else
        theme::text(p, r, Qt::AlignCenter, QString(QChar(k == core::MessageKind::Info ? 'i' : '!')), inter(r.width() > 17 ? 11 : 10, 700), QColor(kWhite));
}
}  // namespace

class Toast : public Popup {
public:
    Toast(Messages &owner, const core::Message &m) : Popup(owner.m_window, Qt::Tool | Qt::WindowDoesNotAcceptFocus), m_owner(owner), m_id(m.id), m_kind(m.kind), m_card(m.card) {
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_Hover);
        setFocusPolicy(Qt::NoFocus);
        m_radius = m_card ? 10 : 9;
        m_from = {owner.m_spot == Messages::Spot::Center ? 0 : owner.m_spot == Messages::Spot::BottomLeft || owner.m_spot == Messages::Spot::TopLeft ? -16 : 16, 0};
        m_title = new Label(str(m.title), m_card ? 14 : 13, m_card ? 600 : 400, kText, this);
        m_title->setWrap(1.4);
        if (!m.text.empty()) {
            m_text = new Label(str(m.text), m_card ? 13 : 12.5, 400, kGray, this);
            m_text->setWrap(m_card ? 1.45 : 1.4);
        }
        m_close = new Button(Button::Tool, {}, QStringLiteral("x"), this);
        m_close->setAccessibleName(tx("window.close"));
        connect(m_close, &QAbstractButton::clicked, this, [this] { m_owner.close(m_id); });
        for (const int a : m.actions) {
            const bool first = m_card && m_buttons.isEmpty();
            auto *b = new Button(first ? Button::Primary : Button::Normal, owner.m_actions.value(a).text, {}, this);
            if (first) b->setFontSize(13, 600);
            else b->setFill(QColor(kToolOn));
            if (!m_card) b->setPadding(11, 11);
            // Карточка остаётся: открыли файл — папка может понадобиться следом
            connect(b, &QAbstractButton::clicked, this, [this, a] { const int id = m_id; const bool stay = m_card; Messages &o = m_owner; o.run(a); if (!stay) o.close(id); });
            m_buttons << b;
        }
        update(m);
        if (m_card) { layCard(); return; }
        // Место: поле 11 8 12 14, кружок 18, промежуток 10, крестик 24
        const int x = kShadow + 14 + 18 + 10, w = 340 - 14 - 18 - 10 - 10 - 24 - 8;
        int y = kShadow + 11;
        m_title->setGeometry(x, y, w, m_title->heightForWidth(w));
        y += m_title->height();
        if (m_text) { y += 2; m_text->setGeometry(x, y, w, m_text->heightForWidth(w)); y += m_text->height(); }
        if (!m_buttons.isEmpty()) {
            y += 9;
            int bx = x;
            for (Button *b : m_buttons) { b->setGeometry(QRect({bx, y}, b->sizeHint())); bx += b->width() + 8; }
            y += 28;
        }
        const int h = qMax(y + 12 - kShadow, 11 + 28 + 12);
        setBodySize({340, h});
        m_close->setGeometry(kShadow + 340 - 8 - 24, kShadow + 11, 24, 28);
    }
    int id() const { return m_id; }
    bool card() const { return m_card; }
    void update(const core::Message &m) {
        m_title->setText(m.count > 1 ? str(m.title) + QStringLiteral(" ×%1").arg(m.count) : str(m.title));
        if (m_text && !m.text.empty()) m_text->setText(str(m.text));
        QWidget::update();
    }

protected:
    void paintEvent(QPaintEvent *e) override {
        Popup::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        badge(p, m_card ? QRectF(kShadow + 16., kShadow + 19., 18, 18) : QRectF(kShadow + 14., kShadow + 12., 18, 18), m_kind);
    }
    void enterEvent(QEnterEvent *) override { m_owner.m_center.hover(m_id, true, ticks()); m_owner.sync(); }
    void leaveEvent(QEvent *) override { m_owner.m_center.hover(m_id, false, ticks()); m_owner.sync(); }

private:
    Messages &m_owner;
    int m_id;
    // Лист WinRenderDone: ширина 372, поля 14 и 16, текст и кнопки — под заголовком
    void layCard() {
        const int x = kShadow + 16 + 27, w = 372 - 16 - 27 - 16;
        m_title->setGeometry(x, kShadow + 14 + 4, w - 24 - 9, 20);
        m_close->setGeometry(kShadow + 372 - 16 - 24, kShadow + 14, 24, 28);
        int y = kShadow + 14 + 28;
        if (m_text) { y += 5; m_text->setGeometry(x, y, w, m_text->heightForWidth(w)); y += m_text->height(); }
        if (!m_buttons.isEmpty()) {
            y += 12;
            int bx = x;
            for (Button *b : m_buttons) { b->setGeometry(QRect({bx, y}, b->sizeHint())); bx += b->width() + 8; }
            y += 28;
        }
        setBodySize({372, y + 14 - kShadow});
    }
    core::MessageKind m_kind;
    bool m_card;
    Label *m_title, *m_text = nullptr;
    Button *m_close;
    QList<Button *> m_buttons;
};

// Список последних сообщений под колокольчиком
class BellList : public Popup {
public:
    explicit BellList(Messages &owner) : Popup(owner.m_window), m_owner(owner) {
        m_radius = 9;
        m_back = QColor(0x2a, 0x2a, 0x2a);
        setAttribute(Qt::WA_DeleteOnClose);
        auto *head = new Label(tx("bell.title"), 13, 600, kText, this);
        head->setGeometry(kShadow + 14, kShadow, 200, 40);
        auto *clear = new Button(Button::Link, tx("bell.clear"), {}, this);
        const QSize s = clear->sizeHint();
        clear->setGeometry(kShadow + 360 - 14 - s.width(), kShadow + 6, s.width(), 28);
        connect(clear, &QAbstractButton::clicked, this, [this] { m_owner.m_center.clear(); emit m_owner.changed(); close(); });
        auto *list = new QWidget;
        int y = 0;
        for (const core::Message &m : m_owner.m_center.history()) {
            const int w = 360 - 28 - 16 - 10 - 10 - 40;
            QString t = m.text.empty() ? str(m.title) : str(m.title) + QStringLiteral(". ") + str(m.text);
            if (m.count > 1) t += QStringLiteral(" ×%1").arg(m.count);
            auto *title = new Label(t, 13, 400, kText, list);
            title->setWrap(1.4);
            const int h = title->heightForWidth(w);
            title->setGeometry(14 + 16 + 10, y + 1 + 9, w, h);
            auto *time = new Label(QDateTime::fromMSecsSinceEpoch(m.when).toString(QStringLiteral("HH:mm")), 12, 400, kGray, list);
            time->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            time->setGeometry(360 - 14 - 40, y + 1 + 9, 40, 18);
            m_rows << Row{y, m.kind};
            int bottom = y + 1 + 9 + h, bx = 14 + 16 + 10;
            // Кнопки остаются, если ещё имеют смысл
            for (const int a : m.actions) {
                const MessageAction act = m_owner.m_actions.value(a);
                if (!act.run || (act.valid && !act.valid())) continue;
                auto *b = new Button(Button::Link, act.text, {}, list);
                b->setGeometry(bx, y + 1 + 9 + h, b->sizeHint().width(), 28);
                bx += b->width() + 14;
                bottom = y + 1 + 9 + h + 28;
                connect(b, &QAbstractButton::clicked, this, [this, a] { Messages &o = m_owner; close(); o.run(a); });
            }
            y = bottom + 9;
        }
        if (m_rows.isEmpty()) {
            auto *none = new Label(tx("bell.empty"), 13, 400, kGray, list);
            none->setAlignment(Qt::AlignCenter);
            none->setGeometry(0, 1, 360, 56);
            y = 57;
        }
        list->resize(360, y);
        list->installEventFilter(this);
        m_list = list;
        auto *scroll = new QScrollArea(this);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        QPalette pal = palette();
        pal.setColor(QPalette::Window, m_back);
        scroll->setPalette(pal);
        scroll->setWidget(list);
        const int h = qMin(y, qMax(120, m_owner.m_window->height() - 160));
        scroll->setGeometry(kShadow, kShadow + 40, 360, h);
        setBodySize({360, 40 + h + 6});
    }

protected:
    bool eventFilter(QObject *o, QEvent *e) override {
        if (o == m_list && e->type() == QEvent::Paint) {
            QPainter p(m_list);
            p.setRenderHint(QPainter::Antialiasing);
            if (m_rows.isEmpty()) p.fillRect(0, 0, 360, 1, QColor(0x3a, 0x3a, 0x3a));
            for (const Row &r : m_rows) {
                p.fillRect(0, r.y, 360, 1, QColor(0x3a, 0x3a, 0x3a));
                badge(p, {14, r.y + 11., 16, 16}, r.kind);
            }
        }
        return false;
    }

private:
    struct Row { int y; core::MessageKind kind; };
    Messages &m_owner;
    QList<Row> m_rows;
    QWidget *m_list = nullptr;
};

Messages::Messages(QWidget *window) : QObject(window), m_window(window) {
    m_timer.setSingleShot(true);
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, [this] { m_center.tick(ticks()); sync(); });
    // Окно «Настройки» встало вперёд — сообщения остаются поверх него; под вопросом они и должны быть
    connect(qApp, &QGuiApplication::focusWindowChanged, this, [this](QWindow *w) { if (w && !QGuiApplication::modalWindow()) for (Toast *t : m_toasts) t->raise(); });
}

Messages::~Messages() { qDeleteAll(m_toasts); }

int Messages::show(core::MessageKind kind, const QString &title, const QString &text, const QList<MessageAction> &actions, bool sticky, bool card) {
    core::Message m;
    m.kind = kind;
    m.title = title.toStdU32String();
    m.text = text.toStdU32String();
    m.sticky = sticky;
    m.card = card;
    m.when = QDateTime::currentMSecsSinceEpoch();
    for (const MessageAction &a : actions) { m_actions.insert(m_nextAction, a); m.actions.push_back(m_nextAction++); }
    const int id = m_center.add(std::move(m), ticks());
    // Действия давно забытых сообщений не держим
    if (m_actions.size() > 400)
        m_actions.removeIf([this](const auto &it) {
            return std::none_of(m_center.history().begin(), m_center.history().end(), [&](const core::Message &h) {
                return std::find(h.actions.begin(), h.actions.end(), it.key()) != h.actions.end(); });
        });
    sync();
    return id;
}

void Messages::close(int id) { m_center.close(id); m_center.tick(ticks()); sync(); }
void Messages::retext(int id, const QString &text) { m_center.retext(id, text.toStdU32String()); sync(); }
bool Messages::open(int id) const { return id && m_center.open(id); }
void Messages::run(int action) { const MessageAction a = m_actions.value(action); if (a.run) QTimer::singleShot(0, this, a.run); }

void Messages::sync() {
    const auto &v = m_center.visible();
    for (int i = int(m_toasts.size()) - 1; i >= 0; --i)
        if (std::none_of(v.begin(), v.end(), [&](const auto &s) { return s.m.id == m_toasts[i]->id(); })) {
            m_toasts[i]->hide();
            m_toasts[i]->deleteLater();
            m_toasts.removeAt(i);
        }
    for (const auto &s : v) {
        auto it = std::find_if(m_toasts.begin(), m_toasts.end(), [&](Toast *t) { return t->id() == s.m.id; });
        if (it != m_toasts.end()) (*it)->update(s.m);
        else m_toasts << new Toast(*this, s.m);
    }
    place();
    for (Toast *t : m_toasts) if (!t->isVisible() && m_window->isVisible()) t->show();
    const qint64 next = m_center.nextEvent();
    if (next < 0) m_timer.stop();
    else m_timer.start(int(std::clamp<qint64>(qint64(next) - ticks(), 0, 60000)));
    emit changed();
}

void Messages::place() {
    // У края: 16 сбоку, 36 от низа, вверху — под строкой меню; новые ниже, между ними 10
    const QPoint o = m_window->mapToGlobal(QPoint());
    const int w = m_window->width(), h = m_window->height();
    int all = -10, low = 36;
    for (const Toast *t : m_toasts) { all += t->body().height() + 10; if (t->card()) low = 38; }      // у карточки свой лист
    const bool top = m_spot == Spot::TopRight || m_spot == Spot::TopLeft, left = m_spot == Spot::BottomLeft || m_spot == Spot::TopLeft;
    int y = top ? core::kTop + 16 : m_spot == Spot::Center ? qMax(core::kTop + 16, (h - all) / 2) : h - low - all;
    for (Toast *t : m_toasts) {
        const QSize s = t->body().size();
        t->placeBody(o + QPoint(m_spot == Spot::Center ? (w - s.width()) / 2 : left ? 16 : w - 16 - s.width(), y));
        y += s.height() + 10;
    }
}

QList<QWidget *> Messages::toastWindows() const { QList<QWidget *> r; for (Toast *t : m_toasts) r << t; return r; }

void Messages::openBell(QWidget *button) {
    if (m_bell) { m_bell->close(); return; }
    m_bell = new BellList(*this);
    const QPoint corner = m_window->mapToGlobal(QPoint(m_window->width() - 8, m_window->height() - 28));
    m_bell->placeBody({corner.x() - m_bell->body().width(), corner.y() - m_bell->body().height()});
    m_bell->show();
    m_center.markRead();
    emit changed();
    Q_UNUSED(button);
}

// ---------------------------------------------------------------- HintBar

namespace {
class BellButton : public Control {
public:
    BellButton(Messages &m, QWidget *parent) : Control(parent), m_messages(m) {
        setAccessibleName(tx("bell.title"));
        setToolTip(tx("bell.title"));
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        iconCentered(p, QStringLiteral("bell"), rect(), 15, hot() || down() ? QColor(kWhite) : QColor(kText));
        if (m_messages.center().unreadErrors()) round(p, {width() - 2. - 7, 3, 7, 7}, 3.5, QColor(0xff, 0x6b, 0x6b));
    }

private:
    Messages &m_messages;
};
}  // namespace

HintBar::HintBar(Messages &messages, QWidget *parent) : QWidget(parent), m_messages(messages) {
    m_label = new Label({}, 12, 400, kGray, this);
    m_label->setElide(true);
    m_bell = new BellButton(messages, this);
    connect(m_bell, &QAbstractButton::clicked, this, [this] { m_messages.openBell(m_bell); });
    // Колокольчик появляется с первым сообщением
    auto refresh = [this] { m_bell->setVisible(!m_messages.center().history().empty()); m_bell->update(); arrange(); };
    connect(&messages, &Messages::changed, this, refresh);
    refresh();
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this] { m_label->setText(m_hint); });
}

void HintBar::setHint(const QString &s) { m_hint = s; if (!m_timer.isActive()) m_label->setText(s); }
void HintBar::flash(const QString &s, int ms) { m_label->setText(s); m_timer.start(ms); }
void HintBar::arrange() {
    m_bell->setGeometry(width() - 12 - 22, 0, 22, height());
    int right = width() - 12 - (m_bell->isHidden() ? 0 : 22 + 12);
    if (const int n = m_side ? qMin(m_need(), right - 12) : 0) {
        m_side->setGeometry(right - n, 0, n, height());
        right -= n + 12;
    }
    m_label->setGeometry(12, 0, qMax(0, right - 12), height());
}
void HintBar::paintEvent(QPaintEvent *) { QPainter(this).fillRect(rect(), QColor(kTop)); }
