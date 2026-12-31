#include "updates.h"
#include "identity.h"
#include "library.h"
#include "log.h"
#include "sha256.h"
#include "theme.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <windows.h>

namespace fs = core::fs;
using core::Error;

namespace {
fs::path fp(const QString &s) { return fs::path(QDir::toNativeSeparators(s).toStdWString()); }

// Обновлятор склеивает прошлую версию и отличия; окна у него нет
bool glue(const QString &exe, const fs::path &old, const fs::path &delta, const fs::path &out, std::stop_token stop) {
    std::wstring line = L"\"" + fp(exe).wstring() + L"\" --silent --log \"" + (out.parent_path() / "patch.log").wstring() + L"\" patch --old \"" + old.wstring() + L"\" --delta \"" + delta.wstring() + L"\" --output \"" + out.wstring() + L"\"";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(fp(exe).c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, out.parent_path().c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread);
    DWORD code = 1;
    for (int i = 0; WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT; ++i)
        if (stop.stop_requested() || i > 3000) { TerminateProcess(pi.hProcess, 1); WaitForSingleObject(pi.hProcess, 5000); break; }
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    return !code;
}

// Пакет нынешней версии: его кладёт обновлятор, а после склейки он остаётся у нас
fs::path packageOf(const fs::path &folder, const std::string &program, const core::Version &v) {
    std::error_code ec;
    const std::string head = program + "-" + v.text() + "-";
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string n = core::toUtf8(it->path().filename());
        if (n.starts_with(head) && n.ends_with("full.nupkg")) return it->path();
    }
    return {};
}
// Отличия до версии новее нынешней ещё пригодятся: программу закрыли, пока она качала остальное
bool stillNeeded(const fs::path &file, const std::string &program, const core::Version &now) {
    const std::string n = core::toUtf8(file.filename()), head = program + "-", tail = "-delta.nupkg";
    if (n.size() <= head.size() + tail.size() || !n.starts_with(head) || !n.ends_with(tail)) return false;
    const auto v = core::Version::parse(n.substr(head.size(), n.size() - head.size() - tail.size()));
    return v && *v > now;
}
}  // namespace

QString Updates::installed() {
    const QDir d(QCoreApplication::applicationDirPath());
    const QString up = QFileInfo(d.path()).path();
    return !d.dirName().compare(QStringLiteral("current"), Qt::CaseInsensitive) && QFileInfo::exists(up + QStringLiteral("/Update.exe")) ? up : QString();
}

Updates::Updates(const QString &data, QObject *parent)
    : QObject(parent), now(core::Version::parse(LAS_VERSION).value_or(core::Version())), root(installed()), key(LAS_UPDATE_KEY), base(LAS_UPDATE_BASE), program(LAS_ID),
      http(std::make_shared<WinHttp>()), metered(meteredConnection), m_data(fp(data)), m_previous(now) {
    m_pool.setMaxThreadCount(1);
    fetch.threads = 2;
    fetch.reserve = 300ull << 20;
    patch = [this](const fs::path &o, const fs::path &d, const fs::path &to, std::stop_token s) { return glue(root + QStringLiteral("/Update.exe"), o, d, to, s); };
    launch = [](const QString &exe, const QStringList &a) { return QProcess::startDetached(exe, a, QDir::homePath()); };
    m_first.setSingleShot(true);
    m_first.setInterval(kFirst);
    m_every.setInterval(kEvery);
    m_wait.setInterval(1000);
    connect(&m_first, &QTimer::timeout, this, [this] { check(false); });
    connect(&m_every, &QTimer::timeout, this, [this] { check(false); });
    connect(&m_wait, &QTimer::timeout, this, [this] { if (!mayLoad || mayLoad()) { m_wait.stop(); load(); } });
}

Updates::~Updates() {
    m_stop.request_stop();
    m_pool.waitForDone();
}

void Updates::background(std::function<void()> work, std::function<void()> done) {
    m_pool.start([this, work = std::move(work), done = std::move(done)] {
        work();
        QMetaObject::invokeMethod(this, done, Qt::QueuedConnection);
    });
}

void Updates::begin(bool automatic) {
    // Чем кончилось прошлое обновление — в стороне: диск может быть занят
    auto s = std::make_shared<core::UpdateState>();
    auto there = std::make_shared<bool>(false);
    background([this, s, there] {
        *s = core::UpdateState::load(m_data);
        std::error_code ec;
        const auto v = core::Version::parse(s->ready);
        const fs::path package = core::fromUtf8(s->package);
        *there = v && *v > now && fs::exists(package, ec);
        const fs::path own = packageOf(folder(), program, now);
        // Остаются готовая версия, нынешняя, скачанные отличия и недокачанное; прочее больше не нужно
        for (fs::directory_iterator it(folder(), ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code gone;
            if (it->path().extension() == ".nupkg" && it->path() != package && it->path() != own && !stillNeeded(it->path(), program, now)) fs::remove(it->path(), gone);
        }
        // Обновлятор прошлые пакеты не стирает. Нужен один — нынешней версии: из него собирается следующая
        const fs::path packages = fp(root) / "packages";
        if (const fs::path mine = packageOf(packages, program, now); canInstall() && (!own.empty() || !mine.empty()))
            for (fs::directory_iterator it(packages, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code gone;
                if (it->path().extension() == ".nupkg" && it->path() != mine) fs::remove(it->path(), gone);
            }
        core::UpdateState next = *s;
        next.failed.clear();
        next.why.clear();
        next.seen = now.text();
        if (!*there) { next.ready.clear(); next.package.clear(); next.sha256.clear(); next.attempt.clear(); }
        if (next.seen != s->seen || !s->failed.empty() || next.ready != s->ready) next.save(m_data);
    }, [this, s, there] {
        if (*there && m_state == State::Idle) { m_found = m_ready = *core::Version::parse(s->ready); set(State::Ready); }
        const auto was = core::Version::parse(s->seen);
        if (was && *was < now) { m_previous = *was; emit updated(); }
        if (!s->failed.empty()) emit notInstalled(tx(s->why.empty() ? "update.why.log" : s->why.c_str()));
        else if (*there) emit ready();
    });
    setAutomatic(automatic);
}

void Updates::setAutomatic(bool on) {
    if (on == m_every.isActive()) return;
    if (on && canInstall()) { m_first.start(); m_every.start(); }  // неустановленную копию обновить нельзя — и спрашивать незачем
    else { m_first.stop(); m_every.stop(); }
}

void Updates::adopt() {
    const auto s = core::UpdateState::load(m_data);
    std::error_code ec;
    if (const auto v = core::Version::parse(s.ready); v && *v > now && fs::exists(core::fromUtf8(s.package), ec)) { m_found = m_ready = *v; m_state = State::Ready; }
}

void Updates::check(bool byHand) {
    if (m_state == State::Checking) { m_byHand |= byHand; return; }
    if (m_state == State::Queued || m_state == State::Loading) { if (byHand) { m_byHand = true; emit arrived(true, false); } return; }
    m_byHand = byHand;
    set(State::Checking);
    auto r = std::make_shared<Result>();
    background([this, r, net = http, url = base + "latest/download/update.json", stop = m_stop.get_token()] {
        std::string text;
        const auto a = net->get(url, 0, 4 << 20, [&](const core::Http::Reply &h) { r->code = h.code; return h.code == 200 || h.code == 206; },
                                [&](const char *d, std::size_t n) { text.append(d, n); return text.size() <= (4u << 20); }, stop);
        r->code = a.code;
        if (a.code == 404) { r->none = true; return; }        // выпусков ещё нет
        if (!a.code || a.cut) r->bad = Bad::Offline;
        else if (a.code != 200 && a.code != 206) r->bad = Bad::Refused;
        else if (!core::readUpdateList(text, key, program, base, r->list)) r->bad = Bad::Sign;
        else if (r->list.version > now && metered) r->metered = metered();
    }, [this, r] { answered(*r); });
}

void Updates::answered(const Result &r) {
    const State rest = m_ready > now ? State::Ready : State::Idle;
    if (r.bad != Bad::None) {
        set(rest);
        return fail(r.bad, r.code);
    }
    if (r.none || r.list.version <= now) {
        set(rest);
        if (m_byHand) emit latest();
        return;
    }
    if (r.list.version <= m_ready) {          // уже скачана
        set(State::Ready);
        if (m_byHand) emit ready();
        return;
    }
    m_list = r.list;
    m_found = r.list.version;
    m_size = 0;
    const auto steps = canInstall() ? m_list.path(now) : std::vector<const core::UpdateFile *>();
    for (const auto *f : steps) m_size += f->file.size;
    if (steps.empty()) m_size = m_list.full()->file.size;
    core::note("update.found", {{"minor", m_found.minor}, {"patch", m_found.patch}, {"size", std::int64_t(m_size)}, {"steps", int(steps.size())}});
    if (!canInstall()) { set(State::Idle); if (m_byHand) emit arrived(true, false); return; }
    if (r.metered) {
        const bool first = !std::exchange(m_asked, true);
        set(State::Asking);
        if (first || m_byHand) emit arrived(m_byHand, true);  // сам — один раз за запуск
        return;
    }
    if (m_byHand) emit arrived(true, false);
    download();
}

void Updates::part(quint64 have, quint64 all) {
    const int p = all ? int(std::min<quint64>(have, all) * 100 / all) : 0;
    if (m_percent.exchange(p) != p) QMetaObject::invokeMethod(this, [this] { emit moved(); }, Qt::QueuedConnection);
}

void Updates::download() {
    if (!canInstall() || !m_list.full() || m_state == State::Loading || m_state == State::Queued || m_ready == m_list.version) return;
    m_percent = 0;
    set(State::Queued);
    if (!mayLoad || mayLoad()) load();
    else m_wait.start();
}

void Updates::load() {
    set(State::Loading);
    struct Got { Bad bad = Bad::None; int code = 0; std::int64_t load = 0, glue = 0; };
    auto g = std::make_shared<Got>();
    background([this, g, list = m_list, net = http, o = fetch, stop = m_stop.get_token(), packages = fp(root) / "packages"] {
        std::error_code ec;
        fs::create_directories(folder(), ec);
        const std::int64_t began = core::nowMs();
        const core::UpdateFile *all = list.full();
        const auto steps = list.path(now);
        quint64 before = 0, whole = 0;
        for (const auto *s : steps) whole += s->file.size;
        const auto get = [&](const core::RemoteFile &f, const fs::path &to) {
            std::string sum;
            if (fs::file_size(to, ec) == f.size && !ec && core::sha256File(to, sum) == Error::None && sum == f.sha256) return true;
            const core::FetchResult r = core::fetchFile(*net, f, to, o, stop, [&](std::uint64_t have, bool checking) { if (!checking) part(std::min(before + have, whole - 1), whole); });   // 100 — когда скачаны все
            g->code = r.code;
            g->bad = r.what == core::Fetch::Done ? Bad::None : r.what == core::Fetch::NoSpace ? Bad::NoSpace : r.what == core::Fetch::Refused ? Bad::Refused
                   : r.what == core::Fetch::BadSum ? Bad::Sign : r.what == core::Fetch::Disk ? Bad::Disk : Bad::Offline;
            return r.what == core::Fetch::Done;
        };
        const fs::path target = folder() / core::fromUtf8(program + "-" + list.version.text() + "-full.nupkg");
        // Сначала отличия: в десятки раз меньше. Не склеилось — качается целиком
        fs::path at = packageOf(packages, program, now);
        if (at.empty()) at = packageOf(folder(), program, now);
        bool glued = !steps.empty() && !at.empty();
        std::vector<fs::path> used;
        const auto deltaOf = [&](const core::UpdateFile &s) { return folder() / core::fromUtf8(s.file.name); };
        for (const auto *s : steps) {
            if (!glued) break;
            if (!get(s->file, deltaOf(*s))) {
                if (g->bad != Bad::Refused && g->bad != Bad::Sign) return;   // нет связи или места: целиком тоже не выйдет
                glued = false;
                break;
            }
            used.push_back(deltaOf(*s));
            before += s->file.size;
        }
        g->load = core::nowMs() - began;
        if (glued) part(1, 1);
        for (const auto *s : steps) {
            if (!glued) break;
            const fs::path delta = deltaOf(*s), next = folder() / core::fromUtf8("step-" + s->version.text() + ".nupkg");
            fs::remove(next, ec);
            if ((o.freeSpace ? o.freeSpace(folder()) : core::freeSpace(folder())) < all->file.size * 3 + o.reserve) { g->bad = Bad::NoSpace; return; }
            glued = patch(at, delta, next, stop) && fs::file_size(next, ec) > 0 && !ec;
            if (stop.stop_requested()) { g->bad = Bad::Offline; return; }
            used.push_back(next);
            at = next;
        }
        g->bad = Bad::None;
        g->glue = core::nowMs() - began - g->load;
        if (glued) {
            if (core::replaceFile(at, target) != Error::None) { g->bad = Bad::Disk; return; }
        } else {
            if (!steps.empty()) core::warn("update.whole");
            before = 0;
            whole = all->file.size;
            part(0, whole);
            const std::int64_t from = core::nowMs();
            if (!get(all->file, target)) return;
            g->load += core::nowMs() - from;
            part(1, 1);
        }
        for (const fs::path &p : used) fs::remove(p, ec);
        std::string sum;
        if (core::sha256File(target, sum) != Error::None) { g->bad = Bad::Disk; return; }
        core::UpdateState s = core::UpdateState::load(m_data);
        s.ready = list.version.text();
        s.package = core::toUtf8(target);
        s.sha256 = sum;
        s.attempt.clear();
        if (s.save(m_data) != Error::None) g->bad = Bad::Disk;
    }, [this, g] { loaded(g->bad, g->code, g->load, g->glue); });
}

void Updates::loaded(Bad bad, int code, std::int64_t loadMs, std::int64_t glueMs) {
    if (bad != Bad::None) {
        set(m_ready > now ? State::Ready : State::Idle);
        return fail(bad, code);
    }
    m_ready = m_list.version;
    core::note("update.ready", {{"minor", m_ready.minor}, {"patch", m_ready.patch}, {"load", loadMs}, {"glue", glueMs}});
    set(State::Ready);
    emit ready();
}

void Updates::fail(Bad b, int code) {
    core::warn("update.fail", {{"why", int(b)}, {"code", code}});
    if (m_byHand) emit failed(b, code);
    m_byHand = false;
}

QString Updates::why(Bad b, int code) {
    switch (b) {
    case Bad::Offline: return tx("update.bad.offline");
    case Bad::Refused: return tx("update.bad.refused").arg(code);
    case Bad::Sign: return tx("update.bad.sign");
    case Bad::NoSpace: return tx("update.bad.space");
    default: return tx("update.bad.disk");
    }
}

std::vector<core::VersionNote> Updates::notes() const {
    if (!m_list.notes.empty()) return core::parseNotes(m_list.notes);
    QFile f(QStringLiteral(":/whatsnew.md"));
    return core::parseNotes(f.open(QIODevice::ReadOnly) ? f.readAll().toStdString() : std::string());
}

bool Updates::restart(const QStringList &args) {
    return launch(QCoreApplication::applicationDirPath() + QStringLiteral("/LasSubbik2Start.exe"),
                  QStringList{QStringLiteral("--wait"), QString::number(GetCurrentProcessId())} + args);
}
