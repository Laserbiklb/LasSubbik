// Шрифты из каталога и свои файлы: скачать в папку LasSubbik 2 или скопировать туда.
#include "dialog.h"
#include "files.h"
#include "fontshop.h"
#include "json.h"
#include "report.h"
#include "sha256.h"
#include "tasks.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <mutex>

namespace fs = std::filesystem;
using core::Fetch;

namespace {
fs::path fp(const QString &s) { return core::fromUtf8(s.toStdString()); }
constexpr const char *kLoad = ".load";                         // сюда качается; на место — когда готовы все файлы шрифта

// Занято другим — « (2)», « (3)»…
fs::path freeAt(const fs::path &dir, const fs::path &name) {
    std::error_code ec;
    fs::path p = dir / name;
    for (int n = 2; fs::exists(p, ec); ++n) p = dir / core::fromUtf8(core::toUtf8(name.stem()) + " (" + std::to_string(n) + ")" + core::toUtf8(name.extension()));
    return p;
}
bool sameFile(const fs::path &a, const fs::path &b) {
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
    std::string x, y;
    const auto go = [](std::uint64_t) { return true; };
    return core::sha256File(a, x, go) == core::Error::None && core::sha256File(b, y, go) == core::Error::None && x == y;
}
QString nameOf(const letters::FaceName &f) { return QString::fromStdString(f.style.empty() || f.style == "Regular" ? f.family : f.family + " " + f.style); }
}  // namespace

// ---------------------------------------------------------------- каталог

void FontShop::readCatalog(const QByteArray &json) {
    m_catalog.clear();
    core::Json j;
    if (!core::Json::parse(json.toStdString(), j)) return;
    const std::string commit = j["commit"].toString();
    for (const core::Json &f : j["fonts"].array()) {
        CatalogFont c;
        c.name = QString::fromStdString(f["name"].toString());
        c.group = int(f["group"].toInt());
        c.faces = int(f["faces"].toInt());
        c.size = std::uint64_t(f["size"].toInt());
        c.russian = f["russian"].isNull() || f["russian"].toBool();
        c.row = int(m_catalog.size());
        c.ready = !commit.empty() && !f["files"].array().empty();
        for (const core::Json &x : f["files"].array()) {
            core::RemoteFile r;
            const std::string path = x["path"].toString();
            r.name = path.substr(path.rfind('/') + 1);
            r.size = std::uint64_t(x["size"].toInt());
            r.sha256 = x["sha256"].toString();
            const std::string at = QUrl::toPercentEncoding(QString::fromStdString(path), "/").toStdString();
            r.urls = {"https://raw.githubusercontent.com/google/fonts/" + commit + "/" + at, "https://cdn.jsdelivr.net/gh/google/fonts@" + commit + "/" + at};
            c.ready = c.ready && r.size && r.sha256.size() == 64;
            c.files.push_back(std::move(r));
        }
        if (!c.name.isEmpty() && c.group >= 0 && c.group < core::kFontGroups) m_catalog.push_back(std::move(c));
    }
}

// Список: что есть на компьютере, и каталог; чего нет — отмечено
void FontShop::merge() {
    std::erase_if(m_fonts, [](const core::FontInfo &f) { return !f.here; });
    for (auto &f : m_fonts) f.group = -1;
    // Разделы каталога идут в его порядке, поэтому его шрифты стоят в списке подряд
    std::vector<core::FontInfo> all;
    for (const CatalogFont &c : m_catalog) {
        const std::string n = c.name.toStdString();
        const auto i = std::find_if(m_fonts.begin(), m_fonts.end(), [&](const auto &f) { return core::sameFont(f.name, n); });
        core::FontInfo f{n, c.faces, c.russian, false, c.group, c.size, 0};
        if (i != m_fonts.end()) { f = *i; f.group = c.group; f.size = c.size; m_fonts.erase(i); }
        all.push_back(std::move(f));
    }
    all.insert(all.end(), m_fonts.begin(), m_fonts.end());
    m_fonts = std::move(all);
}

const FontShop::CatalogFont *FontShop::catalog(const QString &name) const {
    for (const CatalogFont &c : m_catalog) if (c.name.compare(name, Qt::CaseInsensitive) == 0) return &c;
    return nullptr;
}
bool FontShop::loadable(const QString &name) const { const auto *c = catalog(name); return c && c->ready && net.tasks && net.http && !m_folder.isEmpty(); }

QImage FontShop::sample(const QString &name) {
    const auto *c = catalog(name);
    if (!c) return {};
    if (m_samples.isNull() && !m_sampling) {
        m_sampling = true;
        const auto i = std::make_shared<QImage>();
        report::background(this, [i] { // В файле — серым, насколько видна буква
        const QImage g = QImage(QStringLiteral(":/catalog/fonts.png")).convertToFormat(QImage::Format_Grayscale8);
        *i = QImage(g.size(), QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < g.height(); ++y) { const uchar *from = g.constScanLine(y); auto *to = reinterpret_cast<QRgb *>(i->scanLine(y)); for (int x = 0; x < g.width(); ++x) to[x] = from[x] * 0x01010101u; }
    }, [this, i] { m_samples = *i; emit loads(); });
    }
    if (m_samples.isNull()) return {};
    QImage i = m_samples.copy(0, c->row * 2 * kSampleSize.height(), 2 * kSampleSize.width(), 2 * kSampleSize.height());
    i.setDevicePixelRatio(2);
    return i;
}

void FontShop::load(const QStringList &names) {
    std::vector<CatalogFont> what;
    for (const QString &n : names) if (const auto *f = find(n); f && !f->here && loadable(n) && !m_loading.contains(n)) what.push_back(*catalog(n));
    if (what.empty()) return;
    for (const auto &c : what) m_loading << c.name;
    emit loads();
    struct Out { QStringList bad; Fetch why = Fetch::Done; bool any = false; };
    const auto out = std::make_shared<Out>();
    TaskSpec s;
    s.group = core::TaskGroup::Download;
    s.lane = core::TaskLane::Free;                             // шрифты маленькие: очереди за моделями не ждут
    s.kind = "fonts";
    s.window = false;
    s.project = false;
    s.ask = false;
    s.text = {tx("font.task"), {}, tx("download.stop"), tx("download.stop.text"), tx("download.busy"), tx("download.busy.text")};
    s.work = [what, out, http = net.http(), o = net.options, dir = fp(m_folder)](TaskControl &c) {
        std::uint64_t total = 0, before = 0;
        for (const auto &f : what) for (const auto &x : f.files) total += x.size;
        std::error_code ec;
        for (std::size_t n = 0; n < what.size() && !c.stopped(); ++n) {
            const CatalogFont &f = what[n];
            c.doing(what.size() == 1 ? f.name : tx("font.doing").arg(f.name).arg(n + 1).arg(what.size()));
            const std::uint64_t start = before;
            core::FetchResult r;
            for (const auto &x : f.files) {
                const fs::path to = dir / kLoad / core::fromUtf8(x.name);
                std::string sum;
                const bool there = fs::file_size(to, ec) == x.size && !ec && core::sha256File(to, sum, [](std::uint64_t) { return true; }) == core::Error::None && sum == x.sha256;
                if (!there) r = core::fetchFile(*http, x, to, o, c.stop(), [&](std::uint64_t have, bool checking) { c.part(double(before + (checking ? x.size : have)) / double(total)); });
                if (r.what != Fetch::Done) break;
                before += x.size;
            }
            if (c.stopped()) return;
            if (r.what == Fetch::Done) for (const auto &x : f.files) {
                const fs::path from = dir / kLoad / core::fromUtf8(x.name), name = core::fromUtf8(x.name);
                if (sameFile(from, dir / name)) fs::remove(from, ec);
                else if (core::replaceFile(from, freeAt(dir, name)) != core::Error::None) { r.what = Fetch::Disk; break; }
            }
            if (r.what == Fetch::Done) out->any = true;
            else { out->bad << f.name; out->why = r.what; before = start; for (const auto &x : f.files) before += x.size; }
        }
        c.part(1);
    };
    s.done = [this, what, out](bool stopped) {
        QStringList lost;
        for (const auto &c : what) if (stopped || out->bad.contains(c.name)) { m_loading.remove(c.name); lost << c.name; } else m_arrived << c.name;
        if (!lost.isEmpty()) emit failed(lost);
        if (m_loading.size() == m_arrived.size()) { std::error_code ec; fs::remove(fp(m_folder) / kLoad, ec); }        // пустая; с недокачанным останется
        emit loads();
        look(true);
        if (stopped || out->bad.isEmpty() || !net.tell) return;
        const bool disk = out->why == Fetch::NoSpace || out->why == Fetch::Disk;
        const QString one = out->bad.first();
        const auto n = out->bad.size();
        net.tell(n > 1 ? tx(n % 10 == 1 && n % 100 != 11 ? "font.failed.one" : n % 10 >= 2 && n % 10 <= 4 && (n % 100 < 12 || n % 100 > 14) ? "font.failed.few" : "font.failed.many").arg(n) : disk ? tx("font.failed.disk").arg(one) : tx("font.failed").arg(one));
    };
    net.tasks->start(std::move(s));
}

// ---------------------------------------------------------------- свои файлы

Question *FontShop::question() const { return static_cast<Question *>(m_ask.data()); }

struct FontShop::Adding {
    enum Kind { Same, Installed, Taken };                      // уже в папке; уже в Windows; занято имя файла
    QPointer<QWidget> owner;
    QStringList files, broken, uncopied, busy;
    std::vector<std::string> names;                            // что добавилось
    qsizetype at = 0;
    std::map<int, int> forAll;                                 // вид вопроса — ответ для остальных
};

bool FontShop::canAdd() const { return !m_folder.isEmpty() && !m_adding; }

void FontShop::addFiles(QWidget *owner) {
    if (!canAdd() || !pickFiles) return;
    const QStringList files = pickFiles(owner);
    if (files.isEmpty()) return;
    m_adding = std::make_shared<Adding>();
    m_adding->owner = owner;
    m_adding->files = files;
    addNext();
}

void FontShop::addNext() {
    const auto a = m_adding;
    if (!a) return;
    if (a->at >= a->files.size()) return addOver();
    struct Seen { std::vector<letters::FaceName> faces; int ask = -1; QString what; int more = 0; bool inside = false; };
    const auto s = std::make_shared<Seen>();
    const QString file = a->files[a->at];
    report::background(this, [s, file, dir = m_folder] {
        const auto fonts = letters::systemFonts();
        if (!fonts) return;
        s->faces = fonts->faces(QDir::toNativeSeparators(file).toStdString());
        if (s->faces.empty()) return;
        s->inside = QFileInfo(file).absolutePath().compare(QFileInfo(dir).absoluteFilePath(), Qt::CaseInsensitive) == 0;
        if (s->inside) return;
        for (const int kind : {int(Adding::Same), int(Adding::Installed)}) {
            int n = 0;
            for (const auto &f : s->faces) for (const auto &t : fonts->twins(f)) if (t.ours == (kind == Adding::Same)) { if (!n++) s->what = nameOf(f); break; }
            if (n) { s->ask = kind; s->more = n - 1; return; }
        }
        if (QFileInfo::exists(dir + u'/' + QFileInfo(file).fileName())) { s->ask = Adding::Taken; s->what = QFileInfo(file).fileName(); }
    }, [this, a, s, file] {
        const QString name = QFileInfo(file).fileName();
        const auto next = [this, a] { ++a->at; addNext(); };
        if (s->faces.empty()) { a->broken << name; return next(); }
        if (s->inside) { a->names.push_back(s->faces.front().family); return next(); }
        // 0 — пропустить; у «Занято имя» 1 — оставить оба, 2 — заменить
        const auto act = [this, a, s, file, name, next](int answer) {
            if (!answer) return next();
            const auto r = std::make_shared<int>(0);           // 1 — не скопировался, 2 — прежний занят
            report::background(this, [s, r, file, dir = fp(m_folder), answer, kind = s->ask] {
                std::error_code ec;
                fs::create_directories(dir, ec);
                const fs::path from = fp(file), part = dir / fp(QFileInfo(file).fileName() + QStringLiteral(".part"));
                if (!fs::copy_file(from, part, fs::copy_options::overwrite_existing, ec) || ec) { *r = 1; fs::remove(part, ec); return; }
                const auto fonts = letters::systemFonts();
                // Прежние сначала отходят в сторону: не вышло — вернутся
                std::vector<fs::path> aside;
                const auto old = [](fs::path p) { p += ".old"; return p; };
                const auto back = [&](int why) { *r = why; std::error_code no; for (const fs::path &o : aside) fs::rename(old(o), o, no); fs::remove(part, no); };
                const fs::path name = fp(QFileInfo(file).fileName());
                std::set<std::string> was;
                if (kind == Adding::Same) for (const auto &f : s->faces) for (const auto &t : fonts->twins(f)) if (t.ours) was.insert(t.path);
                for (const std::string &o : was) {
                    // Сборник, где есть и другие шрифты, остаётся: новый положен позже и главнее
                    bool all = true;
                    for (const auto &x : fonts->faces(o)) all = all && std::any_of(s->faces.begin(), s->faces.end(), [&](const auto &f) { return f.alike(x); });
                    if (!all) continue;
                    fs::rename(core::fromUtf8(o), old(core::fromUtf8(o)), ec);
                    if (ec) return back(2);
                    aside.push_back(core::fromUtf8(o));
                }
                const bool over = kind == Adding::Taken && answer == 2;
                const fs::path to = over ? dir / name : freeAt(dir, name);
                if (core::replaceFile(part, to) != core::Error::None) return back(over ? 2 : 1);
                for (const fs::path &o : aside) fs::remove(old(o), ec);
                fs::last_write_time(to, fs::file_time_type::clock::now(), ec);         // положенный позже — главнее
                fonts->refresh();
            }, [a, s, r, name, next] {
                if (*r == 1) a->uncopied << name;
                else if (*r == 2) a->busy << name;
                else a->names.push_back(s->faces.front().family);
                next();
            });
        };
        if (s->ask < 0) return act(1);
        if (const auto i = a->forAll.find(s->ask); i != a->forAll.end()) return act(i->second);
        if (!a->owner) return next();                          // окно закрыли — остальное не трогаем
        const QString what = s->what + (s->more ? u' ' + tx("font.more").arg(s->more) : QString());
        const auto answer = [a, kind = s->ask, act](int n) { return [a, kind, act, n](bool all) { if (all) a->forAll[kind] = n; act(n); }; };
        QList<Question::Answer> l{{tx("font.skip"), answer(0)}};
        QString title = tx("font.have.title"), text;
        if (s->ask == Adding::Same) { text = tx("font.have.ours").arg(what); l << Question::Answer{tx("font.replace"), answer(1)}; }
        else if (s->ask == Adding::Installed) { text = tx("font.have.windows").arg(what); l << Question::Answer{tx("font.put"), answer(1)}; }
        else { title = tx("font.taken.title"); text = tx("font.taken").arg(what); l << Question::Answer{tx("font.replace"), answer(2)} << Question::Answer{tx("font.both"), answer(1)}; }
        auto *const q = new Question(a->owner, title, text, l, a->files.size() - a->at > 1 ? tx("font.for.all") : QString());
        m_ask = q;
        q->onCancel = [act] { act(0); };
        q->ask();
    });
}

void FontShop::addOver() {
    const auto a = std::exchange(m_adding, nullptr);
    for (const std::string &n : a->names) { m_seen.erase(n); m_fresh.insert(n); }   // считается новым
    if (!a->names.empty()) {
        for (const std::string &n : a->names) if (const QString q = QString::fromStdString(n); !m_added.contains(q)) m_added << q;
        look(true);
    }
    QStringList t;
    if (!a->broken.isEmpty()) t << tx("font.unread").arg(a->broken.join(QStringLiteral(", ")));
    if (!a->uncopied.isEmpty()) t << tx("font.uncopied").arg(a->uncopied.join(QStringLiteral(", ")));
    for (const QString &f : a->busy) t << tx("font.busy").arg(f);
    if (t.isEmpty() || !a->owner) return;
    auto *const q = new Question(a->owner, tx("font.add.title"), t.join(u'\n'), {{tx("ok"), [](bool) {}}});
    m_ask = q;
    q->ask();
}

void FontShop::takeQuiet(const QStringList &files, std::function<void(int, const QStringList &)> done) {
    struct Got { std::vector<std::string> names; int n = 0; QStringList failed; };
    const auto g = std::make_shared<Got>();
    report::background(this, [g, files, dir = m_folder] {
        const auto fonts = letters::systemFonts();
        std::error_code ec;
        const fs::path to = fp(dir);
        fs::create_directories(to, ec);
        for (const QString &file : files) {
            const auto faces = fonts ? fonts->faces(QDir::toNativeSeparators(file).toStdString()) : std::vector<letters::FaceName>();
            if (faces.empty()) { g->failed << QFileInfo(file).fileName(); continue; }
            // Всё, что внутри, уже есть — ни к чему
            if (std::all_of(faces.begin(), faces.end(), [&](const auto &f) { return !fonts->twins(f).empty(); })) continue;
            const fs::path name = fp(QFileInfo(file).fileName()), part = to / fp(QFileInfo(file).fileName() + QStringLiteral(".part"));
            if (!fs::copy_file(fp(file), part, fs::copy_options::overwrite_existing, ec) || ec || core::replaceFile(part, freeAt(to, name)) != core::Error::None) { fs::remove(part, ec); g->failed << QFileInfo(file).fileName(); continue; }
            ++g->n;
            for (const auto &f : faces) g->names.push_back(f.family);
        }
        if (g->n) fonts->refresh(QDir::toNativeSeparators(dir).toStdString());
    }, [this, g, done = std::move(done)] {
        for (const std::string &n : g->names) m_seen.emplace(n, 0);
        if (g->n) look(true);
        if (done) done(g->n, g->failed);
    });
}
