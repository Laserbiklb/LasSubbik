#include "report.h"
#include "computer.h"
#include "theme.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QThreadPool>
#include <algorithm>
#include <windows.h>
#include <winhttp.h>

namespace fs = core::fs;

namespace {
fs::path fp(const QString &s) { return fs::path(QDir::toNativeSeparators(s).toStdWString()); }
QString qs(const fs::path &p) { return QDir::fromNativeSeparators(QString::fromStdWString(p.wstring())); }
constexpr char kBoundary[] = "LasSubbik2-7f1c5d0e94a2";

quint32 crc32(const QByteArray &d) {
    static const auto table = [] {
        std::array<quint32, 256> t{};
        for (quint32 i = 0; i < 256; ++i) { quint32 c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; }
        return t;
    }();
    quint32 c = ~0u;
    for (const char b : d) c = table[(c ^ uchar(b)) & 255] ^ (c >> 8);
    return ~c;
}
void pack(ReportPart &p, const QByteArray &d) {
    p.size = d.size();
    p.crc = crc32(d);
    // qCompress: 4 байта длины, 2 — заголовок zlib, в конце 4 — его сумма. В zip нужна только середина
    const QByteArray z = qCompress(d, 6);
    p.packed = z.mid(6, z.size() - 10);
}
void le(QByteArray &b, quint32 v, int n) { for (int i = 0; i < n; ++i) b += char(v >> (8 * i)); }
constexpr int kEntry = 30 + 46;
}  // namespace

namespace report {

void makeCase(const core::CrashWhere &w, const QString &folder, const std::function<void(const fs::path &)> &project) {
    core::CrashWhere here = w;
    here.project.clear();                     // проект — как на экране, а не как в файле
    here.id.clear();
    core::collectCase(fp(folder), here, {}, {});
    if (project) project(fp(folder) / "files" / "project");
}

QList<ReportPart> scan(const QString &folder) {
    QList<ReportPart> r;
    const auto add = [&](ReportPart::Kind k, const QString &name, const QString &path) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return;
        ReportPart p;
        p.kind = k;
        p.name = name;
        p.path = path;
        pack(p, f.readAll());
        r << p;
    };
    const QString files = folder + QStringLiteral("/files/");
    // Сведения о компьютере собираются сейчас: они не меняются от падения
    core::CrashWhere w;
    core::readCase(fp(folder), w);
    const QString info = files + QStringLiteral("computer.txt");
    if (!QFile::exists(info)) core::writeFile(fp(info), computerText(QString::fromStdString(w.display), qs(w.data)).toStdString());
    add(ReportPart::Text, tx("report.file.computer"), info);
    add(ReportPart::Text, tx("report.file.settings"), files + QStringLiteral("settings.json"));
    for (const fs::path &p : core::Log::files(fp(files))) add(ReportPart::Log, tx("report.file.log").arg(qs(p.stem())), qs(p));
    add(ReportPart::Dump, tx("report.file.dump"), files + QStringLiteral("crash.dmp"));
    for (const QFileInfo &f : QDir(files + QStringLiteral("project")).entryInfoList(QDir::Files, QDir::Name))
        add(ReportPart::Project, tx("report.file.project") + QStringLiteral("/") + f.fileName(), f.filePath());
    return r;
}

ReportFit fit(const QList<ReportPart> &parts, bool project, qint64 limit) {
    ReportFit f;
    const auto cost = [&](int i) { return parts[i].packed.size() + kEntry + 2 * parts[i].name.toUtf8().size(); };
    f.bytes = 22 + 64 + 3 * (kText + kContact);   // конец архива и файл с текстом
    for (int i = 0; i < parts.size(); ++i) if (parts[i].kind != ReportPart::Project || project) { f.keep << i; f.bytes += cost(i); }
    // Не помещается: сначала проект, потом дамп, потом начало журнала
    const auto drop = [&](ReportPart::Kind k, bool one) {
        bool any = false;
        for (int n = 0; n < f.keep.size() && f.bytes > limit;) {
            if (parts[f.keep[n]].kind != k) { ++n; continue; }
            f.bytes -= cost(f.keep[n]);
            f.keep.removeAt(n);
            any = true;
        }
        // Проект — это несколько файлов: часть его бесполезна
        if (any && !one) for (int n = 0; n < f.keep.size();) { if (parts[f.keep[n]].kind == k) { f.bytes -= cost(f.keep[n]); f.keep.removeAt(n); } else ++n; }
        return any;
    };
    f.noProject = drop(ReportPart::Project, false);
    f.noDump = drop(ReportPart::Dump, false);
    f.lessLog = drop(ReportPart::Log, true);
    return f;
}

QByteArray zip(const QList<ReportPart> &parts, const ReportFit &f, const ReportText &t) {
    ReportPart about;
    about.name = tx("report.file.message");
    pack(about, (tx("report.contact.line").arg(t.contact.isEmpty() ? QStringLiteral("—") : t.contact) + QStringLiteral("\nLasSubbik ") + t.version + QStringLiteral(", ") + t.kind +
                 QStringLiteral("\n\n") + t.text + QStringLiteral("\n")).toUtf8());
    QByteArray out, dir;
    const QDateTime now = QDateTime::currentDateTime();
    const quint32 time = quint32(now.time().hour() << 11 | now.time().minute() << 5 | now.time().second() / 2);
    const quint32 date = quint32((now.date().year() - 1980) << 9 | now.date().month() << 5 | now.date().day());
    int n = 0;
    const auto put = [&](const ReportPart &p) {
        const QByteArray name = p.name.toUtf8();
        const quint32 at = quint32(out.size());
        QByteArray common;                    // версия 2.0, имена в UTF-8, deflate
        le(common, 20, 2); le(common, 0x800, 2); le(common, 8, 2); le(common, time, 2); le(common, date, 2);
        le(common, p.crc, 4); le(common, quint32(p.packed.size()), 4); le(common, quint32(p.size), 4); le(common, quint32(name.size()), 2); le(common, 0, 2);
        out += "PK\3\4"; out += common; out += name; out += p.packed;
        dir += "PK\1\2"; le(dir, 20, 2); dir += common; le(dir, 0, 2); le(dir, 0, 2); le(dir, 0, 2); le(dir, 0, 4); le(dir, at, 4); dir += name;
        ++n;
    };
    put(about);
    for (const int i : f.keep) put(parts[i]);
    const quint32 at = quint32(out.size());
    out += dir;
    out += "PK\5\6"; le(out, 0, 4); le(out, quint32(n), 2); le(out, quint32(n), 2); le(out, quint32(dir.size()), 4); le(out, at, 4); le(out, 0, 2);
    return out;
}

QString message(const ReportText &t) {
    QString s;
    if (!t.contact.isEmpty()) s = tx("report.contact.line").arg(t.contact) + QStringLiteral("\n");
    s += QStringLiteral("LasSubbik ") + t.version + QStringLiteral(", ") + t.kind;
    if (!t.text.isEmpty()) s += QStringLiteral("\n\n") + t.text;
    if (s.size() <= kMessage) return s;
    s = s.left(kMessage - 1);
    if (s.back().isHighSurrogate()) s.chop(1);
    return s + QStringLiteral("…");
}

QString fileName(const QString &v) { return QStringLiteral("LasSubbik ") + v + QDateTime::currentDateTime().toString(QStringLiteral(" yyyy-MM-dd HH-mm")) + QStringLiteral(".zip"); }

QByteArray body(const QByteArray &zip, const ReportText &t) {
    const QByteArray line = QByteArray("--") + kBoundary;
    QByteArray b = line + "\r\nContent-Disposition: form-data; name=\"caption\"\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n" + message(t).toUtf8() + "\r\n";
    b += line + "\r\nContent-Disposition: form-data; name=\"document\"; filename=\"" + fileName(t.version).toUtf8() + "\"\r\nContent-Type: application/zip\r\n\r\n";
    b += zip;
    return b + "\r\n" + line + "--\r\n";
}

QString sizeText(qint64 b) {
    if (b < 1024 * 1000) return tx("size.kb").arg(qMax<qint64>(1, (b + 1023) / 1024));
    return tx("size.mb").arg(QString::number(double(b) / (1 << 20), 'f', 1).replace(u'.', u','));
}
QString filesText(int n) {
    const int a = n % 10, h = n % 100;
    return (a == 1 && h != 11 ? tx("files.one") : a >= 2 && a <= 4 && (h < 12 || h > 14) ? tx("files.few") : tx("files.many")).arg(n);
}

CaseFolder::~CaseFolder() {
    const fs::path p = fp(m_path);
    std::error_code ec;
    if (p.parent_path().filename() == "reports") fs::remove_all(p, ec);
}

void background(QObject *owner, std::function<void()> job, std::function<void()> done) {
    QThreadPool::globalInstance()->start([owner = QPointer<QObject>(owner), job = std::move(job), done = std::move(done)]() mutable {
        job();
        job = {};
        QMetaObject::invokeMethod(qApp, [owner = std::move(owner), done = std::move(done)] { if (owner) done(); }, Qt::QueuedConnection);
    });
}

void sweep(const QString &data) {
    const fs::path r = core::reportsFolder(fp(data));
    const auto old = fs::file_time_type::clock::now() - std::chrono::hours(24);
    std::error_code ec;
    for (const fs::path &dir : {r, r / "dumps"}) {
        std::vector<fs::path> gone;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string n = core::toUtf8(it->path().filename());
            std::error_code e;
            if ((dir != r || n.starts_with("case-") || n.starts_with("manual-")) && it->last_write_time(e) < old) gone.push_back(it->path());
        }
        for (const fs::path &p : gone) fs::remove_all(p, ec);
        ec.clear();
    }
}
}  // namespace report

// ---------------------------------------------------------------- очередь и отправка

ReportSender::ReportSender(const QString &data, QObject *parent)
    : QObject(parent), m_folder(qs(core::reportsFolder(fp(data))) + QStringLiteral("/queue")) {
    clock = [] { return QDateTime::currentMSecsSinceEpoch(); };
}

ReportSender::~ReportSender() {
    {
        std::lock_guard l(m_mutex);
        m_stop = true;
        if (m_request) WinHttpCloseHandle(std::exchange(m_request, nullptr));  // ожидание сети обрывается сразу
    }
    for (std::thread &t : m_threads) t.join();
}

// Ключа бота здесь нет: он только у посредника (tools/posrednik). Автотест подставляет свой приёмник или «-» — не отправлять никуда
QString ReportSender::address() {
    const QString other = qEnvironmentVariable("LASSUBBIK_REPORT_URL");
    if (!other.isEmpty()) return other == QLatin1String("-") ? QString() : other;
    return QStringLiteral("https://lassubbik-report.laserbik.workers.dev/report");
}

QString ReportSender::contact() const {
    QFile f(m_folder + QStringLiteral("/contact.txt"));
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).left(report::kContact) : QString();
}
void ReportSender::setContact(const QString &c) {
    QDir().mkpath(m_folder);
    core::writeFile(fp(m_folder + QStringLiteral("/contact.txt")), c.toStdString());
}

QStringList ReportSender::waiting() const {
    QStringList r;
    for (const QFileInfo &f : QDir(m_folder).entryInfoList({QStringLiteral("*.body")}, QDir::Files, QDir::Name)) r << f.filePath();
    return r;
}

void ReportSender::prune() {
    QStringList all = waiting();
    while (!all.isEmpty() && (all.size() > report::kKeep || QFileInfo(all.first()).completeBaseName().toLongLong() < clock() - report::kDays * 86400000ll)) QFile::remove(all.takeFirst());
}

void ReportSender::run(std::function<void()> work) {
    m_threads.emplace_back([this, work = std::move(work)] {
        work();
        const auto me = std::this_thread::get_id();
        QMetaObject::invokeMethod(this, [this, me] { m_threads.remove_if([me](std::thread &t) { if (t.get_id() != me) return false; t.join(); return true; }); }, Qt::QueuedConnection);
    });
}

void ReportSender::send(const QByteArray &body, std::function<void(Result, const QString &)> done) {
    const qint64 t = clock();
    run([this, body, t, done = std::move(done)] {
        // Сначала в очередь: закроют программу или выключат свет — отчёт уйдёт в следующий раз
        QDir().mkpath(m_folder);
        const QString file = m_folder + QStringLiteral("/%1.body").arg(t);
        const auto saved = core::writeFile(fp(file), std::string_view(body.constData(), size_t(body.size())));
        Answer a{Refused, 0};
        if (saved == core::Error::None) { std::lock_guard one(m_one); a = post(file); if (a.result != Offline) QFile::remove(file); }
        prune();
        QString why;
        if (a.result == Refused) why = saved != core::Error::None ? tx("report.why.disk") : a.code == 413 ? tx("report.why.big") : a.code == 429 ? tx("report.why.often") : tx("report.why.code").arg(a.code);
        core::note("report.send", {{"result", int(a.result)}, {"code", a.code}, {"kb", body.size() / 1024}});
        QMetaObject::invokeMethod(this, [done, a, why] { if (done) done(a.result, why); }, Qt::QueuedConnection);
    });
}

void ReportSender::flush(std::function<void(int)> done) {
    if (address().isEmpty() || waiting().isEmpty() || m_flushing.exchange(true)) return;
    run([this, done = std::move(done)] {
        int sent = 0;
        prune();
        for (const QString &f : waiting()) {
            std::lock_guard one(m_one);
            const Answer a = post(f);
            if (a.result == Offline) break;
            if (a.result == Refused && (a.code == 429 || a.code >= 500)) break;  // занят — в другой раз
            sent += a.result == Sent;
            QFile::remove(f);
        }
        m_flushing = false;
        QMetaObject::invokeMethod(this, [done, sent] { if (done) done(sent); }, Qt::QueuedConnection);
    });
}

ReportSender::Answer ReportSender::post(const QString &file) {
    const std::wstring url = address().toStdWString();
    URL_COMPONENTS u{sizeof u};
    wchar_t host[256], path[1024];
    u.lpszHostName = host; u.dwHostNameLength = 256;
    u.lpszUrlPath = path; u.dwUrlPathLength = 1024;
    if (url.empty() || !WinHttpCrackUrl(url.c_str(), 0, 0, &u)) return {Offline, 0};
    // Пока отчёт отправляется, вторая копия программы его не возьмёт
    const HANDLE f = CreateFileW(fp(file).c_str(), GENERIC_READ, FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {Offline, 0};
    LARGE_INTEGER size{};
    GetFileSizeEx(f, &size);
    Answer a{Offline, 0};
    const HINTERNET s = WinHttpOpen(L"LasSubbik2", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (s) WinHttpSetTimeouts(s, 10000, 10000, 60000, 60000);
    const HINTERNET c = s ? WinHttpConnect(s, host, u.nPort, 0) : nullptr;
    HINTERNET r = c ? WinHttpOpenRequest(c, L"POST", path, nullptr, nullptr, nullptr, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    {
        std::lock_guard l(m_mutex);
        if (m_stop && r) { WinHttpCloseHandle(r); r = nullptr; }
        m_request = r;
    }
    if (r) {
        const std::wstring head = L"Content-Type: multipart/form-data; boundary=" + QString::fromLatin1(kBoundary).toStdWString() + L"\r\nX-LasSubbik-Report: 1\r\n";
        bool ok = WinHttpSendRequest(r, head.c_str(), DWORD(-1), nullptr, 0, DWORD(size.QuadPart), 0);
        std::vector<char> buf(1 << 18);
        DWORD n = 0, w = 0;
        while (ok && ReadFile(f, buf.data(), DWORD(buf.size()), &n, nullptr) && n) for (DWORD at = 0; ok && at < n; at += w) ok = WinHttpWriteData(r, buf.data() + at, n - at, &w);
        // Отказать могут, не дочитав отчёт: ответ всё равно спрашиваем
        DWORD code = 0, len = sizeof code;
        if (WinHttpReceiveResponse(r, nullptr) && WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &len, nullptr))
            a = {code == 200 ? Sent : Refused, int(code)};
    }
    {
        std::lock_guard l(m_mutex);
        if (m_request) WinHttpCloseHandle(std::exchange(m_request, nullptr));
    }
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    CloseHandle(f);
    return a;
}
