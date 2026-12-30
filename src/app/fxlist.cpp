// «Оформление букв»: один список обводок, теней, фона и эффектов. В списке — только добавленное.
// Рисунок одобрен 30.12.2026, глава «Решения для 2.0.4».
#include "picturelook.h"
#include "procue.h"
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>
#include <cstring>
#include <random>

using namespace theme;

namespace {
struct Fx { const char *key, *name, *step; bool core::CueStyle::*on; std::vector<std::string> rows; };       // on пусто — потёртость: включена, когда больше нуля
const std::vector<Fx> &kinds() {
    using S = core::CueStyle;
    static const std::vector<Fx> all{
        {"glow", "look.glow", "step.look.glow", &S::glow, {"glow", "glowPower", "glowWidth", "glowSpread", "glowColor"}},
        {"shadow", "look.shadow", "step.look.shadow", &S::shadow, {"shadow", "shadowShift", "shadowBlur", "shadowAngle", "shadowSpread", "shadowColor"}},
        {"box", "look.back", "step.look.back", &S::box, {"box", "boxOpacity", "boxPad", "boxRadius", "boxColor"}},
        {"innerGlow", "look.inner.glow", "step.look.inner.glow", &S::innerGlow, {"innerGlow", "innerGlowPower", "innerGlowWidth", "innerGlowChoke", "innerGlowCenter", "innerGlowColor"}},
        {"innerShadow", "look.inner.shadow", "step.look.inner.shadow", &S::innerShadow, {"innerShadow", "innerShadowShift", "innerShadowBlur", "innerShadowChoke", "innerShadowOwn", "innerShadowAngle", "innerShadowColor"}},
        {"bevel", "look.bevel", "step.look.bevel", &S::bevel, {"bevel", "bevelSize", "bevelDepth", "bevelSoft", "bevelHigh", "bevelDown", "bevelLight", "bevelDark"}},
        {"volume", "look.volume", "step.look.volume", &S::volume, {"volume", "volumeDepth", "volumeColor"}},
        {"wear", "look.wear", "step.look.wear", nullptr, {"wear", "wearSeed"}}};
    return all;
}
const Fx *fxOf(const QString &key) { for (const Fx &f : kinds()) if (key == QLatin1StringView(f.key)) return &f; return nullptr; }
int strokeKey(const QString &key) { return key.startsWith(u"stroke") && key.size() > 6 ? key.mid(6).toInt() : -1; }
bool isOn(const core::CueStyle &s, const Fx &f) { return f.on ? s.*f.on : s.wear > 0; }
void turn(core::CueStyle &s, const Fx &f, bool on) { if (f.on) s.*f.on = on; else if (on != (s.wear > 0)) {
        // Отдельного выключателя у потёртости нет: её число ждёт в kept — «wear=70»
        double was = 35;
        for (auto i = s.kept.begin(); i != s.kept.end();) if (i->starts_with("wear=")) { was = std::clamp(std::atof(i->c_str() + 5), 1., 100.); i = s.kept.erase(i); } else ++i;
        if (!on) { char now[24]; std::snprintf(now, sizeof now, "wear=%d", int(std::lround(s.wear))); s.kept.insert(now); }
        s.wear = on ? was : 0;
    }
}
bool inList(const core::CueStyle &s, const Fx &f) { return isOn(s, f) || s.kept.contains(f.key); }
std::vector<int> strokes(const core::CueStyle &s) { std::vector<int> r; for (int i = 0; i < core::strokeCount(s); ++i) if (const core::Outline &o = *core::strokeAt(s, i); o.on || o.kept) r.push_back(i); return r; }
QString strokeTitle(const std::vector<int> &all, int i) {
    if (all.size() < 2) return tx("look.outline");
    return tx("look.outline") + QStringLiteral(" %1").arg(int(std::find(all.begin(), all.end(), i) - all.begin()) + 1);
}
bool dark(const std::string &color) {
    const QColor c(QString::fromStdString(color.substr(0, 7)));
    return c.red() * .3 + c.green() * .59 + c.blue() * .11 < 128;
}

// Имя строки и стрелка: щелчок открывает подробности
class Turn : public Control {
public:
    Turn(const QString &name, bool open, bool arrow) : m_open(open), m_arrow(arrow) {
        setText(name);
        setAccessibleName(arrow ? tx("adorn.more").arg(name) : name + QStringLiteral(":"));
        setToolTip(arrow ? tx(open ? "adorn.less.tip" : "adorn.more.tip") : name);
        setCursor(Qt::PointingHandCursor);
        if (arrow) setFixedSize(18, 28); else { setFixedHeight(28); setMinimumWidth(20); setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed); setFocusPolicy(Qt::NoFocus); }
    }
    void setOff(bool off) { if (off != m_off) { m_off = off; update(); } }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        if (dim()) p.setOpacity(theme::kDisabled);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor c(hot() ? kWhite : m_arrow || m_off ? kGray : kText);
        if (!m_arrow) { const QFont f = inter(13, m_open ? 600 : 400); theme::text(p, rect(), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(text(), Qt::ElideRight, width() + 2), f, c); return; }
        p.save();
        p.translate(width() / 2., height() / 2.);
        if (m_open) p.rotate(180);
        drawIcon(p, QStringLiteral("dn"), QRectF(-6.5, -6.5, 13, 13), c);
        p.restore();
        if (ring()) innerLine(p, rect(), 4, 1.5, QColor(kAccent));
    }

private:
    const bool m_open, m_arrow;
    bool m_off = false;
};

class Row : public QWidget {
public:
    explicit Row(bool open) : m_open(open) {}

protected:
    void paintEvent(QPaintEvent *) override {
        if (!m_open && !property("held").toBool()) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x1b, 0x1b, 0x1b));
        p.drawRoundedRect(rect(), 8, 8);
    }

private:
    const bool m_open;
};

// За точки обводку переносят выше или ниже; с клавиатуры — стрелками
class Grip : public Control {
public:
    Grip(const QString &name, QWidget *row, std::shared_ptr<std::vector<QPointer<QWidget>>> all) : m_row(row), m_all(std::move(all)) {
        setAccessibleName(tx("adorn.grip").arg(name));
        setToolTip(tx("adorn.grip.tip"));
        setFixedSize(12, 28);
        setCursor(Qt::OpenHandCursor);
        setProperty("edits", true);
    }
    std::function<void(int from, int to)> onDrop;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        if (dim()) p.setOpacity(theme::kDisabled);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(hot() || m_held ? kText : kGray));
        for (int i = 0; i < 6; ++i) p.drawEllipse(QPointF(4 + (i % 2) * 4, 9.5 + (i / 2) * 4.5), 1.1, 1.1);
        if (ring()) innerLine(p, rect(), 4, 1.5, QColor(kAccent));
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton) return;
        m_held = true;
        m_from = m_to = place();
        m_down = e->globalPosition().toPoint().y();
        m_top = m_row->y();
        m_row->setProperty("held", true);
        m_row->raise();
        m_row->update();
        setCursor(Qt::ClosedHandCursor);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (!m_held || m_from < 0) return;
        std::vector<QWidget *> all;
        for (const auto &w : *m_all) if (w) all.push_back(w); else return;
        if (m_tops.empty()) for (QWidget *w : all) m_tops.push_back(w->y());
        const int low = m_tops.front(), high = m_tops.back() + all.back()->height() - m_row->height();
        const int y = qBound(low, m_top + e->globalPosition().toPoint().y() - m_down, std::max(low, high));
        m_row->move(m_row->x(), y);
        const auto middle = [&](int i) { return m_tops[std::size_t(i)] + all[std::size_t(i)]->height() / 2; };
        m_to = m_from;
        for (int i = m_from - 1; i >= 0 && y < middle(i); --i) m_to = i;
        for (int i = m_from + 1; i < int(all.size()) && y + m_row->height() > middle(i); ++i) m_to = i;
        // Остальные сразу уступают место
        std::vector<QWidget *> now = all;
        now.erase(now.begin() + m_from);
        now.insert(now.begin() + m_to, m_row);
        int at = low;
        for (QWidget *w : now) { if (w != m_row) w->move(w->x(), at); at += w->height() + kGap; }
    }
    void mouseReleaseEvent(QMouseEvent *) override {
        if (!m_held) return;
        m_held = false;
        m_tops.clear();
        m_row->setProperty("held", false);
        m_row->update();
        setCursor(Qt::OpenHandCursor);
        if (m_to != m_from && onDrop) return onDrop(m_from, m_to);
        if (QWidget *w = m_row->parentWidget(); w && w->layout()) { w->layout()->invalidate(); w->layout()->activate(); }
    }
    void keyPressEvent(QKeyEvent *e) override {
        const int by = e->key() == Qt::Key_Up ? -1 : e->key() == Qt::Key_Down ? 1 : 0, at = place();
        if (!by) return Control::keyPressEvent(e);
        if (at >= 0 && at + by >= 0 && at + by < int(m_all->size()) && onDrop) onDrop(at, at + by);
    }

public:
    static constexpr int kGap = 2;

private:
    int place() const { for (std::size_t i = 0; i < m_all->size(); ++i) if ((*m_all)[i] == m_row) return int(i); return -1; }
    QWidget *m_row;
    std::shared_ptr<std::vector<QPointer<QWidget>>> m_all;
    std::vector<int> m_tops;
    bool m_held = false;
    int m_from = 0, m_to = 0, m_down = 0, m_top = 0;
};
}  // namespace

QString ProCue::listed() const {
    const core::CueStyle s = style();
    QString r;
    for (int i = 0; i < core::strokeCount(s); ++i) { const core::Outline &o = *core::strokeAt(s, i); r += o.on ? u'1' : o.kept ? u'k' : u'0'; }
    r += u' ';
    for (const Fx &f : kinds()) r += isOn(s, f) ? u'1' : inList(s, f) ? u'k' : u'0';
    return r + u' ';
}

void ProCue::arrange(core::Project &p, const std::vector<int> &order, const core::Outline *add) const {
    if (m_lettersOn) return restyle(p, core::strokesArranged(order, add));
    core::arrangeStrokes(p, m_level, m_picked, order, add);
    if (!along().empty()) core::editAsCues(p, along(), [&](core::Project &q, const core::Picked &all) { return core::arrangeStrokes(q, core::Level::Cue, all, order, add); });
}

void ProCue::dropKeys(core::Project &p, const std::vector<std::string> &rows) const {
    if (m_lettersOn) return;
    std::vector<core::Id> ids(m_picked.begin(), m_picked.end());
    for (const core::Id &id : along()) ids.push_back(id);
    for (const core::Id &id : ids) {
        if (const auto c = p.get<core::Cue>(id)) { core::Cue n = *c; for (const auto &r : rows) n.keys.set(r, {}); if (!(n.keys == c->keys)) p.put(std::move(n)); }
        else if (const auto k = p.get<core::Clip>(id)) { core::Clip n = *k; for (const auto &r : rows) n.keys.set(std::string(core::kLook) + r, {}); if (!(n.keys == k->keys)) p.put(std::move(n)); }
    }
}

void ProCue::addFx(const QString &key) {
    const motion::Flow flow(m_right);
    if (const Fx *f = fxOf(key)) return set(f->step, [f](core::CueStyle &s) { turn(s, *f, true); s.kept.erase(f->key); });
    if (!key.startsWith(u"stroke")) return;
    const core::CueStyle s = style();
    const std::vector<int> now = strokes(s);
    if (now.size() >= std::size_t(core::kMostStrokes)) return;
    // Рядом с тёмной — светлая и наоборот: новую сразу видно
    core::Outline o{true, 4, now.empty() || !dark(core::strokeAt(s, now.back())->color) ? "#000000" : "#ffffff", {}};
    edit("step.look.outline", [&](core::Project &p) { arrange(p, now, &o); });
}

void ProCue::removeFx(const QString &key) {
    if (const Fx *f = fxOf(key)) return edit("step.adorn.remove", [&](core::Project &p) {
        dropKeys(p, f->rows);
        const core::CueStyle usual;
        restyle(p, [&](core::CueStyle &s) {
            for (const std::string &r : f->rows) core::setCueValue(s, r, core::cueValue(usual, r));
            turn(s, *f, false);
            s.kept.erase(f->key);
            if (!f->on) std::erase_if(s.kept, [](const std::string &k) { return k.starts_with("wear="); });      // убрали совсем
        });
    });
    std::vector<int> now = strokes(style());
    std::erase(now, strokeKey(key));
    edit("step.adorn.remove", [&](core::Project &p) { arrange(p, now, nullptr); });
}

void ProCue::turnFx(const QString &key, bool on) {
    if (const Fx *f = fxOf(key)) return set(f->step, [f, on](core::CueStyle &s) { turn(s, *f, on); if (on) s.kept.erase(f->key); else s.kept.insert(f->key); });
    if (const int i = strokeKey(key); i >= 0) set("step.look.outline", [i, on](core::CueStyle &s) { core::Outline &o = core::strokeOf(s, i); o.on = on; o.kept = !on; });
}

void ProCue::orderStrokes(const std::vector<int> &order) { edit("step.adorn.order", [&](core::Project &p) { arrange(p, order, nullptr); }); }

QList<MenuItem> ProCue::fxMenu() {
    const core::CueStyle s = style();
    QList<MenuItem> l;
    const auto item = [&](const QString &text, const QString &key) { MenuItem m; m.text = text; m.run = [this, key] { QMetaObject::invokeMethod(this, [this, key] { addFx(key); }, Qt::QueuedConnection); }; l << m; };
    if (strokes(s).size() < std::size_t(core::kMostStrokes)) item(tx("look.outline"), QStringLiteral("stroke"));
    for (const Fx &f : kinds()) if (!inList(s, f)) {
        item(tx(f.name), QLatin1StringView(f.key));
        if (m_lettersOn && (!std::strcmp(f.key, "box") || !std::strcmp(f.key, "wear"))) { l.last().enabled = false; l.last().hint = tx("letters.whole"); }
    }
    return l;
}

void ProCue::figure(QHBoxLayout *h, const QString &name, const std::string &row, const char *title, const QString &unit, std::function<double &(core::CueStyle &)> at) {
    const core::Limits l = core::cueLimits(row);
    auto *f = new NumberField(name, 0, row == "wear" ? 1 : l.min, l.max, 1);      // ноль убрал бы потёртость из списка: для этого есть глазик
    f->setUnit(unit);
    f->setFixedSize(50, 28);
    { core::CueStyle usual; f->setUsual(core::strokeOfName(row) >= 0 ? 4 : row == "wear" ? 35 : at(usual)); }
    f->onChange = [this, f, name, title, at](double x) { edit(title, [&](core::Project &p) { restyle(p, [&](core::CueStyle &s) { at(s) = x; }); }, f->held() ? QStringLiteral("number %1 ").arg(f->held()) + name : QString()); };
    m_fill.push_back([this, f, at] { core::CueStyle s = style(); f->setQuiet(at(s)); });
    h->addWidget(f);
}

void ProCue::adorn(QBoxLayout *v) {
    using S = core::CueStyle;
    const S now = style();
    const std::vector<int> all = strokes(now);
    auto *head = new QHBoxLayout;
    head->setContentsMargins(0, 0, 0, 0);
    auto *title = new Label(tx(pictures().empty() ? "adorn.letters" : "adorn.title"), 13, 600, kText);
    title->setFixedHeight(28);
    head->addWidget(title, 1);
    auto *add = new Button(Button::Link, tx("adorn.add"), QStringLiteral("plus"));
    add->setIconSize(14);
    add->setProperty("edits", true);
    connect(add, &QAbstractButton::clicked, this, [this, add] {
        if (refuse && refuse()) return;
        auto *m = new Menu(add);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->set(fxMenu());
        m->popupAt(add->mapToGlobal(QPoint(0, add->height() + 4)), add->mapToGlobal(QPoint(0, -4)).y());
    });
    head->addWidget(add);
    v->addLayout(head);

    auto *list = new QVBoxLayout;
    list->setContentsMargins(0, 0, 0, 0);
    list->setSpacing(Grip::kGap);
    v->addLayout(list);
    const auto rings = std::make_shared<std::vector<QPointer<QWidget>>>();
    const QJsonArray open = opened();
    const QString percent = tx("unit.percent");
    // Строка: точки, выключатель, имя, число, цвет, ромб, стрелка
    const auto row = [&](const QString &key, const QString &name, bool on, const std::function<void(QHBoxLayout *)> &middle) {
        const QString section = QStringLiteral("fx:") + key;
        const bool wide = open.contains(section);
        auto *w = new Row(wide);
        auto *in = new QVBoxLayout(w);
        in->setContentsMargins(6, 2, 6, wide ? 8 : 2);
        in->setSpacing(5);
        auto *h = new QHBoxLayout;
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(6);
        if (strokeKey(key) >= 0) {
            rings->push_back(w);
            if (all.size() > 1) {
                auto *grip = new Grip(name, w, rings);
                grip->onDrop = [this, all](int from, int to) {
                    std::vector<int> order = all;
                    const int one = order[std::size_t(from)];
                    order.erase(order.begin() + from);
                    order.insert(order.begin() + to, one);
                    QMetaObject::invokeMethod(this, [this, order] { orderStrokes(order); }, Qt::QueuedConnection);
                };
                h->addWidget(grip);
            }
        } else if (all.size() > 1) h->addSpacing(18);
        auto *s = new Switch(name);
        s->setEye();
        s->setCheckable(true);
        s->setChecked(on);
        // Состав панели меняется, а выключатель в ней — поэтому не из его же нажатия
        connect(s, &QAbstractButton::clicked, this, [this, key](bool now) { QMetaObject::invokeMethod(this, [this, key, now] { turnFx(key, now); }, Qt::QueuedConnection); });
        // Отказали или отменили — глазик снова показывает, как есть
        m_fill.push_back([this, s, key] { const S now = style(); const int i = strokeKey(key); const Fx *f = fxOf(key); s->setChecked(i >= 0 ? i < core::strokeCount(now) && core::strokeAt(now, i)->on : f && isOn(now, *f)); });
        h->addWidget(s);
        const auto flip = [this, section, wide] { QMetaObject::invokeMethod(this, [this, section, wide] { openSection(section, !wide); }, Qt::QueuedConnection); };
        auto *words = new Turn(name, wide, false), *arrow = new Turn(name, wide, true);
        words->setOff(!on);
        words->setProperty("section", section);
        connect(words, &QAbstractButton::clicked, this, flip);
        connect(arrow, &QAbstractButton::clicked, this, flip);
        h->addWidget(words, 1);
        middle(h);
        h->addWidget(arrow);
        in->addLayout(h);
        list->addWidget(w);
        if (wide) details(in, key);
        if (key == u"box" || key == u"wear") wholeOnly(in);     // под буквами вместо фона — маркер
        if (!wide) return;
        auto *off = new Button(Button::Link, tx("adorn.remove"));
        off->setAccessibleName(tx("adorn.remove.one").arg(name));
        off->setPadding(0, 0);
        off->setProperty("edits", true);
        connect(off, &QAbstractButton::clicked, this, [this, key] { QMetaObject::invokeMethod(this, [this, key] { removeFx(key); }, Qt::QueuedConnection); });
        in->addWidget(off, 0, Qt::AlignLeft);
    };
    const auto gem = [this](QHBoxLayout *h, const QString &name, Names rows) { key(h, name, [rows](const S &) { return rows; }); };
    for (const int i : all) {
        const QString name = strokeTitle(all, i);
        row(QStringLiteral("stroke%1").arg(i), name, core::strokeAt(now, i)->on, [&](QHBoxLayout *h) {
            const std::string at = core::strokeName(i);
            figure(h, name, at + ".width", "step.look.outline", {}, [i](S &s) -> double & { return core::strokeOf(s, i).width; });
            color(h, "color.outline", "step.look.outline.color", [i](S &s) -> std::string & { return core::strokeOf(s, i).color; });
            if (QWidget *w = h->itemAt(h->count() - 1)->widget(); w && all.size() > 1) { const QString full = tx("color.outline") + name.mid(name.lastIndexOf(u' ')); w->setAccessibleName(full); w->setToolTip(full); }
            gem(h, name, {at + ".width", at + ".color"});
        });
    }
    for (const Fx &f : kinds()) if (inList(now, f)) {
        const QString key_ = QLatin1StringView(f.key), name = tx(f.name);
        row(key_, name, isOn(now, f), [&](QHBoxLayout *h) {
            if (key_ == u"glow") { figure(h, name, "glowWidth", f.step, {}, [](S &s) -> double & { return s.glowWidth; }); color(h, "color.glow", f.step, [](S &s) -> std::string & { return s.glowColor; }); gem(h, name, {"glowWidth", "glowColor"}); }
            else if (key_ == u"shadow") { figure(h, name, "shadowShift", f.step, {}, [](S &s) -> double & { return s.shadowShift; }); color(h, "color.shadow", "step.look.shadow.color", [](S &s) -> std::string & { return s.shadowColor; }); gem(h, name, {"shadowShift", "shadowColor"}); }
            else if (key_ == u"box") { figure(h, name, "boxOpacity", f.step, percent, [](S &s) -> double & { return s.boxOpacity; }); color(h, "color.back", "step.look.back.color", [](S &s) -> std::string & { return s.boxColor; }); gem(h, name, {"boxOpacity", "boxColor"}); }
            else if (key_ == u"innerGlow") { color(h, "color.inner.glow", f.step, [](S &s) -> std::string & { return s.innerGlowColor; }); gem(h, name, {"innerGlowColor"}); }
            else if (key_ == u"innerShadow") { color(h, "color.inner.shadow", f.step, [](S &s) -> std::string & { return s.innerShadowColor; }); gem(h, name, {"innerShadowColor"}); }
            else if (key_ == u"bevel") {
                color(h, "color.bevel.light", f.step, [](S &s) -> std::string & { return s.bevelLight; });
                color(h, "color.bevel.dark", f.step, [](S &s) -> std::string & { return s.bevelDark; });
                gem(h, name, {"bevelLight", "bevelDark"});
            } else if (key_ == u"volume") { figure(h, name, "volumeDepth", f.step, {}, [](S &s) -> double & { return s.volumeDepth; }); color(h, "color.volume", f.step, [](S &s) -> std::string & { return s.volumeColor; }); gem(h, name, {"volumeDepth", "volumeColor"}); }
            else { figure(h, name, "wear", f.step, percent, [](S &s) -> double & { return s.wear; }); h->itemAt(h->count() - 1)->widget()->setToolTip(tx("look.wear.tip")); gem(h, name, {"wear"}); }
        });
    }
}

void ProCue::details(QBoxLayout *b, const QString &key_) {
    using S = core::CueStyle;
    const S now = style();
    const QString percent = tx("unit.percent");
    const auto sun = [&] { angle(b, "look.light", "light", "step.look.light", [](S &s) -> double & { return s.light; }, "look.light.tip"); };
    if (const int i = strokeKey(key_); i >= 0) {
        if (!i) choice(b, "look.stroke.place", "outline.place", "step.look.outline", {tx("stroke.out"), tx("stroke.center"), tx("stroke.in")}, [](const S &s) { return s.outline.place; }, [](S &s, int n) { s.outline.place = n; });
        fade(b, "step.look.outline.color", [i](S &s) -> std::string & { return core::strokeOf(s, i).color; });
        paint(b, "color.outline", core::Paint(i + 1), [i](S &s) -> std::string & { return core::strokeOf(s, i).color; });
    } else if (key_ == u"shadow") {
        angle(b, "look.angle", "shadowAngle", "step.look.shadow", [](S &s) -> double & { return s.shadowAngle; }, "look.angle.tip");
        number(b, "look.blur", "shadowBlur", {0, 100, {}, true}, "step.look.shadow", [](S &s) -> double & { return s.shadowBlur; });
        number(b, "look.spread", "shadowSpread", {0, 100, percent}, "step.look.shadow", [](S &s) -> double & { return s.shadowSpread; }, "look.spread.tip");
        fade(b, "step.look.shadow.color", [](S &s) -> std::string & { return s.shadowColor; });
    } else if (key_ == u"glow") {
        number(b, "look.power", "glowPower", {0, 100, percent}, "step.look.glow", [](S &s) -> double & { return s.glowPower; });
        number(b, "look.spread", "glowSpread", {0, 100, percent}, "step.look.glow", [](S &s) -> double & { return s.glowSpread; }, "look.spread.tip");
        fade(b, "step.look.glow", [](S &s) -> std::string & { return s.glowColor; });
    } else if (key_ == u"box") {
        number(b, "look.pad", "boxPad", {0, 120, {}}, "step.look.back", [](S &s) -> double & { return s.boxPad; });
        number(b, "look.radius", "boxRadius", {0, 80, {}}, "step.look.back", [](S &s) -> double & { return s.boxRadius; });
    } else if (key_ == u"innerGlow") {
        number(b, "look.power", "innerGlowPower", {0, 100, percent}, "step.look.inner.glow", [](S &s) -> double & { return s.innerGlowPower; });
        number(b, "look.width", "innerGlowWidth", {0, 80, {}}, "step.look.inner.glow", [](S &s) -> double & { return s.innerGlowWidth; });
        choice(b, "look.source", "innerGlowCenter", "step.look.inner.glow", {tx("source.edge"), tx("source.center")}, [](const S &s) { return int(s.innerGlowCenter); }, [](S &s, int i) { s.innerGlowCenter = i == 1; });
        number(b, "look.choke", "innerGlowChoke", {0, 100, percent}, "step.look.inner.glow", [](S &s) -> double & { return s.innerGlowChoke; }, "look.choke.tip");
    } else if (key_ == u"innerShadow") {
        choice(b, "look.angle.from", "innerShadowOwn", "step.look.inner.shadow", {tx("angle.common"), tx("angle.own")}, [](const S &s) { return int(s.innerShadowOwn); }, [](S &s, int i) { if (i == 1 && !s.innerShadowOwn) s.innerShadowAngle = s.light; s.innerShadowOwn = i == 1; });
        if (now.innerShadowOwn) angle(b, "look.angle", "innerShadowAngle", "step.look.inner.shadow", [](S &s) -> double & { return s.innerShadowAngle; }, "look.angle.tip"); else sun();
        number(b, "look.distance", "innerShadowShift", {0, 40, {}}, "step.look.inner.shadow", [](S &s) -> double & { return s.innerShadowShift; });
        number(b, "look.blur", "innerShadowBlur", {0, 60, {}}, "step.look.inner.shadow", [](S &s) -> double & { return s.innerShadowBlur; });
        number(b, "look.choke", "innerShadowChoke", {0, 100, percent}, "step.look.inner.shadow", [](S &s) -> double & { return s.innerShadowChoke; }, "look.choke.tip");
        fade(b, "step.look.inner.shadow", [](S &s) -> std::string & { return s.innerShadowColor; });
    } else if (key_ == u"bevel") {
        number(b, "look.size", "bevelSize", {0, 60, {}}, "step.look.bevel", [](S &s) -> double & { return s.bevelSize; });
        number(b, "look.deep", "bevelDepth", {1, 500, percent}, "step.look.bevel", [](S &s) -> double & { return s.bevelDepth; });
        number(b, "look.softness", "bevelSoft", {0, 50, {}}, "step.look.bevel", [](S &s) -> double & { return s.bevelSoft; });
        choice(b, "look.direction", "bevelDown", "step.look.bevel", {tx("bevel.up"), tx("bevel.down")}, [](const S &s) { return int(s.bevelDown); }, [](S &s, int i) { s.bevelDown = i == 1; });
        sun();
        number(b, "look.high.light", "bevelHigh", {0, 90, QStringLiteral("°")}, "step.look.bevel", [](S &s) -> double & { return s.bevelHigh; }, "look.high.light.tip");
    } else if (key_ == u"volume") sun();
    else if (key_ == u"wear") {
        auto *h = new QHBoxLayout;
        auto *other = new Button(Button::Normal, tx("look.wear.other"));
        other->setFill(QColor(0x2d, 0x2d, 0x2d));
        other->setProperty("edits", true);
        other->setToolTip(tx("look.wear.other.tip"));
        connect(other, &QAbstractButton::clicked, this, [this] { const int seed = int(std::random_device{}() % 100000) + 1; set("step.look.wear", [&](S &s) { s.wearSeed = seed; }); });
        m_fill.push_back([this, other] { other->setEnabled(style().wear > 0 && !closed()); });
        h->addWidget(other);
        h->addStretch();
        b->addLayout(h);
    }
}

void ProCue::blending(QBoxLayout *b) {
    auto *h = line(b, tx("look.blend"));
    auto *box = new ComboBox(tx("look.blend"), {tx("blend.plain"), tx("blend.multiply"), tx("blend.overlay"), tx("blend.soft"), tx("blend.screen")});
    box->setToolTip(tx("look.blend.tip"));
    box->onOver = [this](int i) { if (i < 0) { if (onLive) onLive(m_project); } else live([&](core::Project &p) { restyle(p, [&](core::CueStyle &s) { s.blend = i; }); }); };
    box->onChange = [this](int i) { set("step.look.blend", [&](core::CueStyle &s) { s.blend = i; }); };
    m_fill.push_back([this, box] { box->setCurrentQuiet(style().blend); });
    h->addWidget(box, 1);
    space(h);
}
