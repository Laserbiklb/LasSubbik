#include "procue.h"
#include "captiondrag.h"
#include <QJsonArray>
#include <cmath>
#include <cstdio>
#include <random>

using namespace theme;

namespace {
Button *chip(const QString &text) {
    auto *b = new Button(Button::Normal, text);
    b->setFill(QColor(0x2d, 0x2d, 0x2d));
    b->setProperty("edits", true);
    return b;
}
// Нажатая — светлее, буквы белые
void press(Button *b, bool on) { b->setFill(on ? QColor(0x43, 0x43, 0x43) : QColor(0x2d, 0x2d, 0x2d)); b->setColor(on ? QColor(kWhite) : QColor()); b->setProperty("on", on); }
QString yes(bool on) { return tx(on ? "sound.yes" : "sound.no"); }
}  // namespace

core::KeyMark ProCue::markOf(const core::Id &id, const std::string &row, std::int64_t at) const { const auto c = m_project.get<core::Cue>(id); return c ? core::keyMark(m_project, *c, row, at) : core::KeyMark::None; }
bool ProCue::under(const core::Id &id, std::int64_t at) const { const auto c = m_project.get<core::Cue>(id); return c && core::editAt(m_project, *c, at).inside; }

bool ProCue::points() const {
    for (const QJsonValue &x : opened()) if (x.toString() == u"points") return true;
    return PointsBox::count(m_project, {m_picked.begin(), m_picked.end()}) > 0;
}

QString ProCue::shape() const {
    const core::CueStyle s = style();
    QString r = LookTab::shape();
    for (const bool x : {s.outline.on, s.second.on, s.shadow, s.box, s.glow, s.innerGlow, s.innerShadow, s.bevel, s.volume, s.bend != 0, s.innerShadowOwn, closed(), points()}) r += x ? u'1' : u'0';
    const auto z = m_project.settings();
    return r + QStringLiteral(" %1 %2 %3 ").arg(s.edge).arg(z->width).arg(z->height);
}

// ---------------------------------------------------------------- строки

// У открытого раздела справа ничего нет: всё и так видно
QBoxLayout *ProCue::part(QBoxLayout *v, const QString &key_, const QString &name, std::function<QString(const core::Project &)> right) {
    const QJsonArray open = opened();
    return section(v, key_, name, open.contains(key_) ? nullptr : std::move(right));
}

void ProCue::space(QHBoxLayout *h) { if (points()) h->addSpacing(14); }
void ProCue::words(QBoxLayout *v, const char *name) { auto *l = new Label(tx(name), 12, 400, kGray); l->setFixedHeight(22); v->addWidget(l); }

void ProCue::key(QHBoxLayout *h, const QString &name, std::function<Names(const core::CueStyle &)> rows) {
    if (!points()) return;                                     // движения нет — и ромбов у чисел нет
    auto *b = new KeyButton(name);
    const auto mark = [this, rows] {
        const Names all = rows(style());
        std::size_t here = 0, none = 0, n = 0;
        const std::int64_t at = core::Grid(m_project).snap(place().time);
        for (const core::Id &id : m_picked) for (const std::string &x : all) { const auto m = markOf(id, x, at); ++n; here += m == core::KeyMark::Here; none += m == core::KeyMark::None; }
        return !n || none == n ? core::KeyMark::None : here == n ? core::KeyMark::Here : core::KeyMark::Elsewhere;
    };
    connect(b, &QAbstractButton::clicked, this, [this, b, rows] {
        const bool put = b->mark() != core::KeyMark::Here;
        const std::int64_t at = core::Grid(m_project).snap(place().time);
        const Names all = rows(style());
        bool on = false;
        for (const core::Id &id : m_picked) on = on || under(id, at);
        if (!on) { if (say) say(tx("pro.key.away"), away()); return; }
        edit(put ? "step.key" : "step.key.drop", [&](core::Project &p) {
            for (const core::Id &id : m_picked) for (const std::string &x : all) if ((markOf(id, x, at) != core::KeyMark::Here) == put) toggleKey(p, id, x, at);
        });
    });
    m_fill.push_back([this, b, mark] { b->setMark(mark()); b->setEnabled(!m_picked.empty()); });       // ключи — у реплик, а не у общего вида
    h->addWidget(b);
}

QHBoxLayout *ProCue::number(QBoxLayout *v, const char *name, const std::string &row, const Num &n, const char *title, std::function<double &(core::CueStyle &)> at, const char *tip) {
    const core::Limits l = core::cueLimits(row == "place" ? "offset" : row);
    double min = l.min, max = l.max;
    if (!core::canKeyCue(row) && row != "place") { min = 0; max = 60000; }       // длительность анимации, мс
    if (row == "place") { core::CueStyle s; const bool side = &at(s) == &s.side; min = side ? -6000 : -2000; max = side ? 6000 : 4000; }
    Range r{min * n.k, max * n.k, n.decimals > 1 ? .1 : 1, n.decimals, n.unit, {}, {}};
    const auto dial = [on = n.dial](double x) { if (!on) return x; x = std::fmod(-x, 360.); return x > 180 ? x - 360 : x <= -180 ? x + 360 : x; };      // хранится, куда смотреть за светом по часовой стрелке
    if (n.dial) { r.min = -180; r.max = 180; }
    { core::CueStyle usual; r.usual = dial(at(usual) * n.k); }
    r.place = [n](double x) { const double k = qBound(0., (x - n.low) / (n.high - n.low), 1.); return n.curved ? std::sqrt(k) : k; };
    r.value = [n](double k) { const double x = n.low + (n.curved ? k * k : k) * (n.high - n.low); return n.decimals > 1 ? std::round(x * 20) / 20 : std::round(x); };
    auto *h = amount(v, tx(name), r, title, [this, at, n, dial](const core::Project &p) -> std::optional<double> { core::CueStyle s = in(p); return dial(at(s) * n.k); },
                     [this, at, n, size = row == "size"](core::Project &p, double x) { restyle(p, [&](core::CueStyle &s) { if (size) resize(s, x / n.k); else if (n.dial) at(s) = std::fmod(720 - x, 360.); else at(s) = x / n.k; }); }, 50, tip ? tx(tip) : QString());
    if (row == "place" || core::canKeyCue(row)) key(h, tx(name), [row](const core::CueStyle &) { return Names{row}; }); else space(h);
    return h;
}

void ProCue::fade(QBoxLayout *v, const char *title, std::function<std::string &(core::CueStyle &)> at) {
    Range r{0, 100, 1, 0, tx("unit.percent"), {}, {}};
    auto *h = amount(v, tx("pro.opacity"), r, title, [this, at](const core::Project &p) -> std::optional<double> {
        core::CueStyle s = in(p);
        const std::string &c = at(s);
        return c.size() < 9 ? 100. : std::round(std::stoi(c.substr(7, 2), nullptr, 16) / 2.55);
    }, [this, at](core::Project &p, double x) {
        restyle(p, [&](core::CueStyle &s) { char b[3]; std::snprintf(b, sizeof b, "%02x", unsigned(std::clamp(int(std::lround(x * 2.55)), 0, 255))); at(s) = at(s).substr(0, 7) + b; });
    }, 50);
    space(h);
}

void ProCue::choice(QBoxLayout *v, const char *name, const std::string &row, const char *title, const QStringList &all, std::function<int(const core::CueStyle &)> get, std::function<void(core::CueStyle &, int)> put) {
    auto *h = line(v, tx(name));
    auto *box = new ComboBox(tx(name), all);
    box->onOver = [this, put](int i) { if (i < 0) { if (onLive) onLive(m_project); } else live([&](core::Project &p) { restyle(p, [&](core::CueStyle &s) { put(s, i); }); }); };
    box->onChange = [this, title, put](int i) { set(title, [&](core::CueStyle &s) { put(s, i); }); };
    m_fill.push_back([this, box, get] { box->setCurrentQuiet(get(style())); });
    h->addWidget(box, 1);
    key(h, tx(name), [row](const core::CueStyle &) { return Names{row}; });
}

QHBoxLayout *ProCue::toggle(QBoxLayout *v, const char *name, const char *title, std::function<bool &(core::CueStyle &)> at) {
    auto *h = new QHBoxLayout;
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);
    core::CueStyle now = style();
    const bool on = at(now);
    auto *s = new Switch(tx(name));
    s->setCheckable(true);
    s->setChecked(on);
    // Состав панели меняется, а выключатель в ней — поэтому не из его же нажатия
    const auto flip = [this, title, at, on] { QMetaObject::invokeMethod(this, [this, title, at, on] { set(title, [&](core::CueStyle &x) { at(x) = !on; }); }, Qt::QueuedConnection); };
    connect(s, &QAbstractButton::clicked, this, flip);
    h->addWidget(s);
    auto *l = new Label(tx(name), 13, 400, kText);
    l->setFixedHeight(28);
    l->setFor(s);
    h->addWidget(l, 1);
    v->addLayout(h);
    return h;
}

// «Цвет» и «Градиент». Ромб — у того, чем красится сейчас
void ProCue::paint(QBoxLayout *v, const char *name, const char *title, core::Paint what, std::function<std::string &(core::CueStyle &)> at) {
    // У реплики обычный цвет выбирают наверху панели, здесь — только градиент
    const bool plain = !joined() || what == core::Paint::Second;
    auto *h = line(v, tx(plain ? "pro.color" : "grad"));
    if (plain) color(h, name, title, at);
    auto *b = chip(tx(plain ? "grad" : "grad.set"));
    b->setAccessibleName(tx(what == core::Paint::Letters ? "grad.letters" : what == core::Paint::Outline ? "grad.outline" : "grad.second"));
    h->addWidget(b);
    h->addStretch();
    m_fill.push_back([this, b, what] { core::CueStyle s = style(); press(b, core::gradientOf(s, what).on); });
    connect(b, &QAbstractButton::clicked, this, [this, b, what, at] {
        if (refuse && refuse()) return;
        core::CueStyle s = style();
        core::Gradient g = core::gradientOf(s, what);
        const bool on = g.on;
        core::turnOn(g, at(s), what == core::Paint::Letters ? "#ffd400" : "#ff3b8a");          // точки есть, а включит его первая правка
        g.on = on;
        auto *w = new GradientPopup(b->window(), m_settings, b->accessibleName(), g);
        m_gradient = w;
        w->onLive = [this, what](const core::Gradient &x) { live([&](core::Project &p) { repaint(p, what, x); }); };
        w->onDone = [this, what](const core::Gradient &x) { edit("step.look.gradient", [&](core::Project &p) { repaint(p, what, x); }); };
        w->onHint = onHint;
        b->setPopup(true);
        connect(w, &Popup::closed, this, [b = QPointer<Button>(b)] { if (b) b->setPopup(false); });
        w->openAt(b, m_page);
    });
    const std::string base = what == core::Paint::Letters ? "" : what == core::Paint::Outline ? "outline." : "second.";
    key(h, tx(name), [base, what](const core::CueStyle &s) { core::CueStyle c = s; return core::gradientOf(c, what).on ? Names{base + "gradient.dots", base + "gradient.angle", base + "gradient.scale"} : Names{base + "color"}; });
}

// ---------------------------------------------------------------- разделы

void ProCue::letters(QBoxLayout *v) {
    QBoxLayout *b = part(v, QStringLiteral("letters"), tx("look.letters.more"), [this](const core::Project &p) { const auto s = in(p), usual = core::CueStyle(); return yes(s.high != usual.high || s.wide != usual.wide || s.letters != usual.letters || s.lines != usual.lines || s.column || s.gradient.on); });
    if (!b) return;
    paint(b, "color.text", "step.look.color", core::Paint::Letters, [](core::CueStyle &s) -> std::string & { return s.color; });
    const QString percent = tx("unit.percent");
    number(b, "look.between", "letters", {-20, 100, {}}, "step.look.between", [](core::CueStyle &s) -> double & { return s.letters; }, "look.between.tip");
    number(b, "look.lines", "lines", {50, 300, percent}, "step.look.lines", [](core::CueStyle &s) -> double & { return s.lines; }, "look.lines.tip");
    number(b, "look.high", "high", {20, 300, percent}, "step.caption.stretch", [](core::CueStyle &s) -> double & { return s.high; });
    number(b, "look.wide", "wide", {20, 300, percent}, "step.caption.stretch", [](core::CueStyle &s) -> double & { return s.wide; });
    toggle(b, "look.column", "step.look.weight", [](core::CueStyle &s) -> bool & { return s.column; });
}

void ProCue::outlines(QBoxLayout *v) {
    QBoxLayout *b = part(v, QStringLiteral("outline"), tx(joined() ? "look.outline.more" : "look.outline.both"), [this](const core::Project &p) { const auto s = in(p); return s.outline.on && s.outline.width > 0 ? QString::number(std::round(s.outline.width * 10) / 10).replace(u'.', u',') : yes(s.second.on); });
    if (!b) return;
    const core::CueStyle now = style();
    const bool whole = !joined();                              // у реплики толщина, сдвиг тени и их цвета — наверху панели
    if (whole) toggle(b, "look.outline", "step.look.outline", [](core::CueStyle &s) -> bool & { return s.outline.on; });
    if (!whole && !now.outline.on && !now.shadow) words(b, "look.outline.first");
    if (now.outline.on) {
        if (!whole) words(b, "look.outline");
        if (whole) number(b, "look.thick", "outline.width", {0, 40, {}}, "step.look.outline", [](core::CueStyle &s) -> double & { return s.outline.width; });
        choice(b, "look.stroke.place", "outline.place", "step.look.outline", {tx("stroke.out"), tx("stroke.center"), tx("stroke.in")}, [](const core::CueStyle &s) { return s.outline.place; }, [](core::CueStyle &s, int i) { s.outline.place = i; });
        fade(b, "step.look.outline.color", [](core::CueStyle &s) -> std::string & { return s.outline.color; });
        paint(b, "color.outline", "step.look.outline.color", core::Paint::Outline, [](core::CueStyle &s) -> std::string & { return s.outline.color; });
    }
    toggle(b, "look.second", "step.look.second", [](core::CueStyle &s) -> bool & { return s.second.on; });
    if (now.second.on) {
        number(b, "look.thick", "second.width", {0, 40, {}}, "step.look.second", [](core::CueStyle &s) -> double & { return s.second.width; });
        paint(b, "color.second", "step.look.second", core::Paint::Second, [](core::CueStyle &s) -> std::string & { return s.second.color; });
    }
    if (whole) toggle(b, "look.shadow", "step.look.shadow", [](core::CueStyle &s) -> bool & { return s.shadow; });
    if (now.shadow) {
        if (!whole) words(b, "look.shadow");
        angle(b, "look.angle", "shadowAngle", "step.look.shadow", [](core::CueStyle &s) -> double & { return s.shadowAngle; }, "look.angle.tip");
        if (whole) number(b, "look.distance", "shadowShift", {0, 100, {}, true}, "step.look.shadow", [](core::CueStyle &s) -> double & { return s.shadowShift; });
        number(b, "look.spread", "shadowSpread", {0, 100, tx("unit.percent")}, "step.look.shadow", [](core::CueStyle &s) -> double & { return s.shadowSpread; }, "look.spread.tip");
        number(b, "look.blur", "shadowBlur", {0, 100, {}, true}, "step.look.shadow", [](core::CueStyle &s) -> double & { return s.shadowBlur; });
        fade(b, "step.look.shadow.color", [](core::CueStyle &s) -> std::string & { return s.shadowColor; });
        if (whole) {
            auto *h = line(b, tx("pro.color"));
            color(h, "color.shadow", "step.look.shadow.color", [](core::CueStyle &s) -> std::string & { return s.shadowColor; });
            h->addStretch();
            key(h, tx("color.shadow"), [](const core::CueStyle &) { return Names{"shadowColor"}; });
        }
    }
}

void ProCue::back(QBoxLayout *v) {
    QBoxLayout *b = part(v, QStringLiteral("back"), tx("look.back.more"), [this](const core::Project &p) { const auto s = in(p); return s.box ? yes(true) : s.glow ? tx("look.glow").toLower() : yes(false); });
    if (!b) return;
    const core::CueStyle now = style();
    const QString percent = tx("unit.percent");
    const auto shade = [&](const char *name, const char *title, const char *row, std::function<std::string &(core::CueStyle &)> at) {
        auto *h = line(b, tx("pro.color"));
        color(h, name, title, std::move(at));
        h->addStretch();
        key(h, tx(name), [row](const core::CueStyle &) { return Names{row}; });
    };
    const bool whole = !joined();
    if (whole) toggle(b, "look.back", "step.look.back", [](core::CueStyle &s) -> bool & { return s.box; });
    if (now.box) {
        if (!whole) words(b, "look.back");
        if (whole) number(b, "pro.opacity", "boxOpacity", {0, 100, percent}, "step.look.back", [](core::CueStyle &s) -> double & { return s.boxOpacity; });
        if (whole) shade("color.back", "step.look.back.color", "boxColor", [](core::CueStyle &s) -> std::string & { return s.boxColor; });
        number(b, "look.pad", "boxPad", {0, 120, {}}, "step.look.back", [](core::CueStyle &s) -> double & { return s.boxPad; });
        number(b, "look.radius", "boxRadius", {0, 80, {}}, "step.look.back", [](core::CueStyle &s) -> double & { return s.boxRadius; });
    }
    toggle(b, "look.glow", "step.look.glow", [](core::CueStyle &s) -> bool & { return s.glow; });
    if (now.glow) {
        number(b, "look.power", "glowPower", {0, 100, percent}, "step.look.glow", [](core::CueStyle &s) -> double & { return s.glowPower; });
        number(b, "look.width", "glowWidth", {0, 80, {}}, "step.look.glow", [](core::CueStyle &s) -> double & { return s.glowWidth; });
        number(b, "look.spread", "glowSpread", {0, 100, percent}, "step.look.glow", [](core::CueStyle &s) -> double & { return s.glowSpread; }, "look.spread.tip");
        fade(b, "step.look.glow", [](core::CueStyle &s) -> std::string & { return s.glowColor; });
        shade("color.glow", "step.look.glow", "glowColor", [](core::CueStyle &s) -> std::string & { return s.glowColor; });
    }
}

void ProCue::spot(QBoxLayout *v) {
    using S = core::CueStyle;
    QBoxLayout *b = part(v, QStringLiteral("place"), tx("look.place.more"), [this](const core::Project &p) { const auto s = in(p); return tx(s.edge == S::Top ? "place.at.top" : s.edge == S::Center ? "place.at.middle" : "place.at.bottom"); });
    if (!b) return;
    const auto z = m_project.settings();
    const double unit = 1080. / std::min(z->width, z->height), wide = z->width * unit, high = z->height * unit;
    const int edge = style().edge;
    number(b, edge == S::Top ? "look.from.top" : edge == S::Center ? "look.from.middle" : "look.from.bottom", "place", edge == S::Center ? Num{-high / 2, high / 2, {}} : Num{-100, high, {}}, "step.look.place", [](S &s) -> double & { return s.offset; });
    number(b, "look.side", "place", {-wide / 2, wide / 2, {}}, "step.look.place", [](S &s) -> double & { return s.side; });
    number(b, "pro.turn", "turn", {-180, 180, QStringLiteral("°")}, "step.caption.turn", [](S &s) -> double & { return s.turn; });
    number(b, "pro.opacity", "opacity", {0, 100, tx("unit.percent")}, "step.look.opacity", [](S &s) -> double & { return s.opacity; });
}

void ProCue::shaped(QBoxLayout *v) {
    using S = core::CueStyle;
    QBoxLayout *b = part(v, QStringLiteral("form"), tx("look.form.more"), [this](const core::Project &p) { const auto s = in(p); return yes(s.bend || (m_picked.size() == 1 && bent && bent())); });
    if (!b) return;
    auto *h = line(b, tx("look.bend"));
    QStringList shapes;
    for (const char *id : {"look.bend.none", "bend.arc", "bend.arch", "bend.bulge", "bend.wave", "bend.flag", "bend.fisheye", "bend.inflate", "bend.squeeze", "bend.twist", "bend.rise"}) shapes << tx(id);
    auto *bend = new ComboBox(tx("look.bend"), shapes);
    // Наведение — видно сразу, выбор — шаг отмены
    bend->onOver = [this](int i) { if (i < 0) { if (onLive) onLive(m_project); } else live([&](core::Project &p) { bool no = false; this->bend(p, i, &no); }); };
    // Состав панели меняется, а список в ней — поэтому не из его же выбора
    bend->onChange = [this](int i) {
        QMetaObject::invokeMethod(this, [this, i] {
            bool replaced = false;
            edit("step.look.bend", [&](core::Project &p) { this->bend(p, i, &replaced); });
            if (replaced && say) say(tx("bend.replaced"), {});
        }, Qt::QueuedConnection);
    };
    m_fill.push_back([this, bend] { bend->setCurrentQuiet(style().bend); });
    h->addWidget(bend, 1);
    space(h);
    if (style().bend) {
        number(b, "look.power", "bendPower", {-100, 100, tx("unit.percent")}, "step.look.bend", [](S &s) -> double & { return s.bendPower; });
        h = line(b, {});
        auto *up = new CheckBox(tx("bend.upright"));
        up->setCheckable(true);
        connect(up, &QAbstractButton::clicked, this, [this](bool on) { set("step.look.bend", [&](S &s) { s.bendUpright = on; }); });
        m_fill.push_back([this, up] { const QSignalBlocker quiet(up); up->setChecked(style().bendUpright); });
        h->addWidget(up);
        h->addStretch();
    }
    h = line(b, tx("look.form"));
    const auto button = [&](QHBoxLayout *to, const char *text, const char *tip, std::function<void()> run) {
        auto *k = chip(tx(text));
        k->setToolTip(tx(tip));
        connect(k, &QAbstractButton::clicked, this, std::move(run));
        to->addWidget(k);
        return k;
    };
    const bool one = m_picked.size() == 1;
    auto *corners = button(h, "look.corners", "form.corners.pull", [this] { if (onShape) onShape(false); }), *mesh = button(h, "look.mesh", "form.mesh.pull", [this] { if (onShape) onShape(true); });
    corners->setEnabled(one);
    mesh->setEnabled(one);
    m_fill.push_back([this, corners, mesh] { const int now = pulling ? pulling() : 0; press(corners, now == 1); press(mesh, now == 2); corners->update(); mesh->update(); });
    h->addStretch();
    h = line(b, {});
    auto *flat = button(h, "look.flat", "look.flat.tip", [this] { if (onFlat) onFlat(); });
    h->addStretch();
    m_fill.push_back([this, flat, one] { flat->setEnabled(one && bent && bent()); });
}

void ProCue::motion(QBoxLayout *v) {
    using P = core::AnimPart;
    QBoxLayout *b = part(v, QStringLiteral("motion"), tx("pro.motion"), [this](const core::Project &p) {
        core::CueStyle s = in(p);
        for (const P part : {P::In, P::Out, P::Loop}) if (const int k = core::animOf(s, part)) return animName(part, k);
        return yes(false);
    });
    if (!b) return;
    const auto list = [&](const char *name, P part) {
        auto *h = line(b, tx(name));
        auto *box = new ComboBox(tx(name), {});
        box->onOpen = [this, box, part] { openAnims(box, part); };
        m_fill.push_back([this, box, part] { core::CueStyle s = style(); box->setShown(animName(part, core::animOf(s, part)), 0, false); });
        h->addWidget(box, 1);
        space(h);
    };
    const auto lasts = [&](P part, const char *key_, std::function<double &(core::CueStyle &)> at) {
        auto *h = number(b, "pro.lasts", key_, {.05, 2, tx("unit.s"), false, 2, .001}, "step.appear.lasts", std::move(at));
        m_fill.push_back([this, h, part] { core::CueStyle s = style(); const bool on = core::animOf(s, part) && !closed(); for (int i = 0; i < h->count(); ++i) if (QWidget *w = h->itemAt(i)->widget()) w->setEnabled(on); });
    };
    list("look.appear", P::In);
    lasts(P::In, "inMs", [](core::CueStyle &s) -> double & { return s.inMs; });
    list("vanish.title", P::Out);
    lasts(P::Out, "outMs", [](core::CueStyle &s) -> double & { return s.outMs; });
    list("around.title", P::Loop);
}

void ProCue::effects(QBoxLayout *v) {
    using S = core::CueStyle;
    QBoxLayout *b = part(v, QStringLiteral("effects"), tx("pro.effects"), [this](const core::Project &p) {
        const S s = in(p);
        const int n = (s.blend != 0) + (s.wear > 0) + s.innerGlow + s.innerShadow + s.bevel + s.volume;
        return n ? QString::number(n) : yes(false);
    });
    if (!b) return;
    const S now = style();
    const QString percent = tx("unit.percent");
    auto *h = line(b, tx("look.blend"));
    auto *blend = new ComboBox(tx("look.blend"), {tx("blend.plain"), tx("blend.multiply"), tx("blend.overlay"), tx("blend.soft"), tx("blend.screen")});
    blend->setToolTip(tx("look.blend.tip"));
    blend->onOver = [this](int i) { if (i < 0) { if (onLive) onLive(m_project); } else live([&](core::Project &p) { restyle(p, [&](core::CueStyle &s) { s.blend = i; }); }); };
    blend->onChange = [this](int i) { set("step.look.blend", [&](S &s) { s.blend = i; }); };
    m_fill.push_back([this, blend] { blend->setCurrentQuiet(style().blend); });
    h->addWidget(blend, 1);
    space(h);
    number(b, "look.wear", "wear", {0, 100, percent}, "step.look.wear", [](S &s) -> double & { return s.wear; }, "look.wear.tip");
    h = line(b, {});
    auto *other = chip(tx("look.wear.other"));
    other->setToolTip(tx("look.wear.other.tip"));
    connect(other, &QAbstractButton::clicked, this, [this] { const int seed = int(std::random_device{}() % 100000) + 1; set("step.look.wear", [&](S &s) { s.wearSeed = seed; }); });
    m_fill.push_back([this, other] { other->setEnabled(style().wear > 0 && !closed()); });
    h->addWidget(other);
    h->addStretch();
    angle(b, "look.light", "light", "step.look.light", [](S &s) -> double & { return s.light; }, "look.light.tip");
    toggle(b, "look.inner.glow", "step.look.inner.glow", [](S &s) -> bool & { return s.innerGlow; });
    const auto shade = [&](const char *name, const char *title, std::function<std::string &(S &)> at) { color(static_cast<QHBoxLayout *>(b->itemAt(b->count() - 1)->layout()), name, title, std::move(at)); };
    const auto keys = [&](const char *name, Names rows) { key(static_cast<QHBoxLayout *>(b->itemAt(b->count() - 1)->layout()), tx(name), [rows](const S &) { return rows; }); };
    if (now.innerGlow) {
        shade("color.inner.glow", "step.look.inner.glow", [](S &s) -> std::string & { return s.innerGlowColor; });
        keys("color.inner.glow", {"innerGlowColor"});
        number(b, "look.power", "innerGlowPower", {0, 100, percent}, "step.look.inner.glow", [](S &s) -> double & { return s.innerGlowPower; });
        number(b, "look.width", "innerGlowWidth", {0, 80, {}}, "step.look.inner.glow", [](S &s) -> double & { return s.innerGlowWidth; });
        choice(b, "look.source", "innerGlowCenter", "step.look.inner.glow", {tx("source.edge"), tx("source.center")}, [](const S &s) { return int(s.innerGlowCenter); }, [](S &s, int i) { s.innerGlowCenter = i == 1; });
        number(b, "look.choke", "innerGlowChoke", {0, 100, percent}, "step.look.inner.glow", [](S &s) -> double & { return s.innerGlowChoke; }, "look.choke.tip");
    }
    toggle(b, "look.inner.shadow", "step.look.inner.shadow", [](S &s) -> bool & { return s.innerShadow; });
    if (now.innerShadow) {
        shade("color.inner.shadow", "step.look.inner.shadow", [](S &s) -> std::string & { return s.innerShadowColor; });
        keys("color.inner.shadow", {"innerShadowColor"});
        choice(b, "look.angle.from", "innerShadowOwn", "step.look.inner.shadow", {tx("angle.common"), tx("angle.own")}, [](const S &s) { return int(s.innerShadowOwn); }, [](S &s, int i) { if (i == 1 && !s.innerShadowOwn) s.innerShadowAngle = s.light; s.innerShadowOwn = i == 1; });
        if (now.innerShadowOwn) angle(b, "look.angle", "innerShadowAngle", "step.look.inner.shadow", [](S &s) -> double & { return s.innerShadowAngle; }, "look.angle.tip");
        number(b, "look.distance", "innerShadowShift", {0, 40, {}}, "step.look.inner.shadow", [](S &s) -> double & { return s.innerShadowShift; });
        number(b, "look.blur", "innerShadowBlur", {0, 60, {}}, "step.look.inner.shadow", [](S &s) -> double & { return s.innerShadowBlur; });
        number(b, "look.choke", "innerShadowChoke", {0, 100, percent}, "step.look.inner.shadow", [](S &s) -> double & { return s.innerShadowChoke; }, "look.choke.tip");
        fade(b, "step.look.inner.shadow", [](S &s) -> std::string & { return s.innerShadowColor; });
    }
    toggle(b, "look.bevel", "step.look.bevel", [](S &s) -> bool & { return s.bevel; });
    if (now.bevel) {
        shade("color.bevel.light", "step.look.bevel", [](S &s) -> std::string & { return s.bevelLight; });
        shade("color.bevel.dark", "step.look.bevel", [](S &s) -> std::string & { return s.bevelDark; });
        keys("look.bevel", {"bevelLight", "bevelDark"});
        number(b, "look.size", "bevelSize", {0, 60, {}}, "step.look.bevel", [](S &s) -> double & { return s.bevelSize; });
        number(b, "look.deep", "bevelDepth", {1, 500, percent}, "step.look.bevel", [](S &s) -> double & { return s.bevelDepth; });
        number(b, "look.softness", "bevelSoft", {0, 50, {}}, "step.look.bevel", [](S &s) -> double & { return s.bevelSoft; });
        choice(b, "look.direction", "bevelDown", "step.look.bevel", {tx("bevel.up"), tx("bevel.down")}, [](const S &s) { return int(s.bevelDown); }, [](S &s, int i) { s.bevelDown = i == 1; });
        number(b, "look.high.light", "bevelHigh", {0, 90, QStringLiteral("°")}, "step.look.bevel", [](S &s) -> double & { return s.bevelHigh; }, "look.high.light.tip");
    }
    toggle(b, "look.volume", "step.look.volume", [](S &s) -> bool & { return s.volume; });
    if (now.volume) {
        shade("color.volume", "step.look.volume", [](S &s) -> std::string & { return s.volumeColor; });
        keys("color.volume", {"volumeColor"});
        number(b, "look.deep", "volumeDepth", {0, 100, {}}, "step.look.volume", [](S &s) -> double & { return s.volumeDepth; });
    }
}

void ProCue::stick(QBoxLayout *v) {
    QBoxLayout *b = part(v, QStringLiteral("stick"), tx("pro.stick"), [this](const core::Project &p) { bool any = false; for (const core::Id &id : m_picked) any = any || p.get<core::Mask>(core::bindOf(p, id).mask); return yes(any); });
    if (!b) return;
    m_bind = new BindBox;
    m_bind->onEdit = [this](const char *title, const std::function<void(core::Project &)> &f, const char *said) { if (onBind) onBind(title, f, said); };
    m_fill.push_back([this] { if (m_bind) m_bind->show(m_project, {m_picked.begin(), m_picked.end()}, place().time); });
    b->addWidget(m_bind);
}

void ProCue::moving(QBoxLayout *v) {
    const auto ids = [this] { return std::vector<core::Id>(m_picked.begin(), m_picked.end()); };
    QBoxLayout *b = section(v, QStringLiteral("points"), tx("points"), [ids](const core::Project &p) { const int n = PointsBox::count(p, ids()); return n ? QString::number(n) : yes(false); });
    if (!b) return;
    auto *box = new PointsBox;
    b->addWidget(box);
    m_fill.push_back([this, box, ids] { box->show(m_project, ids()); box->setEnabled(!m_picked.empty()); });
}

void ProCue::sections(QBoxLayout *v) {
    letters(v);
    outlines(v);
    back(v);
    spot(v);
    shaped(v);
    effects(v);
    moving(v);
    stick(v);
}

void ProCue::more(QBoxLayout *v) {
    auto *all = new QVBoxLayout;                               // разделы идут вплотную, между ними только черта
    all->setSpacing(0);
    v->addLayout(all);
    sections(all);
    v->addStretch();
}
