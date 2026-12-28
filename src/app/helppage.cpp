#include "helppage.h"

using namespace theme;

HelpPage::HelpPage(QWidget *parent) : QWidget(parent) {
    const auto button = [this](const QString &t, std::function<void()> HelpPage::*run) {
        auto *b = new Button(Button::Normal, t, {}, this);
        b->setFill(QColor(0x3d, 0x3d, 0x3d));
        b->setPadding(11, 11);
        if (run) connect(b, &QAbstractButton::clicked, this, [this, run] { if (this->*run) (this->*run)(); });
        else b->setNotReady();
        return b;
    };
    m_guide = button(tx("menu.open.short"), &HelpPage::onGuide);
    m_again = new Button(Button::Link, tx("helppage.guide.again"), {}, this);
    m_again->setPadding(0, 0);
    connect(m_again, &QAbstractButton::clicked, this, [this] { if (onGuideAgain) onGuideAgain(); });
    m_first = new Switch(tx("helppage.guide.first"), this);
    connect(m_first, &QAbstractButton::clicked, this, [this](bool on) { if (onGuideFirst) onGuideFirst(on); });
    m_report = button(tx("helppage.send"), &HelpPage::onReport);
    m_computer = button(tx("helppage.show"), &HelpPage::onComputer);
    m_folder = button(tx("menu.open.short"), &HelpPage::onFolder);
    m_check = button(tx("helppage.check"), &HelpPage::onCheck);
    m_news = new Button(Button::Link, tx("help.news"), {}, this);
    m_news->setPadding(0, 0);
    connect(m_news, &QAbstractButton::clicked, this, [this] { if (onNews) onNews(); });
    m_auto = new Switch(tx("helppage.auto"), this);
    connect(m_auto, &QAbstractButton::clicked, this, [this](bool on) { if (onAuto) onAuto(on); });
    m_cards = {
        {tx("helppage.learn"), 0, {{tx("help.guide"), {}, {m_guide}},
                                   {tx("helppage.guide.first"), {}, {m_again, m_first}}}},
        {tx("helppage.updates"), 0, {{tx("helppage.version").arg(QStringLiteral(LAS_VERSION)), {}, {m_news, m_check}},
                                     {tx("helppage.auto"), {}, {m_auto}}}},
        {tx("helppage.trouble"), 0, {{tx("report.title"), tx("helppage.report.text"), {m_report}},
                                     {tx("help.gpu"), {}, {button(tx("helppage.check"), nullptr)}},
                                     {tx("help.computer"), {}, {m_computer}},
                                     {tx("helppage.folder"), {}, {m_folder}}}}};
    int y = 0;
    for (Card &c : m_cards) {
        c.top = y;
        y += 17 + 7;
        for (int i = 0; i < c.rows.size(); ++i) {
            Row &r = c.rows[i];
            r.first = i == 0;
            r.top = y + (i ? 1 : 0);
            r.height = r.sub.isEmpty() ? 44 : 53;
            y = r.top + r.height;
        }
        y += 16;
    }
    m_end = y;
}

void HelpPage::resizeEvent(QResizeEvent *) {
    for (const Card &c : m_cards)
        for (const Row &r : c.rows) {
            int x = width() - 14;
            for (auto i = r.right.size(); i-- > 0;) {
                const QSize s(r.right[i]->sizeHint().width(), qMin(28, r.right[i]->sizeHint().height()));
                x -= s.width();
                r.right[i]->setGeometry(x, r.top + (r.height - s.height()) / 2, s.width(), s.height());
                x -= 8;
            }
        }
}

void HelpPage::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    for (const Card &c : m_cards) {
        theme::text(p, QRectF(0, c.top, width(), 17), Qt::AlignLeft | Qt::AlignVCenter, c.title, inter(13, 600), QColor(kText));
        const Row &last = c.rows.last();
        round(p, QRectF(0, c.rows[0].top, width(), last.top + last.height - c.rows[0].top), 8, QColor(0x30, 0x30, 0x30));
        for (const Row &r : c.rows) {
            if (!r.first) p.fillRect(QRectF(0, r.top - 1, width(), 1), QColor(0x3a, 0x3a, 0x3a));
            if (r.sub.isEmpty()) theme::text(p, QRectF(14, r.top, width(), r.height), Qt::AlignLeft | Qt::AlignVCenter, r.text, inter(), QColor(kText));
            else {
                theme::text(p, QRectF(14, r.top + 8, width(), 17), Qt::AlignLeft | Qt::AlignVCenter, r.text, inter(), QColor(kText));
                theme::text(p, QRectF(14, r.top + 27, r.right[0]->x() - 28, 18), Qt::AlignLeft | Qt::AlignVCenter, r.sub, inter(12.5), QColor(kGray), true);
            }
        }
    }
    theme::text(p, QRectF(0, m_end, width(), 18), Qt::AlignLeft | Qt::AlignVCenter, tx("helppage.by").arg(QStringLiteral(LAS_VERSION)), inter(12.5), QColor(kGray));
}
