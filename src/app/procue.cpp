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
    if (m_lettersOn) return false;                             // у букв своего движения нет
    for (const QJsonValue &x : opened()) if (x.toString() == u"points") return true;
    return PointsBox::count(m_project, {m_picked.begin(), m_picked.end()}) > 0;
}

QString ProCue::shape() const {
    const core::CueStyle s = style();
    QString r = LookTab::shape();
    r += listed();
    for (const bool x : {s.bend != 0, s.innerShadowOwn, closed(), points()}) r += x ? u'1' : u'0';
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
void ProCue::paint(QBoxLayout *v, const char *name, core::Paint what, std::function<std::string &(core::CueStyle &)> at) {
    // Обычный цвет — у самой строки списка, здесь — только градиент
    auto *h = line(v, tx("grad"));
    auto *b = chip(tx("grad.set"));
    b->setAccessibleName(what == core::Paint::Letters ? tx("grad.letters") : what == core::Paint::Outline ? tx("grad.outline") : tx("grad.outline") + QStringLiteral(" %1").arg(int(what)));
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
    const std::string base = what == core::Paint::Letters ? "" : core::strokeName(int(what) - 1) + ".";
    key(h, tx(name), [base, what](const core::CueStyle &s) { core::CueStyle c = s; return core::gradientOf(c, what).on ? Names{base + "gradient.dots", base + "gradient.angle", base + "gradient.scale"} : Names{base + "color"}; });
}

// ---------------------------------------------------------------- разделы

void ProCue::letters(QBoxLayout *v) {
    QBoxLayout *b = part(v, QStringLiteral("letters"), tx("look.letters.more"), [this](const core::Project &p) { const auto s = in(p), usual = core::CueStyle(); return yes(s.high != usual.high || s.wide != usual.wide || s.letters != usual.letters || s.lines != usual.lines || s.column || s.gradient.on); });
    if (!b) return;
    paint(b, "color.text", core::Paint::Letters, [](core::CueStyle &s) -> std::string & { return s.color; });
    words(b);
    auto *whole = new QVBoxLayout;
    whole->setSpacing(b->spacing());
    b->addLayout(whole);
    b = whole;
    const QString percent = tx("unit.percent");
    number(b, "look.between", "letters", {-20, 100, {}}, "step.look.between", [](core::CueStyle &s) -> double & { return s.letters; }, "look.between.tip");
    number(b, "look.lines", "lines", {50, 300, percent}, "step.look.lines", [](core::CueStyle &s) -> double & { return s.lines; }, "look.lines.tip");
    number(b, "look.high", "high", {20, 300, percent}, "step.caption.stretch", [](core::CueStyle &s) -> double & { return s.high; });
    number(b, "look.wide", "wide", {20, 300, percent}, "step.caption.stretch", [](core::CueStyle &s) -> double & { return s.wide; });
    toggle(b, "look.column", "step.look.weight", [](core::CueStyle &s) -> bool & { return s.column; });
    wholeOnly(whole);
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
    blending(b);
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
    auto *rest = new QVBoxLayout;                              // место, изгиб и движение — у всей надписи
    rest->setSpacing(0);
    v->addLayout(rest);
    spot(rest);
    shaped(rest);
    moving(rest);
    stick(rest);
    wholeOnly(rest);
}

void ProCue::more(QBoxLayout *v) {
    auto *all = new QVBoxLayout;                               // разделы идут вплотную, между ними только черта
    all->setSpacing(0);
    v->addLayout(all);
    sections(all);
    v->addStretch();
}
