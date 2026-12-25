#include "fileimport.h"
#include "frames.h"
#include "controls.h"
#include "files.h"
#include "theme.h"
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QScreen>
#include <atomic>
#include <thread>

using namespace theme;

namespace fileimport {
namespace {
const QStringList &extensions(Kind k) {
    static const QStringList video = QStringLiteral("mp4 mov mkv avi webm m4v mts m2ts ts mpg mpeg wmv flv 3gp ogv vob mxf gif").split(u' '),
                             audio = QStringLiteral("mp3 wav m4a aac flac ogg opus wma aif aiff ac3 mka amr").split(u' '),
                             image = QStringLiteral("png jpg jpeg webp bmp tif tiff avif heic psd psb").split(u' '),
                             subs = QStringLiteral("srt vtt ass ssa").split(u' '), project = {QStringLiteral("lsub"), QStringLiteral("zip")}, none;
    switch (k) {
    case Kind::Video: return video;
    case Kind::Audio: return audio;
    case Kind::Image: return image;
    case Kind::Subs: return subs;
    case Kind::Project: return project;
    default: return none;
    }
}
// 1 картинка, 2 картинки, 5 картинок
QString count(int n, const char *one, const char *few, const char *many) {
    const int a = n % 10, b = n % 100;
    return QString::number(n) + u' ' + tx(a == 1 && b != 11 ? one : a >= 2 && a <= 4 && (b < 12 || b > 14) ? few : many);
}
QString upper(QString s) { if (!s.isEmpty()) s[0] = s[0].toUpper(); return s; }
}  // namespace

Kind kindOf(const QString &path) {
    if (QFileInfo(path).isDir()) return Kind::Video;         // папка кадров
    const QString e = QFileInfo(path).suffix().toLower();
    for (const Kind k : {Kind::Video, Kind::Audio, Kind::Image, Kind::Subs, Kind::Project}) if (extensions(k).contains(e)) return k;
    return Kind::Other;
}

QString filter() {
    const auto masks = [](std::initializer_list<Kind> kinds) {
        QStringList l;
        for (const Kind k : kinds) for (const QString &e : extensions(k)) l << QStringLiteral("*.") + e;
        return u'(' + l.join(u' ') + u')';
    };
    return tx("import.filter.all") + u' ' + masks({Kind::Video, Kind::Audio, Kind::Image, Kind::Subs}) + QStringLiteral(";;") + tx("import.filter.video") + u' ' + masks({Kind::Video}) + QStringLiteral(";;")
         + tx("import.filter.audio") + u' ' + masks({Kind::Audio}) + QStringLiteral(";;") + tx("import.filter.image") + u' ' + masks({Kind::Image}) + QStringLiteral(";;") + tx("subs.filter.short") + u' ' + masks({Kind::Subs}) + QStringLiteral(";;") + tx("import.filter.any") + QStringLiteral(" (*)");
}

QString videoFilter() {
    QStringList l;
    for (const QString &e : extensions(Kind::Video)) l << QStringLiteral("*.") + e;
    return tx("import.filter.video") + QStringLiteral(" (") + l.join(u' ') + QStringLiteral(");;") + tx("import.filter.any") + QStringLiteral(" (*)");
}
QString imageFilter() {
    QStringList l;
    for (const QString &e : extensions(Kind::Image)) l << QStringLiteral("*.") + e;
    return tx("import.filter.image") + QStringLiteral(" (") + l.join(u' ') + QStringLiteral(");;") + tx("import.filter.any") + QStringLiteral(" (*)");
}

QString soundFilter() {
    QStringList l;
    for (const QString &e : extensions(Kind::Audio)) l << QStringLiteral("*.") + e;
    return tx("import.filter.audio") + QStringLiteral(" (") + l.join(u' ') + QStringLiteral(");;") + tx("import.filter.any") + QStringLiteral(" (*)");
}

QString dropText(const QStringList &files) {
    int n[6]{};
    for (const QString &f : files) ++n[int(kindOf(f))];
    const int video = n[0], audio = n[1], image = n[2], subs = n[int(Kind::Subs)], other = n[5];
    QStringList line;                              // что встанет на линию времени
    if (image) line << (image == 1 ? tx("drop.image") : count(image, "drop.image", "drop.image.few", "drop.image.many"));
    if (audio) line << (audio == 1 ? tx("drop.sound") : count(audio, "drop.sound", "drop.sound.few", "drop.sound.many"));
    if (subs) line << tx("drop.subs");
    if (other) line << (other == 1 ? tx("drop.file") : count(other, "drop.file", "drop.file.few", "drop.file.many"));
    QString what = line.join(QStringLiteral(", "));
    if (const auto at = what.lastIndexOf(QStringLiteral(", ")); at >= 0) what.replace(at, 2, tx("drop.and"));
    if (video) {
        const QString v = video == 1 ? tx("drop.video.one") : tx("drop.video.many").arg(video);
        return what.isEmpty() ? v : v + tx("drop.rest").arg(what);
    }
    return what.isEmpty() ? QString() : upper(what) + tx(image + audio + other == 1 && !subs ? "drop.line.one" : "drop.line.many");
}

namespace {
// Имя слоя годится для имени файла
std::string fileName(const std::string &s) {
    QString r;
    for (const QChar c : QString::fromStdString(s)) r += c < u' ' || QStringLiteral("\\/:*?\"<>|").contains(c) ? QChar(u'_') : c;
    r = r.left(60).trimmed();
    if (!r.isEmpty() && r.back().isHighSurrogate()) r.chop(1);
    while (r.endsWith(u'.') || r.endsWith(u' ')) r.chop(1);
    return r.toStdString();
}
// Слои листа: обрезаны по его краям, как видно в Photoshop. Нет ни одного — ложь
bool layersOf(Probed &r, const std::filesystem::path &p) {
    auto psd = std::make_shared<core::Psd>();
    if (psd->open(p) != core::Psd::Fail::None || psd->layers().empty()) return false;
    const auto there = core::stampOf(p);
    const std::string folder = "images/" + core::quickHash(core::toUtf8(p) + " " + (there ? there->text() : std::string())) + "/";
    static std::atomic<int> sheets{0};
    const int sheet = ++sheets, w = psd->width(), h = psd->height();
    for (int i = 0; i < int(psd->layers().size()); ++i) {
        const core::PsdLayer &l = psd->layers()[std::size_t(i)];
        int x0 = std::max(0, l.left), y0 = std::max(0, l.top), x1 = std::min(w, l.left + l.width), y1 = std::min(h, l.top + l.height);
        if (x0 >= x1 || y0 >= y1) continue;                // весь за краем листа
        // Совсем крошечный — с прозрачными полями: мельче сотой доли кадра клип не бывает
        const auto grow = [](int &a, int &b, int all) { const int least = std::min(all, all / 50 + 1); if (b - a < least) { a = std::min(a, all - least); b = a + least; } };
        grow(x0, x1, w);
        grow(y0, y1, h);
        Probed::Cut c;
        c.layer = i;
        c.left = x0 - l.left;
        c.top = y0 - l.top;
        c.file.width = x1 - x0;
        c.file.height = y1 - y0;
        c.file.media.type = int(core::MediaType::Image);
        const std::string name = l.name.empty() ? tx("psd.layer").arg(i + 1).toStdString() : l.name, number = std::to_string(i + 1), safe = fileName(name);
        c.file.media.path = core::dataName(folder + (number.size() < 2 ? "0" : "") + number + (safe.empty() ? "" : " " + safe) + ".png");
        c.file.sheet = {sheet, name, w, h, x0, y0, l.opacity, l.hidden};
        r.blends = r.blends || (l.blend != "norm" && l.blend != "pass");
        r.layers.push_back(std::move(c));
    }
    r.psd = std::move(psd);
    return !r.layers.empty();
}
}  // namespace

std::vector<core::NewFile> Probed::files() const {
    if (layers.empty()) return {file};
    std::vector<core::NewFile> r;
    for (const Cut &c : layers) r.push_back(c.file);
    return r;
}

bool saveLayers(Probed &p, const core::fs::path &data) {
    std::atomic<std::size_t> next = 0;
    std::atomic<bool> good = true;
    const auto work = [&] {
        for (std::size_t i; good && (i = next++) < p.layers.size();) {
            Probed::Cut &c = p.layers[i];
            const core::PsdLayer &l = p.psd->layers()[std::size_t(c.layer)];
            const core::fs::path to = data / core::fromUtf8(c.file.media.path.substr(core::dataName("").size()));
            std::error_code ec;
            if (!core::fs::exists(to, ec)) {
                std::vector<std::uint8_t> dots;
                if (!p.psd->pixels(c.layer, dots)) { good = false; return; }
                const QImage all(dots.data(), l.width, l.height, qsizetype(l.width) * 4, QImage::Format_RGBA8888);
                core::fs::create_directories(to.parent_path(), ec);
                core::fs::path part = to;
                part += L".part";
                // Сжатие лёгкое: важнее, чтобы слои встали сразу
                if (!all.copy(c.left, c.top, c.file.width, c.file.height).save(QString::fromStdWString(part.wstring()), "PNG", 80) || core::replaceFile(part, to) != core::Error::None) { core::fs::remove(part, ec); good = false; return; }
            }
            c.file.media.size = std::int64_t(core::fs::file_size(to, ec));
            c.file.media.print = core::quickPrint(to);
        }
    };
    std::vector<std::jthread> pool;
    for (std::size_t i = 1; i < std::min<std::size_t>(4, p.layers.size()); ++i) pool.emplace_back(work);
    work();
    pool.clear();
    return good;
}

Probed probe(const QString &path) {
    Probed r;
    r.path = path;
    const std::filesystem::path p = path.toStdWString();
    media::Reader reader;
    media::Fail f = reader.open(p);
    const media::Info &i = reader.info();
    core::Media &m = r.file.media;
    m.path = core::toUtf8(p);
    std::error_code ec;
    r.file.frames = std::filesystem::is_directory(p, ec);
    if (r.file.frames && !core::framesIn(p)) { r.fail = media::Fail::NoVideo; r.noFrames = true; return r; }
    if (const auto there = core::stampOf(p)) m.size = std::int64_t(there->size);
    m.print = core::printOf(p);
    if (const QString e = QFileInfo(path).suffix().toLower(); (e == QStringLiteral("psd") || e == QStringLiteral("psb")) && layersOf(r, p)) return r;
    if (f == media::Fail::NoVideo && !i.audio.empty()) {
        f = media::Fail::None;
        m.type = int(core::MediaType::Audio);
        m.duration = i.audio.front().duration > 0 ? i.audio.front().duration : i.duration;
        if (m.duration <= 0) f = media::Fail::Broken;
    } else if (f == media::Fail::None) {
        m.type = int(i.still ? core::MediaType::Image : core::MediaType::Video);
        m.duration = i.still ? 0 : i.duration;
        r.file.fpsNum = i.fpsNum;
        r.file.fpsDen = i.fpsDen;
        r.file.width = i.showWidth;
        r.file.height = i.showHeight;
        r.file.sound = !i.still && !i.audio.empty();
        if (!i.still) r.subs = i.subs;
        if (!i.still && m.duration <= 0) {         // длина в файле не записана: считаем кадры
            core::FrameIndex x;
            f = media::indexFile(p, x);
            m.duration = x.duration();
            if (f == media::Fail::None && m.duration <= 0) f = media::Fail::Broken;
        }
    }
    r.fail = f;
    return r;
}

QString reason(const Probed &p) {
    if (p.noFrames) return tx("import.no.frames");
    switch (p.fail) {
    case media::Fail::NotFound: return tx("import.gone");
    case media::Fail::Busy: return tx("import.busy");
    case media::Fail::NoDecoder: return tx("import.format");
    case media::Fail::Broken: return tx("import.broken");
    default: return tx("import.not.media");
    }
}
}  // namespace fileimport

// ---------------------------------------------------------------- подсказка

class DropCover::Names : public QWidget {
public:
    explicit Names(QWidget *owner) : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::WindowTransparentForInput) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
    }
    void set(const QStringList &files) {
        constexpr int kMost = 6;
        lines.clear();
        for (const QString &f : files) { if (lines.size() == kMost) break; lines << QFileInfo(f).fileName(); }
        if (files.size() > kMost) lines << tx("drop.more").arg(files.size() - kMost);
        qreal w = 0;
        for (const QString &s : lines) w = qMax(w, textWidth(s, inter()));
        resize(int(std::ceil(qMin(w, 320.))) + 24, 16 + int(std::ceil(lines.size() * 19.5)));
    }
    QStringList lines;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        round(p, rect(), 6, QColor(0x2d, 0x2d, 0x2d));
        innerLine(p, rect(), 6, 1, QColor(kPopupEdge));
        for (int i = 0; i < lines.size(); ++i)
            theme::text(p, QRectF(12, 8 + i * 19.5, width() - 24, 19.5), Qt::AlignLeft | Qt::AlignVCenter, lines[i], inter(), QColor(kText), true);
    }
};

DropCover::DropCover(QWidget *owner) : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::WindowTransparentForInput) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    m_names = new Names(this);
}

void DropCover::showOver(const QRect &global, const QStringList &files) {
    m_text = fileimport::dropText(files);
    m_names->set(files);
    setGeometry(global);
    show();
    update();
}

void DropCover::moveNames(const QPoint &g) {
    QPoint p = g + QPoint(14, 20);                 // ниже и правее мыши: там же, где подпись Проводника
    if (const QScreen *s = screen()) {
        const QRect r = s->availableGeometry();
        p.setX(qMin(p.x(), r.right() - m_names->width()));
        if (p.y() + m_names->height() > r.bottom()) p.setY(g.y() - 12 - m_names->height());
    }
    m_names->move(p);
    if (!m_names->isVisible()) m_names->show();
}

QWidget *DropCover::names() const { return m_names; }

void DropCover::hideAll() { m_names->hide(); hide(); }

void DropCover::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(20, 30, 48, 209));
    QPen pen(QColor(kAccent), 2);
    pen.setCapStyle(Qt::FlatCap);
    pen.setDashPattern({3, 2});
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(rect()).adjusted(1, 1, -1, -1));
    // Значок 40, слова 19 и 13 — столбиком посередине
    const qreal top = std::floor((height() - (40 + 10 + 25 + 5 + 17)) / 2.);
    drawIcon(p, QStringLiteral("drop"), QRectF(width() / 2. - 22, top, 44, 40), QColor(0x7f, 0xa6, 0xe8));
    theme::text(p, QRectF(0, top + 50, width(), 25), Qt::AlignCenter, tx("drop.release"), inter(19, 600), QColor(kText), true);
    theme::text(p, QRectF(8, top + 80, width() - 16, 17), Qt::AlignCenter, m_text, inter(), QColor(0xc3, 0xd2, 0xee), true);
}
