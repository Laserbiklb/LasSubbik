#include "reportwindow.h"
#include "block.h"
#include "computer.h"
#include "settings.h"
#include "single.h"
#include "workspace.h"
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QProcess>
#include <QScreen>
#include <QStandardPaths>
#include <QAbstractTextDocumentLayout>
#include <QTextDocument>
#include <shellapi.h>

using namespace theme;

namespace {
constexpr int kW = 480, kPad = 20, kInner = kW - 2 * kPad, kRow = 24;
constexpr QRgb kDialogButton = 0xff3d3d3d, kSoftText = 0xffd2d2d2, kHint = 0xff8e8e8e;
core::fs::path fp(const QString &s) { return core::fs::path(QDir::toNativeSeparators(s).toStdWString()); }

class FileRow : public Control {
public:
    FileRow(const QString &name, const QString &size, QWidget *parent) : Control(parent), m_size(size) { setText(name); setCursor(Qt::PointingHandCursor); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal w = textWidth(m_size, inter(12.5));
        theme::text(p, QRectF(0, 0, width() - w - 12, height()), Qt::AlignLeft | Qt::AlignVCenter, text(), inter(12.5), QColor(down() ? kLinkDown : hot() ? kLinkHover : kLink), true);
        theme::text(p, QRectF(width() - w - 1, 0, w + 1, height()), Qt::AlignRight | Qt::AlignVCenter, m_size, inter(12.5), QColor(kGray));
        if (ring()) focusRing(p, QRectF(rect()).adjusted(3, 3, -3, -3), 4);
    }

private:
    QString m_size;
};
}  // namespace

// ---------------------------------------------------------------- TextArea

TextArea::TextArea(const QString &name, int limit, QWidget *parent) : QPlainTextEdit(parent), m_limit(limit) {
    setViewport(new GrayViewport);
    document()->documentLayout()->setPaintDevice(viewport());  // иначе остаётся прежний, уже удалённый
    setAccessibleName(name);
    setFrameShape(QFrame::NoFrame);
    setTabChangesFocus(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint &p) {
        const bool some = textCursor().hasSelection();
        editMenu(this, viewport()->mapToGlobal(p), {some ? std::function<void()>([this] { cut(); }) : nullptr, some ? std::function<void()>([this] { copy(); }) : nullptr, canPaste() ? std::function<void()>([this] { paste(); }) : nullptr, std::function<void()>([this] { selectAll(); })});
    });
    setFont(inter());
    document()->setDocumentMargin(0);
    QPalette p = palette();
    p.setColor(QPalette::Base, Qt::transparent);
    p.setColor(QPalette::Text, QColor(kText));
    setPalette(p);
    viewport()->setAutoFillBackground(false);
    viewport()->setCursor(Qt::IBeamCursor);
    connect(this, &QPlainTextEdit::textChanged, this, [this] {
        const QString t = toPlainText();
        if (t.size() <= m_limit) return;
        const int at = textCursor().position();
        QSignalBlocker b(this);
        setPlainText(t.left(m_limit));
        QTextCursor c = textCursor();
        c.setPosition(qMin(at, m_limit));
        setTextCursor(c);
    });
}

// ---------------------------------------------------------------- ReportWindow

ReportWindow::ReportWindow(QWidget *owner, Kind kind, const QString &folder, ReportSender &sender, std::function<void()> prepare)
    : Dialog(owner, kind == Crash ? tx("crash.title") : kind == Hang ? tx("hang.title") : tx("report.title"), kW), m_kind(kind), m_folder(std::make_shared<report::CaseFolder>(folder)), m_sender(sender) {
    core::CrashWhere w;
    m_version = core::readCase(fp(folder), w) ? QString::fromStdString(w.app) : QStringLiteral(LAS_VERSION);
    m_lead = new Label(kind == Crash && (!w.id.empty()) ? tx("crash.text") : QString(), 13, 400, kSoftText, this);
    m_what = new Label(tx("report.what"), 13, 400, kText, this);
    m_text = new TextArea(tx("report.what"), report::kText, this);
    m_how = new Label(tx("report.contact"), 13, 400, kText, this);
    m_optional = new Label(tx("report.optional"), 13, 400, kGray, this);
    m_contact = new TextField(tx("report.contact"), this);
    m_contact->setMaxLength(report::kContact);
    m_contact->setPlaceholderText(tx("report.contact.hint"));
    QPalette p = m_contact->palette();
    p.setColor(QPalette::PlaceholderText, QColor(kHint));
    m_contact->setPalette(p);
    m_contact->setText(sender.contact());
    m_with = new Label(tx("report.project"), 13, 400, kText, this);
    m_without = new Label(tx("report.novideo"), 13, 400, kGray, this);
    m_project = new Switch(tx("report.project") + QStringLiteral(" ") + tx("report.novideo"), this);
    m_project->setEnabled(false);
    m_files = new Button(Button::Link, tx("report.files.wait"), QStringLiteral("dn"), this);
    m_files->setIconSize(14);
    m_files->setIconRight();
    m_files->setEnabled(false);
    m_note = new Label({}, 12.5, 400, 0xfff0b429, this);
    m_note->setWrap(1.4);
    m_status = new Label({}, 13, 400, kSoftText, this);
    m_status->setWrap(1.5);
    const auto plain = [&](const QString &t) { auto *b = new Button(Button::Normal, t, {}, this); b->setFill(QColor(kDialogButton)); b->setPadding(11, 11); return b; };
    m_save = plain(tx("report.save"));
    m_save->setEnabled(false);
    m_second = plain(kind == Help ? tx("cancel") : tx("restart"));
    m_send = new Button(Button::Primary, tx("report.send"), {}, this);
    m_send->setFontSize(13, 600);
    if (ReportSender::address().isEmpty()) m_send->setNotReady();

    pickSave = [this](const QString &n) { return QFileDialog::getSaveFileName(this, tx("report.save"), QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/") + n, QStringLiteral("ZIP (*.zip)")); };
    openFile = [](const QString &f) {
        const std::wstring n = QDir::toNativeSeparators(f).toStdWString();
        const bool text = f.endsWith(QStringLiteral(".txt")) || f.endsWith(QStringLiteral(".json"));
        // Дамп и проект открывать нечем или незачем — показываем в папке
        if (text) ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + n + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        else ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + n + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    };
    connect(m_text, &QPlainTextEdit::textChanged, this, [this] { refresh(); });
    connect(m_text, &QPlainTextEdit::cursorPositionChanged, this, [this] { update(); });
    connect(m_project, &QAbstractButton::toggled, this, [this] { refresh(); });
    connect(m_files, &QAbstractButton::clicked, this, [this] { m_opened = !m_opened; refresh(); });
    connect(m_save, &QAbstractButton::clicked, this, [this] { save(); });
    connect(m_send, &QAbstractButton::clicked, this, [this] { send(); });
    connect(m_second, &QAbstractButton::clicked, this, [this] {
        if (m_kind != Help && m_restart) { if (onRestart) onRestart(); }
        close();
    });
    connect(m_contact, &QLineEdit::editingFinished, this, [this] { if (m_contact->text() != m_sender.contact()) m_sender.setContact(m_contact->text()); });

    auto parts = std::make_shared<QList<ReportPart>>();
    report::background(this, [parts, prepare = std::move(prepare), keep = m_folder] { if (prepare) prepare(); *parts = report::scan(keep->path()); }, [this, parts] {
        m_parts = std::move(*parts);
        m_ready = true;
        m_files->setEnabled(true);
        m_save->setEnabled(true);
        m_project->setEnabled(std::any_of(m_parts.begin(), m_parts.end(), [](const ReportPart &x) { return x.kind == ReportPart::Project; }));
        refresh();
    });
    refresh();
}

void ReportWindow::open() {
    if (QWidget *o = parentWidget()) {
        const QSize b = body().size();
        openAt({(o->width() - b.width()) / 2, qBound(0, qRound(o->height() * 172 / 768.), qMax(0, o->height() - b.height()))}, true, true);
    } else
        openAt({}, false, false);
    m_text->setFocus(Qt::OtherFocusReason);
}

ReportText ReportWindow::texts() const {
    return {m_kind == Crash ? tx("report.kind.crash") : m_kind == Hang ? tx("report.kind.hang") : tx("report.kind.help"), m_version, m_contact->text().trimmed(), m_text->text().trimmed()};
}

void ReportWindow::refresh() {
    if (m_ready) {
        m_fit = report::fit(m_parts, m_project->isChecked());
        m_files->setText(tx("report.files").arg(report::filesText(int(m_fit.keep.size()) + 1), report::sizeText(m_fit.bytes)));
        QStringList n;
        if (m_fit.noProject) n << tx("report.no.project");
        if (m_fit.noDump) n << tx("report.no.dump");
        if (m_fit.lessLog) n << tx("report.less.log");
        m_note->setText(n.isEmpty() ? QString() : tx("report.limit") + QStringLiteral(" ") + n.join(u' '));
    }
    // Из «Справки» без слов отчёт бесполезен; после падения поле можно оставить пустым
    if (!ReportSender::address().isEmpty()) m_send->setEnabled(m_ready && !m_done && (m_kind != Help || !m_text->text().trimmed().isEmpty()));
    qDeleteAll(m_rows);
    m_rows.clear();
    if (m_opened && !m_done) {
        for (const int i : m_fit.keep) {
            const ReportPart &x = m_parts[i];
            auto *r = new FileRow(x.name, report::sizeText(x.packed.size()), this);
            connect(r, &QAbstractButton::clicked, this, [this, f = x.path] { openFile(f); });
            m_rows << r;
        }
    }
    arrange();
}

void ReportWindow::arrange() {
    const QPoint o = body().topLeft() + QPoint(kPad, 0);
    int y = kHeader + 4;
    const auto line = [&](Label *l, int gap) { l->setGeometry(o.x(), o.y() + y, l->sizeHint().width(), 17); y += 17 + gap; };
    const bool form = !m_done;
    for (QWidget *w : std::initializer_list<QWidget *>{m_what, m_text, m_how, m_optional, m_contact, m_with, m_without, m_project, m_files}) w->setVisible(form);
    m_send->setVisible(form);
    m_status->setVisible(!form);
    m_lead->setVisible(form && !m_lead->text().isEmpty());
    if (form) {
        if (!m_lead->text().isEmpty()) { m_lead->setGeometry(o.x(), o.y() + y, kInner, 18); y += 18 + 14; }
        m_top = y;
        line(m_what, 6);
        m_text->setGeometry(o.x() + 12, o.y() + y + 9, kInner - 24 + 8, 84 - 18);
        y += 84 + 14;
        line(m_how, 0);
        m_optional->setGeometry(m_how->geometry().right() + 4, m_how->y(), m_optional->sizeHint().width(), 17);
        y += 6;
        m_contact->setGeometry(o.x(), o.y() + y, kInner, 28);
        y += 28 + 14;
        line(m_with, 0);
        m_without->setGeometry(m_with->geometry().right() + 4, m_with->y(), m_without->sizeHint().width(), 17);
        m_project->setGeometry(o.x() + kInner - 26, m_with->y() + (17 - 16) / 2, 26, 16);
        y += 4;
        m_files->setPadding(0, 0);
        m_files->setGap(5);
        m_files->setGeometry(o.x(), o.y() + y, m_files->sizeHint().width(), 28);
        y += 28;
        for (QWidget *r : m_rows) { r->setGeometry(o.x(), o.y() + y, kInner, kRow); r->show(); y += kRow; }
        const bool note = !m_note->text().isEmpty();
        m_note->setVisible(note);
        if (note) { const int h = m_note->heightForWidth(kInner); m_note->setGeometry(o.x(), o.y() + y + 4, kInner, h); y += h + 4; }
    } else {
        m_note->hide();
        const int h = m_status->heightForWidth(kInner);
        m_status->setGeometry(o.x(), o.y() + y, kInner, h);
        y += h;
    }
    y += 18;
    m_save->setGeometry(o.x(), o.y() + y, m_save->sizeHint().width(), 28);
    int x = o.x() + kInner;
    if (form) { const int w = m_send->sizeHint().width(); m_send->setGeometry(x -= w, o.y() + y, w, 28); x -= 8; }
    const int w = m_second->sizeHint().width();
    m_second->setGeometry(x - w, o.y() + y, w, 28);
    setBodyHeight(y + 28 + 18);
    update();
}

void ReportWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    if (m_done) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF box(body().left() + kPad, body().top() + m_top + 23, kInner, 84);
    round(p, box, 6, QColor(kTop));
    if (m_text->hasFocus()) innerLine(p, box, 6, 1.5, QColor(kAccent));
}

void ReportWindow::setRestart(bool on) {
    if (m_kind == Help || m_restart == on) return;
    m_restart = on;
    m_second->setText(on ? tx("restart") : tx("window.close"));
    arrange();
}

void ReportWindow::save() {
    const QString to = pickSave(report::fileName(m_version));
    if (to.isEmpty()) return;
    m_save->setEnabled(false);
    auto e = std::make_shared<core::Error>();
    report::background(this, [e, to, t = texts(), f = m_fit, parts = m_parts] { const QByteArray z = report::zip(parts, f, t); *e = core::writeFile(fp(to), std::string_view(z.constData(), size_t(z.size()))); }, [this, e, to] {
        m_save->setEnabled(true);
        if (*e != core::Error::None) return finish(tx("report.save.failed") + QStringLiteral(" ") + reasonText(*e, to), true);
        finish(tx("report.saved").arg(QFileInfo(to).fileName()), false);
    });
}

void ReportWindow::finish(const QString &s, bool canSave) {
    m_status->setText(s);
    m_done = true;
    m_save->setVisible(canSave);
    m_second->setText(m_kind != Help && m_restart ? tx("restart") : tx("window.close"));
    refresh();
}

void ReportWindow::send() {
    if (m_contact->text() != m_sender.contact()) m_sender.setContact(m_contact->text());
    finish(tx("report.sending"), false);
    auto b = std::make_shared<QByteArray>();
    report::background(this, [b, t = texts(), f = m_fit, parts = m_parts] { *b = report::body(report::zip(parts, f, t), t); }, [this, b] {
        QPointer<ReportWindow> me = this;
        m_sender.send(*b, [me](ReportSender::Result r, const QString &why) {
            if (!me) return;
            const QString s = r == ReportSender::Sent ? tx("report.sent") : r == ReportSender::Offline ? tx("report.later") : tx("report.failed").arg(why);
            if (me->m_kind == Help && me->onResult && r != ReportSender::Refused) { me->onResult(r, why, {}); me->close(); return; }
            me->finish(s, r == ReportSender::Refused);
        });
    });
}

// ---------------------------------------------------------------- ComputerWindow

ComputerWindow::ComputerWindow(QWidget *owner, const QString &display, const QString &data) : Dialog(owner, tx("help.computer"), kW) {
    m_text = new Label({}, 13, 400, kSoftText, this);
    m_text->setWrap(1.6);
    m_copy = new Button(Button::Normal, tx("copy"), {}, this);
    m_copy->setFill(QColor(kDialogButton));
    m_copy->setPadding(11, 11);
    m_copy->setEnabled(false);
    m_close = new Button(Button::Primary, tx("window.close"), {}, this);
    m_close->setFontSize(13, 600);
    connect(m_close, &QAbstractButton::clicked, this, &QWidget::close);
    connect(m_copy, &QAbstractButton::clicked, this, [this] { QApplication::clipboard()->setText(m_text->text()); m_copy->setText(tx("copied")); m_copy->resize(m_copy->sizeHint()); });
    const auto place = [this] {
        const QPoint o = body().topLeft() + QPoint(kPad, kHeader + 4);
        const int h = qMax(200, m_text->heightForWidth(kInner));
        m_text->setGeometry(o.x(), o.y(), kInner, h);
        const int c = m_close->sizeHint().width();
        m_copy->setGeometry(o.x(), o.y() + h + 18, m_copy->sizeHint().width(), 28);
        m_close->setGeometry(o.x() + kInner - c, o.y() + h + 18, c, 28);
        setBodyHeight(kHeader + 4 + h + 18 + 28 + 18);
    };
    place();
    auto t = std::make_shared<QString>();
    report::background(this, [t, display, data] { *t = computerText(display, data).trimmed(); }, [this, t, place] { m_text->setText(*t); m_copy->setEnabled(true); place(); });
}
void ComputerWindow::open() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * 172 / 768.), qMax(0, o.height() - b.height()))}, true, true);
}

// ---------------------------------------------------------------- отдельный запуск от сторожа

int runCrashWindow(QApplication &app, const QStringList &a) {
    const auto value = [&](const char *n) { const auto i = a.indexOf(QLatin1String(n)); return i > 0 && i + 1 < a.size() ? a[i + 1] : QString(); };
    const bool hang = a.contains(QStringLiteral("--hang"));
    const QString folder = QDir::fromNativeSeparators(value(hang ? "--hang" : "--crash")), own = value("--data");
    core::CrashWhere w;
    if (!core::readCase(fp(folder), w)) return 0;
    const QString data = QDir::fromNativeSeparators(QString::fromStdWString(w.data.wstring()));
    core::Log log(fp(data) / "log");
    core::setLog(&log);
    core::note(hang ? core::Word("window.hang") : core::Word("window.crash"));
    ReportSender sender(data);
    GuardMap map(value("--block").toStdWString(), false);
    GuardBlock *b = hang ? map.get() : nullptr;
    if (hang && !b) return 0;
    const std::uint64_t beat = b ? b->beat.load() : 0;
    const auto revived = [&] { return b && b->beat != beat; };
    const HANDLE process = b ? OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, b->pid) : nullptr;
    // Программа закрылась, пока окно открывалось: спрашивать уже не о чем, а само окно об этом не узнало бы никогда
    if (hang && !process) return 0;

    const auto restart = [&] {
        if (process && !revived()) { TerminateProcess(process, core::kExitRestart); WaitForSingleObject(process, 10000); }
        QStringList args;
        if (!own.isEmpty()) args << QStringLiteral("--data") << own;
        if (!w.id.empty()) args << QStringLiteral("--resume") << QString::fromStdString(w.id);
        if (!w.project.empty()) args << QStringLiteral("--project") << QString::fromStdWString(w.project.wstring());
        AllowSetForegroundWindow(ASFW_ANY);
        QProcess::startDetached(QApplication::applicationFilePath(), args);
    };
    app.setQuitOnLastWindowClosed(true);
    QPointer<ReportWindow> form;
    const auto report = [&](ReportWindow::Kind k) {
        form = new ReportWindow(nullptr, k, folder, sender);
        form->onRestart = restart;
        form->open();
    };
    QPointer<Question> ask;
    int answer = int(kHangWait);                  // крестик — то же, что «Подождать»
    if (hang) {
        const int render = b->render;
        const QString text = render >= 0 ? tx("hang.render").arg(render) : tx("hang.text");
        ask = new Question(nullptr, tx("hang.title"), text, {{tx("restart"), [&](bool) { answer = 0; restart(); app.exit(0); }}, {tx("hang.wait"), {}}}, {},
                           {{}, {tx("report.offer"), [&](bool) { answer = 0; report(ReportWindow::Hang); ask->close(); }}});
        ask->ask();
    } else
        report(ReportWindow::Crash);

    QTimer t;
    const std::wstring mutex = L"Local\\" + instanceName(own.isEmpty() ? Settings::defaultFolder() : own).toStdWString();
    QObject::connect(&t, &QTimer::timeout, [&] {
        if (hang) {
            const bool over = revived() || WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
            if (over && ask) { answer = 0; ask->close(); }  // ожила — окно больше не нужно
            if (form) form->setRestart(!over);
        } else if (form) {
            const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, mutex.c_str());
            if (m) CloseHandle(m);
            form->setRestart(!m);                 // программу уже запустили ярлыком
        }
    });
    t.start(300);
    const int r = app.exec();
    if (process) CloseHandle(process);
    return r ? r : answer;
}
