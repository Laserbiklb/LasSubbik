#include "fontshop.h"
#include "dialog.h"
#include "files.h"
#include "json.h"
#include "report.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QPainter>
#include <QStandardPaths>

namespace {
constexpr std::int64_t kNew = 14ll * 24 * 3600 * 1000;         // «Новый» — две недели
QJsonArray list(const std::vector<std::string> &v) { QJsonArray a; for (const auto &x : v) a << QString::fromStdString(x); return a; }
std::vector<std::string> list(const QJsonValue &v) { std::vector<std::string> r; for (const QJsonValue &x : v.toArray()) if (x.isString()) r.push_back(x.toString().toStdString()); return r; }
QStringList windowsFolders() {
    return {QDir::fromNativeSeparators(qEnvironmentVariable("WINDIR", QStringLiteral("C:/Windows"))) + QStringLiteral("/Fonts"),
            QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Microsoft/Windows/Fonts")};
}
QByteArray markOf(const QStringList &folders) {
    QCryptographicHash h(QCryptographicHash::Sha1);
    for (const QString &f : folders) for (const QFileInfo &i : QDir(f).entryInfoList(QDir::Files | QDir::Hidden | QDir::System, QDir::Name))
        h.addData(QStringLiteral("%1|%2|%3\n").arg(i.filePath()).arg(i.size()).arg(i.lastModified().toMSecsSinceEpoch()).toUtf8());
    return h.result();
}
}  // namespace

FontPicture fontPicture(letters::Fonts &fonts, const QString &family, const QString &text, double px, double width, bool bold, bool italic) {
    FontPicture r;
    const auto face = fonts.face({family.toStdString(), bold, italic});
    if (!face) return r;
    r.path.setFillRule(Qt::WindingFill);
    auto line = face->shape(text.toStdU32String(), px);
    const auto wide = [](const auto &l) { double w = 0; for (const auto &g : l) w += g.advance; return w; };
    if (wide(line) > width) {
        std::u32string s = text.toStdU32String();
        while (!s.empty() && wide(line) > width) { s.pop_back(); while (!s.empty() && s.back() == U' ') s.pop_back(); line = face->shape(s + (face->has(U'…') ? U"…" : U"..."), px); }
    }
    double x = 0;
    for (const auto &g : line) {
        if (const auto c = face->outline(g.glyph)) {
            const auto at = [&](std::size_t i) { return QPointF(x + g.x + c->points[i].x * px, g.y + c->points[i].y * px); };
            std::size_t i = 0;
            using K = letters::Contours;
            for (const auto k : c->kinds) switch (k) {
            case K::Move: r.path.moveTo(at(i)); ++i; break;
            case K::Line: r.path.lineTo(at(i)); ++i; break;
            case K::Quad: r.path.quadTo(at(i), at(i + 1)); i += 2; break;
            case K::Cubic: r.path.cubicTo(at(i), at(i + 1), at(i + 2)); i += 3; break;
            }
        }
        x += g.advance;
    }
    r.width = x;
    return r;
}

QImage fontLine(letters::Fonts &fonts, const QString &family, const QString &text, double px, const QSize &size, qreal dpr, const QColor &c, bool bold, bool italic) {
    QImage i(size * dpr, QImage::Format_ARGB32_Premultiplied);
    i.setDevicePixelRatio(dpr);
    i.fill(Qt::transparent);
    const FontPicture f = fontPicture(fonts, family, text, px, size.width(), bold, italic);
    if (f.path.isEmpty()) return i;
    const auto face = fonts.face({family.toStdString(), bold, italic});
    const letters::Metrics m = face->metrics(px);
    // Линия — по меркам шрифта, но буквы не должны вылезать: у рукописных мерки бывают странные
    double base = (size.height() - m.up - m.down) / 2 + m.up;
    const QRectF ink = f.path.boundingRect();
    if (base + ink.top() < 1 || base + ink.bottom() > size.height() - 1) base = (size.height() - ink.height()) / 2 - ink.top();
    QPainter p(&i);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(std::max(0., -ink.left()), std::round(base * dpr) / dpr);
    p.fillPath(f.path, c);
    return i;
}

FontShop::FontShop(Settings &settings, QObject *parent) : QObject(parent), m_settings(settings), m_file(QFileInfo(settings.path()).absolutePath() + QStringLiteral("/fonts.json")) {
    const QJsonObject o = settings.value(QStringLiteral("fonts")).toObject();
    m_shelf.favorites = list(o[u"favorites"]);
    m_shelf.recent = list(o.contains(u"recent") ? o[u"recent"] : settings.value(QStringLiteral("fontsRecent")));
    for (const QJsonValue &v : o[u"own"].toArray()) {
        const std::string name = core::FontShelf::tidy(v[u"name"].toString().toStdString());
        if (!name.empty() && !m_shelf.taken(name)) m_shelf.own.push_back({name, v[u"color"].toInt(core::kFontColors[0]) & 0xffffff, list(v[u"fonts"])});
    }
    m_shelf.russian = o[u"russian"].toBool(false);
    m_shelf.video = o[u"video"].toBool(true);
    if (QFile f(QStringLiteral(":/catalog/fonts.json")); f.open(QIODevice::ReadOnly)) readCatalog(f.readAll());
    m_calm.setSingleShot(true);
    m_calm.setInterval(700);                                   // копируют сразу несколько — прочитать один раз
    connect(&m_calm, &QTimer::timeout, this, [this] { look(); });
    connect(&m_watch, &QFileSystemWatcher::directoryChanged, this, [this] { m_calm.start(); });
}
FontShop::~FontShop() = default;

void FontShop::change(const std::function<void(core::FontShelf &)> &f) {
    core::FontShelf s = m_shelf;
    f(s);
    if (s == m_shelf) return;
    m_shelf = std::move(s);
    QJsonArray own;
    for (const auto &c : m_shelf.own) own << QJsonObject{{"name", QString::fromStdString(c.name)}, {"color", c.color}, {"fonts", list(c.fonts)}};
    m_settings.set(QStringLiteral("fonts"), QJsonObject{{"favorites", list(m_shelf.favorites)}, {"recent", list(m_shelf.recent)}, {"own", own}, {"russian", m_shelf.russian}, {"video", m_shelf.video}});
    emit shelfChanged();
}

const core::FontInfo *FontShop::find(const QString &name) const {
    const std::string n = name.toStdString();
    for (const auto &f : m_fonts) if (core::sameFont(f.name, n)) return &f;
    return nullptr;
}
bool FontShop::here(const QString &name) {
    if (!m_ready) return true;
    if (const auto *f = find(name); f && f->here) return true;
    if (const auto i = m_other.constFind(name); i != m_other.constEnd()) return *i;
    m_other.insert(name, true);
    const auto there = std::make_shared<bool>(true);
    report::background(this, [name, there] { if (const auto all = letters::systemFonts()) *there = all->known(name.toStdString()); }, [this, name, there] { m_other.insert(name, *there); if (!*there) emit changed(); });
    return true;
}
QStringList FontShop::names() const { QStringList r; for (const auto &f : m_fonts) if (f.here) r << QString::fromStdString(f.name); std::sort(r.begin(), r.end(), [](const QString &a, const QString &b) { return core::fontBefore(a.toStdString(), b.toStdString()); }); return r; }
QStringList FontShop::recent(int most) const {
    QStringList r;
    for (const auto &n : m_shelf.recent) if (const auto *f = find(QString::fromStdString(n)); f && f->here && r.size() < most) r << QString::fromStdString(f->name);
    return r;
}

void FontShop::setFolder(const QString &models) {
    const QString f = models.isEmpty() ? QString() : QDir::fromNativeSeparators(models) + QStringLiteral("/Fonts");
    if (f == m_folder && m_ready) return look();
    m_folder = f;
    look(true);
}

void FontShop::watch() {
    QStringList want;
    for (const QString &f : windowsFolders()) if (QFileInfo(f).isDir()) want << f;
    // Своей папки ещё нет — смотрим за ближайшей, что есть: как создадут, узнаем
    if (!m_folder.isEmpty()) { QString f = m_folder; while (!QFileInfo(f).isDir() && QFileInfo(f).path() != f) f = QFileInfo(f).path(); want << f; }
    const QStringList now = m_watch.directories();
    for (const QString &f : now) if (!want.contains(f)) m_watch.removePath(f);
    for (const QString &f : want) if (!now.contains(f)) m_watch.addPath(f);
}

void FontShop::look(bool always) {
    m_force |= always;
    if (m_busy) { m_again = true; return; }
    m_busy = true;
    struct Read { QByteArray mark; std::vector<letters::Family> list; bool fresh = false; std::map<std::string, std::int64_t> seen; bool known = false; };
    const auto r = std::make_shared<Read>();
    report::background(this, [r, folder = m_folder, was = m_mark, force = std::exchange(m_force, false), file = m_file, first = !m_known, recent = m_shelf.recent] {
        r->mark = markOf(windowsFolders() << (folder.isEmpty() ? QStringList() : QStringList(folder)));
        if (r->mark == was && !force) return;
        const auto fonts = letters::systemFonts();
        if (!fonts) return;
        fonts->refresh(QDir::toNativeSeparators(folder).toStdString());
        r->list = fonts->families();
        r->fresh = true;
        // Меню недавних рисует их сразу, не читая файлов
        for (std::size_t i = 0; i < recent.size() && i < 5; ++i) fonts->face({recent[i]});
        std::string text;
        core::Json j;
        if (!first || core::readFile(core::fromUtf8(file.toStdString()), text) != core::Error::None || !core::Json::parse(text, j)) return;
        for (const auto &[name, v] : j.object()) r->seen[name] = v.toInt();
        r->known = true;
    }, [this, r] {
        m_busy = false;
        m_mark = r->mark;
        if (r->fresh) {
            if (!m_known) m_seen = r->seen;
            m_files.clear();
            const bool first = !m_known && !r->known;          // самый первый просмотр: новых нет
            m_known = true;
            const std::int64_t now = core::nowMs();
            std::map<std::string, std::int64_t> seen;
            m_fonts.clear();
            m_other.clear();
            for (const letters::Family &f : r->list) {
                const auto at = m_seen.find(f.name);
                const bool fresh = m_fresh.erase(f.name) > 0;
                const std::int64_t added = fresh ? now : first ? 0 : at == m_seen.end() ? now : at->second;
                if (!f.files.empty()) { QStringList l; for (const auto &x : f.files) l << QString::fromStdString(x); m_files.insert(QString::fromStdString(f.name).toLower(), l); }
                seen[f.name] = added;
                m_fonts.push_back({f.name, f.faces, f.russian, true, -1, 0, now - added < kNew ? added : 0});
            }
            std::stable_sort(m_fonts.begin(), m_fonts.end(), [](const auto &a, const auto &b) { return core::fontBefore(a.name, b.name); });
            merge();
            // Пока читали, положили ещё файл — о нём скажет следующее чтение
            const bool stale = m_again || m_force;
            if (!stale) m_loading -= std::exchange(m_arrived, {});
            if (seen != m_seen || !r->known) {
                core::Json::Object o;
                for (const auto &[n, t] : seen) o.push_back({n, t});
                const core::Json j(std::move(o));
                report::background(this, [file = m_file, text = j.dump()] { core::writeFile(core::fromUtf8(file.toStdString()), text); }, [] {});
            }
            m_seen = std::move(seen);
            m_ready = true;
            emit changed();
            if (!stale && !m_added.isEmpty()) emit added(std::exchange(m_added, {}));
        }
        watch();
        if (onRead) onRead();
        if (std::exchange(m_again, false) || m_force) look();
    });
}
