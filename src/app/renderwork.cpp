// Окно программы: «Рендер» — открыть окно, проверить имя, папку и место, запомнить настройки, запустить.
#include "baker.h"
#include "download.h"
#include "files.h"
#include "log.h"
#include "mainwindow.h"
#include "report.h"
#include "storage.h"
#include "take.h"
#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <shellapi.h>
#include <shlobj.h>

namespace {
namespace fs = std::filesystem;
fs::path fp(const QString &s) { return fs::path(QDir::toNativeSeparators(s).toStdWString()); }
QString qs(const fs::path &p) { return QDir::fromNativeSeparators(QString::fromStdWString(p.wstring())); }
QJsonObject toQt(const core::Json &j) { return QJsonDocument::fromJson(QByteArray::fromStdString(j.dump())).object(); }
core::Json fromQt(const QJsonObject &o) {
    core::Json j;
    core::Json::parse(QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString(), j);
    return j;
}
QString realOf(const core::Media &m) { return qs(core::realPath(m.path)); }

// «D:» — диск, на котором лежит папка; у сетевой — её корень
fs::path rootOf(const fs::path &p) {
    std::wstring r(p.native().size() + 4, L'\0');
    return GetVolumePathNameW(p.c_str(), r.data(), DWORD(r.size())) ? fs::path(r.c_str()) : p.root_path();
}
QString diskName(const fs::path &root) { QString s = QString::fromStdWString(root.wstring()); while (s.endsWith(u'\\')) s.chop(1); return s; }

struct Checked {
    bool folder = false, writes = false, tooLong = false, used = false, exists = false, fat = false;
    struct Space { fs::path root; double need = 0; std::uint64_t free = 0; };
    std::vector<Space> less;                       // где может не хватить
};

Checked check(const fs::path &file, const std::vector<fs::path> &project, double bytes, double seconds, const fs::path &temp) {
    Checked r;
    std::error_code ec;
    const fs::path folder = file.parent_path();
    r.folder = fs::is_directory(folder, ec);
    if (!r.folder) return r;
    // Пробный файл с самым длинным именем, какое понадобится: заодно видно, влезает ли путь
    const HANDLE h = CreateFileW((file.native() + L" (2).part").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    const DWORD why = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    r.tooLong = why == ERROR_PATH_NOT_FOUND || why == ERROR_FILENAME_EXCED_RANGE || why == ERROR_INVALID_NAME || why == ERROR_BUFFER_OVERFLOW;
    r.writes = !why || why == ERROR_FILE_EXISTS || why == ERROR_DISK_FULL;
    r.exists = fs::exists(file, ec);
    for (const fs::path &p : project) if (std::error_code no; r.exists ? fs::equivalent(p, file, no) : CompareStringOrdinal(p.c_str(), -1, file.c_str(), -1, TRUE) == CSTR_EQUAL) r.used = true;
    const auto want = [&](const fs::path &where, double need) {
        const fs::path root = rootOf(where);
        for (Checked::Space &s : r.less) if (s.root == root) { s.need += need; return; }
        r.less.push_back({root, need, core::freeSpace(where)});
    };
    want(folder, bytes * 1.3);
    want(temp, seconds * 400'000);
    std::erase_if(r.less, [](const Checked::Space &s) { return !s.free || double(s.free) >= s.need; });      // 0 — диск не сказал
    wchar_t kind[32]{};
    if (GetVolumeInformationW(rootOf(folder).c_str(), nullptr, 0, nullptr, nullptr, nullptr, kind, 32)) r.fat = !wcscmp(kind, L"FAT32") && bytes >= 4294967295.;
    return r;
}
}  // namespace

// Файлы нынешнего проекта: их читает и рендер — в проект могли добавить файл с именем готового
struct MainWindow::RenderFiles {
    std::mutex lock;
    std::vector<fs::path> list;
    void set(std::vector<fs::path> l) { std::lock_guard g(lock); list = std::move(l); }
    bool has(const fs::path &p) {
        std::lock_guard g(lock);
        return std::any_of(list.begin(), list.end(), [&](const fs::path &x) { return CompareStringOrdinal(x.c_str(), -1, p.c_str(), -1, TRUE) == CSTR_EQUAL; });
    }
};

void MainWindow::makeRender() {
    m_renderFiles = std::make_shared<RenderFiles>();
    connect(m_render, &QAbstractButton::clicked, this, [this] { m_commands.trigger(QStringLiteral("render")); });
    connect(m_tasks, &Tasks::changed, this, [this] { showRender(); });
    connect(m_tasks, &Tasks::ticked, this, [this] { m_renderPlayed = m_renderPlayed || m_player->playing(); });
    connect(m_workspace, &Workspace::changed, this, [this] {
        std::vector<fs::path> l;
        m_workspace->whole().each<core::Media>([&](const core::Media &m) { if (!m.path.empty()) l.push_back(core::realPath(m.path)); });
        m_renderFiles->set(std::move(l));
        if (!m_renderKnown && core::projectEnd(m_workspace->whole()) > 0) checkCard();
    });
    pickRender = [this](const QString &now) {
        return QFileDialog::getExistingDirectory(m_renderWindow ? static_cast<QWidget *>(m_renderWindow) : this, tx("render.pick"), QDir(now).exists() ? now : QString());
    };
    openFile = [this](const QString &f) {
        if (!QFileInfo::exists(f)) return tell(core::MessageKind::Error, tx("render.gone"), {}, {}, false, false, 0);
        ShellExecuteW(nullptr, L"open", QDir::toNativeSeparators(f).toStdWString().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    };
    showFile = [this](const QString &f) {
        if (!QFileInfo::exists(f)) return tell(core::MessageKind::Error, tx("render.gone"), {}, {}, false, false, 0);
        PIDLIST_ABSOLUTE id = nullptr;
        if (SUCCEEDED(SHParseDisplayName(QDir::toNativeSeparators(f).toStdWString().c_str(), nullptr, &id, 0, nullptr))) { SHOpenFolderAndSelectItems(id, 0, nullptr, 0); CoTaskMemFree(id); }
    };
    // После падения: недописанные файлы и временный звук
    report::background(this, [temp = renderTemp()] { render::sweepTemps(temp); }, [] {});
    showRender();
}

std::filesystem::path MainWindow::renderTemp() const {
    const fs::path s = m_library->serviceFolder();
    return s.empty() ? fp(m_data) : s;
}

// Чем эта видеокарта умеет записывать: до секунды, поэтому заранее и в стороне
void MainWindow::checkCard() {
    if (m_renderChecks) return;
    const std::optional<LUID> card = m_player->stage().baker() ? m_player->stage().baker()->card() : std::nullopt;
    if (!card && ++m_renderTries < 40) return QTimer::singleShot(250, this, [this] { if (!m_renderKnown) checkCard(); });
    m_renderChecks = true;
    auto can = std::make_shared<core::RenderCan>();
    report::background(this, [can, card] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        Microsoft::WRL::ComPtr<ID3D11Device> d;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> c;
        if (card && player::quietDevice(*card, d, c)) *can = render::canOf(d.Get());
    }, [this, can] {
        m_renderCan = *can;
        m_renderKnown = true;
        core::note("render.can", {{"maker", int(can->maker)}, {"h264", int(can->h264.on)}, {"h265", int(can->h265.on)}, {"av1", int(can->av1.on)}});
        if (m_renderWindow) m_renderWindow->setCan(m_renderCan);
    });
}

// Почему рендер сейчас не начать; пусто — можно
QString MainWindow::renderBlocked() const {
    for (const core::Task *t : m_tasks->list().ordered()) if (t->group == core::TaskGroup::Hand) return tx("render.blocked").arg(m_tasks->name(t->id));
    return {};
}

void MainWindow::showRender() {
    const QString why = renderBlocked();
    m_render->setEnabled(why.isEmpty());
    m_render->setToolTip(why);
    Tooltips::setKey(m_render, why.isEmpty() ? m_commands.key(QStringLiteral("render")) : QString());
}

void MainWindow::openRender() {
    if (m_renderWindow) return m_renderWindow->raise();
    if (m_voice->refuse()) return;
    for (const core::Task *t : m_tasks->list().ordered()) if (t->group == core::TaskGroup::Render) return m_tasks->openWindow(t->id);
    if (const QString why = renderBlocked(); !why.isEmpty()) { m_messages->show(core::MessageKind::Info, why); return; }
    m_player->pause();
    const core::Project &p = m_workspace->whole();
    if (core::projectEnd(p) <= 0) { m_messages->show(core::MessageKind::Info, tx("render.empty")); return; }

    RenderAsk a;
    a.project = p;
    a.known = m_renderKnown;
    a.can = m_renderCan;
    if (!m_renderKnown) {
        // Проверка вот-вот кончится: пока показываем как обычно, начать даст она
        a.can.maker = core::RenderMaker::Nvenc;
        a.can.h264 = {true, false, 4096};
        a.can.h265 = a.can.av1 = {true, true, 8192};
        checkCard();
    }
    a.cpuCan = render::cpuCan;
    a.sound = render::soundsIn(p);
    a.lessons = core::RenderLessons::read(fromQt(m_settings.value(QStringLiteral("renderLessons")).toObject()));
    a.setup = core::renderSetup(fromQt(m_settings.value(QStringLiteral("render")).toObject()));
    a.preset = m_settings.value(QStringLiteral("renderPreset")).toString();
    a.more = m_settings.value(QStringLiteral("renderMore")).toBool();
    for (const QJsonValue &v : m_settings.value(QStringLiteral("renderPresets")).toArray()) {
        const QString name = v[QStringLiteral("name")].toString().trimmed().left(40);
        if (!name.isEmpty()) a.own.push_back({name.toStdString(), core::renderSetup(fromQt(v[QStringLiteral("setup")].toObject()))});
    }
    // Прозрачный фон и имя — свои у каждого проекта
    const QJsonObject mine = m_renderPlace["id"].toString() == QString::fromStdString(m_workspace->session().id().text()) ? m_renderPlace : QJsonObject();
    if (const QJsonObject c = mine["clear"].toObject(); !c.isEmpty()) {
        const core::RenderSetup s = core::renderSetup(fromQt(c));
        a.setup.box = s.box;
        a.setup.codec = s.codec;
        a.setup.sound = s.sound;
        a.setup.clear = true;
    }
    p.each<core::Media>([&](const core::Media &m) { if (!m.path.empty()) a.files << realOf(m); });
    QString first;
    std::int64_t best = INT64_MAX;
    p.each<core::Clip>([&](const core::Clip &c) {
        if (const auto m = p.get<core::Media>(c.media); m && m->type == int(core::MediaType::Video) && !m->path.empty() && c.start < best) { best = c.start; first = realOf(*m); }
    });
    const fs::path file = m_workspace->session().file();
    const QStringList places{m_settings.value(QStringLiteral("renderFolder")).toString(), file.empty() ? QString() : qs(file.parent_path()), first.isEmpty() ? QString() : QFileInfo(first).path()};
    for (const QString &f : places) if (!f.isEmpty() && QDir(f).exists()) { a.folder = f; break; }
    if (a.folder.isEmpty()) a.folder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    a.name = mine["name"].toString();
    if (a.name.isEmpty()) a.name = !file.empty() ? m_workspace->name() : first.isEmpty() ? tx("render.video") : QFileInfo(first).completeBaseName() + QStringLiteral("_ru");
    a.name = QString::fromStdString(core::renderName(a.name.toStdString()));
    const core::RenderSetup soon = core::renderFit(a.setup, a.can, p.settings()->width, p.settings()->height);
    const QString full = a.folder + u'/' + a.name + QString::fromStdString(core::renderSuffix(soon.box));
    if (a.files.contains(QDir::cleanPath(full), Qt::CaseInsensitive)) a.name += QStringLiteral("_ru");
    a.folder = QDir::toNativeSeparators(a.folder);

    m_renderWindow = new RenderWindow(this, std::move(a));
    m_renderWindow->setAttribute(Qt::WA_DeleteOnClose);
    m_renderWindow->pickFolder = [this](const QString &now) { return QDir::toNativeSeparators(pickRender(now)); };
    m_renderWindow->onMore = [this](bool on) { m_settings.set(QStringLiteral("renderMore"), on); };
    m_renderWindow->onPresets = [this](const std::vector<core::RenderPreset> &l) {
        QJsonArray all;
        for (const core::RenderPreset &x : l) all << QJsonObject{{"name", QString::fromStdString(x.name)}, {"setup", toQt(core::renderJson(x.setup))}};
        m_settings.set(QStringLiteral("renderPresets"), all);
    };
    m_renderWindow->onStart = [this](const RenderOrder &o) { checkRender(o); };
    m_renderWindow->open();
}

// Папка может быть на спящем или сетевом диске: смотрим в стороне, окно не ждёт
void MainWindow::checkRender(const RenderOrder &order) {
    using F = RenderWindow::Field;
    const QPointer<RenderWindow> w = m_renderWindow;
    if (order.folder.isEmpty() || !QDir::isAbsolutePath(order.folder)) return w->refuse(tx("render.no.folder"), F::Folder);
    w->setBusy(true);
    auto got = std::make_shared<Checked>();
    std::vector<fs::path> files;
    { std::lock_guard g(m_renderFiles->lock); files = m_renderFiles->list; }
    const double seconds = double(order.clock.frames) * double(order.clock.den) / double(order.clock.num);
    report::background(this, [got, file = fp(order.file), files, bytes = order.bytes, seconds, temp = renderTemp()] { *got = check(file, files, bytes, seconds, temp); }, [this, w, got, order] {
        if (!w) return;                            // окно закрыли, пока смотрели
        w->setBusy(false);
        if (!got->folder) return w->refuse(tx("render.no.folder"), F::Folder);
        if (got->tooLong) return w->refuse(tx("render.long"), F::Name);
        if (!got->writes) return w->refuse(tx("render.no.write"), F::Folder);
        if (got->used) return w->refuse(tx("render.used"), F::Name);
        struct Ask { QString title, text, yes; };
        QList<Ask> asks;
        if (got->exists) asks << Ask{tx("render.there").arg(QFileInfo(order.file).fileName()), tx("render.there.text"), tx("render.replace")};
        for (const Checked::Space &s : got->less) asks << Ask{tx("render.space").arg(diskName(s.root)), tx("render.space.text").arg(sizeText(quint64(s.need), 2), sizeText(s.free, 2)), tx("render.anyway")};
        if (got->fat) asks << Ask{tx("render.fat"), tx("render.fat.text"), tx("render.anyway")};
        RenderOrder o = order;
        o.replace = got->exists;
        // Вопросы — по одному, «Отмена» возвращает в окно
        auto next = std::make_shared<std::function<void(int)>>();
        *next = [this, w, asks, o, weak = std::weak_ptr(next)](int i) {
            if (!w) return;
            if (i == asks.size()) { w->close(); return startRender(o); }
            auto *q = new Question(w, asks[i].title, asks[i].text, {{tx("cancel"), {}}, {asks[i].yes, [again = weak.lock(), i](bool) { (*again)(i + 1); }}});
            m_renderQuestion = q;
            q->ask();
        };
        (*next)(0);
    });
}

void MainWindow::startRender(const RenderOrder &o) {
    // Что помнится: общее — программе, имя и прозрачный фон — проекту
    core::RenderSetup keep = o.setup;
    keep.clear = false;
    m_settings.set(QStringLiteral("render"), toQt(core::renderJson(keep)));
    m_settings.set(QStringLiteral("renderPreset"), o.preset);
    m_settings.set(QStringLiteral("renderFolder"), QDir::fromNativeSeparators(o.folder));
    m_renderPlace = {{"id", QString::fromStdString(m_workspace->session().id().text())}, {"name", o.name}};
    if (o.setup.clear) m_renderPlace["clear"] = toQt(core::renderJson(o.setup));

    auto job = std::make_shared<render::TakeJob>();
    job->project = m_workspace->whole();
    job->setup = o.setup;
    job->span = o.span;
    job->to = fp(o.file);
    job->replace = o.replace;
    job->temp = renderTemp();
    job->indexes = &m_player->stage().indexes();
    job->have = {m_player->edits(), m_player->speech()};
    const std::optional<LUID> card = m_player->stage().baker() ? m_player->stage().baker()->card() : std::nullopt;
    job->device = [card](Microsoft::WRL::ComPtr<ID3D11Device> &d, Microsoft::WRL::ComPtr<ID3D11DeviceContext> &c) { return card && player::quietDevice(*card, d, c); };
    job->wait = [stage = &m_player->stage()] { return stage->painting(); };
    job->used = [files = m_renderFiles](const fs::path &p) { return files->has(p); };
    auto out = std::make_shared<render::TakeResult>();
    m_renderPlayed = false;

    TaskSpec s;
    s.group = core::TaskGroup::Render;
    s.kind = "render";
    s.project = true;
    s.text = {tx("top.render"), tx("render.note"), tx("render.stop"), tx("render.stop.text"), tx("render.busy"), tx("render.busy.text"), {}};
    s.work = [job, out, held = m_player->stage().baker() ? m_player->stage().baker()->held() : nullptr](TaskControl &c) {
        // Кэш собранных кадров на это время уступает видеокарту
        struct Hold {
            std::shared_ptr<std::atomic<int>> n;
            explicit Hold(std::shared_ptr<std::atomic<int>> x) : n(std::move(x)) { if (n) ++*n; }
            ~Hold() { if (n) --*n; }
        } hold(held);
        job->progress = [&c](const render::TakeNow &n) {
            c.doing(n.step == render::TakeStep::Sound ? tx("render.do.sound") : n.step == render::TakeStep::Film ? tx("render.do.film").arg(n.done).arg(n.all) : tx("render.do.finish"));
            c.part(n.step == render::TakeStep::Sound ? -1 : n.percent / 100.);
        };
        *out = render::takeAll(*job, c.stop());
        job->progress = {};
    };
    s.done = [this, o, out, sound = job->project](bool stopped) { renderDone(o, *out, stopped, render::soundsIn(sound)); };
    core::note("render.start", {{"codec", int(o.setup.codec)}, {"cpu", int(o.setup.cpu)}, {"w", o.frame.w}, {"h", o.frame.h}, {"frames", o.clock.frames}});
    m_tasks->start(std::move(s));
}

void MainWindow::renderDone(const RenderOrder &o, const render::TakeResult &r, bool stopped, bool sound) {
    using T = render::TakeFail;
    core::note("render.end", {{"fail", int(r.fail)}, {"ms", std::int64_t(r.seconds * 1000)}, {"direct", int(r.film.direct)}, {"ease", r.film.ease}, {"restarts", r.restarts}, {"cpu", int(r.cpuInstead)}});
    if (r.fail == T::Stopped || (stopped && r.fail != T::None)) return tell(core::MessageKind::Info, tx("render.stopped"), {}, {}, false, false, 0);
    const QString file = qs(r.file.empty() ? fp(o.file) : r.file), name = QFileInfo(file).fileName();
    if (r.fail != T::None) {
        const QString disk = diskName(rootOf(fp(o.file)));
        QString why;
        switch (r.fail) {
        case T::Plugin: why = tx("render.bad.plugin"); break;
        case T::Speech: why = tx("render.bad.speech"); break;
        case T::Device: why = tx("render.bad.device"); break;
        case T::Encoder: why = tx("render.bad.encoder"); break;
        case T::Full: why = tx("render.bad.full").arg(diskName(rootOf(r.file.empty() ? fp(o.file) : r.file))); break;
        case T::TooBig: why = tx("render.fat"); break;
        case T::Source: why = tx("render.bad.source").arg(QFileInfo(QString::fromStdString(r.source)).fileName()); break;
        case T::Stuck: why = tx("render.bad.stuck"); break;
        case T::Name: why = tx("render.bad.name").arg(QDir::toNativeSeparators(file)); break;
        default: why = tx("render.bad.disk").arg(disk); break;
        }
        return tell(core::MessageKind::Error, tx("render.failed").arg(QFileInfo(o.file).fileName()), why, {}, true, false, std::int64_t(r.seconds * 1000));
    }
    const quint64 bytes = quint64(QFileInfo(file).size());
    // Следующая прикидка точнее: сколько вышло на самом деле
    core::RenderLessons l = core::RenderLessons::read(fromQt(m_settings.value(QStringLiteral("renderLessons")).toObject()));
    core::RenderJob done{o.setup, o.frame, o.clock, sound};
    if (r.cpuInstead) done.setup.cpu = true;
    core::renderLearnSize(l, done, double(bytes));
    if (!m_renderPlayed) core::renderLearnSpeed(l, done, r.filmed);
    m_settings.set(QStringLiteral("renderLessons"), toQt(l.json()));

    const qint64 s = qMax<qint64>(1, qRound64(r.seconds));
    QStringList text{tx("render.done.text").arg(QStringLiteral("%1×%2").arg(o.frame.w).arg(o.frame.h), renderFps(o.clock.num, o.clock.den), sizeText(bytes, 2),
                                                s < 60 ? tx("render.took.s").arg(s) : s < 3600 ? tx("render.took.m").arg(s / 60).arg(s % 60) : tx("render.took.h").arg(s / 3600).arg(s / 60 % 60))};
    if (r.renamed != render::Renamed::No) text << tx(r.renamed == render::Renamed::Busy ? "render.name.busy" : r.renamed == render::Renamed::Used ? "render.name.used" : "render.name.there").arg(QFileInfo(o.file).fileName());
    if (r.cpuInstead) text << tx("render.cpu.instead");
    if (r.noCover) text << tx("render.no.cover");
    for (const auto &[f, n] : r.damaged) text << tx("render.damaged").arg(QFileInfo(QString::fromStdString(f)).fileName(), QString::number(n));
    const auto level = [](double v) { return QLocale(QLocale::Russian).toString(v, 'f', 1).replace(u'-', u'−'); };
    if (o.setup.norm == core::RenderNorm::Keep) {
        if (r.sounded && r.sound.peak > 1.0001) text << tx("render.over").arg(level(20 * std::log10(r.sound.peak)));
    } else if (r.sounded && r.sound.lufs && !r.sound.reached) {
        const double goal = core::renderLoudness(o.setup.norm);
        if (*r.sound.lufs < goal - 1) text << tx(r.sound.gain >= 19.99 ? "render.quiet" : "render.less.loud").arg(level(*r.sound.lufs)).arg(level(goal).section(u',', 0, 0));
    }
    tell(core::MessageKind::Done, tx("render.done").arg(name), text.join(u'\n'),
         {{tx("render.open"), [this, file] { openFile(file); }, {}}, {tx("render.show"), [this, file] { showFile(file); }, {}}}, true, false, std::int64_t(r.seconds * 1000));
}
