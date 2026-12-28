#include "cardwindow.h"
#include "log.h"
#include <QDir>
#include <QKeyEvent>
#include <QPainter>
#include <QTimer>

using namespace theme;

namespace {
constexpr int kWide = 440, kPad = 20;
QString partName(render::CardPart p) {
    static constexpr const char *kNames[] = {"card.picture", "card.letters", "card.masks", "card.write", "card.read"};
    return tx(kNames[int(p)]);
}
}  // namespace

CardWindow::CardWindow(QWidget *owner, const QString &temp) : Dialog(owner, tx("help.gpu"), kWide), m_temp(temp), m_tick(new QTimer(this)) {
    m_text = new Label(tx("card.ask"), 13, 400, 0xffd2d2d2, this);
    m_text->setWrap(1.5);
    m_no = new Button(Button::Normal, tx("cancel"), {}, this);
    m_no->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_no->setPadding(11, 11);
    m_yes = new Button(Button::Primary, tx("card.start"), {}, this);
    m_yes->setFontSize(13, 600);
    connect(m_yes, &QAbstractButton::clicked, this, [this] { if (m_step == Step::Ask) begin(); else close(); });
    connect(m_no, &QAbstractButton::clicked, this, [this] {
        const auto send = m_step == Step::Done ? onSend : nullptr;
        const QString what = m_report;
        close();
        if (send) send(what);
    });
    m_tick->setInterval(50);
    connect(m_tick, &QTimer::timeout, this, [this] { update(m_bar); });
    arrange();
}
CardWindow::~CardWindow() { m_thread.request_stop(); }          // ждёт сам: проверка смотрит на остановку между кадрами

void CardWindow::arrange() {
    const QPoint o = body().topLeft() + QPoint(kPad, kHeader + 4);
    const int in = kWide - 2 * kPad, h = m_text->heightForWidth(in);
    m_text->setGeometry(o.x(), o.y(), in, h);
    int y = o.y() + h;
    m_bar = m_step == Step::Going ? QRect(o.x(), y + 14, in, 6) : QRect();
    if (!m_bar.isEmpty()) y += 20;
    y += 18;
    int x = o.x() + in;
    for (Button *b : {m_yes, m_no}) {
        if (b->isHidden()) continue;
        const int w = b->sizeHint().width();
        x -= w;
        b->setGeometry(x, y, w, 28);
        x -= 8;
    }
    setBodyHeight(y + 28 + 18 - body().top());
    update();
}

void CardWindow::open() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * 250 / 768.), qMax(0, o.height() - b.height()))}, true, true);
}

void CardWindow::begin() {
    m_step = Step::Going;
    m_text->setText(tx("card.going"));
    m_yes->hide();
    arrange();
    m_tick->start();
    m_thread = std::jthread([this, run = check, folder = std::filesystem::path(QDir::toNativeSeparators(m_temp).toStdWString())](std::stop_token stop) {
        auto all = run(folder, [this](double p) { m_part = p; }, stop);
        if (!stop.stop_requested()) QMetaObject::invokeMethod(this, [this, all = std::move(all)] { finish(all); }, Qt::QueuedConnection);
    });
}

void CardWindow::finish(const std::vector<render::CardResult> &all) {
    m_step = Step::Done;
    m_tick->stop();
    QStringList bad, report;
    for (const render::CardResult &r : all) {
        QStringList off;
        report << QString::fromStdString(r.card);
        for (const render::CardPartResult &p : r.parts) {
            if (p.says == render::CardSays::Differs) off << partName(p.part);
            report << QStringLiteral("  %1: %2, %3 / %4 % %5").arg(partName(p.part), tx(p.says == render::CardSays::Same ? "card.same" : p.says == render::CardSays::Differs ? "card.differs" : "card.cannot"))
                      .arg(p.off, 0, 'f', 2).arg(p.far_, 0, 'f', 3).arg(QString::fromStdString(p.why));
        }
        if (!off.isEmpty()) bad << (all.size() > 1 ? tx("card.bad.named").arg(QString::fromStdString(r.card), off.join(QStringLiteral(", "))) : tx("card.bad").arg(off.join(QStringLiteral(", "))));
    }
    m_report = report.join(u'\n');
    core::note("card.check", {{"cards", std::int64_t(all.size())}, {"bad", std::int64_t(bad.size())}});
    m_text->setText(all.empty() ? tx("card.none") : bad.isEmpty() ? tx("card.good") : bad.join(u'\n') + u'\n' + tx("card.bad.send"));
    m_yes->setText(tx("window.close"));
    m_yes->show();
    m_no->setText(tx("card.send"));
    m_no->setVisible(!all.empty());
    arrange();
}

void CardWindow::closeEvent(QCloseEvent *e) { m_thread.request_stop(); Dialog::closeEvent(e); }

void CardWindow::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) { if (m_yes->isVisible()) m_yes->click(); }
    else Dialog::keyPressEvent(e);
}

void CardWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    if (m_bar.isEmpty()) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    round(p, m_bar, 3, QColor(0x3a, 0x3a, 0x3a));
    const double w = m_bar.width() * std::clamp(m_part.load(), 0., 1.);
    if (w >= 6) round(p, QRectF(m_bar.x(), m_bar.y(), w, m_bar.height()), 3, QColor(kAccent));
}
