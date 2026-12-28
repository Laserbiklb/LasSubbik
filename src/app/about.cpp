#include "about.h"
#include "identity.h"
#include "log.h"
#include "report.h"
#include "reportwindow.h"
#include "settings.h"
#include "updates.h"
#include "workspace.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QLocale>
#include <QPainter>
#include <QScrollArea>

using namespace theme;

namespace {
constexpr QRgb kFill = 0xff3d3d3d, kSoft = 0xffd2d2d2;
constexpr int kPad = 20;
Button *plain(const QString &t, QWidget *p) { auto *b = new Button(Button::Normal, t, {}, p); b->setFill(QColor(kFill)); b->setPadding(11, 11); return b; }
Button *blue(const QString &t, QWidget *p) { auto *b = new Button(Button::Primary, t, {}, p); b->setFontSize(13, 600); return b; }
bool enter(const QKeyEvent *e) { return e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter; }
void openCentered(Dialog *d, int top, bool dark, bool modal) {
    const QSize o = d->parentWidget()->size(), b = d->body().size();
    d->openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * top / 768.), qMax(0, o.height() - b.height()))}, dark, modal);
}

// Страница из надписей: точки у строк и метки версий рисует сама
class NotesPage : public QWidget {
public:
    using QWidget::QWidget;
    QList<QPointF> dots;
    QList<QPair<QRectF, QString>> chips;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        for (const QPointF &d : dots) round(p, QRectF(d, QSizeF(5, 5)), 2.5, QColor(0x8b, 0x8b, 0x8b));
        for (const auto &[r, t] : chips) {
            round(p, r, 4, QColor(0x1f, 0x33, 0x54));
            theme::text(p, r, Qt::AlignCenter, t, inter(12), QColor(kLink));
        }
    }
};
}  // namespace

// ---------------------------------------------------------------- окно со страницей

PageWindow::PageWindow(QWidget *owner, const QString &title, const QString &ok) : Dialog(owner, title, kWide), m_ok(blue(ok, this)), m_scroll(new QScrollArea(this)) {
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setFocusPolicy(Qt::NoFocus);
    QPalette pal = m_scroll->palette();
    pal.setColor(QPalette::Window, QColor(0x27, 0x27, 0x27));
    m_scroll->setPalette(pal);
    connect(m_ok, &QAbstractButton::clicked, this, &QWidget::close);
}

void PageWindow::setPage(QWidget *page, int height) {
    page->resize(kPage, height);
    m_scroll->setWidget(page);
    page->setAutoFillBackground(false);
    // Короткий список — окно ниже: пустого места нет
    const int h = qBound(90, height, 400);
    const QPoint o = body().topLeft() + QPoint(kPad, kHeader + 4);
    m_scroll->setGeometry(o.x(), o.y(), kWide - kPad - 8, h);
    const int y = o.y() + h + 18, w = m_ok->sizeHint().width();
    m_ok->setGeometry(o.x() + kWide - 2 * kPad - w, y, w, 28);
    if (m_left) m_left->setGeometry(o.x(), y, m_left->sizeHint().width(), 28);
    setBodyHeight(kHeader + 4 + h + 18 + 28 + 18);
}

void PageWindow::open(int top, bool dark, bool modal) { openCentered(this, top, dark, modal); }
void PageWindow::keyPressEvent(QKeyEvent *e) {
    if (enter(e)) {
        if (auto *b = dynamic_cast<Button *>(focusWidget())) b->click();
        else close();
    } else Dialog::keyPressEvent(e);
}

// ---------------------------------------------------------------- «Что нового»

QString versionDay(const std::string &date) {
    const QDate d = QDate::fromString(QString::fromStdString(date), Qt::ISODate);
    if (!d.isValid()) return {};
    return QLocale(QLocale::Russian).toString(d, d.year() == QDate::currentDate().year() ? QStringLiteral("d MMMM") : QStringLiteral("d MMMM yyyy"));
}

NewsWindow::NewsWindow(QWidget *owner, const std::vector<core::VersionNote> &notes, const core::Version &now, const core::Version &previous)
    : PageWindow(owner, tx("help.news"), tx("news.ok")) {
    auto *page = new NotesPage;
    int y = 0;
    for (const core::VersionNote &n : notes) {
        const QString v = QString::fromStdString(n.version.text());
        auto *name = new Label(v, 15, 600, kText, page);
        name->setGeometry(0, y, name->sizeHint().width(), 22);
        int x = name->width() + 10;
        if (const QString d = versionDay(n.date); !d.isEmpty()) {
            auto *day = new Label(d, 12.5, 400, kGray, page);
            day->setGeometry(x, y + 2, day->sizeHint().width(), 20);
            x += day->width() + 10;
        }
        const QString chip = n.version == now ? tx("news.now") : n.version > previous && n.version < now ? tx("news.fresh") : QString();
        if (!chip.isEmpty()) {
            page->chips << qMakePair(QRectF(x, y + 1, textWidth(chip, inter(12)) + 16, 20), chip);
            m_chips << v + u' ' + chip;
        }
        y += 22 + 7;
        for (const std::string &s : n.lines) {
            auto *l = new Label(QString::fromStdString(s), 13, 400, kText, page);
            l->setWrap(1.45);
            const int w = kPage - 15, h = l->heightForWidth(w);
            l->setGeometry(15, y, w, h);
            page->dots << QPointF(0, y + 7);
            m_lines << l->text();
            y += h + 6;
        }
        y += 14;
    }
    setPage(page, qMax(0, y - 20));
}

// ---------------------------------------------------------------- «Лицензии»

QList<LicenseEntry> licenses() {
    QList<LicenseEntry> r;
    QFile f(QStringLiteral(":/licenses/list.txt"));
    if (!f.open(QIODevice::ReadOnly)) return r;
    QString section;                                           // «# Нейросети»
    for (const QString &line : QString::fromUtf8(f.readAll()).split(u'\n')) {
        if (line.startsWith(u'#')) { section = line.mid(1).trimmed(); continue; }
        const QStringList p = line.trimmed().split(u'|');
        if (p.size() == 4) r << LicenseEntry{p[0].trimmed(), p[1].trimmed(), p[2].trimmed(), p[3].trimmed(), section};
    }
    return r;
}

namespace {
class LicenseRow : public Control {
public:
    LicenseRow(const LicenseEntry &e, QWidget *parent) : Control(parent), m_entry(e) { setAccessibleName(e.name); setToolTip(tx("licenses.open")); setCursor(Qt::PointingHandCursor); setAttribute(Qt::WA_Hover); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        if (underMouse() || hasFocus()) { p.setRenderHint(QPainter::Antialiasing); p.setPen(Qt::NoPen); p.setBrush(QColor(0x34, 0x34, 0x34)); p.drawRoundedRect(QRectF(rect()), 5, 5); }
        const QFont a = inter(13, 600), b = inter(12.5);
        theme::text(p, QRectF(8, 4, width() - 16, 19), Qt::AlignLeft | Qt::AlignVCenter, QFontMetricsF(a).elidedText(m_entry.name, Qt::ElideRight, width() - 16), a, QColor(kText));
        theme::text(p, QRectF(8, 24, width() - 16, 18), Qt::AlignLeft | Qt::AlignVCenter, QFontMetricsF(b).elidedText(m_entry.license + QStringLiteral(" · ") + m_entry.site, Qt::ElideRight, width() - 16), b, QColor(kGray));
    }

private:
    const LicenseEntry m_entry;
};
}  // namespace

LicensesWindow::LicensesWindow(QWidget *owner) : PageWindow(owner, tx("about.licenses"), tx("window.close")) {
    auto *page = new NotesPage;
    auto *head = new Label(tx("licenses.text"), 13, 400, kSoft, page);
    head->setWrap(1.45);
    int y = head->heightForWidth(kPage);
    head->setGeometry(0, 0, kPage, y);
    y += 14;
    QString section;
    for (const LicenseEntry &e : licenses()) {
        if (e.section != section) {
            section = e.section;
            auto *t = new Label(section, 12, 400, kGray, page);
            t->setGeometry(0, y, kPage, 24);
            y += 26;
        }
        auto *r = new LicenseRow(e, page);
        r->setGeometry(0, y, kPage, 46);
        connect(r, &QAbstractButton::clicked, this, [this, file = e.file] { if (onText) onText(file); });
        m_rows << r;
        y += 46 + 4;
    }
    m_left = plain(tx("licenses.texts"), this);
    connect(m_left, &QAbstractButton::clicked, this, [this] { if (onTexts) onTexts(); });
    setPage(page, qMax(0, y - 4));
}

// ---------------------------------------------------------------- «О программе»

AboutWindow::AboutWindow(QWidget *owner, const QString &version) : Dialog(owner, tx("help.about"), 400) {
    const QPoint o = body().topLeft() + QPoint(kPad, kHeader + 4 + 6);
    int y = o.y();
    const auto line = [&](const QString &t, qreal px, int weight, QRgb c, int h) {
        auto *l = new Label(t, px, weight, c, this);
        l->setAlignment(Qt::AlignCenter);
        l->setGeometry(o.x(), y, 360, h);
        y += h;
    };
    line(tx("about.name"), 26, 600, kText, 31);
    y += 4;
    line(tx("about.version").arg(version), 13, 400, kGray, 16);
    y += 14;
    line(QStringLiteral("By Laserbik"), 13, 400, kText, 16);
    m_telegram = new Button(Button::Link, QStringLiteral("Telegram: @laserbik"), {}, this);
    const int w = m_telegram->sizeHint().width();
    m_telegram->setGeometry(o.x() + (360 - w) / 2, y, w, 28);
    y += 28 + 4 + 18;
    m_news = plain(tx("help.news"), this);
    m_licenses = plain(tx("about.licenses"), this);
    m_ok = blue(tx("window.close"), this);
    m_news->setGeometry(o.x(), y, m_news->sizeHint().width(), 28);
    m_licenses->setGeometry(o.x() + m_news->width() + 8, y, m_licenses->sizeHint().width(), 28);
    m_ok->setGeometry(o.x() + 360 - m_ok->sizeHint().width(), y, m_ok->sizeHint().width(), 28);
    setBodyHeight(y + 28 + 18 - body().top());
    connect(m_ok, &QAbstractButton::clicked, this, &QWidget::close);
    const auto go = [this](Button *b, std::function<void()> AboutWindow::*run) { connect(b, &QAbstractButton::clicked, this, [this, run] { if (this->*run) (this->*run)(); }); };
    go(m_news, &AboutWindow::onNews);
    go(m_licenses, &AboutWindow::onLicenses);
    go(m_telegram, &AboutWindow::onTelegram);
}
void AboutWindow::open() { openCentered(this, 250, true, true); }
void AboutWindow::keyPressEvent(QKeyEvent *e) {
    if (enter(e)) {
        if (auto *b = dynamic_cast<Button *>(focusWidget())) b->click();
        else close();
    } else Dialog::keyPressEvent(e);
}

// ---------------------------------------------------------------- несохранённая работа перед обновлением

namespace { constexpr int kWork = 520, kRow = 52, kMaxWork = 6; }

PendingWindow::PendingWindow(QWidget *owner, const QList<PendingWork> &work) : Dialog(owner, tx("update.work.title"), kWork) {
    m_text = new Label(tx("update.work.text"), 13, 400, kSoft, this);
    m_text->setWrap(1.5);
    setWork(work);
}

void PendingWindow::setWork(const QList<PendingWork> &work) {
    for (const auto &l : {m_names, m_times}) for (Label *x : l) x->deleteLater();
    for (const auto &l : {m_restore, m_discard}) for (Button *x : l) { x->hide(); x->deleteLater(); }
    for (const auto &l : {m_names, m_times}) for (Label *x : l) x->hide();
    m_names.clear(); m_times.clear(); m_restore.clear(); m_discard.clear();
    m_work = work.mid(0, kMaxWork);           // остальные покажутся, когда ответят на эти
    for (int i = 0; i < int(m_work.size()); ++i) {
        auto *name = new Label(m_work[i].name, 13, 600, kText, this), *time = new Label(workTime(m_work[i].time, QDateTime::currentDateTime()), 12.5, 400, kGray, this);
        name->setElide(true);
        auto *yes = plain(tx("start.restore"), this), *no = plain(tx("start.discard"), this);
        connect(yes, &QAbstractButton::clicked, this, [this, i] { if (onRestore) onRestore(i); });
        connect(no, &QAbstractButton::clicked, this, [this, i] { if (onDiscard) onDiscard(i); });
        m_names << name; m_times << time; m_restore << yes; m_discard << no;
        for (QWidget *w : std::initializer_list<QWidget *>{name, time, yes, no}) w->show();
    }
    arrange();
}

void PendingWindow::arrange() {
    const QRect b = body();
    const int w = kWork - 2 * kPad, h = m_text->heightForWidth(w);
    m_text->setGeometry(b.left() + kPad, b.top() + kHeader + 4, w, h);
    int y = m_text->geometry().bottom() + 1 + 14;
    for (int i = 0; i < int(m_work.size()); ++i, y += kRow) {
        int x = b.left() + kPad + w - 14;
        for (Button *k : {m_discard[i], m_restore[i]}) { const int n = k->sizeHint().width(); k->setGeometry(x - n, y + 12, n, 28); x -= n + 8; }
        const int left = b.left() + kPad + 14;
        m_names[i]->setGeometry(left, y + 8, x - left - 6, 18);
        m_times[i]->setGeometry(left, y + 27, x - left - 6, 17);
    }
    setBodyHeight(y + 20 - b.top());
    update();
}

void PendingWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    if (m_work.isEmpty()) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF all(body().left() + kPad, m_text->geometry().bottom() + 15, kWork - 2 * kPad, m_work.size() * kRow);
    round(p, all, 8, QColor(0x30, 0x30, 0x30));
    for (int i = 1; i < int(m_work.size()); ++i) p.fillRect(QRectF(all.left(), all.top() + i * kRow - 1, all.width(), 1), QColor(0x3a, 0x3a, 0x3a));
}
void PendingWindow::open() { openCentered(this, 200, true, true); }

// ---------------------------------------------------------------- программа не запускается

int runTroubleWindow(QApplication &app, const QStringList &a) {
    const auto value = [&](const char *n) { const auto i = a.indexOf(QLatin1String(n)); return i > 0 && i + 1 < a.size() ? a[i + 1] : QString(); };
    const QString own = value("--data"), data = own.isEmpty() ? Workspace::defaultData() : own + QStringLiteral("/Data");
    core::Log log(core::fs::path(QDir::toNativeSeparators(data).toStdWString()) / "log");
    core::setLog(&log);
    core::note("window.trouble");
    Updates updates(data);
    ReportSender sender(data);
    const QStringList where = own.isEmpty() ? QStringList() : QStringList{QStringLiteral("--data"), own};
    app.setQuitOnLastWindowClosed(false);

    // Последний отчёт сторожа, если он успел его сложить
    const core::fs::path reports = core::reportsFolder(core::fs::path(QDir::toNativeSeparators(data).toStdWString()));
    const QDir dir(QString::fromStdWString(reports.wstring()));
    const QStringList cases = dir.entryList({QStringLiteral("case-*")}, QDir::Dirs, QDir::Name);
    const QString folder = cases.isEmpty() ? QString() : dir.filePath(cases.last());

    QPointer<Question> ask;
    QPointer<ReportWindow> form;
    bool leaving = false;
    std::function<void()> show;
    const auto quit = [&] { leaving = true; app.quit(); };
    const auto clean = [&](bool) { updates.restart(where + QStringList{QStringLiteral("--clean")}); quit(); };
    QString state;                            // что с обновлением
    bool found = false, wanted = false;       // wanted — «Обновить» уже нажали: скачается — ставим сразу
    const auto update = [&](bool) {
        if (updates.state() == Updates::State::Ready) { updates.restart(where + QStringList{QStringLiteral("--force"), QStringLiteral("--clean")}); return quit(); }
        state = tx("trouble.loading").arg(QString::fromStdString(updates.found().text()));
        found = false;
        wanted = true;
        updates.download();
        show();
    };
    show = [&] {
        if (form || leaving) return;
        if (ask) { ask->onCancel = {}; ask->close(); }
        QList<Question::Answer> answers;
        if (!found) answers << Question::Answer{tx("trouble.clean"), clean};
        else answers << Question::Answer{tx("trouble.clean"), clean} << Question::Answer{tx("trouble.update"), update};
        Question::Extra extra;
        if (!folder.isEmpty()) extra.left = {tx("report.offer"), [&](bool) {
            form = new ReportWindow(nullptr, ReportWindow::Crash, folder, sender);
            form->setRestart(false);
            QObject::connect(form, &Dialog::closed, &app, [&] { form = nullptr; QTimer::singleShot(0, &app, [&] { show(); }); });
            if (ask) { ask->onCancel = {}; ask->close(); }
            form->open();
        }};
        ask = new Question(nullptr, tx("trouble.title"), tx("trouble.text") + (state.isEmpty() ? QString() : QStringLiteral("\n\n") + state), answers, {}, extra);
        ask->onCancel = quit;
        ask->ask();
    };
    const auto say = [&](const QString &s, bool can) { state = s; found = can; show(); };
    QObject::connect(&updates, &Updates::arrived, &app, [&](bool, bool) { if (updates.state() != Updates::State::Loading && updates.canInstall()) say(tx("trouble.found").arg(QString::fromStdString(updates.found().text())), true); });
    QObject::connect(&updates, &Updates::ready, &app, [&] { if (wanted) return update(false); say(tx("trouble.ready").arg(QString::fromStdString(updates.found().text())), true); });
    QObject::connect(&updates, &Updates::latest, &app, [&] { say(tx("trouble.latest"), false); });
    QObject::connect(&updates, &Updates::failed, &app, [&](Updates::Bad b, int code) { wanted = false; say(tx("update.bad").arg(Updates::why(b, code)), false); });
    updates.metered = [] { return true; };    // сама не качает: решает человек
    updates.adopt();
    if (updates.state() == Updates::State::Ready) { state = tx("trouble.ready").arg(QString::fromStdString(updates.found().text())); found = true; }
    show();
    if (!found && updates.canInstall()) updates.check(true);
    const int r = app.exec();
    core::setLog(nullptr);
    return r;
}
