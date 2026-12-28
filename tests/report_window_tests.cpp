// Окна неполадок и отправка: приёмник вместо посредника, настоящая программа падает и зависает.
// Идёт третьей частью window_tests, на своём невидимом рабочем столе.
#include <winsock2.h>
#include <ws2tcpip.h>
#include "identity.h"
#include "app.h"
#include "crash.h"
#include "block.h"
#include "mainwindow.h"
#include <QClipboard>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <cstdio>
#include <tlhelp32.h>
#include <dbghelp.h>

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); std::fflush(stdout); } } while (0)
static QString shots;
static void save(QWidget &w, const char *name) { if (!shots.isEmpty()) { w.grab(); QCoreApplication::processEvents(); w.grab().save(shots + "/" + name + ".png"); } }
template <class F> static bool until(F f, int ms = 15000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(20); } return true; }
static QByteArray bytes(const QString &p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }
static core::fs::path fp(const QString &s) { return core::fs::path(QDir::toNativeSeparators(s).toStdWString()); }

// Приёмник отчётов на этом компьютере
class Receiver {
public:
    Receiver() {
        WSADATA d;
        WSAStartup(MAKEWORD(2, 2), &d);
        m_s = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(m_s, reinterpret_cast<sockaddr *>(&a), sizeof a);
        int n = sizeof a;
        getsockname(m_s, reinterpret_cast<sockaddr *>(&a), &n);
        port = ntohs(a.sin_port);
        listen(m_s, 5);
        m_t = std::thread([this] { for (SOCKET c; (c = accept(m_s, nullptr, nullptr)) != INVALID_SOCKET;) { serve(c); closesocket(c); } });
    }
    ~Receiver() { closesocket(m_s); m_t.join(); }
    int port = 0;
    std::atomic<int> code{200}, got{0}, delay{0};
    std::atomic<bool> cut{false};                 // оборвать связь на середине
    QByteArray head, body;

private:
    void serve(SOCKET c) {
        QByteArray d;
        std::vector<char> b(1 << 16);
        qsizetype end = -1, need = -1;
        while (need < 0 || d.size() < need) {
            const int n = recv(c, b.data(), int(b.size()), 0);
            if (n <= 0) return;
            d.append(b.data(), n);
            if (end < 0 && (end = d.indexOf("\r\n\r\n")) >= 0) {
                const auto i = d.toLower().indexOf("content-length:");
                need = end + 4 + d.mid(i + 15, d.indexOf('\r', i) - i - 15).trimmed().toLongLong();
            }
            if (cut && d.size() > 500) { linger l{1, 0}; setsockopt(c, SOL_SOCKET, SO_LINGER, reinterpret_cast<char *>(&l), sizeof l); return; }
        }
        Sleep(DWORD(delay.load()));
        head = d.left(end);
        body = d.mid(end + 4);
        const QByteArray r = "HTTP/1.1 " + QByteArray::number(code) + " X\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
        ++got;
        ::send(c, r.constData(), int(r.size()), 0);
        shutdown(c, SD_SEND);
        while (recv(c, b.data(), int(b.size()), 0) > 0) {}
    }
    SOCKET m_s;
    std::thread m_t;
};

static QByteArray zipOf(const QByteArray &body) { const auto a = body.indexOf("PK\3\4"), b = body.lastIndexOf("\r\n--"); return body.mid(a, b - a); }
// Архив открывает обычный распаковщик Windows
static QMap<QString, QByteArray> unzip(const QByteArray &z) {
    QTemporaryDir d;
    QFile f(d.filePath("a.zip"));
    CHECK(f.open(QIODevice::WriteOnly));
    f.write(z);
    f.close();
    QDir(d.path()).mkdir("out");
    QProcess p;
    p.start("C:/Windows/System32/tar.exe", {"-xf", d.filePath("a.zip"), "-C", d.filePath("out")});
    p.waitForFinished();
    if (p.exitCode()) {   // на нерусской Windows tar не создаёт файлы с русскими именами, а Проводник и .NET — создают
        QDir(d.filePath("out")).removeRecursively();
        p.start("powershell.exe", {"-NoProfile", "-Command", QString("Add-Type -AssemblyName System.IO.Compression.FileSystem; [IO.Compression.ZipFile]::ExtractToDirectory('%1', '%2')").arg(d.filePath("a.zip"), d.filePath("out"))});
        p.waitForFinished();
    }
    CHECK(p.exitCode() == 0);
    QMap<QString, QByteArray> r;
    QDirIterator it(d.filePath("out"), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) { const QString n = it.next(); r[n.mid(d.filePath("out").size() + 1)] = bytes(n); }
    return r;
}

static void pure() {
    auto part = [](ReportPart::Kind k, const char *n, qint64 size) { ReportPart p; p.kind = k; p.name = n; p.packed = QByteArray(size, 'x'); p.size = size; return p; };
    const qint64 m = 1 << 20;
    const QList<ReportPart> all{part(ReportPart::Text, "a", 1000), part(ReportPart::Log, "l1", 20 * m), part(ReportPart::Log, "l2", 20 * m), part(ReportPart::Dump, "d", 12 * m), part(ReportPart::Project, "p1", 30 * m), part(ReportPart::Project, "p2", 10)};
    ReportFit f = report::fit(all, false);
    CHECK(f.noDump && !f.noProject && !f.lessLog && f.keep == QList<int>({0, 1, 2}));
    f = report::fit(all, true);
    CHECK(f.noProject && f.noDump && !f.lessLog && f.keep == QList<int>({0, 1, 2}) && f.bytes <= report::kLimit);
    f = report::fit(all, true, 25 * m);
    CHECK(f.lessLog && f.keep == QList<int>({0, 2}));            // уходит начало журнала, конец остаётся
    f = report::fit(all, true, 200 * m);
    CHECK(f.keep.size() == 6 && !f.noProject && !f.noDump);
    f = report::fit(all, true, 82 * m);
    CHECK(f.noProject && !f.noDump && f.keep == QList<int>({0, 1, 2, 3}));  // часть проекта не уходит

    ReportText t{"падение", "2.0.0", QString(100, u'я'), QString(2000, u'ы')};
    CHECK(report::message(t).size() == 1000 && report::message(t).startsWith("Связаться: "));
    t.contact.clear();
    t.text = "коротко";
    CHECK(report::message(t) == "LasSubbik 2.0.0, падение\n\nкоротко");
    t.text = QString(978, u'a') + QString::fromUtf8("🙂🙂🙂");
    CHECK(!report::message(t).chopped(1).back().isHighSurrogate());
    CHECK(report::filesText(1) == "1 файл" && report::filesText(3) == "3 файла" && report::filesText(11) == "11 файлов" && report::filesText(22) == "22 файла" && report::filesText(25) == "25 файлов");
    CHECK(report::sizeText(240 * 1024) == "240 КБ" && report::sizeText(1) == "1 КБ" && report::sizeText(12 * m + m / 2) == "12,5 МБ");
}

static void type(QWidget *w, const QString &s) { w->setFocus(); QTest::keyClicks(w, s); }

static void helpReport(MainWindow &w, Receiver &net, const QString &root) {
    // Проект с несохранённой правкой
    const QString file = root + "/Свадьба Анны.lsub";
    w.workspace().pickSave = [&](const QString &) { return file; };
    w.workspace().edit(core::withFps(w.workspace().project(), 25, 1), "Проверка");
    w.workspace().save();
    CHECK(until([&] { return QFile::exists(file) && !w.workspace().session().dirty(); }));
    w.workspace().edit(core::withFps(w.workspace().project(), 50, 1), "Проверка 2");

    CHECK(w.commands().trigger("report"));
    ReportWindow *r = w.reportWindow();
    CHECK(r && r->isVisible());
    if (!r) return;
    CHECK(until([&] { return r->ready(); }));
    QTest::qWait(50);
    CHECK(!r->sendButton()->isEnabled() && r->saveButton()->isEnabled() && r->projectSwitch()->isEnabled() && !r->projectSwitch()->isChecked());
    save(*r, "report-empty");
    type(r->textField()->viewport() ? static_cast<QWidget *>(r->textField()) : r, "Tanul masku");
    r->textField()->setPlainText("Тянул маску, и программа закрылась");
    CHECK(r->sendButton()->isEnabled());
    r->textField()->setPlainText(QString(2500, u'я'));
    CHECK(r->textField()->text().size() == 2000);
    r->textField()->setPlainText("Тянул маску, и программа закрылась");
    QTest::qWait(30);
    r->textField()->clearFocus();
    save(*r, "report");
    const auto before = r->fitted().keep.size();
    const QString text = r->filesButton()->text();
    QTest::mouseClick(r->projectSwitch(), Qt::LeftButton);
    CHECK(r->fitted().keep.size() == before + 1 && r->filesButton()->text() != text && r->filesButton()->text().startsWith("Что отправится: "));
    QTest::mouseClick(r->filesButton(), Qt::LeftButton);
    CHECK(r->rows().size() == r->fitted().keep.size());
    QStringList opened;
    r->openFile = [&](const QString &f) { opened << f; };
    for (QWidget *x : r->rows()) QTest::mouseClick(x, Qt::LeftButton);
    CHECK(opened.size() == r->rows().size());
    for (const QString &f : opened) CHECK(QFile::exists(f));
    type(r->contactField(), "@friend");
    save(*r, "report-files");
    for (QWidget *c : r->findChildren<QWidget *>(Qt::FindDirectChildrenOnly)) if (c->isVisible()) CHECK(r->body().contains(c->geometry()));

    // Отправка: ушло то, что показано
    net.code = 200;
    QTest::mouseClick(r->sendButton(), Qt::LeftButton);
    CHECK(until([&] { return !w.reportWindow() && net.got == 1; }));
    CHECK(until([&] { return !w.messages().toastWindows().isEmpty(); }));
    save(*w.messages().toastWindows().value(0), "report-toast");
    CHECK(net.head.contains("X-LasSubbik-Report: 1") && net.head.contains("multipart/form-data; boundary="));
    CHECK(net.body.contains(QString("Связаться: @friend\nLasSubbik " LAS_VERSION ", из «Справки»\n\nТянул маску").toUtf8()));
    const auto in = unzip(zipOf(net.body));
    CHECK(in.value("Сообщение.txt").contains(QString("Тянул маску, и программа закрылась").toUtf8()));
    CHECK(in.value("Компьютер.txt").contains("Windows") && in.contains("Настройки.json") && in.contains("Проект/Свадьба Анны.lsub"));
    QByteArray everything;
    for (auto i = in.begin(); i != in.end(); ++i) if (!i.key().startsWith("Проект") && i.key() != "Сообщение.txt") everything += i.value();
    for (const QString &bad : {qEnvironmentVariable("USERNAME"), QStringLiteral("Свадьба"), QStringLiteral("groq-secret-1"), QStringLiteral("\\Users\\"), QStringLiteral("/Users/")}) CHECK(!everything.contains(bad.toUtf8()));
    CHECK(everything.contains("do action=report") && everything.contains("project.save ms="));
    {   // Проект — как на экране, с несохранённым
        QFile p(root + "/из отчёта.lsub");
        CHECK(p.open(QIODevice::WriteOnly));
        p.write(in.value("Проект/Свадьба Анны.lsub"));
        p.close();
        const core::Loaded l = core::loadProject(fp(p.fileName()));
        CHECK(l.error == core::Error::None && l.state.project.settings()->fpsNum == 50);
    }
    CHECK(until([&] { return QDir(root + "/set/Data/reports").entryList({"manual-*"}, QDir::Dirs).isEmpty(); }));  // копия убрана

    // Контакт запомнился; интернета нет — отчёт ждёт и уходит сам
    net.cut = true;
    w.openReport();
    r = w.reportWindow();
    CHECK(until([&] { return r->ready(); }) && r->contactField()->text() == "@friend");
    r->textField()->setPlainText("второй");
    QTest::mouseClick(r->sendButton(), Qt::LeftButton);
    CHECK(until([&] { return !w.reportWindow(); }));
    CHECK(w.reports().waiting().size() == 1 && net.got == 1);
    CHECK(until([&] { return w.messages().center().visible().size() > 0; }));
    net.cut = false;
    // Через 3 секунды после запуска программа шлёт и сама: кто бы ни отправил, отчёт уходит один раз
    CHECK(until([&] { w.reports().flush({}); return w.reports().waiting().isEmpty(); }) && net.got == 2 && net.body.contains("второй"));

    // Посредник не принял: причина и «Сохранить в файл…»
    net.code = 429;
    w.openReport();
    r = w.reportWindow();
    CHECK(until([&] { return r->ready(); }));
    r->textField()->setPlainText("третий");
    QTest::mouseClick(r->sendButton(), Qt::LeftButton);
    CHECK(until([&] { return r->status().startsWith("Не получилось отправить: "); }));
    CHECK(w.reports().waiting().isEmpty() && r->saveButton()->isVisible() && r->saveButton()->isEnabled());
    save(*r, "report-refused");
    const QString to = root + "/отчёт.zip";
    r->pickSave = [&](const QString &n) { CHECK(n.startsWith("LasSubbik " LAS_VERSION " ") && n.endsWith(".zip")); return to; };
    QTest::mouseClick(r->saveButton(), Qt::LeftButton);
    CHECK(until([&] { return r->status().startsWith("Отчёт сохранён"); }) && unzip(bytes(to)).value("Сообщение.txt").contains("третий"));
    QTest::mouseClick(r->secondButton(), Qt::LeftButton);
    CHECK(until([&] { return !w.reportWindow(); }));
    net.code = 200;
}

static void queue(const QString &root, Receiver &net) {
    const QString data = root + "/очередь";
    ReportSender s(data);
    qint64 now = 1800000000000;
    s.clock = [&] { return ++now; };
    net.cut = true;
    int done = 0;
    for (int i = 0; i < 7; ++i) { s.send(QByteArray(5000, char('a' + i)), [&](ReportSender::Result r, const QString &) { CHECK(r == ReportSender::Offline); ++done; }); CHECK(until([&] { return done == i + 1; })); }
    QStringList left = s.waiting();
    CHECK(left.size() == 5 && bytes(left.first()).startsWith("c"));        // самые старые убраны
    now += 15ll * 86400000;
    net.cut = false;
    int sent = -1;
    s.flush([&](int n) { sent = n; });
    CHECK(until([&] { return sent == 0; }) && s.waiting().isEmpty());       // старше 14 дней не уходят
    // Программу закрыли, пока отчёт отправлялся
    net.delay = 3000;
    QElapsedTimer t;
    {
        ReportSender x(data);
        x.clock = s.clock;
        x.send(QByteArray(100000, 'z'), {});
        QTest::qWait(400);
        t.start();
    }
    CHECK(t.elapsed() < 1000 && s.waiting().size() == 1);
    net.delay = 0;
    // Большой отчёт: 48 МБ
    sent = -1;
    s.flush([&](int n) { sent = n; });
    CHECK(until([&] { return sent == 1; }));
    t.start();
    bool ok = false;
    s.send(QByteArray(48 << 20, 'q'), [&](ReportSender::Result r, const QString &) { ok = r == ReportSender::Sent; });
    const qint64 call = t.elapsed();
    CHECK(until([&] { return ok; }) && net.body.size() == 48 << 20);
    std::printf("Отчёт 48 МБ: окно занято %lld мс, отправка %lld мс\n", call, t.elapsed());
    CHECK(call < 50);
}

static void slow(App &a) {
    struct Stall : QObject { bool event(QEvent *e) override { if (e->type() == QEvent::User) Sleep(120); if (e->type() == QEvent::Type(QEvent::User + 1)) { MSG m; const ULONGLONG t = GetTickCount64(); while (GetTickCount64() - t < 150) { MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT); while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m); } } return true; } } s;
    double worst = 0;
    int n = 0;
    a.onSlow = [&](double ms, const char *) { worst = qMax(worst, ms); ++n; };
    QCoreApplication::postEvent(&s, new QEvent(QEvent::User));
    QTest::qWait(300);
    CHECK(n == 1 && worst > 110 && worst < 400);
    // Цикл Windows внутри события (перетаскивание окна, «Открыть файл») — не задержка
    n = 0;
    QTimer tick;
    tick.start(10);
    QCoreApplication::postEvent(&s, new QEvent(QEvent::Type(QEvent::User + 1)));
    QTest::qWait(400);
    CHECK(n == 0);
    a.onSlow = {};
}

static void help(MainWindow &w) {
    CHECK(w.commands().trigger("settings") && w.settingsWindow()->general() && w.settingsWindow()->general()->isVisible());  // «Файл → Настройки…»
    w.settingsWindow()->close();
    QTest::qWait(50);
    w.openSettings(SettingsWindow::Frame);
    SettingsWindow *s = w.settingsWindow();
    QTest::mouseClick(s->helpRow(), Qt::LeftButton);
    CHECK(s->help()->isVisible() && !s->sizeBox()->isVisible());
    QTest::qWait(50);
    s->setFocus();
    save(*s, "help");
    QString folder;
    w.showFolder = [&](const QString &f) { folder = f; };
    QTest::mouseClick(s->help()->folderButton(), Qt::LeftButton);
    CHECK(folder.endsWith("/Data/log"));
    QTest::mouseClick(s->help()->computerButton(), Qt::LeftButton);
    CHECK(w.computerWindow() && until([&] { return w.computerWindow()->text().contains("Память: "); }));
    QTest::qWait(50);
    save(*w.computerWindow(), "computer");
    std::printf("%s\n", qPrintable(w.computerWindow()->text()));
    QTest::mouseClick(w.computerWindow()->copyButton(), Qt::LeftButton);
    w.computerWindow()->close();
    QTest::mouseClick(s->help()->reportButton(), Qt::LeftButton);
    CHECK(w.reportWindow() && w.reportWindow()->isVisible());
    w.reportWindow()->close();
    QTest::mouseClick(s->frameRow(), Qt::LeftButton);
    CHECK(!s->help()->isVisible() && s->sizeBox()->isVisible());
    s->close();
    QTest::qWait(50);
}

static void errorWindow(MainWindow &w, const QString &root) {
    w.workspace().pickSave = [&](const QString &) { return root + "/нет такой папки/a.lsub"; };
    w.workspace().saveAs();
    CHECK(until([&] { return w.workspace().question() != nullptr; }));
    Question *q = w.workspace().question();
    CHECK(q && q->leftButton() && q->moreButton() && q->buttons().size() == 3);
    if (!q) return;
    QTest::qWait(50);
    save(*q, "error");
    const int h = q->height();
    QTest::mouseClick(q->moreButton(), Qt::LeftButton);
    CHECK(q->height() > h && q->copyButton()->isVisible());
    save(*q, "error-more");
    QTest::mouseClick(q->leftButton(), Qt::LeftButton);
    CHECK(w.reportWindow() && w.reportWindow()->isVisible() && q->isVisible());
    w.reportWindow()->close();
    QTest::qWait(50);
    q->close();
    QTest::qWait(50);
}

// ---------------------------------------------------------------- настоящая программа

struct Found { DWORD pid; const char *title; HWND h; };
static HWND windowOf(DWORD pid, const QString &title) {
    struct Ask { DWORD pid; std::wstring t; HWND h; } a{pid, title.toStdWString(), nullptr};
    EnumDesktopWindows(GetThreadDesktop(GetCurrentThreadId()), [](HWND h, LPARAM p) -> BOOL {
        auto *a = reinterpret_cast<Ask *>(p);
        DWORD pid = 0;
        wchar_t t[256];
        GetWindowThreadProcessId(h, &pid);
        GetWindowTextW(h, t, 256);
        if (IsWindowVisible(h) && (!a->pid || pid == a->pid) && std::wstring(t).find(a->t) != std::wstring::npos) a->h = h;
        return !a->h;
    }, LPARAM(&a));
    return a.h;
}
static DWORD pidOf(HWND h) { DWORD p = 0; GetWindowThreadProcessId(h, &p); return p; }
// Окно не закрылось: где стоят потоки его программы. Без этого редкий сбой в облаке не понять
static void whereStuck(HWND h) {
    const DWORD pid = pidOf(h);
    const HANDLE p = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!p) { std::printf("   окна нет\n"); return; }
    std::printf("   процесс %lu, окно отвечает: %d\n", pid, SendMessageTimeoutW(h, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 1000, nullptr) != 0);
    SymInitialize(p, nullptr, TRUE);
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 e{sizeof e};
    for (BOOL more = Thread32First(all, &e); more; more = Thread32Next(all, &e)) {
        if (e.th32OwnerProcessID != pid) continue;
        const HANDLE t = OpenThread(THREAD_ALL_ACCESS, FALSE, e.th32ThreadID);
        if (!t) continue;
        const DWORD before = SuspendThread(t);
        std::printf("   поток %lu, остановлен раньше: %lu\n", e.th32ThreadID, before);
        CONTEXT c{};
        c.ContextFlags = CONTEXT_FULL;
        STACKFRAME64 f{};
        if (GetThreadContext(t, &c)) {
            f.AddrPC = {c.Rip, 0, AddrModeFlat};
            f.AddrStack = {c.Rsp, 0, AddrModeFlat};
            f.AddrFrame = {c.Rbp, 0, AddrModeFlat};
            for (int n = 0; n < 30 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, p, t, &f, &c, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr); ++n) {
                alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256]{};
                auto *s = reinterpret_cast<SYMBOL_INFO *>(buf);
                s->SizeOfStruct = sizeof(SYMBOL_INFO);
                s->MaxNameLen = 255;
                IMAGEHLP_MODULE64 m{sizeof m};
                SymGetModuleInfo64(p, f.AddrPC.Offset, &m);
                std::printf("      %s!%s\n", m.ModuleName, SymFromAddr(p, f.AddrPC.Offset, nullptr, s) ? s->Name : "?");
            }
        }
        ResumeThread(t);
        CloseHandle(t);
    }
    CloseHandle(all);
    SymCleanup(p);
    CloseHandle(p);
}
static void clickAt(HWND h, const QPoint &p, double k) {
    const LPARAM l = MAKELPARAM(int(p.x() * k), int(p.y() * k));
    PostMessageW(h, WM_MOUSEMOVE, 0, l);
    PostMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, l);
    PostMessageW(h, WM_LBUTTONUP, 0, l);
}
static QPoint center(QWidget *b, QWidget *w) { return b->mapTo(w, b->rect().center()); }

static void program(const QString &root) {
    const QString exe = QCoreApplication::applicationDirPath() + "/LasSubbik2.exe", set = root + "/прога", file = root + "/клип.lsub";
    const double k = qApp->primaryScreen()->devicePixelRatio();
    // Проект с правкой, которую программа не успела сохранить
    {
        core::Session s(fp(set + "/Data"), "2.0.0", 100, [](std::function<void()>) {});
        core::Meta m;
        m.project = core::Id::make();
        m.mark = core::Id::make();
        m.app = "2.0.0";
        CHECK(core::writeProject(fp(file), s.doc.state(), m) == core::Error::None);
        std::string owner;
        CHECK(s.open(fp(file), core::loadProject(fp(file)), false, owner) == core::Error::None);
        s.doc.commit(core::withFps(s.doc.project(), 48, 1), "fps", 5);
        s.drain(2000);
        QFile::copy(file + "-recovery", root + "/правки");
    }
    QFile::remove(file + "-recovery");
    QFile::copy(root + "/правки", file + "-recovery");
    qputenv("LASSUBBIK_GUARD_SPEED", "20");
    const auto start = [&] {
        qint64 pid = 0;
        CHECK(QProcess::startDetached(exe, {"--data", set, "--project", file}, {}, &pid));
        return DWORD(pid);
    };
    const auto ready = [&](DWORD pid) { HWND h = nullptr; CHECK(until([&] { return (h = windowOf(pid, "клип — LasSubbik 2")) != nullptr; })); QTest::qWait(300); return h; };
    const auto crash = [](DWORD pid) {
        const HANDLE p = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
        CloseHandle(CreateRemoteThread(p, nullptr, 0, nullptr, nullptr, 0, nullptr));  // поток с нулевым адресом: сбой посреди работы
        CHECK(WaitForSingleObject(p, 15000) == WAIT_OBJECT_0);
        CloseHandle(p);
    };
    const auto freeze = [](DWORD thread, bool on) { const HANDLE t = OpenThread(THREAD_SUSPEND_RESUME, FALSE, thread); on ? SuspendThread(t) : ResumeThread(t); CloseHandle(t); };
    // Где кнопки: такое же окно, собранное здесь
    ReportSender sender(root + "/x");
    const QString fake = root + "/x/reports/case-1";
    core::CrashWhere cw;
    cw.kind = "crash"; cw.app = "2.0.0"; cw.id = core::Id::make().text(); cw.data = fp(root + "/x"); cw.project = fp(file);
    core::collectCase(fp(fake), cw, {}, {});
    auto *like = new ReportWindow(nullptr, ReportWindow::Crash, fake, sender);
    like->open();
    CHECK(until([&] { return like->ready(); }));
    QTest::qWait(50);
    like->setFocus();
    save(*like, "crash");
    const QPoint send = center(like->sendButton(), like), restart = center(like->secondButton(), like);
    like->close();

    // Падение → окно → «Перезапустить» → тот же проект с правками
    DWORD pid = start();
    HWND h = ready(pid);
    crash(pid);
    HWND c = nullptr;
    QElapsedTimer t;
    t.start();
    CHECK(until([&] { return (c = windowOf(0, "Программа упала")) != nullptr; }));
    std::printf("Окно после падения: через %lld мс\n", t.elapsed());
    QTest::qWait(500);
    if (!shots.isEmpty()) {
        const QPixmap p = qApp->primaryScreen()->grabWindow(WId(c));
        p.save(shots + "/crash-real.png");
    }
    {   // Чужое окно, открывшееся следом, его не закрывает
        QWidget other;
        other.setGeometry(qApp->primaryScreen()->availableGeometry());
        other.show();
        other.raise();
        QTest::qWait(100);
        HWND top = GetTopWindow(nullptr);
        while (top && top != c && top != HWND(other.winId())) top = GetWindow(top, GW_HWNDNEXT);
        CHECK(top == c);
    }
    const DWORD window = pidOf(c);
    clickAt(c, restart, k);
    CHECK(until([&] { h = windowOf(0, "клип — LasSubbik 2"); return h && pidOf(h) != pid; }));
    CHECK(until([&] { return !windowOf(window, "Программа упала"); }));
    QTest::qWait(300);

    // Снова падение → «Отправить»; у окна остаётся «Перезапустить», крестик программу не запускает
    pid = pidOf(h);
    crash(pid);
    CHECK(until([&] { return (c = windowOf(0, "Программа упала")) != nullptr; }));
    QTest::qWait(700);
    extern Receiver *g_net;
    const int was = g_net->got;
    clickAt(c, send, k);
    CHECK(until([&] { return g_net->got == was + 1; }));
    const auto in = unzip(zipOf(g_net->body));
    CHECK(in.value("Дамп сбоя.dmp").startsWith("MDMP") && g_net->body.contains(QString("падение").toUtf8()));
    CHECK(!in.contains("Проект/клип.lsub"));
    QByteArray log;
    for (auto i = in.begin(); i != in.end(); ++i) if (i.key().startsWith("Журнал")) log += i.value();
    CHECK(log.contains("guard: crash 0xC0000005") && log.contains("start version="));
    for (auto i = in.begin(); i != in.end(); ++i) for (const QString &bad : {qEnvironmentVariable("USERNAME"), QStringLiteral("клип")}) {
        CHECK(!i.value().contains(bad.toUtf8()));
        CHECK(!i.value().contains(QByteArray(reinterpret_cast<const char *>(bad.utf16()), bad.size() * 2)));
    }
    QTest::qWait(300);
    // Программу запустили ярлыком — «Перезапустить» в окне меняется на «Закрыть»
    pid = start();
    h = ready(pid);
    QTest::qWait(500);
    CHECK(IsWindow(c));
    PostMessageW(c, WM_CLOSE, 0, 0);
    CHECK(until([&] { return !IsWindow(c); }));

    // Программа закрылась раньше, чем открылось окно «Не отвечает»: окна нет, иначе оно висело бы вечно
    {
        QProcess gone;
        gone.start("cmd.exe", {"/c", "exit"});
        CHECK(gone.waitForStarted());
        const DWORD dead = DWORD(gone.processId());
        CHECK(gone.waitForFinished());
        const QString name = QStringLiteral("Local\\LasSubbik2.test.%1").arg(GetCurrentProcessId());
        GuardMap map(name.toStdWString(), true);
        CHECK(map.get() != nullptr);
        if (map.get()) {
            map.get()->version = GuardBlock::kVersion;
            map.get()->pid = dead;
            map.get()->beat = 5;
            map.get()->render = -1;
            QProcess w;
            w.start(exe, {"--hang", QDir::toNativeSeparators(fake), "--block", name, "--data", root + "/x"});
            CHECK(w.waitForStarted());
            CHECK(w.waitForFinished(15000) && w.exitCode() == 0);
            if (w.state() != QProcess::NotRunning) { w.kill(); w.waitForFinished(); }
        }
    }

    // Зависание → окно; ожила — закрылось само
    const DWORD ui = GetWindowThreadProcessId(h, nullptr);
    freeze(ui, true);
    t.start();
    CHECK(until([&] { return (c = windowOf(0, "LasSubbik 2 не отвечает")) != nullptr; }));
    QTest::qWait(300);
    if (!shots.isEmpty()) qApp->primaryScreen()->grabWindow(WId(c)).save(shots + "/hang-real.png");
    freeze(ui, false);
    const bool gone = until([&] { return !IsWindow(c); });
    CHECK(gone);
    if (!gone) { whereStuck(c); std::printf("   сама программа:\n"); whereStuck(h); }
    CHECK(windowOf(pid, "клип — LasSubbik 2") != nullptr);
    // Снова зависла → «Перезапустить»: старая закрыта, новая открыла тот же проект, окна сбоя нет
    freeze(ui, true);
    CHECK(until([&] { return (c = windowOf(0, "LasSubbik 2 не отвечает")) != nullptr; }));
    QTest::qWait(300);
    Question q(nullptr, tx("hang.title"), tx("hang.text"), {{tx("restart"), {}}, {tx("hang.wait"), {}}}, {}, {{}, {tx("report.offer"), {}}});
    q.ask();
    save(q, "hang");
    const QPoint again = center(q.buttons()[0], &q);
    q.hide();
    clickAt(c, again, k);
    CHECK(until([&] { h = windowOf(0, "клип — LasSubbik 2"); return h && pidOf(h) != pid; }));
    CHECK(!windowOf(0, "Программа упала"));
    // Обычный выход: сторож уходит следом, окон нет
    pid = pidOf(h);
    QTest::qWait(300);
    const HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid);
    TerminateProcess(p, 1);                       // «Диспетчер задач»
    WaitForSingleObject(p, 5000);
    CloseHandle(p);
    CHECK(until([&] { return QDir(set + "/Data/reports/dumps").entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty(); }));
    CHECK(!windowOf(0, "Программа упала"));
    core::Pending work;
    CHECK(core::findPendingFor(fp(set + "/Data"), fp(file), work) && core::recover(work, 100).state.project.settings()->fpsNum == 48);
}

Receiver *g_net = nullptr;
void showCrashes();                           // window_tests.cpp

int reportsPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir dir;
    const QString root = dir.path();
    Receiver net;
    g_net = &net;
    CHECK(ReportSender::address().isEmpty());                    // автотесты не шлют никуда
    qunsetenv("LASSUBBIK_REPORT_URL");
    CHECK(ReportSender::address() == "https://lassubbik-report.laserbik.workers.dev/report");
    qputenv("LASSUBBIK_REPORT_URL", QByteArray("http://127.0.0.1:") + QByteArray::number(net.port) + "/report");
    core::Log::hide(qEnvironmentVariable("USERNAME").toStdString());
    QDir().mkpath(root + "/set/Data/log");
    core::Log log(fp(root + "/set/Data/log"));
    core::setLog(&log);
    pure();
    slow(app);
    {
        engine::Engine engine;
        Settings settings(root + "/set");
        settings.set("groqKey", "groq-secret-1");
        settings.set("modelsFolder", root + "/m/LasSubbik 2 Модели");
        settings.set("serviceFolder", root + "/m/LasSubbik 2 Кэш");
        MainWindow w(engine, settings, root + "/set/Data");
        w.open();
        QTest::qWait(200);
        help(w);
        helpReport(w, net, root);
        errorWindow(w, root);
        w.hide();
    }
    queue(root, net);
    program(root);
    std::printf("Окна неполадок: проверок %d, не прошло %d\n", total, failed);
    std::fflush(stdout);
    return failed != 0;
}
