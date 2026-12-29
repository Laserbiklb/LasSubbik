#include "propicture.h"
#include "cutout.h"
#include <cmath>

using namespace theme;

namespace { bool lockedAt(const core::Project &p, const core::Clip &c) { const auto t = p.get<core::Track>(c.track); return !t || t->locked; } }

std::string ProPicture::rowOf(const std::string &row) { const std::string own = std::string(core::kLook) + row; return core::isLook(own) ? own : row; }

void ProPicture::showPictures(const core::Project &p, const std::vector<core::Id> &clips) {
    m_project = p;
    m_clips = clips;
    m_picked.clear();
    for (const core::Id &id : clips) if (const auto c = p.get<core::Clip>(id); c && !lockedAt(p, *c)) m_picked.insert(id);
    m_all = int(clips.size());
    m_level = core::Level::Cue;
    if (const QString s = shape(); s != m_shape || !m_body) { m_shape = s; buildRight(); } else fill();
}

void ProPicture::timeMoved() {
    bool keys = false;
    for (const core::Id &id : m_clips) if (const auto c = m_project.get<core::Clip>(id)) keys = keys || !c->keys.empty();
    if (!keys) return;
    if (const QString s = shape(); s != m_shape) { m_shape = s; buildRight(); } else fill();
}

// Показывается вид первой из выбранных
core::CueStyle ProPicture::styleIn(const core::Project &p) const {
    const auto c = m_clips.empty() ? nullptr : p.get<core::Clip>(m_clips.front());
    return c ? core::lookAt(*c, core::Grid(p).snap(place().time)) : core::pictureStyle();
}

QString ProPicture::shape() const {
    const core::CueStyle s = style();
    QString r;
    for (const core::Id &id : m_clips) if (const auto c = m_project.get<core::Clip>(id)) r += QString::fromStdString(id.text() + c->media.text()) + (lockedAt(m_project, *c) ? u'-' : u'+');
    for (const bool x : {s.outline.on, s.second.on, s.shadow, s.box, s.glow, s.innerGlow, s.innerShadow, s.bevel, s.volume, s.bend != 0, s.innerShadowOwn, closed(), points()}) r += x ? u'1' : u'0';
    const auto z = m_project.settings();
    return r + QStringLiteral(" %1 %2").arg(z->width).arg(z->height);
}

core::KeyMark ProPicture::markOf(const core::Id &id, const std::string &row, std::int64_t at) const {
    const auto c = m_project.get<core::Clip>(id);
    return c ? core::keyMark(m_project, *c, rowOf(row), at) : core::KeyMark::None;
}
bool ProPicture::under(const core::Id &id, std::int64_t at) const { const auto c = m_project.get<core::Clip>(id); return c && at >= c->start && at < c->start + c->length; }

double ProPicture::unitHigh(const core::Clip &c) const {
    const auto s = m_project.settings();
    const double unit = 1080. / std::min(s->width, s->height), k = shapeOf ? shapeOf(c.media) : 0;
    return k > 0 ? std::min(s->height * unit, s->width * unit / k) : s->height * unit;
}

void ProPicture::head(QBoxLayout *v) {
    const bool one = m_clips.size() == 1;
    const auto c = one ? m_project.get<core::Clip>(m_clips.front()) : nullptr;
    const auto m = c ? m_project.get<core::Media>(c->media) : nullptr;
    const QString name = !one ? tx("decor.many").arg(m_clips.size()) : !m ? QString() : !m->name.empty() ? QString::fromStdString(m->name) : QString::fromStdString(m->path).section(u'/', -1).section(u'\\', -1);
    auto *h = new QHBoxLayout;
    h->setSpacing(8);
    auto *title = new Label(name, 13, 600);
    title->setFixedHeight(28);
    title->setElide(true);
    title->setToolTip(name);
    h->addWidget(title, 1);
    if (one) {
        auto *b = new Button(Button::Link, tx("pro.replace"));
        b->setPadding(0, 0);
        b->setEnabled(!closed());
        connect(b, &QAbstractButton::clicked, this, [this] { if (onReplace && !(refuse && refuse())) onReplace(m_clips.front()); });
        h->addWidget(b);
    }
    v->addLayout(h);
    auto *cut = new Button(Button::Normal, tx("decor.cut"));
    connect(cut, &QAbstractButton::clicked, this, [this] { if (onCut) onCut(); });
    m_fill.push_back([this, cut] {
        bool can = false, back = false;
        for (const core::Id &id : m_clips) if (const auto k = m_project.get<core::Clip>(id)) { can = can || core::canCut(m_project, *k); back = back || core::canUncut(m_project, *k); }
        const bool busy = can && cutting && cutting();
        cut->setText(tx(!can && back ? "decor.uncut" : "decor.cut"));
        cut->setEnabled((can || back) && !busy);
        cut->setToolTip(busy ? tx("cut.busy") : QString());
    });
    v->addWidget(cut, 0, Qt::AlignLeft);
}

void ProPicture::leave() {
    m_fill.clear();
    m_body = nullptr;                                          // саму панель убирает страница
}

void ProPicture::buildRight() {
    m_fill.clear();
    if (m_body) { m_body->hide(); m_body->deleteLater(); }
    m_body = new QWidget;
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    head(v);
    v->addSpacing(4);
    auto *all = new QVBoxLayout;                               // разделы идут вплотную, между ними только черта
    all->setSpacing(0);
    v->addLayout(all);
    sections(all);
    v->addStretch();
    if (closed()) m_fill.push_back([this] {                    // запертая: разделы открываются, вид не меняется
        for (QWidget *w : m_body->findChildren<QWidget *>()) if (dynamic_cast<Slider *>(w) || dynamic_cast<TextField *>(w) || dynamic_cast<KeyButton *>(w) || dynamic_cast<Switch *>(w) || dynamic_cast<ColorButton *>(w) || dynamic_cast<ComboBox *>(w) || w->property("edits").toBool()) w->setEnabled(false);
    });
    settle();
    fill();
}

void ProPicture::sections(QBoxLayout *v) {
    where_(v);
    outlines(v);
    motion(v);
    back(v);
    shaped(v);
    effects(v);
    moving(v);
    stick(v);
}

void ProPicture::where_(QBoxLayout *v) {
    const auto at = [this] { return core::Grid(m_project).snap(place().time); };
    // Число одно на всех выбранных; разные — пусто
    const auto common = [this, at](const core::Project &p, const std::string &row, std::size_t n, const std::function<double(const core::Clip &)> &k) -> std::optional<double> {
        std::optional<double> r;
        for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id)) {
            const double x = std::round(core::valueNow(*c, row, at()).n.at(n) * k(*c) * 10) / 10;
            if (r && std::abs(*r - x) > 1e-9) return {};
            r = x;
        }
        return r;
    };
    const auto high = [this](const core::Clip &c) { return unitHigh(c); };
    QBoxLayout *b = part(v, QStringLiteral("place"), tx("pro.place"), [common, high](const core::Project &p) { const auto x = common(p, "size", 0, high); return x ? QString::number(std::round(*x)) : QStringLiteral("—"); });
    if (!b) return;
    const auto number = [&](const char *name, const Range &r, const char *step, const std::string &row, std::size_t n, std::function<double(const core::Clip &)> k) {
        auto *h = amount(b, tx(name), r, step, [common, row, n, k](const core::Project &p) { return common(p, row, n, k); },
            [this, at, row, n, k](core::Project &p, double x) {
                for (const core::Id &id : m_picked) if (const auto c = p.get<core::Clip>(id)) {
                    core::Value now = core::valueNow(*c, row, at());
                    now.n.at(n) = x / k(*c);
                    core::changePlace(p, id, row, now, at(), place().record);
                }
            }, 50);
        key(h, tx(name), [row](const core::CueStyle &) { return Names{row}; });
    };
    const auto whole = [](double a, double z) { return [a, z](double k) { return std::round(a + k * (z - a)); }; };
    const auto share = [](double a, double z) { return [a, z](double x) { return qBound(0., (x - a) / (z - a), 1.); }; };
    const auto same = [](double k) { return [k](const core::Clip &) { return k; }; };
    // Ползунок — от края до края кадра, дальше — числом
    const auto s = m_project.settings();
    const double unit = 540. / std::min(s->width, s->height), wide = s->width * unit, tall = s->height * unit;
    number("look.size", {8, 6000, 1, 1, {}, [](double x) { return std::sqrt(qBound(0., (x - 8) / (2160 - 8), 1.)); }, [](double k) { return std::round(8 + k * k * (2160 - 8)); }}, "step.picture.size", "size", 0, high);
    number("pro.turn", {-180, 180, 1, 1, QStringLiteral("°"), {}, whole(-180, 180)}, "step.picture.turn", "turn", 0, same(1));
    number("pro.x", {-6000, 6000, 1, 1, {}, share(-wide, wide), whole(-wide, wide)}, "step.picture.place", "place", 0, same(1));
    number("pro.y", {-6000, 6000, 1, 1, {}, share(-tall, tall), whole(-tall, tall)}, "step.picture.place", "place", 1, same(1));
    number("pro.opacity", {0, 100, 1, 1, tx("unit.percent"), {}, whole(0, 100)}, "step.picture.opacity", "opacity", 0, same(100));
}
