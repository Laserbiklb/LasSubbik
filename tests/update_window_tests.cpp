// Обновления: проверка, скачивание, сообщения, окна «Что нового» и «О программе», запускающий файл.
// Шестая часть window_tests, на своём невидимом рабочем столе. Сеть — поддельная.
#include "library.h"
#include "app.h"
#include "identity.h"
#include "json.h"
#include "mainwindow.h"
#include "options.h"
#include "recovery.h"
#include "sha256.h"
#include "sign.h"
#include "single.h"
#include <QScrollArea>
#include <QScrollBar>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <cstdio>

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); std::fflush(stdout); } } while (0)
static QString shots;
static void save(QWidget &w, const char *name) { if (!shots.isEmpty()) { w.grab(); QCoreApplication::processEvents(); w.grab().save(shots + "/" + name + ".png"); } }
template <class F> static bool until(F f, int ms = 8000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(10); } return true; }
static core::fs::path fp(const QString &s) { return core::fs::path(QDir::toNativeSeparators(s).toStdWString()); }
static std::string sum(const std::string &s) { core::Sha256 h; h.add(s.data(), s.size()); return h.hex(); }
static std::string bytes(const core::fs::path &p) { std::string s; core::readFile(p, s); return s; }
static void put(const core::fs::path &p, const std::string &s) { std::error_code ec; core::fs::create_directories(p.parent_path(), ec); core::writeFile(p, s); }
static void click(QWidget *w) { QTest::mouseClick(w, Qt::LeftButton); QTest::qWait(30); }
static core::Version ver(const char *s) { return *core::Version::parse(s); }

struct Net : core::Http {
    std::mutex m;
    std::map<std::string, std::string> files;
    QStringList asked;
    std::atomic<bool> down{false}, slow{false};
    Reply get(const std::string &url, std::uint64_t from, std::uint64_t to, const std::function<bool(const Reply &)> &head, const Sink &sink, std::stop_token stop) override {
        std::string s;
        {
            std::lock_guard l(m);
            asked << QString::fromStdString(url).section(u'/', -1);
            if (down) return {};
            const auto f = files.find(url);
            if (f == files.end()) { const Reply r{404}; head(r); return r; }
            s = f->second;
        }
        while (slow && !stop.stop_requested()) Sleep(5);
        Reply r{206, s.size()};
        if (stop.stop_requested()) { r.cut = true; return r; }
        if (head(r)) sink(s.data() + from, std::size_t(std::min<std::uint64_t>(to, s.size()) - from));
        return r;
    }
    QStringList take() { std::lock_guard l(m); return std::exchange(asked, {}); }
};

static const core::SignKeys &keys() { static const auto k = core::makeSignKeys(); return k; }
static const std::string kOld(5000, 'o'), kDelta(300, 'd'), kFull(9000, 'f');
static std::string list(const char *version, const std::string &full = kFull, const std::string &delta = kDelta, const char *secret = nullptr) {
    core::Json::Array f{core::Json::Object{{"version", version}, {"name", std::string("P-") + version + "-full.nupkg"}, {"size", std::int64_t(full.size())}, {"sha256", sum(full)}},
                        core::Json::Object{{"version", version}, {"from", "2.0.0"}, {"name", std::string("P-") + version + "-delta.nupkg"}, {"size", std::int64_t(delta.size())}, {"sha256", sum(delta)}}};
    return core::signedList(core::Json(core::Json::Object{{"program", "P"}, {"version", version}, {"notes", std::string("# ") + version + " — 2027-01-08\n- Быстрее открываются большие проекты.\n- Исправлена очень длинная строка про перенос слов, которая точно не помещается в окно целиком и поэтому переходит на следующую.\n# 2.0.0\n- Новая программа."}, {"files", std::move(f)}}).dump(), secret ? secret : keys().secret);
}
static void serve(Net &n, const char *version, const std::string &text) {
    std::lock_guard l(n.m);
    n.files["b/latest/download/update.json"] = text;
    n.files[std::string("b/download/v") + version + "/P-" + version + "-full.nupkg"] = kFull;
    n.files[std::string("b/download/v") + version + "/P-" + version + "-delta.nupkg"] = kDelta;
}
static void setUp(Updates &u, std::shared_ptr<Net> net, const QString &root) {
    u.now = ver("2.0.0");
    u.key = keys().open;
    u.base = "b/";
    u.program = "P";
    u.root = root;
    u.http = net;
    u.fetch.waits = {5, 5};
    u.fetch.freeSpace = [](const core::fs::path &) { return 1ull << 40; };
    u.metered = [] { return false; };
    u.patch = [](const core::fs::path &o, const core::fs::path &d, const core::fs::path &to, std::stop_token) { put(to, bytes(o) + bytes(d)); return true; };
}

// Всё, что решают обновления, без окон
static void logic(const QString &dir) {
    int k = 0;
    struct One {
        QString data, root;
        std::shared_ptr<Net> net = std::make_shared<Net>();
        std::unique_ptr<Updates> u;
        QStringList said;
    };
    const auto make = [&](bool own = true) {
        auto o = std::make_unique<One>();
        o->data = dir + "/logic" + QString::number(++k);
        o->root = o->data + "/root";
        QDir().mkpath(o->root + "/packages");
        if (own) put(fp(o->root + "/packages/P-2.0.0-full.nupkg"), kOld);
        o->u = std::make_unique<Updates>(o->data);
        setUp(*o->u, o->net, o->root);
        One *p = o.get();
        QObject::connect(p->u.get(), &Updates::latest, [p] { p->said << "latest"; });
        QObject::connect(p->u.get(), &Updates::failed, [p](Updates::Bad b, int c) { p->said << QString("failed %1 %2").arg(int(b)).arg(c); });
        QObject::connect(p->u.get(), &Updates::arrived, [p](bool h, bool a) { p->said << QString("arrived %1 %2").arg(h).arg(a); });
        QObject::connect(p->u.get(), &Updates::ready, [p] { p->said << "ready"; });
        QObject::connect(p->u.get(), &Updates::updated, [p] { p->said << "updated"; });
        QObject::connect(p->u.get(), &Updates::notInstalled, [p](const QString &w) { p->said << "not " + w; });
        return o;
    };
    using S = Updates::State;
    const auto rest = [](One &o) { return until([&] { const S s = o.u->state(); return s != S::Checking && s != S::Loading; }); };
    const auto bad = [](Updates::Bad b, int c) { return QString("failed %1 %2").arg(int(b)).arg(c); };
    {   // Отличия: качаются только они
        auto o = make();
        serve(*o->net, "2.0.1", list("2.0.1"));
        o->u->check(true);
        CHECK(o->u->state() == S::Checking && rest(*o) && o->said == (QStringList{"arrived 1 0", "ready"}) && o->u->state() == S::Ready);
        const auto s = core::UpdateState::load(fp(o->data));
        CHECK(s.ready == "2.0.1" && bytes(core::fromUtf8(s.package)) == kOld + kDelta && s.sha256 == sum(kOld + kDelta) && o->u->size() == kDelta.size());
        CHECK(o->net->take() == (QStringList{"update.json", "P-2.0.1-delta.nupkg"}));
        CHECK(QDir(o->data + "/update").entryList(QDir::Files) == QStringList("P-2.0.1-full.nupkg"));   // лишнего не осталось
        CHECK(o->u->notes().size() == 2 && o->u->notes()[0].version == ver("2.0.1"));
        // Снова: уже скачана; потом вышла ещё одна
        o->u->check(true);
        CHECK(rest(*o) && o->said.last() == "ready" && o->net->take() == QStringList("update.json"));
        serve(*o->net, "2.0.2", list("2.0.2"));
        o->u->check(false);
        // Ждём состояния, а не файла: частое чтение мешало бы программе его записать
        const bool second = rest(*o) && core::UpdateState::load(fp(o->data)).ready == "2.0.2";
        CHECK(second);
        if (!second) std::printf("[НЕТ]   скачано «%s», состояние %d, было: %s; просили: %s\n", core::UpdateState::load(fp(o->data)).ready.c_str(), int(o->u->state()), qPrintable(o->said.join("; ")), qPrintable(o->net->take().join("; ")));
        // «Перезапустить»
        QString exe;
        QStringList args;
        o->u->launch = [&](const QString &e, const QStringList &a) { exe = e; args = a; return true; };
        CHECK(o->u->restart({"--x"}) && exe.endsWith("/LasSubbik2Start.exe") && args == (QStringList{"--wait", QString::number(GetCurrentProcessId()), "--x"}));
    }
    {   // Не склеилось, нет своей версии, отличия испорчены — целиком
        for (int i = 0; i < 3; ++i) {
            auto o = make(i != 1);
            if (i == 0) o->u->patch = [](const core::fs::path &, const core::fs::path &, const core::fs::path &, std::stop_token) { return false; };
            serve(*o->net, "2.0.1", list("2.0.1"));
            if (i == 2) o->net->files["b/download/v2.0.1/P-2.0.1-delta.nupkg"] = std::string(300, 'x');
            o->u->check(false);
            CHECK(rest(*o) && o->u->state() == S::Ready && bytes(core::fromUtf8(core::UpdateState::load(fp(o->data)).package)) == kFull && o->said == QStringList("ready"));
        }
    }
    {   // Подмена, порча, старая версия, нет выпуска, нет связи
        auto o = make(false);
        o->u->check(true);
        CHECK(rest(*o) && o->said == QStringList("latest"));                                  // 404: выпусков ещё нет
        const auto again = [&](const std::string &text) { serve(*o->net, "2.0.1", text); o->said.clear(); o->u->check(true); return rest(*o) ? o->said : QStringList("завис"); };
        std::string t = list("2.0.1");
        t[t.size() - 3] ^= 1;
        CHECK(again(t) == QStringList(bad(Updates::Bad::Sign, 206)));
        CHECK(again(list("2.0.1", kFull, kDelta, core::makeSignKeys().secret.c_str())) == QStringList(bad(Updates::Bad::Sign, 206)));
        CHECK(again("<html>") == QStringList(bad(Updates::Bad::Sign, 206)));
        CHECK(again(list("1.9.9")) == QStringList("latest") && again(list("2.0.0")) == QStringList("latest"));
        CHECK(again(list("2.0.1", std::string(9000, 'z'))).last().startsWith(QString("failed %1").arg(int(Updates::Bad::Sign))));   // файл не тот
        CHECK(core::UpdateState::load(fp(o->data)).ready.empty() && o->u->state() == S::Idle);
        o->net->down = true;
        CHECK(again(list("2.0.1")) == QStringList(bad(Updates::Bad::Offline, 0)));
        o->said.clear();
        o->u->check(false);
        CHECK(rest(*o) && o->said.isEmpty());                                                 // сама — молча
        o->net->down = false;
        o->u->fetch.freeSpace = [](const core::fs::path &) { return 1000ull; };
        CHECK(again(list("2.0.1")).last().startsWith(QString("failed %1").arg(int(Updates::Bad::NoSpace))));
        o->u->fetch.freeSpace = [](const core::fs::path &) { return 1ull << 40; };
        CHECK(again(list("2.0.1")).last() == "ready");
    }
    {   // Лимитное подключение: спрашивает, сама — один раз
        auto o = make();
        o->u->metered = [] { return true; };
        serve(*o->net, "2.0.1", list("2.0.1"));
        o->u->check(false);
        CHECK(rest(*o) && o->u->state() == S::Asking && o->said == QStringList("arrived 0 1"));
        o->u->check(false);
        CHECK(rest(*o) && o->said.size() == 1);
        o->u->check(true);
        CHECK(rest(*o) && o->said.last() == "arrived 1 1" && o->net->take().filter("nupkg").isEmpty());
        o->u->download();
        CHECK(rest(*o) && o->u->state() == S::Ready);
    }
    {   // Сначала модели
        auto o = make();
        bool may = false;
        o->u->mayLoad = [&] { return may; };
        serve(*o->net, "2.0.1", list("2.0.1"));
        o->u->check(false);
        CHECK(until([&] { return o->u->state() == S::Queued; }) && o->net->take().size() == 1);
        may = true;
        CHECK(until([&] { return o->u->state() == S::Ready; }));
    }
    {   // Не установлена: сама не проверяет, кнопкой — только говорит
        auto o = make();
        o->u->root.clear();
        serve(*o->net, "2.0.1", list("2.0.1"));
        o->u->begin(true);
        o->u->check(true);
        CHECK(rest(*o) && o->said == QStringList("arrived 1 0") && o->u->state() == S::Idle && o->net->take().size() == 1);
    }
    {   // Запуск: обновились, лишние пакеты стёрты
        auto o = make();
        core::UpdateState s;
        s.seen = "1.9.0";
        s.save(fp(o->data));
        put(fp(o->data + "/update/P-1.9.0-full.nupkg"), "x");
        put(fp(o->root + "/packages/P-1.9.0-full.nupkg"), "x");
        o->u->begin(false);
        CHECK(until([&] { return !o->said.isEmpty(); }) && o->said == QStringList("updated") && o->u->previous() == ver("1.9.0"));
        CHECK(!QFile::exists(o->data + "/update/P-1.9.0-full.nupkg") && !QFile::exists(o->root + "/packages/P-1.9.0-full.nupkg") && QFile::exists(o->root + "/packages/P-2.0.0-full.nupkg"));
        CHECK(core::UpdateState::load(fp(o->data)).seen == "2.0.0");
    }
    {   // Запуск: не встало; версия всё ещё ждёт
        auto o = make();
        put(fp(o->data + "/update/P-2.0.1-full.nupkg"), kFull);
        core::UpdateState s;
        s.seen = "2.0.0"; s.ready = s.failed = "2.0.1"; s.why = "update.why.busy"; s.package = core::toUtf8(fp(o->data + "/update/P-2.0.1-full.nupkg")); s.sha256 = sum(kFull);
        s.save(fp(o->data));
        o->u->begin(false);
        CHECK(until([&] { return !o->said.isEmpty(); }) && o->said == QStringList("not " + tx("update.why.busy")) && o->u->state() == S::Ready);
        const auto now = core::UpdateState::load(fp(o->data));
        CHECK(now.failed.empty() && now.ready == "2.0.1" && QFile::exists(o->data + "/update/P-2.0.1-full.nupkg"));
    }
    {   // Закрыли посреди скачивания — не ждём
        auto o = make();
        serve(*o->net, "2.0.1", list("2.0.1"));
        o->net->slow = true;
        o->u->check(false);
        QTest::qWait(50);
        QElapsedTimer t;
        t.start();
        o->u.reset();
        CHECK(t.elapsed() < 500);
    }
}

static QStringList titles(MainWindow &w) { QStringList r; for (const auto &m : w.messages().center().history()) r << QString::fromStdU32String(m.title); return r; }
static Button *toastButton(MainWindow &w, const QString &text) {
    for (QWidget *t : w.messages().toastWindows()) for (QAbstractButton *a : t->findChildren<QAbstractButton *>()) if (auto *b = dynamic_cast<Button *>(a); b && b->text() == text && b->isVisible()) return b;
    return nullptr;
}

static void windows(MainWindow &w, Settings &set, const QString &root) {
    auto net = std::make_shared<Net>();
    Updates &u = w.updates();
    setUp(u, net, root + "/install");
    put(fp(root + "/install/packages/P-2.0.0-full.nupkg"), kOld);
    QStringList args;
    int launched = 0;
    bool launches = false;
    u.launch = [&](const QString &, const QStringList &a) { args = a; ++launched; return launches; };
    QStringList opened;
    w.openUrl = [&](const QString &s) { opened << s; };
    w.showFolder = [&](const QString &s) { opened << s; };

    // «О программе»
    CHECK(w.commands().trigger("about") && w.aboutWindow());
    if (!w.aboutWindow()) return;
    QTest::qWait(50);
    save(*w.aboutWindow(), "about");
    CHECK(w.aboutWindow()->body().width() == 400);
    click(w.aboutWindow()->telegramButton());
    CHECK(opened == QStringList("https://t.me/laserbik"));
    click(w.aboutWindow()->licensesButton());
    CHECK(until([&] { return !w.aboutWindow() && w.licensesWindow(); }));
    if (w.licensesWindow()) {
        QTest::qWait(50);
        save(*w.licensesWindow(), "licenses");
        click(w.licensesWindow()->textsButton());
        CHECK(opened.last().endsWith("/licenses"));
        // Щелчок по строке — полный текст; файла нет (программа не из установщика) — папка
        const auto rows = w.licensesWindow()->rows();
        CHECK(rows.size() == licenses().size() && rows[0]->accessibleName() == "Qt 6.12.1");
        rows[0]->click();
        CHECK(opened.last().endsWith("/licenses"));
        const QString folder = QApplication::applicationDirPath() + "/licenses";
        QDir().mkpath(folder);
        { QFile f(folder + "/Qt-LGPL-3.0.txt"); CHECK(f.open(QIODevice::WriteOnly)); f.write("текст"); }
        rows[0]->click();
        CHECK(QDir::fromNativeSeparators(opened.last()).endsWith("/licenses/Qt-LGPL-3.0.txt"));
        QDir(folder).removeRecursively();
        for (QScrollArea *a : w.licensesWindow()->findChildren<QScrollArea *>()) a->verticalScrollBar()->setValue(a->verticalScrollBar()->maximum() * 6 / 10);
        QTest::qWait(30);
        save(*w.licensesWindow(), "licenses-models");
        QTest::keyClick(w.licensesWindow(), Qt::Key_Return);
        CHECK(until([&] { return !w.licensesWindow(); }));
    }
    // Библиотеки внутри FFmpeg и то, что вошло вместе с ними: у каждой из перечня — полный текст и автор
    for (const auto &[file, count] : {std::pair{"FFmpeg-parts.txt", 36}, {"FFmpeg-inner.txt", 37}}) {
        QFile f(QStringLiteral(LAS_SOURCE "/res/licenses/") + file);
        CHECK(f.open(QIODevice::ReadOnly));
        const QStringList parts = QString::fromUtf8(f.readAll()).remove(u'\r').split(u'\n' + QString(72, u'=') + u'\n');
        QStringList listed;
        for (const QString &line : parts[0].split(u'\n')) if (line.contains(" — https://")) listed << line.section(" — https://", 0, 0);
        CHECK(listed.size() == count && parts.size() == listed.size() + 1);
        for (qsizetype i = 0; i < listed.size() && i + 1 < parts.size(); ++i) {
            const QString &p = parts[i + 1];
            const bool whole = p.startsWith(listed[i] + u'\n') && p.contains("Copyright", Qt::CaseInsensitive) && (p.size() > 900 || p.contains("Текст тот же"));
            if (!whole) std::printf("    нет полного текста: %s\n", qPrintable(listed[i]));
            CHECK(whole);
        }
        bool counted = false;
        for (const LicenseEntry &e : licenses()) counted = counted || (e.file == QLatin1String(file) && e.name.endsWith(QStringLiteral(" и ещё %1").arg(count - 3)));
        CHECK(counted);
    }
    // Части на Rust: каждая из перечня названа ещё раз — у своего текста или среди тех, у кого он общий
    {
        QFile f(QStringLiteral(LAS_SOURCE "/res/licenses/FFmpeg-rust.txt"));
        CHECK(f.open(QIODevice::ReadOnly));
        const QString all = QString::fromUtf8(f.readAll()).remove(u'\r');
        const qsizetype end = all.indexOf(QString(72, u'='));
        const QString texts = all.mid(end);
        int listed = 0;
        for (const QString &line : all.left(end).section(QStringLiteral("\n\n"), 1).split(u'\n')) {
            if (!line.contains(" — ")) continue;
            ++listed;
            const QString who = line.section(" — ", 0, 0);
            if (!texts.contains(who)) std::printf("    нет текста: %s\n", qPrintable(who));
            CHECK(texts.contains(who));
        }
        CHECK(listed == 335);
    }
    // Ничего не забыто: у каждой нейросети и каждого дополнения, что программа скачивает, есть своя строка
    for (const ModelInfo &m : modelCatalogue()) {
        if (m.files.empty()) continue;
        const QString name = m.tech.section(u' ', 0, 0);
        bool there = false;
        for (const LicenseEntry &e : licenses()) there = there || (e.name.contains(name, Qt::CaseInsensitive) && (e.section == (m.addon ? "Дополнения" : "Нейросети")));
        if (!there) std::printf("    нет лицензии: %s\n", qPrintable(m.tech));
        CHECK(there);
    }
    for (const LicenseEntry &e : licenses()) CHECK(!e.name.isEmpty() && !e.site.isEmpty() && QFile::exists(QStringLiteral(LAS_SOURCE "/res/licenses/") + e.file));

    // «Что нового» до обновления — из самой программы; Escape закрывает
    w.commands().trigger("news");
    CHECK(w.newsWindow() && w.newsWindow()->chips() == QStringList("2.0.0 " + tx("news.now")) && w.newsWindow()->lines().size() >= 3);
    if (w.newsWindow()) { QTest::qWait(50); save(*w.newsWindow(), "news-one"); QTest::keyClick(w.newsWindow(), Qt::Key_Escape); }
    CHECK(until([&] { return !w.newsWindow(); }));

    // «Помощь»: кнопка, выключатель, сообщения
    w.openSettings(SettingsWindow::Help);
    HelpPage *h = w.settingsWindow()->help();
    CHECK(h->newsButton()->isEnabled() && h->checkButton()->isEnabled() && h->autoSwitch()->isEnabled() && h->autoSwitch()->isChecked());
    QTest::qWait(50);
    save(*w.settingsWindow(), "help");
    click(h->autoSwitch());
    CHECK(!optionOn(set, "updateAuto"));
    click(h->autoSwitch());
    CHECK(optionOn(set, "updateAuto"));
    QTest::mouseClick(h->checkButton(), Qt::LeftButton);
    CHECK(until([&] { return titles(w).contains(tx("update.latest").arg(LAS_VERSION)); }) && until([&] { return h->checkButton()->isEnabled(); }));
    net->down = true;
    click(h->checkButton());
    CHECK(until([&] { return titles(w).contains(tx("update.bad").arg(tx("update.bad.offline"))); }));
    net->down = false;
    w.settingsWindow()->close();

    // Пока идёт рендер, «готова» ждёт
    TaskSpec s;
    std::atomic<bool> end{false};
    s.kind = "speech";
    s.group = core::TaskGroup::Render;
    s.lane = core::TaskLane::Free;
    s.text = {"Рендер", "", "", "", "", "", "Рендер"};
    s.work = [&](TaskControl &c) { while (!c.stopped() && !end) Sleep(5); };
    const int task = w.tasks().start(s);
    serve(*net, "2.0.1", list("2.0.1"));
    u.check(true);
    CHECK(until([&] { return u.state() == Updates::State::Ready; }) && titles(w).contains(tx("update.arrived").arg("2.0.1")));
    CHECK(!toastButton(w, tx("help.news")));              // плашка с процентами закрылась сама
    QTest::qWait(100);
    CHECK(w.tasks().running(task) && !titles(w).contains(tx("update.ready").arg("2.0.1")));
    end = true;
    CHECK(until([&] { return titles(w).contains(tx("update.ready").arg("2.0.1")); }));
    QTest::qWait(300);
    for (QWidget *t : w.messages().toastWindows()) if (auto *b = toastButton(w, tx("restart")); b && b->window() == t) save(*t, "toast-ready");
    CHECK(toastButton(w, tx("restart")) && toastButton(w, tx("help.news")));
    if (Button *b = toastButton(w, tx("help.news"))) click(b);
    CHECK(until([&] { return w.newsWindow() != nullptr; }) && w.newsWindow()->lines().size() == 3 && w.newsWindow()->chips() == QStringList("2.0.0 " + tx("news.now")));
    if (w.newsWindow()) { QTest::qWait(50); save(*w.newsWindow(), "news-two"); click(w.newsWindow()->okButton()); }

    // Чужая несохранённая работа: сначала решить
    const core::fs::path data = fp(root + "/set/Data");
    const auto leaveWork = [&] {
        core::Project p = w.workspace().project();
        core::Meta m;
        m.project = core::Id::make();
        core::Document d;
        d.commit(core::withFps(p, 50, 1), "Частота", core::nowMs());
        const core::State st = d.state();
        core::Journal j(data);
        j.start({}, m, st, 0, true);
        j.drain(3000);
    };
    const auto agree = [] { for (QWidget *x : QApplication::topLevelWidgets()) if (auto *q = dynamic_cast<Question *>(x); q && q->isVisible()) { q->buttons()[1]->click(); break; } QTest::qWait(60); };       // «Точно убрать?»
    leaveWork();
    leaveWork();
    CHECK(core::findPending(data).size() == 2);
    w.restartToUpdate();
    CHECK(until([&] { return w.pendingWindow() != nullptr; }) && launched == 0);
    if (!w.pendingWindow()) return;
    QTest::qWait(50);
    save(*w.pendingWindow(), "pending");
    CHECK(w.pendingWindow()->restoreButtons().size() == 2);
    QTest::keyClick(w.pendingWindow(), Qt::Key_Escape);
    CHECK(until([&] { return !w.pendingWindow(); }) && launched == 0 && core::findPending(data).size() == 2);   // передумали
    w.restartToUpdate();
    CHECK(until([&] { return w.pendingWindow() != nullptr; }));
    click(w.pendingWindow()->discardButtons()[0]); agree();
    CHECK(until([&] { return w.pendingWindow() && w.pendingWindow()->discardButtons().size() == 1; }) && core::findPending(data).size() == 1);
    // Последнюю решили — перезапуск сам. Запускающий файл не открылся: окно остаётся
    click(w.pendingWindow()->discardButtons()[0]); agree();
    CHECK(until([&] { return launched == 1; }) && w.isVisible() && titles(w).contains(tx("update.norestart")) && core::findPending(data).empty());
    // «Восстановить» — открывается проект, обновление ждёт
    leaveWork();
    w.restartToUpdate();
    CHECK(until([&] { return w.pendingWindow() != nullptr; }));
    click(w.pendingWindow()->restoreButtons()[0]);
    CHECK(until([&] { return w.workspace().hasProject() && !w.workspace().busy(); }));
    CHECK(launched == 1 && !w.pendingWindow());

    // С сохранённым проектом: он же и откроется
    const QString file = root + "/Проект мой.lsub";
    w.workspace().pickSave = [&](const QString &) { return file; };
    w.workspace().save();
    CHECK(until([&] { return QFile::exists(file) && !w.workspace().busy() && !w.workspace().session().dirty(); }));
    launches = true;
    if (Button *b = toastButton(w, tx("restart"))) click(b);
    else w.restartToUpdate();
    CHECK(until([&] { return launched == 2; }) && args.size() == 5 && args[2] == "--data" && QDir(args[3]) == QDir(root + "/set") && QFileInfo(args.last()) == QFileInfo(file));
    CHECK(until([&] { return !w.isVisible(); }) && w.closing());
}

static void sentences(MainWindow &w) {
    Updates &u = w.updates();
    emit u.updated();
    emit u.notInstalled(tx("update.why.space"));
    CHECK(titles(w).contains(tx("update.done").arg(LAS_VERSION)) && titles(w).contains(tx("update.notset").arg(tx("update.why.space"))));
    QTest::qWait(300);
    int i = 0;
    for (QWidget *t : w.messages().toastWindows()) save(*t, qPrintable(QString("toast-%1").arg(++i)));
    // После обновления через версию: пропущенные отмечены «новое»
    std::vector<core::VersionNote> n = core::parseNotes("# 2.0.3 — 2026-12-20\n- Три.\n# 2.0.2 — 2025-12-01\n- Два.\n# 2.0.1\n- Раз.\n# 2.0.0\n- Ноль.");
    for (int k = 0; k < 14; ++k) n[3].lines.push_back("Строка, чтобы список стал длинным и прокручивался.");
    NewsWindow m(&w, n, ver("2.0.3"), ver("2.0.1"));
    CHECK(m.chips() == (QStringList{"2.0.3 " + tx("news.now"), "2.0.2 " + tx("news.fresh")}));
    CHECK(versionDay("2026-12-20").startsWith("20 декабря") && versionDay("2025-12-01") == "1 декабря 2025" && versionDay("").isEmpty());
    m.open(92, false, false);
    QTest::qWait(50);
    save(m, "news-many");
}

// Запускающий файл с подставными программой и обновлятором
static void launcher(const QString &dir) {
    const QString root = dir + "/Папка установки", cur = root + "/current", set = dir + "/настройки", data = set + "/Data", here = QCoreApplication::applicationDirPath();
    QDir().mkpath(cur);
    QDir().mkpath(set);
    CHECK(QFile::copy(here + "/LasSubbik2Start.exe", cur + "/LasSubbik2Start.exe") && QFile::copy(here + "/start_probe.exe", cur + "/LasSubbik2.exe") && QFile::copy(here + "/start_probe.exe", root + "/Update.exe"));
    const QString name = instanceName(set);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("LAS_PROBE_NAME", "Local\\" + name);
    const auto took = [](const QString &p) { const std::string s = bytes(fp(p)); QFile::remove(p); return QString::fromWCharArray(reinterpret_cast<const wchar_t *>(s.data()), qsizetype(s.size() / 2)).trimmed(); };
    const auto run = [&](const QStringList &a) {
        QProcess p;
        p.setProcessEnvironment(env);
        p.start(cur + "/LasSubbik2Start.exe", QStringList{"--data", set} + a);
        const bool ok = until([&] { return p.state() == QProcess::NotRunning; }, 15000);
        QTest::qWait(250);                    // подставная программа доживает своё
        return ok ? p.exitCode() : -1;
    };
    const auto program = [&] { return took(cur + "/LasSubbik2.exe.args"); };
    const auto updater = [&] { return took(root + "/Update.exe.args"); };
    const QString base = "--started|--data|" + set, file = QDir::toNativeSeparators(dir + "/Мой проект.lsub");

    CHECK(run({}) == 0 && program() == base && updater().isEmpty());
    CHECK(run({file}) == 0 && program() == base + "|--open|" + file);
    CHECK(run({"--resume", "7", "--project", file}) == 0 && program() == base + "|--resume|7|--project|" + file);
    // Файл — уже открытой программе
    {
        SingleInstance one(name);
        QWidget w;
        QStringList calls;
        bool closing = false;
        one.onCall = [&](const QString &f) { calls << f; };
        one.closing = [&] { return closing; };
        w.show();
        one.listen(HWND(w.winId()));
        CHECK(one.first() && run({file}) == 0 && calls == QStringList(file) && program().isEmpty());
        CHECK(run({}) == 0 && calls.size() == 2 && calls.last().isEmpty());
        SingleInstance two(name);
        CHECK(!two.first());
    }
    // Два падения подряд — окно с выбором; «без восстановления» — обычный запуск
    core::StartCount{2, 0}.save(fp(data));
    CHECK(run({file}) == 0 && program() == base + "|--trouble|--open|" + file);
    CHECK(run({"--clean", "--resume", "7", file}) == 0 && program() == base && !core::StartCount::load(fp(data)).trouble());

    // Готовое обновление
    const QString pack = data + "/update/P.nupkg";
    const auto ready = [&](const char *v, bool good = true) {
        put(fp(pack), kFull);
        core::UpdateState s;
        s.ready = v; s.package = core::toUtf8(fp(pack)); s.sha256 = good ? sum(kFull) : sum("x");
        s.save(fp(data));
    };
    ready("9.0.0");
    CHECK(run({file}) == 0 && program().isEmpty());
    const QString asked = updater();
    CHECK(asked.startsWith("--silent|--log|") && asked.contains("|apply|--waitPid|") && asked.endsWith("|--package|" + QDir::toNativeSeparators(pack) + "|--|--data|" + set + "|" + file));
    CHECK(core::UpdateState::load(fp(data)).attempt == "9.0.0");
    // Версия прежняя — не встало: говорим и открываемся; в следующий раз пробуем снова
    put(fp(data + "/update/install.log"), "Command: Apply\nThe process cannot access the file (os error 32)");
    CHECK(run({}) == 0 && program() == base && updater().isEmpty());
    auto s = core::UpdateState::load(fp(data));
    CHECK(s.failed == "9.0.0" && s.why == "update.why.busy" && s.ready == "9.0.0" && s.attempt.empty());
    CHECK(run({}) == 0 && !updater().isEmpty() && program().isEmpty());
    // Файл программы держит другая программа — открываемся сразу и говорим, обновлятор не зовём
    ready("9.0.0");
    {
        const HANDLE h = CreateFileW(fp(cur + "/LasSubbik2.exe").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE && run({}) == 0 && program() == base && updater().isEmpty());
        CloseHandle(h);
        s = core::UpdateState::load(fp(data));
        CHECK(s.failed == "9.0.0" && s.why == "update.why.busy" && s.ready == "9.0.0" && s.attempt.empty());
    }
    CHECK(run({}) == 0 && !updater().isEmpty() && program().isEmpty());
    // Подменили файл, старая версия — не ставим
    ready("9.0.0", false);
    CHECK(run({}) == 0 && program() == base && updater().isEmpty() && core::UpdateState::load(fp(data)).ready.empty());
    ready("1.0.0");
    CHECK(run({}) == 0 && program() == base && updater().isEmpty());
    // Несохранённая работа — сначала решит человек; --force — после двух падений
    ready("9.0.0");
    {
        core::Meta m;
        m.project = core::Id::make();
        core::State st;
        core::Journal j(fp(data));
        j.start({}, m, st, 0, true);
        j.drain(3000);
    }
    CHECK(core::findPending(fp(data)).size() == 1 && run({}) == 0 && program() == base && updater().isEmpty());
    CHECK(run({"--force", "--clean"}) == 0 && updater().endsWith("|--|--data|" + set + "|--clean") && program().isEmpty());
    // Не установлена — обновлятора нет
    QFile::remove(root + "/Update.exe");
    CHECK(run({}) == 0 && program() == base);
}

int updatesPart(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir dir;
    const QString root = dir.path();
    logic(root);
    launcher(root + "/start");
    engine::Engine engine;
    {
        Settings s(root + "/set");
        MainWindow w(engine, s, root + "/set/Data");
        w.open();
        w.resize(1366, 768);
        QTest::qWait(150);
        windows(w, s, root);
        w.hide();
    }
    {
        Settings s(root + "/set2");
        MainWindow w(engine, s, root + "/set2/Data");
        w.open();
        w.resize(1366, 768);
        sentences(w);
        w.hide();
    }
    std::printf("Обновления в окнах: проверок %d, не прошло %d\n", total, failed);
    std::fflush(stdout);
    return failed != 0;
}
