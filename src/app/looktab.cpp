#include "looktab.h"
#include "animpopup.h"
#include "captiondrag.h"
#include "colorpopup.h"
#include "personwindow.h"
#include "settings.h"
#include <QFontDatabase>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScreen>
#include <QWheelEvent>

using namespace theme;

namespace {
QColor colorOf(const std::string &s) { QColor c(QString::fromStdString(s.substr(0, 7))); if (s.size() >= 9) c.setAlpha(QString::fromStdString(s.substr(7, 2)).toInt(nullptr, 16)); return c; }
QJsonValue plain(const core::Json &j) { return QJsonDocument::fromJson("[" + QByteArray::fromStdString(j.dump()) + "]").array().at(0); }
core::Json core_(const QJsonValue &v) { core::Json j; core::Json::parse(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact).toStdString(), j); return j.array().empty() ? core::Json() : j.array()[0]; }
QString nameOf(const core::NamedStyle &s, bool ready) {
    if (!ready) return QString::fromStdString(s.name);
    return s.name == "yellow" ? tx("style.yellow") : s.name == "plate" ? tx("style.plate") : s.name == "neon" ? tx("style.neon") : tx("style.plain");
}
bool isReady(const std::string &n) { for (const auto &r : core::readyStyles()) if (r.name == n) return true; return false; }
}  // namespace

// ---------------------------------------------------------------- образец стиля

StyleTile::StyleTile(const core::CueStyle &s, const QString &name, QWidget *parent) : Control(parent), m_style(s) {
    setAccessibleName(name);
    setToolTip(name);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}
void StyleTile::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (dim()) p.setOpacity(kDisabled);
    round(p, rect(), 5, QColor(kWindow));
    if (m_on) innerLine(p, rect(), 5, 1.5, QColor(kAccent)); else if (hot()) innerLine(p, rect(), 5, 1, QColor(kTrackGray));
    const QString s = tx("style.sample");
    QFont f = inter(13.5, m_style.bold ? 700 : 400);
    f.setItalic(m_style.italic);
    const QRectF r = rect();
    if (m_style.box) {
        QColor c = colorOf(m_style.boxColor);
        c.setAlphaF(float(c.alphaF() * m_style.boxOpacity / 100));
        const qreal w = textWidth(s, f) + 10;
        round(p, {r.center().x() - w / 2, r.center().y() - 9, w, 18}, 3, c);
    }
    if (m_style.glow) {
        QColor c = colorOf(m_style.glowColor);
        c.setAlpha(40);
        for (int i = 3; i > 0; --i) for (const QPointF d : {QPointF(i, 0), QPointF(-i, 0), QPointF(0, i), QPointF(0, -i)}) theme::text(p, r.translated(d), Qt::AlignCenter, s, f, c);
    }
    if (m_style.outline.on && m_style.outline.width > 0)
        for (const QPointF d : {QPointF(1, 0), QPointF(-1, 0), QPointF(0, 1), QPointF(0, -1)}) theme::text(p, r.translated(d), Qt::AlignCenter, s, f, colorOf(m_style.outline.color));
    theme::text(p, r, Qt::AlignCenter, s, f, colorOf(m_style.color));
    if (ring()) innerLine(p, rect(), 5, 1.5, QColor(kWhite));
}

// ---------------------------------------------------------------- шрифты

namespace { constexpr int kFontRow = 30, kFontWide = 260, kFontRows = 10; }

QStringList FontPopup::all() {
    QStringList r;
    for (const QString &f : QFontDatabase::families()) if (!f.startsWith(u'@') && QFontDatabase::isScalable(f) && !QFontDatabase::isPrivateFamily(f)) r << f;
    return r;
}

FontPopup::FontPopup(QWidget *parent, const QStringList &recent, const QString &now, std::function<void(const QString &)> pick) : Popup(parent), m_recent(recent), m_now(now), m_pick(std::move(pick)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setBodySize({kFontWide, 8 + 28 + 8 + kFontRows * kFontRow + 6});
    m_find = new TextField(tx("font.find"), this);
    m_find->setPlaceholderText(tx("font.find"));
    m_find->setGeometry(body().left() + 8, body().top() + 8, kFontWide - 16, 28);
    m_find->installEventFilter(this);
    connect(m_find, &QLineEdit::textChanged, this, [this] { filter(); });
    filter();
}
void FontPopup::filter() {
    static const QStringList fonts = all();
    const QString t = m_find->text().trimmed();
    m_shown.clear();
    if (t.isEmpty()) { for (const QString &f : m_recent) if (fonts.contains(f)) m_shown << f; if (!m_shown.isEmpty()) m_shown << QString(); }
    for (const QString &f : fonts) if (t.isEmpty() || f.contains(t, Qt::CaseInsensitive)) m_shown << f;
    m_scroll = 0;
    m_hot = t.isEmpty() ? -1 : m_shown.isEmpty() ? -1 : 0;
    update();
}
QRect FontPopup::list() const { return {body().left(), body().top() + 44, body().width(), kFontRows * kFontRow}; }
int FontPopup::rowAt(const QPoint &p) const { const int r = list().contains(p) ? (p.y() - list().top() + m_scroll) / kFontRow : -1; return r < m_shown.size() && (r < 0 || !m_shown[r].isEmpty()) ? r : -1; }
void FontPopup::openAt(QWidget *b) {
    const QRect area = b->screen()->availableGeometry();
    const QPoint low = b->mapToGlobal(QPoint(0, b->height() + 4)), high = b->mapToGlobal(QPoint(0, -4));
    const int w = body().width(), h = body().height();
    placeBody({qBound(area.left(), low.x(), area.right() + 1 - w), low.y() + h <= area.bottom() + 1 ? low.y() : std::max(area.top(), high.y() - h)});
    show();
    m_find->setFocus();
}
void FontPopup::step(int by) {
    int to = m_hot;
    do to += by; while (to >= 0 && to < m_shown.size() && m_shown[to].isEmpty());
    if (to < 0 || to >= m_shown.size()) return;
    m_hot = to;
    m_scroll = qBound(qMax(0, (to + 1) * kFontRow - list().height()), m_scroll, to * kFontRow);
    update();
}
void FontPopup::take(int row) { if (row < 0 || row >= m_shown.size() || m_shown[row].isEmpty()) return; const QString f = m_shown[row]; const auto run = std::exchange(m_pick, {}); close(); if (run) run(f); }
bool FontPopup::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::KeyPress) switch (static_cast<QKeyEvent *>(e)->key()) {
    case Qt::Key_Down: step(1); return true;
    case Qt::Key_Up: step(-1); return true;
    case Qt::Key_Return: case Qt::Key_Enter: take(m_hot); return true;
    case Qt::Key_Escape: close(); return true;
    default: break;
    }
    return Popup::eventFilter(o, e);
}
void FontPopup::mousePressEvent(QMouseEvent *e) { if (!body().contains(e->position().toPoint())) return Popup::mousePressEvent(e); if (e->button() == Qt::LeftButton) take(rowAt(e->position().toPoint())); }
void FontPopup::mouseMoveEvent(QMouseEvent *e) { if (const int r = rowAt(e->position().toPoint()); r != m_hot && r >= 0) { m_hot = r; update(); } }
void FontPopup::wheelEvent(QWheelEvent *e) { m_scroll = qBound(0, m_scroll - e->angleDelta().y() * kFontRow * 3 / 120, qMax(0, int(m_shown.size()) * kFontRow - list().height())); m_hot = rowAt(e->position().toPoint()); update(); e->accept(); }
void FontPopup::paintEvent(QPaintEvent *e) {
    Popup::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect l = list();
    if (m_shown.isEmpty()) return theme::text(p, l.adjusted(14, 8, -14, 0), Qt::AlignLeft | Qt::AlignTop, tx("font.none"), inter(), QColor(kGray));
    p.setClipRect(l);
    for (int i = m_scroll / kFontRow; i < m_shown.size(); ++i) {
        const QRectF b(l.left() + 6, l.top() + i * kFontRow - m_scroll, l.width() - 12, kFontRow);
        if (b.top() >= l.bottom()) break;
        if (m_shown[i].isEmpty()) { p.fillRect(QRectF(b.left() + 6, b.center().y(), b.width() - 12, 1), QColor(kLine)); continue; }
        if (i == m_hot) round(p, b, 4, QColor(kBlue));
        // Знаковые шрифты своё имя не напишут — его рисует обычный
        QFont f(m_shown[i]);
        f.setPixelSize(16);
        if (!QFontDatabase::writingSystems(m_shown[i]).contains(QFontDatabase::Latin)) f = inter();
        p.setFont(f);
        p.setPen(QColor(kText));
        const QRectF at = b.adjusted(10, 0, -26, 0);
        p.drawText(at, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, QFontMetricsF(f).elidedText(m_shown[i], Qt::ElideRight, at.width()));
        if (m_shown[i] == m_now) theme::text(p, b.adjusted(0, 0, -8, 0), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("✓"), inter(), QColor(kText));
    }
    if (const int all = int(m_shown.size()) * kFontRow; all > l.height()) {
        p.setClipping(false);
        const qreal h = qMax(24., double(l.height()) * l.height() / all);
        round(p, QRectF(l.right() - 5, l.top() + (l.height() - h) * m_scroll / (all - l.height()), 4, h), 2, QColor(kOff));
    }
}

// ---------------------------------------------------------------- «Все стили»

namespace {
class StylesPopup : public Popup {
public:
    struct One { core::CueStyle style; QString name; bool own; };
    StylesPopup(QWidget *parent, const std::vector<One> &all, const core::CueStyle &now, std::function<void(int)> pick, std::function<QList<MenuItem>(int)> menu) : Popup(parent) {
        setAttribute(Qt::WA_DeleteOnClose);
        const int rows = (int(all.size()) + 2) / 3;
        setBodySize({270, 12 + rows * 58 - 10 + 12});
        for (int i = 0; i < int(all.size()); ++i) {
            const One &s = all[std::size_t(i)];
            const QPoint at = body().topLeft() + QPoint(12 + i % 3 * 84, 12 + i / 3 * 58);
            auto *t = new StyleTile(s.style, s.name, this);
            t->setGeometry(at.x(), at.y(), 78, 30);
            t->setOn(s.style == now);
            connect(t, &QAbstractButton::clicked, this, [this, pick, i] { close(); pick(i); });
            t->onMenu = [this, menu, i](const QPoint &p) { auto *m = new Menu(this); m->setAttribute(Qt::WA_DeleteOnClose); m->set(menu(i)); m->popupAt(p); };
            auto *l = new Label(s.name, 11.5, 400, kGray, this);
            l->setAlignment(Qt::AlignCenter);
            l->setElide(true);
            l->setGeometry(at.x(), at.y() + 32, 78, 16);
        }
    }
};
}  // namespace

// ---------------------------------------------------------------- панель

LookTab::LookTab(QWidget *page, Settings &settings, QObject *parent, const QString &key) : Board(settings, key, page, parent), m_page(page) {}

std::vector<core::NamedStyle> LookTab::own(const Settings &s) { return core::stylesFrom(core_(s.value(QStringLiteral("cueStyles")))); }
void LookTab::keep(const std::vector<core::NamedStyle> &all) { m_settings.set(QStringLiteral("cueStyles"), plain(core::toJson(all))); }
core::Json LookTab::forNew(const Settings &s) {
    const std::string name = s.value(QStringLiteral("cueStyleNew")).toString().toStdString();
    for (const auto &x : own(s)) if (x.name == name) return core::toJson(x.style);
    if (name.starts_with("*")) for (const auto &x : core::readyStyles()) if ("*" + x.name == name) return core::toJson(x.style);     // готовый
    return {};
}
void LookTab::remember(const QString &name) {
    QJsonArray a = m_settings.value(QStringLiteral("cueStylesRecent")).toArray(), n{name};
    for (const QJsonValue &x : a) if (x.toString() != name && n.size() < 4) n << x;
    m_settings.set(QStringLiteral("cueStylesRecent"), n);
}
std::vector<core::NamedStyle> LookTab::row() const {
    std::vector<core::NamedStyle> r;
    const auto mine = own(m_settings);
    for (const QJsonValue &x : m_settings.value(QStringLiteral("cueStylesRecent")).toArray()) for (const auto &s : mine) if (s.name == x.toString().toStdString() && r.size() < 4) r.push_back(s);
    for (const auto &s : core::readyStyles()) if (r.size() < 4) r.push_back(s);
    return r;
}

// Чей вид выбран, и поверх него — ключи реплики на этом кадре: правка этих настроек уйдёт в них же
core::CueStyle LookTab::styleIn(const core::Project &p) const {
    const auto c = m_current ? p.get<core::Cue>(m_current) : nullptr;
    if (!c) return core::generalStyle(p);
    const auto who = m_level == core::Level::Person ? core::speakerOf(p, *c) : nullptr;
    const core::CueStyle s = m_level == core::Level::Cue ? core::styleOf(p, *c) : who && !who->style.isNull() ? core::styleFrom(who->style) : core::generalStyle(p);
    return c->keys.empty() ? s : core::withKeys(s, *c, place().time);
}
void LookTab::timeMoved() {
    const auto c = m_current ? m_project.get<core::Cue>(m_current) : nullptr;
    if (!c || c->keys.empty()) return;
    if (const QString s = shape(); s != m_shape) { m_shape = s; buildRight(); } else fill();
}

void LookTab::set(const char *title, const core::Restyle &f, const QString &merge) { edit(title, [&](core::Project &p) { core::restyleAt(p, m_level, m_picked, place(), f); }, merge); }
// Готовый вид ключей не ставит, а движение, что уже есть, остаётся
void LookTab::put(const core::CueStyle &s) { edit("step.look.style", [&](core::Project &p) { if (s.bend) letters::dropMesh(p, m_level, m_picked); core::restyleAt(p, m_level, m_picked, {place().time, false, true}, [&](core::CueStyle &x) { x = s; }); }); }
void LookTab::setLevel(core::Level l) { if (l == m_level) return; m_level = l; m_shape = shape(); buildRight(); }

std::shared_ptr<const core::Person> LookTab::person(bool *all) const {
    const auto of = [this](const core::Id &id) { const auto c = id ? m_project.get<core::Cue>(id) : nullptr; return c ? core::speakerOf(m_project, *c) : nullptr; };
    auto who = of(m_current);
    for (const core::Id &id : m_picked) if (!who) who = of(id);
    if (all) { *all = who && !m_picked.empty(); for (const core::Id &id : m_picked) { const auto x = of(id); *all = *all && x && x->id == who->id; } }
    return who;
}

QString LookTab::shape() const {
    bool same = false;
    const auto who = person(&same);
    QString r = QStringLiteral("%1 %2 %3 %4 ").arg(int(m_level)).arg(m_all).arg(m_picked.size()).arg(m_project.table(core::Kind::Cue).size() ? 1 : 0);
    if (who) r += QString::fromStdString(who->name) + QStringLiteral(" %1 %2 ").arg(who->color).arg(same);
    const core::CueStyle s = style();
    r += s.box ? u'1' : u'0';
    for (const auto &x : row()) r += QString::fromStdString(x.name) + u'|';
    return r;
}

void LookTab::show(const core::Project &p, const core::Picked &picked, const core::Id &current) {
    m_project = p;
    core::Picked open;
    int all = 0;
    for (const core::Id &id : picked) if (const auto c = p.get<core::Cue>(id)) { ++all; if (const auto t = p.get<core::Track>(c->track); t && !t->locked) open.insert(id); }
    core::Id now = p.get<core::Cue>(current) && picked.contains(current) ? current : core::Id{};
    if (!now && all) for (const core::Id &id : picked) if (p.get<core::Cue>(id)) { now = id; break; }
    // Выбрали другое — переключатель встаёт туда, откуда реплика берёт вид
    if (open != m_picked || !(now == m_current) || all != m_all) {
        m_picked = open;
        m_all = all;
        m_current = now;
        const auto c = now ? p.get<core::Cue>(now) : nullptr;
        m_level = !c || open.empty() ? core::Level::All : all > 1 ? core::Level::Cue : core::levelOf(p, *c);
    }
    if (m_level == core::Level::Person && (!m_current || !core::speakerOf(p, *p.get<core::Cue>(m_current)))) m_level = core::Level::All;
    if (const QString s = shape(); s != m_shape || !m_body) { m_shape = s; buildRight(); } else fill();
}

void LookTab::color(QHBoxLayout *h, const char *name, const char *title, std::function<std::string &(core::CueStyle &)> at) {
    auto *b = new ColorButton(tx(name), QColor());
    b->setToolTip(tx(name));
    h->addWidget(b);
    connect(b, &QAbstractButton::clicked, this, [this, b, title, at] {
        if (refuse && refuse()) return;
        core::CueStyle s = style();
        auto *c = new ColorPopup(b->window(), m_settings, QString::fromStdString(at(s)));
        const auto write = [this, at](const QString &v) { return [this, at, v](core::Project &p) { core::restyleAt(p, m_level, m_picked, place(), [&](core::CueStyle &x) { at(x) = v.toStdString(); }); }; };
        c->onLive = [this, write](const QString &v) { live(write(v)); };
        c->onDone = [this, write, title](const QString &v) { edit(title, write(v)); };
        c->onHint = onHint;
        c->openAt(b);
    });
    m_fill.push_back([this, b, at] { core::CueStyle s = style(); b->setColor(colorOf(at(s))); });
}

void LookTab::whose(QBoxLayout *v) {
    bool same = false;
    const auto who = person(&same);
    if (!m_project.table(core::Kind::Cue).size()) {
        auto *title = new Label(tx("look.title"), 13, 600);
        title->setFixedHeight(28);
        title->setElide(true);
        v->addWidget(title);
    } else {
        using L = core::Level;
        QStringList names{tx("look.all.cues")};
        QList<L> levels{L::All};
        if (who) { names << tx("look.person"); levels << L::Person; }
        names << (m_all > 1 ? tx("look.picked").arg(m_all) : tx("look.cue"));
        levels << L::Cue;
        auto *s = new Segmented(tx("look.whose"), names, int(levels.indexOf(m_level)));
        if (who) { s->setDot(1, people::edge(who->color)); s->setItemEnabled(1, same); s->setToolTip(tx("look.person.tip").arg(QString::fromStdString(who->name))); }
        s->setItemEnabled(int(levels.size()) - 1, !m_picked.empty());
        // Состав панели меняется, а переключатель в ней — поэтому не из его же нажатия
        s->onChange = [this, levels](int i) { QMetaObject::invokeMethod(this, [this, l = levels[i]] { setLevel(l); }, Qt::QueuedConnection); };
        v->addWidget(s);
    }
}

void LookTab::pickFont(ComboBox *font) {
    const auto pick = [this](const QString &f) {
        QJsonArray n{f};
        for (const QJsonValue &x : m_settings.value(QStringLiteral("fontsRecent")).toArray()) if (x.toString() != f && n.size() < 5) n << x;
        m_settings.set(QStringLiteral("fontsRecent"), n);
        set("step.look.font", [&](core::CueStyle &s) { s.face = f.toStdString(); });
    };
    font->onOpen = [this, font, pick] {
        QStringList recent;
        for (const QJsonValue &x : m_settings.value(QStringLiteral("fontsRecent")).toArray()) recent << x.toString();
        (new FontPopup(font->window(), recent, QString::fromStdString(style().face), pick))->openAt(font);
    };
    m_fill.push_back([this, font] { font->setShown(QString::fromStdString(style().face), 0, false); });
}

void LookTab::settle() {
    static_cast<QVBoxLayout *>(m_page->layout())->insertWidget(0, m_body);
    m_body->show();                                            // сразу, а не через миг: панель не мигает
    m_page->layout()->activate();
}

void LookTab::buildRight() {
    m_fill.clear();
    m_tiles.clear();
    if (m_body) { m_body->hide(); m_body->deleteLater(); }
    m_body = new QWidget;
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    whose(v);
    v->addSpacing(4);
    // ---- стиль
    auto *h = line(v, tx("look.style"));
    h->setSpacing(6);
    for (const auto &s : row()) {
        const bool ready = isReady(s.name);
        auto *t = new StyleTile(s.style, nameOf(s, ready));
        connect(t, &QAbstractButton::clicked, this, [this, s, ready] { if (!ready) remember(QString::fromStdString(s.name)); put(s.style); });
        m_fill.push_back([this, t, s] { t->setOn(style() == s.style); });
        m_tiles << t;
        h->addWidget(t, 1);
    }
    h->addSpacing(-2);
    auto *more = new Button(Button::Tool, {}, QStringLiteral("more"));
    more->setAccessibleName(tx("style.all"));
    more->setToolTip(tx("style.more"));
    more->setFixedWidth(24);
    connect(more, &QAbstractButton::clicked, this, [this, more] { auto *m = new Menu(more); m->setAttribute(Qt::WA_DeleteOnClose); m->set(menu()); m->popupAt(more->mapToGlobal(QPoint(0, more->height() + 4)), more->mapToGlobal(QPoint(0, -4)).y()); });
    h->addWidget(more);
    // ---- шрифт
    h = line(v, tx("look.font"));
    auto *font = new ComboBox(tx("look.font"), {});
    font->setMinimumWidth(40);
    pickFont(font);
    h->addWidget(font, 1);
    auto *weight = new ComboBox(tx("look.weight"), {tx("look.plain"), tx("look.bold"), tx("look.italic"), tx("look.bold.italic")});
    weight->setFixedWidth(88);
    weight->onChange = [this](int i) { set("step.look.weight", [&](core::CueStyle &s) { s.bold = i & 1; s.italic = i & 2; }); };
    m_fill.push_back([this, weight] { const core::CueStyle s = style(); weight->setCurrentQuiet((s.bold ? 1 : 0) + (s.italic ? 2 : 0)); weight->setToolTip(weight->currentText()); });
    h->addWidget(weight);
    // ---- числа. Ползунок — обычные пределы, в поле можно вписать больше
    const auto number = [&](const char *name, double min, double max, double low, double high, const char *title, std::function<double(const core::CueStyle &)> read, std::function<void(core::CueStyle &, double)> write, bool curved = false, const QString &unit = {}) {
        Range r{min, max, 1, 1, unit, {}, {}};
        r.place = [=](double x) { const double k = qBound(0., (x - low) / (high - low), 1.); return curved ? std::sqrt(k) : k; };
        r.value = [=](double k) { return std::round(low + (curved ? k * k : k) * (high - low)); };
        return amount(v, tx(name), r, title, [this, read](const core::Project &p) -> std::optional<double> {
            return read(styleIn(p));
        }, [this, write](core::Project &p, double x) { core::restyleAt(p, m_level, m_picked, place(), [&](core::CueStyle &s) { write(s, x); }); }, 46);
    };
    h = number("look.size", .1, 2000, 8, 500, "step.look.size", [](const core::CueStyle &s) { return s.size; }, [](core::CueStyle &s, double x) {
        // Углы перспективы растут вместе с буквами
        core::CueStyle n = s;
        n.size = x;
        s = core::dressed(s, n);
    }, true);
    color(h, "color.text", "step.look.color", [](core::CueStyle &s) -> std::string & { return s.color; });
    v->addWidget(new board::Rule(4));
    h = number("look.outline", 0, 300, 0, 40, "step.look.outline", [](const core::CueStyle &s) { return s.outline.on ? s.outline.width : 0; }, [](core::CueStyle &s, double x) { s.outline.on = x > 0; if (x > 0) s.outline.width = x; });
    color(h, "color.outline", "step.look.outline.color", [](core::CueStyle &s) -> std::string & { return s.outline.color; });
    h = number("look.shadow", 0, 300, 0, 40, "step.look.shadow", [](const core::CueStyle &s) { return s.shadow ? s.shadowShift : 0; }, [](core::CueStyle &s, double x) { s.shadow = x > 0; if (x > 0) s.shadowShift = x; });
    color(h, "color.shadow", "step.look.shadow.color", [](core::CueStyle &s) -> std::string & { return s.shadowColor; });
    // ---- фон: включён — в той же строке ползунок, число и цвет
    const bool box = style().box;
    if (box) {
        h = number("look.back", 0, 100, 0, 100, "step.look.back", [](const core::CueStyle &s) { return s.boxOpacity; }, [](core::CueStyle &s, double x) { s.boxOpacity = x; }, false, QStringLiteral("%"));
        color(h, "color.back", "step.look.back.color", [](core::CueStyle &s) -> std::string & { return s.boxColor; });
    } else { h = line(v, tx("look.back")); h->addStretch(); }
    auto *on = new Switch(tx("look.back"));
    on->setCheckable(true);
    on->setChecked(box);
    connect(on, &QAbstractButton::clicked, this, [this, box] { QMetaObject::invokeMethod(this, [this, box] { set("step.look.back", [&](core::CueStyle &s) { s.box = !box; }); }, Qt::QueuedConnection); });
    h->addWidget(on);
    v->addWidget(new board::Rule(4));
    // ---- место
    h = line(v, tx("look.place"));
    auto *spot = new Segmented(tx("look.place"), {tx("place.top"), tx("place.middle"), tx("place.bottom")}, 2);
    constexpr core::CueStyle::Edge kEdges[] = {core::CueStyle::Top, core::CueStyle::Center, core::CueStyle::Bottom};
    spot->onChange = [this, kEdges](int i) { edit("step.look.place", [&](core::Project &p) { letters::putAt(p, m_level, m_picked, kEdges[i], place(), *letters::systemFonts()); }); };
    m_fill.push_back([this, spot, kEdges] { const core::CueStyle s = style(); int at = -1; for (int i = 0; i < 3; ++i) if (core::placedAt(s, kEdges[i])) at = i; spot->setCurrentQuiet(at); });
    h->addWidget(spot, 1);
    h = line(v, tx("look.appear"));
    auto *appear = new ComboBox(tx("look.appear"), {});
    appear->onOpen = [this, appear] { openAnims(appear); };
    // Видно первое из того, что есть: появление, исчезание, движение всё время
    m_fill.push_back([this, appear] {
        core::CueStyle s = style();
        QString name = animName(core::AnimPart::In, 0);
        for (const auto part : {core::AnimPart::Loop, core::AnimPart::Out, core::AnimPart::In}) if (const int k = core::animOf(s, part); k) name = animName(part, k);
        appear->setShown(name, 0, false);
    });
    h->addWidget(appear, 1);
    settle();
    if (closed()) m_body->setEnabled(false);                   // запертая реплика: её вид не меняется
    fill();
}

void LookTab::openAnims(ComboBox *box, core::AnimPart part_) {
    if (refuse && refuse()) return;
    auto *w = new AnimPopup(box->window(), style());
    w->parts()->setCurrent(int(part_));
    m_anims = w;
    const auto demoOf = [](core::AnimPart part) {              // появление и ещё чуть; исчезание — сначала стоит; кругом — 2,5 с
        return part == core::AnimPart::In ? letters::Demo{core::kIn, 0, 600} : part == core::AnimPart::Out ? letters::Demo{core::kOut, 0, 500} : letters::Demo{core::kLoop, 0, 2500};
    };
    const auto put = [](core::AnimPart part, int kind) { return [part, kind](core::CueStyle &s) { core::animOf(s, part) = kind; }; };
    const auto play = [this](const core::Project &p, const letters::Demo &d) { if (onDemo) onDemo(p, d); };
    const auto stop = [this] { if (onDemoEnd) onDemoEnd(); if (onLive) onLive(m_project); };
    w->onTry = [this, put, demoOf, play, stop](core::AnimPart part, int kind) {
        if (kind < 0) return stop();
        core::Project p = m_project;
        core::restyleAt(p, m_level, m_picked, place(), put(part, kind));
        if (onLive) onLive(p);
        play(p, demoOf(part));
    };
    w->onPick = [this, put, demoOf, play](core::AnimPart part, int kind) {
        set(part == core::AnimPart::In ? "step.appear" : part == core::AnimPart::Out ? "step.vanish" : "step.around", put(part, kind));
        play(m_project, demoOf(part));
    };
    w->onAmount = [this](core::AnimPart part, double v, bool on) {
        const auto f = [part, v](core::CueStyle &s) { (part == core::AnimPart::In ? s.inMs : part == core::AnimPart::Out ? s.outMs : s.loopSpeed) = v; };
        if (on) live([&](core::Project &p) { core::restyleAt(p, m_level, m_picked, place(), f); });
        else set(part == core::AnimPart::Loop ? "step.around.speed" : "step.appear.lasts", f, QStringLiteral("anim %1").arg(int(part)));
    };
    w->onPlay = [this, play] { play(m_project, {core::kAllParts, 0, style().loop ? 2000. : 600.}); };
    box->setOpen(true);
    connect(w, &Popup::closed, this, [stop, b = QPointer<ComboBox>(box)] { stop(); if (b) b->setOpen(false); });
    w->openAt(box);
}

QList<MenuItem> LookTab::menu() {
    QList<MenuItem> l;
    const auto item = [&](const char *text, std::function<void()> run) { MenuItem m; m.text = tx(text); m.enabled = bool(run); m.run = std::move(run); l << m; };
    item("style.all", [this] { if (!m_tiles.isEmpty()) allStyles(m_tiles.first()); });
    item("style.save", [this] {
        if (askName) askName([this, s = style()](const QString &name) {
            auto all = own(m_settings);
            if (!core::keepStyle(all, name.toStdString(), s)) return;
            keep(all);
            remember(name.trimmed());
            m_shape = shape();
            buildRight();
        });
    });
    const auto c = m_current ? m_project.get<core::Cue>(m_current) : nullptr;
    if (core::canReturn(m_project, m_level, m_picked)) {
        const auto who = c ? core::speakerOf(m_project, *c) : nullptr;
        const bool person = m_level == core::Level::Cue && who && !who->style.isNull();
        l << MenuItem::separator();
        item(person ? "style.back.person" : "style.back.all", [this] { edit("step.look.back.to", [this](core::Project &p) { core::giveBack(p, m_level, m_picked); }); });
    }
    return l;
}

void LookTab::allStyles(QWidget *at) {
    std::vector<StylesPopup::One> all;
    for (const auto &s : own(m_settings)) all.push_back({s.style, QString::fromStdString(s.name), true});
    for (const auto &s : core::readyStyles()) all.push_back({s.style, nameOf(s, true), false});
    const auto code = [all](int i) { const auto &s = all[std::size_t(i)]; if (s.own) return s.name; for (const auto &r : core::readyStyles()) if (r.style == s.style) return QStringLiteral("*") + QString::fromStdString(r.name); return QString(); };
    auto *p = new StylesPopup(at->window(), all, style(), [this, all](int i) { if (all[std::size_t(i)].own) remember(all[std::size_t(i)].name); put(all[std::size_t(i)].style); }, [this, all, code](int i) {
        QList<MenuItem> l;
        MenuItem fresh, gone;
        const bool on = m_settings.value(QStringLiteral("cueStyleNew")).toString() == code(i);
        fresh.text = tx("style.new");
        fresh.checked = on;
        fresh.run = [this, name = code(i), on] { m_settings.set(QStringLiteral("cueStyleNew"), on ? QString() : name); if (onNewStyle) onNewStyle(); };
        l << fresh;
        if (!all[std::size_t(i)].own) return l;                // готовые не удаляются
        gone.text = tx("style.drop");
        gone.run = [this, name = all[std::size_t(i)].name] {
            auto mine = own(m_settings);
            std::erase_if(mine, [&](const core::NamedStyle &s) { return s.name == name.toStdString(); });
            keep(mine);
            if (m_settings.value(QStringLiteral("cueStyleNew")).toString() == name) { m_settings.set(QStringLiteral("cueStyleNew"), QString()); if (onNewStyle) onNewStyle(); }
            m_shape = shape();
            buildRight();
        };
        return l << gone;
    });
    const QPoint low = at->mapToGlobal(QPoint(0, at->height() + 4));
    const QRect area = at->screen()->availableGeometry();
    p->placeBody({qBound(area.left(), low.x(), area.right() + 1 - p->body().width()), qBound(area.top(), low.y(), area.bottom() + 1 - p->body().height())});
    p->show();
}
