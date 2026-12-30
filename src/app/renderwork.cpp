// Окно программы: «Рендер» — открыть окно, проверить имя, папку и место, запомнить настройки, запустить.
#include "app.h"
#include "baker.h"
#include "beforerender.h"
#include "catalog.h"
#include "compound.h"
#include "download.h"
#include "face.h"
#include "files.h"
#include "fontshop.h"
#include "log.h"
#include "mainwindow.h"
#include "erasing.h"
#include "report.h"
#include "storage.h"
#include "offwindow.h"
#include "still.h"
#include "take.h"
#include "timecode.h"
#include "untouched.h"
#include <QApplication>
#include <QDir>
#include <QBuffer>
#include <QFileDialog>
#include <QSaveFile>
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

}  // namespace

struct RenderChecked {
    bool folder = false, writes = false, tooLong = false, used = false, exists = false, fat = false;
    struct Space { fs::path root; double need = 0; std::uint64_t free = 0; };
    std::vector<Space> less;                       // где может не хватить
};

namespace {
using Checked = RenderChecked;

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

struct MainWindow::RenderAnswers {
    std::set<std::string> agreed;                  // «file:путь», «plugin:имя», «font:имя», «cube:путь»
    QStringList files;                             // без каких файлов
    bool replace = false, fat = false;
    std::map<fs::path, std::uint64_t> space;       // на каком диске и сколько было свободно, когда согласились
    core::Id project;
    int turn = 0;
};

struct MainWindow::RenderRun {
    RenderOrder order;
    AnswersPtr answers;
    render::TakeJob job;
    std::shared_ptr<std::atomic<bool>> off;        // «Выключить компьютер в конце»: меняется и по ходу
    std::shared_ptr<void> hold;                    // прежняя папка данных проекта
};

void MainWindow::makeRender() {
    m_renderFiles = std::make_shared<RenderFiles>();
    connect(m_render, &QAbstractButton::clicked, this, [this] { m_commands.trigger(QStringLiteral("render")); });
    connect(m_tasks, &Tasks::changed, this, [this] { showRender(); });
    connect(m_tasks, &Tasks::ticked, this, [this] { m_renderPlayed = m_renderPlayed || m_player->playing(); renderTick(); });
    connect(m_workspace, &Workspace::changed, this, [this] {
        std::vector<fs::path> l;
        m_workspace->whole().each<core::Media>([&](const core::Media &m) { if (!m.path.empty()) l.push_back(core::realPath(m.path)); });
        m_renderFiles->set(std::move(l));
        if (!m_renderKnown && core::projectEnd(m_workspace->film()) > 0) checkCard();
    });
    pickRender = [this](const QString &now) {
        return QFileDialog::getExistingDirectory(m_renderWindow ? static_cast<QWidget *>(m_renderWindow) : this, tx("render.pick"), QDir(now).exists() ? now : QString());
    };
    pickFrame = [this](const QString &now) { return QFileDialog::getSaveFileName(this, tx("frame.title"), now, tx("frame.filter")); };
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
        m_renderCan = renderCard ? renderCard() : *can;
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
    const QString why = renderTask() ? QString() : renderBlocked();      // идёт рендер — кнопка открывает его ход
    // Одно место на оба условия: другая задача не мешает и есть что рендерить
    m_render->setEnabled(renderTask() || (why.isEmpty() && m_commands.item(QStringLiteral("render")).enabled));
    m_render->setToolTip(why);
    Tooltips::setKey(m_render, why.isEmpty() ? m_commands.key(QStringLiteral("render")) : QString());
}

void MainWindow::openRender() {
    if (m_renderWindow && m_renderWindow->isVisible()) return m_renderWindow->raise();      // закрытое удаляется чуть позже
    if (m_voice->refuse()) return;
    if (const int id = renderTask()) return m_tasks->openWindow(id);
    if (const QString why = renderBlocked(); !why.isEmpty()) { m_messages->show(core::MessageKind::Info, why); return; }
    m_player->pause();
    const core::Project &p = m_workspace->film();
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

    a.original = [this](const core::RenderSetup &s, const core::RenderSpan &span, RenderAsk::Copied done) { lookOriginal(s, span, std::move(done)); };
    a.erasing = [this, p](const core::RenderSpan &span) { return eraseSeconds(p, span); };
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

// ---------------------------------------------------------------- «Сохранить кадр…»

QString MainWindow::takeBlocked() const {
    for (const core::Task *t : m_tasks->list().ordered()) if (t->group == core::TaskGroup::Hand) return tx("frame.blocked").arg(m_tasks->name(t->id));
    return {};
}

void MainWindow::saveFrame() {
    if (const QString why = takeBlocked(); !why.isEmpty()) { m_messages->show(core::MessageKind::Info, why, tx("frame.blocked.text")); return; }
    m_player->pause();
    const core::Project p = m_workspace->project();        // открытая вкладка: ролик или составной
    if (core::projectEnd(p) <= 0) { m_messages->show(core::MessageKind::Info, tx("render.empty")); return; }
    const core::Grid grid(p);
    const std::int64_t at = grid.time(grid.frame(m_player->place()));
    const fs::path project = m_workspace->session().file();
    QString folder = m_settings.value(QStringLiteral("frameFolder")).toString();
    if (folder.isEmpty() || !QDir(folder).exists()) folder = project.empty() ? QString() : qs(project.parent_path());
    if (folder.isEmpty() || !QDir(folder).exists()) folder = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    const QString name = (project.empty() ? tx("frame.project") : m_workspace->name()) + u' ' + QString::fromStdString(core::fileTime(double(at) / double(core::kFlicks))) + QStringLiteral(".png");
    QString file = pickFrame(folder + u'/' + name);
    if (file.isEmpty()) return;
    m_settings.set(QStringLiteral("frameFolder"), QFileInfo(file).path());
    if (file.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)) return takeFrame(p, at, file);
    // Окно Windows спрашивало про имя без «.png»
    file += QStringLiteral(".png");
    if (!QFileInfo::exists(file)) return takeFrame(p, at, file);
    (new Question(this, tx("render.there").arg(QFileInfo(file).fileName()), {}, {{tx("cancel"), {}}, {tx("render.replace"), [this, p, at, file](bool) { takeFrame(p, at, file); }}}))->ask();
}

void MainWindow::takeFrame(const core::Project &p, std::int64_t at, const QString &file) {
    if (!needEraser(p, at, at + 1, {tx("menu.save.frame"), [this, p, at, file] { writeFrame(p, at, file); }})) writeFrame(p, at, file);
}

void MainWindow::writeFrame(const core::Project &p, std::int64_t at, const QString &file) {
    const auto failed = [this](const QString &why) { tell(core::MessageKind::Error, tx("frame.failed"), why, {}, false, false, 0); };
    if (m_renderFiles->has(fp(file))) return failed(tx("render.used"));
    player::Still::Shot s;
    s.project = p;
    s.time = at;
    s.captions = s.mark = s.film = true;
    s.clear = m_renderPlace["id"].toString() == QString::fromStdString(m_workspace->session().id().text()) && !m_renderPlace["clear"].toObject().isEmpty();
    auto still = std::make_shared<player::Still>(m_player->stage().indexes(), [card = m_player->stage().baker() ? m_player->stage().baker()->card() : std::nullopt] { return card; });
    m_savers.push_back(still);
    still->ask(std::move(s), [this, file, failed, key = still.get()](int w, int h, std::vector<std::uint32_t> dots) {
        QString why;
        if (w <= 0) why = tx(h == 2 ? "erase.failed.film" : h ? "render.bad.stuck" : "render.bad.device");
        else {
            // Сначала целиком в памяти: прежний файл заменяется готовым
            QByteArray png;
            QBuffer to(&png);
            to.open(QIODevice::WriteOnly);
            const bool clear = std::any_of(dots.begin(), dots.end(), [](std::uint32_t v) { return v >> 24 != 255; });
            QImage(reinterpret_cast<const uchar *>(dots.data()), w, h, w * 4, clear ? QImage::Format_ARGB32 : QImage::Format_RGB32).save(&to, "PNG");
            const QString folder = QFileInfo(file).path();
            QSaveFile f(file);
            if (!QDir(folder).exists()) why = tx("frame.no.folder");
            else if (!f.open(QIODevice::WriteOnly)) why = tx("frame.no.write");
            else if (png.isEmpty() || f.write(png) != png.size() || !f.commit()) {
                const std::uint64_t left = core::freeSpace(fp(folder));
                why = tx(left && left < std::uint64_t(png.size()) ? "render.bad.full" : "render.bad.disk").arg(diskName(rootOf(fp(folder))));
            }
        }
        QMetaObject::invokeMethod(this, [this, file, failed, why, key] {
            std::erase_if(m_savers, [&](const auto &x) { return x.get() == key; });       // видеопамять — тем, кто работает
            if (!why.isEmpty()) return failed(why);
            m_messages->show(core::MessageKind::Done, tx("frame.done").arg(QFileInfo(file).fileName()), {}, {{tx("render.show"), [this, file] { showFile(file); }, {}}});
        }, Qt::QueuedConnection);
    });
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
        auto ans = std::make_shared<RenderAnswers>();
        ans->project = m_workspace->session().opened();
        ans->turn = ++m_renderTurn;
        // «Отмена» в любом из вопросов возвращает в окно
        askPlace(w, *got, order, ans, [this, w, ans](const RenderOrder &o) {
            if (w) w->close();
            askLacks([this] { return m_workspace->film(); }, o, ans, [this, o, ans] { fetchThenRender(o, ans); });
        });
    });
}

void MainWindow::askPlace(QWidget *over, const RenderChecked &got, RenderOrder o, AnswersPtr a, std::function<void(const RenderOrder &)> go) {
    struct Ask { QString title, text, yes; };
    QList<Ask> asks;
    if (got.exists && !a->replace) asks << Ask{tx("render.there").arg(QFileInfo(o.file).fileName()), tx("render.there.text"), tx("render.replace")};
    for (const Checked::Space &s : got.less) {
        // Согласились, когда было столько же: мелкие колебания не в счёт
        if (const auto i = a->space.find(s.root); i != a->space.end() && double(s.free) > double(i->second) * .95) continue;
        asks << Ask{tx("render.space").arg(diskName(s.root)), tx("render.space.text").arg(sizeText(quint64(s.need), 2), sizeText(s.free, 2)), tx("render.anyway")};
    }
    if (got.fat && !a->fat) asks << Ask{tx("render.fat"), tx("render.fat.text"), tx("render.anyway")};
    o.replace = got.exists;
    auto next = std::make_shared<std::function<void(int)>>();
    *next = [this, over = QPointer<QWidget>(over), asks, o, a, got, go, weak = std::weak_ptr(next)](int i) {
        if (!over) return;
        if (i == asks.size()) {
            a->replace = a->replace || got.exists;
            a->fat = a->fat || got.fat;
            for (const Checked::Space &s : got.less) a->space[s.root] = s.free;
            return go(o);
        }
        auto *q = new Question(over, asks[i].title, asks[i].text, {{tx("cancel"), {}}, {asks[i].yes, [again = weak.lock(), i](bool) { (*again)(i + 1); }}});
        m_renderQuestion = q;
        q->ask();
    };
    (*next)(0);
}

// ---------------------------------------------------------------- «Перед рендером»

struct MainWindow::RenderLacks {
    std::vector<core::Media> files;
    struct Plugin { QString name; QStringList tracks; bool broken = false; };      // broken — есть, но не загрузился
    QList<Plugin> plugins;
    QStringList fonts;
};

namespace {
QString listed(const QStringList &l) { return l.size() <= 4 ? l.join(QStringLiteral(", ")) : tx("before.more").arg(l.mid(0, 3).join(QStringLiteral(", "))).arg(l.size() - 3); }
}  // namespace

void MainWindow::askLacks(std::function<core::Project()> project, const RenderOrder &o, AnswersPtr a, std::function<void()> go) {
    struct Got { core::RenderNeeds needs; RenderLacks lacks; bool noCover = false; };
    auto got = std::make_shared<Got>();
    // Какие плагины уже пробовали загрузить для просмотра и не вышло, знает только он
    std::set<std::string> broken;
    const core::Project p = project();
    const auto from = o.span.from, to = o.span.to;
    {
        sound::Plugs &plugs = m_player->transport().mixer().plugs();
        for (const auto &x : core::renderNeeds(p, from, to, o.setup.subs, !o.part).plugins)
            if (const auto i = x.inner ? std::nullopt : plugs.info(x.owner, x.id); i && i->state == sound::PlugState::Failed) broken.insert(x.name);
    }
    report::background(this, [got, p, from, to, subs = o.setup.subs, whole = !o.part, broken, list = m_plugins->list()] {
        got->needs = core::renderNeeds(p, from, to, subs, whole);
        const auto there = [](const std::string &path) { std::error_code ec; return fs::exists(core::realPath(path), ec); };
        for (const core::Media &m : got->needs.files) if (!there(m.path)) got->lacks.files.push_back(m);
        for (const auto &x : got->needs.plugins) {
            std::error_code ec;
            const std::string other = list.pathOf(x.cid);
            const bool have = (!x.path.empty() && fs::exists(core::fromUtf8(x.path), ec)) || (!other.empty() && fs::exists(core::fromUtf8(other), ec));
            if (have && !broken.contains(x.name)) continue;
            const QString name = QString::fromStdString(x.name), track = x.track.empty() ? tx("before.film") : QString::fromStdString(x.track);
            auto i = std::find_if(got->lacks.plugins.begin(), got->lacks.plugins.end(), [&](const RenderLacks::Plugin &y) { return y.name == name; });
            if (i == got->lacks.plugins.end()) i = got->lacks.plugins.insert(i, {name, {}, have});
            if (!i->tracks.contains(track)) i->tracks << track;
        }
        if (const auto all = letters::systemFonts()) for (const std::string &f : got->needs.fonts) if (!all->known(f)) got->lacks.fonts << QString::fromStdString(f);
        got->noCover = got->needs.cover && (got->needs.coverPath.empty() || !there(got->needs.coverPath));
    }, [this, got, project, o, a, go] {
        if (!m_editing || !(m_workspace->session().opened() == a->project)) return;
        const auto is = [&](const char *kind, const QString &what) { return a->agreed.contains(kind + what.toStdString()); };
        QList<BeforeWindow::Row> rows;
        std::vector<std::string> keys;
        QStringList files, cubes;
        const auto named = [&](const char *kind, const std::vector<core::Media> &l, bool cube) {
            QList<core::Media> r;
            for (const core::Media &m : l) if ((m.type == int(core::MediaType::Cube)) == cube && !is(kind, QString::fromStdString(m.path))) { r << m; keys.push_back(kind + m.path); }
            return r;
        };
        const auto names = [](const QList<core::Media> &l) { QStringList r; for (const core::Media &m : l) r << QFileInfo(QString::fromStdString(m.path)).fileName(); return r; };
        if (const auto l = named("file:", got->lacks.files, false); !l.isEmpty()) {
            files = names(l);
            const auto all = [&](core::MediaType t) { return std::all_of(l.begin(), l.end(), [t](const core::Media &m) { return m.type == int(t); }); };
            const bool one = l.size() == 1, song = all(core::MediaType::Audio), pic = all(core::MediaType::Image);
            rows << BeforeWindow::Row{QStringLiteral("film"), tx(!one ? "before.files" : song ? "before.sound" : pic ? "before.picture" : "before.video").arg(listed(files)),
                                      tx(song ? (one ? "before.sound.text" : "before.sounds.text") : pic ? (one ? "before.picture.text" : "before.pictures.text") : one ? "before.video.text" : "before.files.text"), true};
        }
        if (const auto l = named("cube:", got->lacks.files, true); !l.isEmpty()) {
            cubes = names(l);
            rows << BeforeWindow::Row{QStringLiteral("fx"), tx(l.size() == 1 ? "before.cube" : "before.cubes").arg(listed(cubes)), tx("before.cube.text"), rows.isEmpty()};
        }
        for (const bool broken : {false, true}) {
            QStringList l, tracks;
            for (const auto &x : got->lacks.plugins) if (x.broken == broken && !is("plugin:", x.name)) {
                l << x.name;
                keys.push_back("plugin:" + x.name.toStdString());
                for (const QString &t : x.tracks) if (!tracks.contains(t)) tracks << t;
            }
            if (l.isEmpty()) continue;
            const bool one = l.size() == 1;
            rows << BeforeWindow::Row{QStringLiteral("spk"), tx(broken ? (one ? "before.plug.bad" : "before.plugs.bad") : one ? "before.plug" : "before.plugs").arg(listed(l)),
                                      tracks.size() == 1 ? tx(one ? "before.plug.text" : "before.plugs.text").arg(tracks[0]) : tx("before.plug.many").arg(listed(tracks))};
        }
        QStringList fonts;
        for (const QString &f : got->lacks.fonts) if (!is("font:", f) && !(m_fonts->find(f) && m_fonts->find(f)->here)) { fonts << f; keys.push_back("font:" + f.toStdString()); }
        if (!fonts.isEmpty()) rows << BeforeWindow::Row{QStringLiteral("sub"), tx(fonts.size() == 1 ? "before.font" : "before.fonts").arg(listed(fonts)), tx(fonts.size() == 1 ? "before.font.text" : "before.fonts.text")};

        // Предупреждения: в этом же окне, а без него — плашками. По одному разу на рендер
        const bool window = !rows.isEmpty();
        const auto warn = [&](const char *key, const QString &icon, const QString &title, const QString &text, const QString &toast) {
            if (is("warn:", QLatin1String(key))) return;
            if (window) { rows << BeforeWindow::Row{icon, title, text}; keys.push_back(std::string("warn:") + key); }
            else { a->agreed.insert(std::string("warn:") + key); m_messages->show(core::MessageKind::Info, toast); }
        };
        if (got->needs.solo) warn("solo", QStringLiteral("spk"), tx("before.solo"), tx("before.solo.text"), tx("before.solo.toast"));
        if (!got->needs.deaf.empty()) {
            QStringList l;
            for (const std::string &t : got->needs.deaf) l << (t.empty() ? tx("before.film") : QString::fromStdString(t));
            warn("noise", QStringLiteral("spk"), tx("before.noise").arg(listed(l)), tx("before.noise.text"), tx("before.noise.toast").arg(listed(l)));
        }
        if (got->noCover) {
            const bool none = got->needs.coverPath.empty();
            warn("cover", QStringLiteral("frm"), tx(none ? "before.cover.none" : "before.cover"), tx("before.cover.text"), tx(none ? "before.cover.none.toast" : "before.cover.toast"));
        }
        if (!window) return go();
        whenFree([this, rows, keys, files = files + cubes, project, o, a, go] {
            if (!(m_workspace->session().opened() == a->project)) return;
            m_before = new BeforeWindow(this, rows);
            m_before->onGo = [a, keys, files, go] { a->agreed.insert(keys.begin(), keys.end()); a->files += files; go(); };
            m_before->onFind = [this, project, o, a, go] { lookForLost(false, [this, project, o, a, go] { askLacks(project, o, a, go); }); };
            m_before->ask();
        });
    });
}

void MainWindow::whenFree(std::function<void()> f) {
    if (!QApplication::activeModalWidget()) return f();
    QTimer::singleShot(300, this, [this, f = std::move(f)] { whenFree(f); });
}

// ---------------------------------------------------------------- скачивание и запуск после него

void MainWindow::fetchThenRender(const RenderOrder &o, AnswersPtr a) {
    if (needEraser(m_workspace->film(), o.span.from, o.span.to, {tx("render.start"), [this, o, a] { resumeRender(o, a); }})) return rememberRender(o);
    const auto go = [this, o, a](bool copy) {
        const Library::Wanted w{tx("render.start"), [this, o, a] { resumeRender(o, a); }};
        if (!copy && (renderFetch ? renderFetch(o, w) : fetchCoder(o.setup, w))) return rememberRender(o);
        startRender(o, a);
    };
    // Картинка возьмётся из исходника — кодировщик не понадобится, качать его незачем
    if (renderFetch || !o.setup.cpu || render::cpuCan(o.setup.codec) || !coderPath().empty()) return go(false);
    lookOriginal(o.setup, o.span, [this, a, go](std::optional<double> copy) {
        if (a->turn == m_renderTurn && m_editing && !renderTask() && !m_renderWindow && m_workspace->session().opened() == a->project) go(copy.has_value());
    });
}

void MainWindow::lookOriginal(const core::RenderSetup &s, const core::RenderSpan &span, std::function<void(std::optional<double>)> done) {
    const core::Project &p = m_workspace->film();
    if (!core::untouched(p, s, span)) return done({});     // видно и без чтения файла
    auto got = std::make_shared<std::optional<double>>();
    ++*m_originalBusy;
    report::background(this, [got, p, s, span, indexes = &m_player->stage().indexes(), stop = m_originalStop.get_token(), busy = m_originalBusy] {
        if (const auto o = render::originalOf(p, s, span, *indexes, stop)) *got = o->bytes;
        --*busy;
    }, [got, done = std::move(done)] { done(*got); });
}

// x264 и x265 — в отдельном ffmpeg.exe: он скачивается, когда понадобился впервые
bool MainWindow::fetchCoder(const core::RenderSetup &s, const Library::Wanted &w) {
    if (!s.cpu || render::cpuCan(s.codec) || !coderPath().empty()) return false;
    m_library->need(tx("render.need"), tx("render.need.note"), {m_library->find("ffmpeg")}, w);
    return true;
}

fs::path MainWindow::coderPath() const {
    const int i = m_library->find("ffmpeg");
    return i >= 0 && m_library->item(i).state == Library::State::Ready ? m_library->file(i, "ffmpeg.exe") : fs::path();
}

// Видеокарта не смогла, а ffmpeg.exe нет: рендер стоит, пока он скачивается, и сам начинается сначала. Из потока рендера
std::optional<fs::path> MainWindow::fetchNow(std::stop_token stop) {
    struct Wait { std::atomic<int> answer{0}; fs::path path; bool begun = false; };      // 1 — есть, 2 — не скачалось, −1 — отмена
    auto x = std::make_shared<Wait>();
    QMetaObject::invokeMethod(this, [this, x, stop] {
        if (x->path = coderPath(); !x->path.empty()) { x->answer = 1; return; }
        m_renderWaits = true;
        const int i = m_library->find("ffmpeg");
        const QString title = tx("render.card.no"), text = tx("render.card.no.text").arg(sizeText(m_library->models()[size_t(i)].size()));
        notify(title, text, true, false, 0);
        whenFree([this, x, i, title, text, stop] {
            if (stop.stop_requested()) return;
            const auto say = [this, x](int v) { if (x->answer) return; m_renderWaits = false; x->answer = v; };
            auto *q = new Question(this, title, text, {{tx("model.download"), [this, x, i, say](bool) {
                auto *watch = new QObject(this);
                const auto look = [this, x, i, say, watch] {
                    if (x->answer) return watch->deleteLater();
                    if (x->path = coderPath(); !x->path.empty()) { say(1); return watch->deleteLater(); }
                    if (m_library->taskOf(i)) { x->begun = true; return; }
                    if (x->begun || m_library->gone()) { say(2); watch->deleteLater(); }      // почему не скачалось, сказала плашка
                };
                connect(m_library, &Library::changed, watch, look);
                m_library->download({i}, tx("render.need.note"));
                look();
            }}, {tx("render.cancel"), [say](bool) { say(-1); }}});
            q->onCancel = [say] { say(-1); };
            m_renderQuestion = q;
            q->ask();
        });
    }, Qt::QueuedConnection);
    while (!x->answer && !stop.stop_requested()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (x->answer > 0) return x->answer == 1 ? x->path : fs::path();
    QMetaObject::invokeMethod(this, [this, x] {
        if (!x->answer) x->answer = -1;
        if (std::exchange(m_renderWaits, false) && m_renderQuestion) m_renderQuestion->close();
    }, Qt::QueuedConnection);
    return std::nullopt;
}

// Скачалось — может быть, через час: всё проверяется заново, но спрашивается только новое
void MainWindow::resumeRender(RenderOrder o, AnswersPtr a) {
    if (a->turn != m_renderTurn || !m_editing || !(m_workspace->session().opened() == a->project)) return;      // начали другой рендер или закрыли проект
    if (m_renderWindow && m_renderWindow->isVisible()) return m_renderWindow->raise();      // закрытое удаляется чуть позже
    if (const int id = renderTask()) return m_tasks->openWindow(id);
    if (m_voice->refuse()) return;
    if (const QString why = renderBlocked(); !why.isEmpty()) { m_messages->show(core::MessageKind::Info, why); return; }
    const core::Project &p = m_workspace->film();
    if (core::projectEnd(p) <= 0) { m_messages->show(core::MessageKind::Info, tx("render.empty")); return; }
    // Проект могли изменить: длина и кадры — нынешние
    const auto part = o.part ? core::renderPart(p) : std::nullopt;
    const double was = double(std::max<std::int64_t>(1, o.clock.frames));
    o.part = part.has_value();
    o.span = part ? *part : core::renderWhole(p);
    o.frame = core::renderFrame(o.setup, p.settings()->width, p.settings()->height);
    o.clock = core::renderClock(p, o.setup, o.span);
    o.bytes *= double(o.clock.frames) / was;
    auto got = std::make_shared<Checked>();
    std::vector<fs::path> files;
    { std::lock_guard g(m_renderFiles->lock); files = m_renderFiles->list; }
    const double seconds = double(o.clock.frames) * double(o.clock.den) / double(o.clock.num);
    report::background(this, [got, file = fp(o.file), files, bytes = o.bytes, seconds, temp = renderTemp()] { *got = check(file, files, bytes, seconds, temp); }, [this, got, o, a] {
        using F = RenderWindow::Field;
        if (a->turn != m_renderTurn || !m_editing || renderTask() || m_renderWindow) return;
        const char *why = !got->folder ? "render.no.folder" : got->tooLong ? "render.long" : !got->writes ? "render.no.write" : got->used ? "render.used" : nullptr;
        if (why) {
            openRender();
            if (!m_renderWindow) return;
            m_renderWindow->nameField()->setText(o.name);
            m_renderWindow->folderField()->setText(o.folder);
            return m_renderWindow->refuse(tx(why), got->tooLong || got->used ? F::Name : F::Folder);
        }
        askPlace(this, *got, o, a, [this, a](const RenderOrder &now) {
            askLacks([this] { return m_workspace->film(); }, now, a, [this, now, a] { startRender(now, a); });
        });
    });
}

void MainWindow::rememberRender(const RenderOrder &o) {
    // Что помнится: общее — программе, имя и прозрачный фон — проекту
    core::RenderSetup keep = o.setup;
    keep.clear = false;
    m_settings.set(QStringLiteral("render"), toQt(core::renderJson(keep)));
    m_settings.set(QStringLiteral("renderPreset"), o.preset);
    m_settings.set(QStringLiteral("renderFolder"), QDir::fromNativeSeparators(o.folder));
    m_renderPlace = {{"id", QString::fromStdString(m_workspace->session().id().text())}, {"name", o.name}};
    if (o.setup.clear) m_renderPlace["clear"] = toQt(core::renderJson(o.setup));
}

void MainWindow::startRender(const RenderOrder &o, AnswersPtr a) {
    rememberRender(o);
    auto run = std::make_shared<RenderRun>();
    run->order = o;
    run->answers = std::move(a);
    run->off = std::make_shared<std::atomic<bool>>(o.off);
    run->hold = m_workspace->session().holdData();
    render::TakeJob *job = &run->job;
    job->project = m_workspace->film();
    job->setup = o.setup;
    job->span = o.span;
    job->to = fp(o.file);
    job->replace = o.replace;
    job->temp = renderTemp();
    job->indexes = &m_player->stage().indexes();
    job->have.edits = m_player->edits();
    job->have.speech = m_player->speech();
    job->fits = m_fit->store();
    job->wait = [stage = &m_player->stage()] { return stage->painting(); };
    job->used = [files = m_renderFiles](const fs::path &p) { return files->has(p); };
    runRender(run);
}

int MainWindow::renderTask() const {
    for (const core::Task *t : m_tasks->list().ordered()) if (t->group == core::TaskGroup::Render) return t->id;
    return 0;
}

void MainWindow::runRender(std::shared_ptr<RenderRun> run) {
    m_offTimer.stop();                         // новый рендер — прежнее «выключить» уже не к месту
    if (m_offWindow) m_offWindow->close();
    const std::optional<LUID> card = m_player->stage().baker() ? m_player->stage().baker()->card() : std::nullopt;
    run->job.device = [card](Microsoft::WRL::ComPtr<ID3D11Device> &d, Microsoft::WRL::ComPtr<ID3D11DeviceContext> &c) { return card && player::quietDevice(*card, d, c); };
    run->job.coder = coderPath();
    auto out = std::make_shared<render::TakeResult>();
    m_renderPlayed = false;
    const RenderOrder &o = run->order;

    TaskSpec s;
    s.group = core::TaskGroup::Render;
    s.kind = "render";
    s.project = true;
    s.text = {tx("top.render"), tx("render.note"), tx("render.stop"), tx("render.stop.text"), tx("render.busy"), tx("render.busy.text"), QFileInfo(o.file).fileName()};
    s.askAfter = 60000;
    s.check = tx("render.off");
    s.checked = run->off;
    s.work = [this, run, out, with = renderWith, held = m_player->stage().baker() ? m_player->stage().baker()->held() : nullptr](TaskControl &c) {
        // Кэш собранных кадров на это время уступает видеокарту
        struct Hold {
            std::shared_ptr<std::atomic<int>> n;
            explicit Hold(std::shared_ptr<std::atomic<int>> x) : n(std::move(x)) { if (n) ++*n; }
            ~Hold() { if (n) --*n; }
        } hold(held);
        render::TakeJob job = run->job;
        job.agree = [this, run](const std::vector<std::string> &names, std::stop_token stop) { return agreeRender(run, names, stop); };
        job.fetch = [this](std::stop_token stop) { return fetchNow(stop); };
        job.progress = [&c](const render::TakeNow &n) {
            const char *sound = n.sound == sound::Doing::Plugin ? "render.do.plugin" : n.sound == sound::Doing::Speech ? "render.do.speech" : n.sound == sound::Doing::Fit ? "render.do.fit" : "render.do.sound";
            c.doing(n.step == render::TakeStep::Sound ? tx(sound) : n.step == render::TakeStep::Film ? tx("render.do.film").arg(n.done).arg(n.all) : tx("render.do.finish"));
            c.part(n.step == render::TakeStep::Sound ? -1 : n.percent / 100.);
        };
        *out = with ? with(job, c.stop()) : render::takeAll(job, c.stop());
    };
    s.done = [this, run, out](bool stopped) { renderDone(run, *out, stopped); };
    core::note("render.start", {{"codec", int(o.setup.codec)}, {"cpu", int(o.setup.cpu)}, {"w", o.frame.w}, {"h", o.frame.h}, {"frames", o.clock.frames}});
    ShutdownBlockReasonCreate(HWND(winId()), tx("render.block").toStdWString().c_str());
    m_tasks->start(std::move(s));
    renderTick();
}

// Плагин есть, а загрузиться для ролика не смог: рендер стоит и ждёт ответа. Зовётся из его потока
bool MainWindow::agreeRender(std::shared_ptr<RenderRun> run, const std::vector<std::string> &names, std::stop_token stop) {
    auto answer = std::make_shared<std::atomic<int>>(0);       // 1 — продолжать, −1 — нет
    QMetaObject::invokeMethod(this, [this, run, names, answer, stop] {
        QStringList l;
        for (const std::string &n : names) if (!run->answers->agreed.contains("plugin:" + n)) l << QString::fromStdString(n);
        if (l.isEmpty()) { *answer = 1; return; }
        m_renderWaits = true;
        const QString title = tx(l.size() == 1 ? "before.plug.bad" : "before.plugs.bad").arg(listed(l)), text = tx("before.late.text");
        notify(title, text, true, false, 0);
        whenFree([this, run, l, title, text, answer, stop] {
            if (stop.stop_requested()) return;
            const auto say = [this, answer](int v) { m_renderWaits = false; *answer = v; };
            auto *q = new Question(this, title, text, {{tx("before.go"), [run, l, say](bool) { for (const QString &n : l) run->answers->agreed.insert("plugin:" + n.toStdString()); say(1); }}, {tx("cancel"), [say](bool) { say(-1); }}});
            q->onCancel = [say] { say(-1); };
            m_renderQuestion = q;
            q->ask();
        });
    }, Qt::QueuedConnection);
    while (!*answer && !stop.stop_requested()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (*answer) return *answer > 0;
    QMetaObject::invokeMethod(this, [this] { if (std::exchange(m_renderWaits, false) && m_renderQuestion) m_renderQuestion->close(); }, Qt::QueuedConnection);
    return false;
}

// Ход — в кнопке, на значке в панели задач и у сторожа
void MainWindow::renderTick() {
    const int id = renderTask();
    const double part = id ? m_tasks->part(id) : -1;
    const QString text = id ? tx("task.percent").arg(core::percent(qMax(0., part))) : tx("top.render");
    m_render->setPart(id ? qMax(0., part) : -1);
    if (m_render->text() != text) { m_render->setText(text); arrange(); }
    if (GuardBlock *b = guardBlock()) b->render = id ? core::percent(qMax(0., part)) : -1;
    if (id) m_taskbar.set(m_tasks->question() || m_renderWaits ? Taskbar::Waits : part < 0 ? Taskbar::Unknown : Taskbar::Going, qMax(0., part));
    else if (m_taskbar.state() != Taskbar::Failed) m_taskbar.set(Taskbar::None);
}

void MainWindow::renderDone(std::shared_ptr<RenderRun> run, const render::TakeResult &r, bool stopped) {
    using T = render::TakeFail;
    const RenderOrder &o = run->order;
    ShutdownBlockReasonDestroy(HWND(winId()));
    renderTick();
    core::note("render.end", {{"fail", int(r.fail)}, {"ms", std::int64_t(r.seconds * 1000)}, {"direct", int(r.film.direct)}, {"ease", r.film.ease}, {"restarts", r.restarts}, {"cpu", int(r.cpuInstead)}, {"copy", int(r.copied)}});
    if (r.fail == T::Stopped || (stopped && r.fail != T::None)) return tell(core::MessageKind::Info, tx("render.stopped"), {}, {}, false, false, 0);
    const QString file = qs(r.file.empty() ? fp(o.file) : r.file);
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
        case T::Erase: why = tx("erase.failed.film"); break;
        case T::Name: why = tx("render.bad.name").arg(QDir::toNativeSeparators(file)); break;
        default: why = tx("render.bad.disk").arg(disk); break;
        }
        static const char *const names[] = {"None", "Stopped", "Plugin", "Speech", "Device", "Encoder", "Disk", "Full", "TooBig", "Source", "Stuck", "Name", "Erase"};
        QStringList details{tx("error.kind").arg(QLatin1String(names[int(r.fail)]))};
        if (!r.film.encoder.empty()) details << QString::fromStdString(r.film.encoder);
        if (!r.film.detail.empty()) details << QString::fromStdString(r.film.detail);
        return renderFailed(run, why, details.join(u'\n'));
    }
    const quint64 bytes = quint64(QFileInfo(file).size());
    // Следующая прикидка точнее: сколько вышло на самом деле
    core::RenderLessons l = core::RenderLessons::read(fromQt(m_settings.value(QStringLiteral("renderLessons")).toObject()));
    core::RenderJob done{o.setup, o.frame, o.clock, r.sounded};
    if (r.cpuInstead || r.cardInstead) done.setup.cpu = r.cpuInstead;
    if (!r.copied) {                               // взятое из исходника о кодировщике ничего не говорит
        core::renderLearnSize(l, done, double(bytes));
        // Со «Стереть» время зависит от масок, а не от кодировщика
        if (!m_renderPlayed && core::eraseWork(run->job.project, o.span.from, o.span.to) <= 0) core::renderLearnSpeed(l, done, r.filmed);
        m_settings.set(QStringLiteral("renderLessons"), toQt(l.json()));
    }

    const qint64 s = qMax<qint64>(1, qRound64(r.seconds));
    QStringList text{QFileInfo(file).fileName(), tx("render.done.text").arg(sizeText(bytes, 2), s < 60 ? tx("render.took.s").arg(s) : s < 3600 ? tx("render.took.m").arg(s / 60).arg(s % 60) : tx("render.took.h").arg(s / 3600).arg(s / 60 % 60))};
    if (r.renamed != render::Renamed::No) text << tx(r.renamed == render::Renamed::Busy ? "render.name.busy" : r.renamed == render::Renamed::Used ? "render.name.used" : "render.name.there").arg(QFileInfo(o.file).fileName());
    if (!run->answers->files.isEmpty()) text << tx("render.without.files").arg(listed(run->answers->files));
    if (!r.sound.without.empty()) { QStringList plugs; for (const std::string &n : r.sound.without) plugs << QString::fromStdString(n); text << tx("render.without.plugs").arg(listed(plugs)); }
    if (!r.fitted.empty() && m_workspace->session().opened() == run->answers->project) {
        const std::set<core::Id> wait = core::fitWaiting(m_workspace->whole()).imports;       // на таймлайне шаг ещё ждёт
        if (std::any_of(r.fitted.begin(), r.fitted.end(), [&](const core::Id &i) { return wait.contains(i); })) text << tx("render.fit.waits");
    }
    for (const std::string &f : r.unfit) text << tx("loud.failed").arg(QFileInfo(QString::fromStdString(f)).fileName()) + u'.';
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
    m_messages->show(core::MessageKind::Done, tx("render.done"), text.join(u'\n'),
                     {{tx("render.open"), [this, file] { openFile(file); }, {}}, {tx("render.show"), [this, file] { showFile(file); }, {}}}, true, true);
    notify(tx("render.done"), text.mid(0, 2).join(u'\n'), false, false, std::int64_t(r.seconds * 1000));
    if (*run->off) turnOffSoon();
}

// Снимок хранится, пока окно открыто: «Повторить» рендерит то же самое
void MainWindow::renderFailed(std::shared_ptr<RenderRun> run, const QString &why, const QString &details) {
    m_taskbar.set(Taskbar::Failed);
    const QString title = tx("render.failed").arg(QFileInfo(run->order.file).fileName());
    notify(title, why, true, false, 0);
    whenFree([this, run, title, why, details] {
        const auto off = [this] { if (!renderTask()) m_taskbar.set(Taskbar::None); };
        auto *q = new Question(this, title, why, {{tx("window.close"), [off](bool) { off(); }}, {tx("retry"), [this, run, off](bool) { off(); retryRender(run); }}}, {}, {details, {tx("report.offer"), [this](bool) { openReport(); }}});
        q->onCancel = off;
        m_renderQuestion = q;
        q->ask();
    });
}

// В снимке меняются только пути нашедшихся файлов
static core::Project found(const core::Project &snapshot, const core::Project &now) {
    core::Project all = core::everythingOf(snapshot);
    const core::Project live = core::everythingOf(now);
    bool any = false;
    core::everythingOf(snapshot).each<core::Media>([&](const core::Media &m) {
        const auto n = live.get<core::Media>(m.id);
        std::error_code ec;
        if (!n || n->path == m.path || m.path.empty() || fs::exists(core::realPath(m.path), ec)) return;
        core::Media x = m;
        x.path = n->path;
        x.size = n->size;
        x.print = n->print;
        all.put(x);
        any = true;
    });
    return any ? core::viewOf(all) : snapshot;
}

void MainWindow::retryRender(std::shared_ptr<RenderRun> run) {
    const RenderOrder &o = run->order;
    auto got = std::make_shared<Checked>();
    const double seconds = double(o.clock.frames) * double(o.clock.den) / double(o.clock.num);
    report::background(this, [got, file = fp(o.file), bytes = o.bytes, seconds, temp = renderTemp()] { *got = check(file, {}, bytes, seconds, temp); }, [this, run, got] {
        if (renderTask() || !m_editing) return;
        if (!got->folder) return renderFailed(run, tx("render.no.folder.now"), {});
        if (!got->writes) return renderFailed(run, tx("render.no.write.now"), {});
        if (!got->less.empty()) {
            const Checked::Space &s = got->less.front();
            return renderFailed(run, tx("render.space").arg(diskName(s.root)) + QStringLiteral(". ") + tx("render.space.text").arg(sizeText(quint64(s.need), 2), sizeText(s.free, 2)), {});
        }
        run->answers->project = m_workspace->session().opened();
        askLacks([this, run] { return run->job.project = found(run->job.project, m_workspace->whole()); }, run->order, run->answers, [this, run] {
            if (renderTask() || fetchCoder(run->order.setup, {tx("render.start"), [this, run] { retryRender(run); }})) return;
            runRender(run);
        });
    });
}

// ---------------------------------------------------------------- выключение компьютера

void MainWindow::turnOffSoon() {
    // Идёт задача, запущенная рукой, или запись — сначала пусть закончатся
    const auto busy = [this] { return !renderBlocked().isEmpty() || m_voice->active() || m_workspace->session().saving(); };
    const auto ask = [this] {
        m_offTimer.stop();
        m_offWindow = new OffWindow(tx("render.done"), offSeconds);
        m_offWindow->setAttribute(Qt::WA_DeleteOnClose);
        m_offWindow->onTime = [this] { turnOff(); };
        m_offWindow->ask();
    };
    if (!busy()) return ask();
    m_offTimer.disconnect();
    connect(&m_offTimer, &QTimer::timeout, this, [busy, ask] { if (!busy()) ask(); });
    m_offTimer.start(500);
    m_messages->show(core::MessageKind::Info, tx("off.later"), {}, {{tx("off.stay"), [this] { m_offTimer.stop(); }, [this] { return m_offTimer.isActive(); }}}, true);
}

void MainWindow::turnOff() {
    closeText();
    settleField(false);
    // Несохранённое — в файл восстановления; не записалось — компьютер остаётся включённым
    if (m_workspace->hasProject() && !m_workspace->session().drain(5000)) return tell(core::MessageKind::Error, tx("off.failed"), tx("off.unsaved"), {}, true, false, 0);
    savePlaces();
    m_settings.save();
    core::note("render.off", {});
    if (!powerOff || !powerOff()) tell(core::MessageKind::Error, tx("off.failed"), tx("off.refused"), {}, true, false, 0);
}
