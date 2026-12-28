#include "startscreen.h"
#include <QDir>
#include <QFileInfo>
#include <QHelpEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainterPath>
#include <algorithm>

using namespace theme;

namespace {
constexpr int kWidth = 912, kZone = 214, kCardW = 216, kCardH = 177, kGap = 16, kWorkRow = 48;
const QLocale &russian() { static const QLocale l(QLocale::Russian, QLocale::Russia); return l; }
QString day(const QDateTime &t, const QDateTime &now) {
    return russian().toString(t, t.date().year() == now.date().year() ? QStringLiteral("d MMMM") : QStringLiteral("d MMMM yyyy"));
}
}  // namespace

QString RecentProject::name() const { return QFileInfo(path).completeBaseName(); }

QString cardTime(const QDateTime &t, const QDateTime &now) {
    const auto days = t.date().daysTo(now.date());
    const QString clock = t.toString(QStringLiteral("HH:mm"));
    return days == 0 ? tx("day.today").arg(clock) : days == 1 ? tx("day.yesterday").arg(clock) : day(t, now);
}

QString workTime(const QDateTime &t, const QDateTime &now) {
    const auto days = t.date().daysTo(now.date());
    const QString clock = t.toString(QStringLiteral("HH:mm"));
    return days == 0 ? clock : days == 1 ? tx("day.yesterday").arg(clock) : day(t, now) + QStringLiteral(", ") + clock;
}

// ---------------------------------------------------------------- карточка

ProjectCard::ProjectCard(const RecentProject &p, QWidget *parent) : Control(parent), m_project(p) {
    setFixedSize(kCardW, kCardH);
    setAccessibleName(p.name());
    setToolTip(QDir::toNativeSeparators(p.path));
    setCursor(Qt::PointingHandCursor);
    m_remove = new Button(Button::Tool, {}, QStringLiteral("x"), this);
    m_remove->setIconSize(14);
    m_remove->setFill(QColor(0x15, 0x15, 0x15, 210));
    m_remove->setGeometry(kCardW - 8 - 24, 8, 24, 24);
    m_remove->setAccessibleName(tx("start.remove"));
    m_remove->setToolTip(tx("start.remove"));
    m_remove->setFocusPolicy(Qt::NoFocus);
    m_remove->setCursor(Qt::ArrowCursor);
    m_remove->hide();
}

bool ProjectCard::event(QEvent *e) {
    if (e->type() == QEvent::Enter) m_remove->show();
    else if (e->type() == QEvent::Leave) m_remove->hide();
    return Control::event(e);
}

void ProjectCard::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = rect();
    round(p, r, 10, QColor(down() ? 0xff1f1f1f : hot() ? 0xff2a2a2a : 0xff232323));
    p.save();
    p.setClipRect(QRectF(1, 1, r.width() - 2, 122));
    round(p, QRectF(1, 1, r.width() - 2, 140), 9, QColor(0x15, 0x15, 0x15));
    p.restore();
    if (const QImage &f = m_project.frame; !f.isNull() && !m_project.missing) {        // закрывает место целиком, лишнее срезается по краям
        const QRectF place(1, 1, r.width() - 2, 122);
        const double k = std::max(place.width() / f.width(), place.height() / f.height());
        const QSizeF part = place.size() / k;
        p.save();
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        QPainterPath shape;
        shape.addRoundedRect(place.adjusted(0, 0, 0, 20), 9, 9);
        p.setClipRect(place);
        p.setClipPath(shape, Qt::IntersectClip);
        p.drawImage(place, f, QRectF(QPointF((f.width() - part.width()) / 2, (f.height() - part.height()) / 2), part));
        p.restore();
    } else {
        theme::text(p, QRectF(1, 1, r.width() - 2, 122), Qt::AlignCenter, tx("start.noframe"), inter(12), QColor(0x8a, 0x8a, 0x8a));
    }
    innerLine(p, r, 10, 1, QColor(hot() ? 0xff4a4a4a : 0xff363636));
    QColor name(kText);
    if (m_project.missing) name.setAlphaF(.55f);
    theme::text(p, QRectF(12, 131, r.width() - 24, 17), Qt::AlignLeft | Qt::AlignVCenter, m_project.name(), inter(13, 600), name, true);
    theme::text(p, QRectF(12, 151, r.width() - 24, 16), Qt::AlignLeft | Qt::AlignVCenter,
                m_project.missing ? tx("start.missing") : cardTime(m_project.time, QDateTime::currentDateTime()), inter(12),
                m_project.missing ? QColor(0xe0, 0x9a, 0x6a) : QColor(kGray));
    if (ring()) focusRing(p, r.adjusted(4, 4, -4, -4), 7);
}

// ---------------------------------------------------------------- страница

class StartScreen::Page : public QWidget {
public:
    using QWidget::QWidget;
    QList<PendingWork> work;
    bool first = false, hot = false, none = true;
    int top = 14, bannerY = 0, zoneY = 0, listY = 0, guideY = 0;
    Button *guide = nullptr;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), QColor(kWindow));
        const qreal x = std::floor((width() - kWidth) / 2.);
        theme::text(p, QRectF(0, top, width(), 42), Qt::AlignCenter, tx("start.title"), inter(29, 600), QColor(kWhite));
        theme::text(p, QRectF(0, top + 42, width(), 18), Qt::AlignCenter, tx("start.about"), inter(13.5), QColor(kGray));
        if (!work.isEmpty()) {
            const QRectF b(x, bannerY, kWidth, work.size() * kWorkRow);
            round(p, b, 9, QColor(0x1f, 0x33, 0x54));
            innerLine(p, b, 9, 1, QColor(0x44, 0x70, 0xb8));
            const QDateTime now = QDateTime::currentDateTime();
            for (int i = 0; i < work.size(); ++i) {
                const PendingWork &w = work[i];
                QString s = tx("start.work").arg(workTime(w.time, now), w.name);
                if (!w.otherVersion.isEmpty()) s += QStringLiteral(". ") + tx("start.work.version").arg(w.otherVersion);
                theme::text(p, QRectF(x + 16, bannerY + i * kWorkRow, kWidth - 16 - 220, kWorkRow), Qt::AlignLeft | Qt::AlignVCenter, s, inter(), QColor(kText), true);
            }
        }
        const QRectF z(x, zoneY, kWidth, kZone);
        round(p, z, 16, hot ? QColor(0x1f, 0x33, 0x54) : QColor(kPanel));
        QPen pen(hot ? QColor(kAccent) : QColor(0x4a, 0x5b, 0x7c), 2);
        pen.setCapStyle(Qt::FlatCap);
        pen.setDashPattern({3, 2});
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(z.adjusted(1, 1, -1, -1), 15, 15);
        drawIcon(p, QStringLiteral("drop"), QRectF(width() / 2. - 22, zoneY + 22, 44, 40), QColor(0x7f, 0xa6, 0xe8));
        theme::text(p, QRectF(0, zoneY + 69, width(), 25), Qt::AlignCenter, tx("start.drop"), inter(19, 600), QColor(kText));
        theme::text(p, QRectF(0, zoneY + 99, width(), 17), Qt::AlignCenter, tx("start.formats"), inter(), QColor(kGray));
        theme::text(p, QRectF(x, listY, kWidth, 18), Qt::AlignLeft | Qt::AlignVCenter, tx("start.recent"), inter(14, 600), QColor(kText));
        if (none) theme::text(p, QRectF(x, listY + 28, kWidth, 17), Qt::AlignLeft | Qt::AlignVCenter, tx("start.empty"), inter(), QColor(kGray));
        if (first) theme::text(p, QRectF(x, guideY, 200, 17), Qt::AlignLeft | Qt::AlignVCenter, tx("start.first"), inter(), QColor(kGray));
    }
};

StartScreen::StartScreen(QWidget *parent) : QScrollArea(parent) {
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setWidgetResizable(false);
    setFocusPolicy(Qt::NoFocus);
    m_page = new Page(this);
    setWidget(m_page);
    m_files = new Button(Button::Primary, tx("start.files"), {}, m_page);
    m_files->setFontSize(13.5, 600);
    m_files->setRadius(7);
    connect(m_files, &QAbstractButton::clicked, this, [this] { if (onFiles) onFiles(); });
    m_open = new Button(Button::Link, tx("start.open"), {}, m_page);
    connect(m_open, &QAbstractButton::clicked, this, [this] { if (onOpen) onOpen(); });
    m_page->guide = new Button(Button::Link, tx("start.guide"), {}, m_page);
    connect(m_page->guide, &QAbstractButton::clicked, this, [this] { if (onGuide) onGuide(); });
    QWidget::hide();
}

void StartScreen::setDropHot(bool on) { m_page->hot = on; m_page->update(); }

void StartScreen::show(const QList<RecentProject> &recent, const QList<PendingWork> &work, bool first) {
    // Щелчок по кнопке карточки может прийти отсюда же — удаляем позже
    for (ProjectCard *c : m_cards) { c->hide(); c->deleteLater(); }
    for (Button *b : m_restore + m_discard) if (b) { b->hide(); b->deleteLater(); }
    m_cards.clear();
    m_restore.clear();
    m_discard.clear();
    for (int i = 0; i < recent.size(); ++i) {
        auto *c = new ProjectCard(recent[i], m_page);
        connect(c, &QAbstractButton::clicked, this, [this, i] { if (onRecent) onRecent(i); });
        connect(c->removeButton(), &QAbstractButton::clicked, this, [this, i] { if (onRemove) onRemove(i); });
        c->QWidget::show();
        m_cards << c;
    }
    for (int i = 0; i < work.size(); ++i) {
        auto *no = new Button(Button::Normal, tx("start.discard"), {}, m_page);
        no->setFill(QColor(0x33, 0x49, 0x6f));
        connect(no, &QAbstractButton::clicked, this, [this, i] { if (onDiscard) onDiscard(i); });
        no->show();
        Button *yes = nullptr;
        if (work[i].otherVersion.isEmpty()) {
            yes = new Button(Button::Primary, tx("start.restore"), {}, m_page);
            connect(yes, &QAbstractButton::clicked, this, [this, i] { if (onRestore) onRestore(i); });
            yes->show();
        }
        m_discard << no;
        m_restore << yes;
    }
    m_page->work = work;
    m_page->first = first;
    m_page->none = recent.isEmpty();
    m_page->guide->setVisible(first);
    arrange();
    QWidget::show();
}

void StartScreen::resizeEvent(QResizeEvent *e) { QScrollArea::resizeEvent(e); arrange(); }

void StartScreen::arrange() {
    Page &p = *m_page;
    const int rows = (int(m_cards.size()) + 3) / 4;
    const int banner = p.work.isEmpty() ? 0 : int(p.work.size()) * kWorkRow + 12;
    const int list = rows ? rows * kCardH + (rows - 1) * kGap : 17 + (p.first ? 26 + 17 : 0);
    const int content = 74 + banner + kZone + 22 + 18 + 10 + list + 16;
    // Чуть выше середины. На трёх листах сверху 104, 40 и 14 — этот расчёт даёт ровно столько же
    const int free = viewport()->height() - content;
    p.top = qMax(14, qRound(free * .3616 - 9.5));
    // Полоса прокрутки ложится поверх поля справа: середина от неё не сдвигается
    const int w = width();
    p.resize(w, qMax(viewport()->height(), p.top + content));
    const int x = (w - kWidth) / 2;
    p.bannerY = p.top + 74;
    p.zoneY = p.bannerY + banner;
    p.listY = p.zoneY + kZone + 22;
    p.guideY = p.listY + 28 + 17 + 26;
    for (int i = 0; i < m_discard.size(); ++i) {
        int right = x + kWidth - 10;
        const int y = p.bannerY + i * kWorkRow + 10;
        if (Button *b = m_restore[i]) { const int bw = b->sizeHint().width(); b->setGeometry(right - bw, y, bw, 28); right -= bw + 8; }
        const int bw = m_discard[i]->sizeHint().width();
        m_discard[i]->setGeometry(right - bw, y, bw, 28);
    }
    m_files->setGeometry((w - 172) / 2, p.zoneY + 130, 172, 36);
    const int ow = m_open->sizeHint().width();
    m_open->setGeometry((w - ow) / 2, p.zoneY + 171, ow, 24);
    const int text = qCeil(textWidth(tx("start.first") + QChar(u' '), inter()));
    p.guide->setGeometry(x + text, p.guideY - 4, p.guide->sizeHint().width(), 24);
    for (int i = 0; i < m_cards.size(); ++i) m_cards[i]->move(x + i % 4 * (kCardW + kGap), p.listY + 28 + i / 4 * (kCardH + kGap));
    p.update();
}
