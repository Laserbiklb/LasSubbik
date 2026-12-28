#include "homemove.h"
#include "identity.h"
#include "settings.h"
#include "single.h"
#include "tasklist.h"
#include "updates.h"
#include "library.h"
#include "workspace.h"
#include <QCloseEvent>
#include <QDir>
#include <QProcess>

using namespace theme;

HomeMoveWindow::HomeMoveWindow(Run run) : Dialog(nullptr, tx("home.name"), 420), m_run(std::move(run)) {
    m_percent = new Label(QStringLiteral("…"), 26, 600, kText, this);
    m_bar = new ProgressBar(-1, this);
    m_doing = new Label({}, 12.5, 400, kGray, this);
    m_note = new Label(tx("home.note"), 13, 400, kGray, this);
    m_note->setWrap(1.45);
    m_stop = new Button(Button::Normal, tx("task.stop"), {}, this);
    m_stop->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_stop->setPadding(11, 11);
    connect(m_stop, &QAbstractButton::clicked, this, [this] { m_thread.request_stop(); m_stop->setEnabled(false); });
    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
    arrange();
}
HomeMoveWindow::~HomeMoveWindow() = default;

void HomeMoveWindow::open() {
    openAt({}, false, false);
    m_thread = std::jthread([this](std::stop_token stop) {
        m_out = m_run(stop, [this](std::uint64_t a, std::uint64_t b) { m_all = b; m_done = a; });
        m_ended = true;
    });
    m_timer.start(50);
}

void HomeMoveWindow::tick() {
    const std::uint64_t all = m_all, done = m_done;
    if (all) {
        const double p = std::min(1., double(done) / double(all));
        m_percent->setText(tx("task.percent").arg(core::percent(p)));
        m_bar->setValue(p);
        m_doing->setText(tx("move.doing").arg(sizeText(done, 2), sizeText(all, 2)));
    }
    if (!m_ended) return;
    m_timer.stop();
    if (m_thread.joinable()) m_thread.join();
    if (onEnd) onEnd(m_out);
}

void HomeMoveWindow::arrange() {              // как окно хода задачи (лист WinTaskDl)
    const QRect b = body();
    const int x = b.left() + 20, w = b.width() - 40;
    int y = b.top() + kHeader + 4;
    m_percent->setGeometry(x, y, 150, 34);
    m_bar->setGeometry(x, y + 44, w, 6);
    m_doing->setGeometry(x, y + 59, w, 16);
    const int h = m_note->heightForWidth(w);
    m_note->setGeometry(x, y + 87, w, h);
    y += 87 + h + 18;
    const int s = m_stop->sizeHint().width();
    m_stop->setGeometry(x + w - s, y, s, 28);
    setBodyHeight(y + 28 + 18 - b.top());
}

void HomeMoveWindow::closeEvent(QCloseEvent *e) {
    if (m_ended) return Dialog::closeEvent(e);
    e->ignore();                              // крестик — «Остановить»: файлы сначала вернутся на место
    m_thread.request_stop();
    m_stop->setEnabled(false);
}

int runHomeMove(QApplication &app, const QStringList &a) {
    const auto value = [&](const char *n) { const auto i = a.indexOf(QLatin1String(n)); return i > 0 && i + 1 < a.size() ? a[i + 1] : QString(); };
    const auto native = [](const QString &s) { return core::fs::path(QDir::toNativeSeparators(s).toStdWString()); };
    if (const HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, DWORD(value("--wait").toUInt()))) { WaitForSingleObject(p, 120000); CloseHandle(p); }
    const core::fs::path to = native(value("--move")), root = native(Updates::installed()), from = programHome().settings;
    app.setQuitOnLastWindowClosed(false);
    const auto again = [&] {
        QStringList s{QStringLiteral("--wait"), QString::number(GetCurrentProcessId())};
        if (const QString f = value("--open"); !f.isEmpty()) s << f;
        QProcess::startDetached(app.applicationDirPath() + QStringLiteral("/LasSubbik2Start.exe"), s, QDir::homePath());
    };
    if (to.empty() || root.empty() || programHome().state != core::HomeState::Ready) return again(), 0;
    SingleInstance one(instanceName(QString::fromStdWString(from.wstring())));       // пока переносим, программу вторым щелчком не открыть
    if (!one.first()) return again(), 0;
    HomeMoveWindow w([&](std::stop_token stop, const std::function<void(std::uint64_t, std::uint64_t)> &progress) {
        core::removeTree(from / core::fromUtf8(core::kHomeTemp));
        core::FolderMove::Out r;
        for (int i = 0; i < 5; ++i) {         // сторож закрывается чуть позже программы и держит свои файлы
            r = core::FolderMove::run(from, to, root / core::kHomeMove, [&] { return core::noteHome(LAS_WIDE(LAS_ID), to); }, {}, stop, progress);
            if (r.result != core::FolderMove::Result::Failed || r.error != core::Error::Busy) break;
            Sleep(500);
        }
        return r;
    });
    w.setAttribute(Qt::WA_DeleteOnClose, false);
    one.onCall = [&](const QString &) { w.raise(); w.activateWindow(); };
    w.onEnd = [&](const core::FolderMove::Out &r) {
        using R = core::FolderMove::Result;
        w.hide();
        if (r.result == R::Done || r.result == R::Stopped) { again(); return app.quit(); }
        const QString why = r.result == R::NoSpace ? tx("disk.nospace").arg(QString::fromStdWString(to.wstring()).left(2), sizeText(r.need), sizeText(r.free)) : reasonText(r.error, QString::fromStdWString(to.wstring()));
        auto *q = new Question(nullptr, tx("home.failed"), why + QStringLiteral(" ") + tx("move.stays"), {{tx("ok"), {}}});
        QObject::connect(q, &Dialog::closed, &app, [&] { again(); app.quit(); });
        q->ask();
    };
    w.open();
    one.listen(HWND(w.winId()));
    return app.exec();
}
