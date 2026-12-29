#include "looktab.h"
#include "cueeditor.h"
#include "picturelook.h"
#include "animpopup.h"
#include "captiondrag.h"
#include "colorpopup.h"
#include "fontshop.h"
#include "personwindow.h"
#include "settings.h"
#include <QJsonArray>
#include <QApplication>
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
}  // namespace

// ---------------------------------------------------------------- панель

LookTab::LookTab(QWidget *page, Settings &settings, QObject *parent, const QString &key) : Board(settings, key, page, parent), m_page(page) {}

std::vector<core::NamedStyle> LookTab::own(const Settings &s) { return core::stylesFrom(core_(s.value(QStringLiteral("cueStyles")))); }
void LookTab::keep(const std::vector<core::NamedStyle> &all) { m_settings.set(QStringLiteral("cueStyles"), plain(core::toJson(all))); }
core::Json LookTab::forNew(const Settings &s) {
    const std::string name = s.value(QStringLiteral("cueStyleNew")).toString().toStdString();
    for (const auto &x : own(s)) if (x.name == name) return core::toJson(x.style);
    return {};
}
// Имя сохранённого стиля, который сейчас стоит; пусто — «Свой стиль»
QString LookTab::styleName() const {
    const auto mine = own(m_settings);
    const int i = core::indexOf(mine, style());
    return i < 0 ? QString() : QString::fromStdString(mine[std::size_t(i)].name);
}
// «Свой стиль» помнится отдельно у общего вида, у каждого персонажа и у каждой реплики — до закрытия программы
QString LookTab::whose_() const {
    const auto c = m_current ? m_project.get<core::Cue>(m_current) : nullptr;
    const auto who = c && m_level == core::Level::Person ? core::speakerOf(m_project, *c) : nullptr;
    return m_level == core::Level::Cue && c ? QString::fromStdString(c->id.text()) : who ? QString::fromStdString(who->id.text()) : QStringLiteral("all");
}
void LookTab::pickStyle(int i) {
    const auto mine = own(m_settings);
    if (i > 0 && i <= int(mine.size())) {
        if (styleName().isEmpty()) m_before[whose_()] = style();       // было своё оформление — к нему можно вернуться
        return put(mine[std::size_t(i - 1)].style);
    }
    if (const auto was = m_before.find(whose_()); was != m_before.end() && !(was->second == style())) return put(was->second);
    fill();
}

// Чей вид выбран, и поверх него — ключи реплики на этом кадре: правка этих настроек уйдёт в них же
core::CueStyle LookTab::styleIn(const core::Project &p) const {
    const auto c = m_current ? p.get<core::Cue>(m_current) : nullptr;
    if (!c) return core::generalStyle(p);
    const auto who = m_level == core::Level::Person ? core::speakerOf(p, *c) : nullptr;
    const core::CueStyle s = m_level == core::Level::Cue ? core::styleOf(p, *c) : who && !who->style.isNull() ? core::styleFrom(who->style) : core::generalStyle(p);
    return c->keys.empty() ? s : core::withKeys(s, *c, place().time);
}
void LookTab::resize(core::CueStyle &s, double size) const {
    const auto c = m_current ? m_project.get<core::Cue>(m_current) : nullptr;
    if (!place().record && !(c && c->keys.find("size"))) return core::resize(s, size);
    core::CueStyle n = s;
    n.size = size;
    s = core::dressed(s, n);
}
void LookTab::timeMoved() {
    const auto c = m_current ? m_project.get<core::Cue>(m_current) : nullptr;
    if (!c || c->keys.empty()) return;
    if (const QString s = shape(); s != m_shape) { m_shape = s; buildRight(); } else fill();
}

void LookTab::restyle(core::Project &p, const core::Restyle &f) const {
    core::restyleAt(p, m_level, m_picked, place(), f);
    if (const auto also = along(); !also.empty()) core::restyleLook(p, also, place(), core::sharedOnly(f));
}
void LookTab::set(const char *title, const core::Restyle &f, const QString &merge) { edit(title, [&](core::Project &p) { restyle(p, f); }, merge); }
// Стиль — всё оформление целиком. Ключей он не ставит, а движение, что уже есть, остаётся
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
    return r + (m_lettersOn ? QStringLiteral("буквы") : m_lettersSome ? QStringLiteral("есть буквы") : QString());
}

void LookTab::show(const core::Project &p, const core::Picked &picked, const core::Id &current) {
    m_project = p;
    m_along.clear();
    for (const core::Id &id : picked) if (const auto c = p.get<core::Clip>(id)) if (const auto t = p.get<core::Track>(c->track); t && t->type == int(core::TrackType::Image)) m_along.push_back(id);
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
        const auto write = [this, at](const QString &v) { return [this, at, v](core::Project &p) { restyle(p, [&](core::CueStyle &x) { at(x) = v.toStdString(); }); }; };
        c->onLive = [this, write](const QString &v) { live(write(v)); };
        c->onDone = [this, write, title](const QString &v) { edit(title, write(v)); };
        c->onHint = onHint;
        c->openAt(b);
    });
    m_fill.push_back([this, b, at] { core::CueStyle s = style(); b->setColor(colorOf(at(s))); });
}

// ---------------------------------------------------------------- выделенные буквы

namespace {
struct Marker { const char *name, *color; };
constexpr Marker kMarkers[] = {{"mark.yellow", "#ffe14d"}, {"mark.green", "#7dff8a"}, {"mark.pink", "#ff8fd1"}, {"mark.blue", "#7fc8ff"}, {"mark.orange", "#ffb347"}, {"mark.white", "#ffffff"}, {"mark.black", "#000000"}};
constexpr int kLetterLow = 25, kLetterHigh = 400;

// «Ч» с чертой: подчёркнутый и зачёркнутый
class LineButton : public Button {
public:
    LineButton(const QString &name, bool strike) : Button(Tool, {}, {}, nullptr), m_strike(strike) { setAccessibleName(name); setToolTip(name); setCheckable(true); setFixedSize(34, 28); setFocusPolicy(Qt::NoFocus); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        round(p, rect(), 5, QColor(isChecked() ? kToolOn : hot() || down() ? kButtonHover : kButton));
        QFont f = inter(13);
        f.setUnderline(!m_strike);
        f.setStrikeOut(m_strike);
        theme::text(p, rect(), Qt::AlignCenter, tx(m_strike ? "mark.s" : "mark.u"), f, QColor(kText));
    }

private:
    const bool m_strike;
};
}  // namespace

void LookTab::lettersChanged() {
    const CueField *f = field ? field() : nullptr;
    const bool some = f && f->textCursor().hasSelection(), part = some && f->textCursor().selectionEnd() - f->textCursor().selectionStart() < f->toPlainText().size();
    if (some == m_lettersSome && part == m_lettersPart) { if (m_lettersOn) fill(); return; }
    // Выделили часть — панель сразу о ней. Выделено всё, как при открытии, — вид пока у всей реплики
    if (part != m_lettersPart || !some) m_lettersOn = part;
    m_lettersSome = some;
    m_lettersPart = part;
    if (!m_body) return;
    if (const QString s = shape(); s != m_shape) { m_shape = s; buildRight(); } else fill();
}

void LookTab::lettersPage(QBoxLayout *v) {
    const auto now = [this] { return QPointer<CueField>(field ? field() : nullptr); };
    const auto look = [now] { const auto f = now(); return f ? f->look() : core::WordLook(); };
    // После кнопки печатают дальше: фокус возвращается в поле
    const auto put = [now](const std::function<void(CueField &)> &run) { const auto f = now(); if (!f) return; run(*f); f->activateWindow(); f->setFocus(); };
    // ---- шрифт
    auto *h = line(v, tx("look.font"));
    auto *font = new ComboBox(tx("look.font"), {});
    font->setMinimumWidth(40);
    font->setToolTip(tx("mark.font.tip"));
    font->more = [this, now, put] {
        QList<MenuItem> l;
        const auto f = now();
        const QString own = f ? QString::fromStdString(f->look().face) : QString();
        MenuItem same, all;
        same.text = tx("letters.same");
        same.checked = own.isEmpty();
        same.run = [put] { put([](CueField &x) { x.setFace({}); }); };
        l << same;
        if (fonts) for (const QString &n : fonts->recent()) { MenuItem m; m.text = n; m.checked = n == own; m.run = [put, n] { put([&](CueField &x) { x.setFace(n); }); }; l << m; }
        all.text = tx("font.window");
        all.run = [this, now] { if (const auto x = now(); x && onLetterFont) onLetterFont(x); };
        return l << MenuItem::separator() << all;
    };
    font->onStep = [](int) {};
    m_fill.push_back([font, look] { const QString f = QString::fromStdString(look().face); font->setShown(f.isEmpty() ? tx("letters.same") : f, -1, false); });
    h->addWidget(font, 1);
    auto *weight = new ComboBox(tx("look.weight"), {tx("look.plain"), tx("look.bold"), tx("look.italic"), tx("look.bold.italic")});
    weight->setFixedWidth(102);
    weight->onChange = [put](int i) { put([i](CueField &f) { if (f.marked(CueField::Bold) != bool(i & 1)) f.toggle(CueField::Bold); if (f.marked(CueField::Italic) != bool(i & 2)) f.toggle(CueField::Italic); }); };
    m_fill.push_back([weight, now] { if (const auto f = now()) weight->setCurrentQuiet((f->marked(CueField::Bold) ? 1 : 0) + (f->marked(CueField::Italic) ? 2 : 0)); });
    h->addWidget(weight);
    // ---- размер — от размера всей строки
    h = line(v, tx("look.size"));
    auto *slider = new Slider(tx("mark.size"), 0, 1000);
    auto *number = new NumberField(tx("mark.size"), 100, 10, 1000, 0);
    slider->setToolTip(tx("mark.size.tip"));
    number->setUnit(tx("unit.percent"));
    number->setStep(5);
    number->setFixedSize(56, 28);
    slider->setMinimumWidth(40);
    const auto going = std::make_shared<bool>(false);          // тянут — вся тяга одной отменой
    connect(slider, &QSlider::sliderPressed, this, [going] { *going = false; });
    connect(slider, &QSlider::sliderReleased, this, [going] { *going = false; });
    connect(slider, &QSlider::valueChanged, this, [now, slider, going](int x) {
        const auto f = now();
        if (!f) return;
        if (*going) f->joinNext();
        *going = slider->isSliderDown();
        f->setSize(qRound(kLetterLow * std::pow(double(kLetterHigh) / kLetterLow, x / 1000.)));
    });
    number->onChange = [now](double x) { if (const auto f = now()) f->setSize(qRound(x)); };
    m_fill.push_back([slider, number, look] {
        const int x = look().size ? look().size : 100;
        const QSignalBlocker quiet(slider);
        if (!slider->isSliderDown()) slider->setValue(qRound(1000 * std::log(double(qBound(kLetterLow, x, kLetterHigh)) / kLetterLow) / std::log(double(kLetterHigh) / kLetterLow)));
        number->setQuiet(x);
    });
    h->addWidget(slider, 1);
    h->addWidget(number);
    // ---- цвет
    const auto dye = [this, now](QWidget *at, const QString &from, void (CueField::*set)(const QString &)) {
        auto *c = new ColorPopup(at->window(), m_settings, from);
        c->onHint = onHint;
        c->onLive = c->onDone = [now, set, first = std::make_shared<bool>(true)](const QString &s) { const auto f = now(); if (!f) return; if (!std::exchange(*first, false)) f->joinNext(); (f->*set)(s); };
        c->openAt(at);
    };
    auto *ink = new ColorButton(tx("mark.color"), QColor(Qt::white));
    ink->setToolTip(tx("mark.color.tip"));
    connect(ink, &QAbstractButton::clicked, this, [this, ink, look, dye] { const std::string own = look().color; dye(ink, QString::fromStdString(own.empty() ? style().color : own), &CueField::setColor); });
    m_fill.push_back([this, ink, look] { const std::string own = look().color; ink->setColor(colorOf(own.empty() ? style().color : own)); });
    h->addWidget(ink);
    v->addWidget(new board::Rule(4));
    // ---- черта и маркер
    h = line(v, tx("letters.line"));
    for (const auto m : {CueField::Under, CueField::Strike}) {
        auto *b = new LineButton(tx(m == CueField::Under ? "mark.under.tip" : "mark.strike.tip"), m == CueField::Strike);
        connect(b, &QAbstractButton::clicked, this, [this, put, m] { put([m](CueField &f) { f.toggle(m); }); fill(); });
        m_fill.push_back([b, now, m] { if (const auto f = now()) b->setChecked(f->marked(m)); });
        h->addWidget(b);
    }
    h->addStretch();
    h = line(v, tx("mark.back"));
    auto *back = new ComboBox(tx("mark.back"), {});
    back->setMinimumWidth(40);
    back->setToolTip(tx("mark.back.tip"));
    back->more = [back, look, put, dye] {
        QList<MenuItem> l;
        const std::string own = look().back;
        MenuItem none, mine;
        none.text = tx("letters.none");
        none.checked = own.empty();
        none.run = [put] { put([](CueField &f) { f.setBack({}); }); };
        l << none;
        for (const Marker &x : kMarkers) {
            MenuItem m;
            m.text = tx(x.name);
            m.checked = own == x.color;
            m.picture = [c = QColor(QLatin1String(x.color))](QPainter &p, const QRectF &r, const QColor &) { const QRectF b(r.center().x() - 7, r.center().y() - 7, 14, 14); round(p, b, 3, c); innerLine(p, b, 3, 1, QColor(255, 255, 255, 90)); };
            m.run = [put, s = QString::fromLatin1(x.color)] { put([&](CueField &f) { f.setBack(s); }); };
            l << m;
        }
        mine.text = tx("mark.own");
        mine.run = [back, own, dye] { dye(back, own.empty() ? QStringLiteral("#ffe14d") : QString::fromStdString(own), &CueField::setBack); };
        return l << MenuItem::separator() << mine;
    };
    back->onStep = [](int) {};
    m_fill.push_back([back, look] {
        const std::string own = look().back;
        QString s = own.empty() ? tx("letters.none") : QString::fromStdString(own.substr(1)).toUpper();
        for (const Marker &x : kMarkers) if (own == x.color) s = tx(x.name);
        back->setShown(s, -1, false);
    });
    h->addWidget(back, 1);
    v->addSpacing(4);
    auto *clear = new Button(Button::Normal, tx("mark.clear"));
    clear->setToolTip(tx("letters.clear.tip"));
    clear->setFocusPolicy(Qt::NoFocus);
    connect(clear, &QAbstractButton::clicked, this, [put] { put([](CueField &f) { f.plain(); }); });
    v->addWidget(clear);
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
        const int cue = int(levels.size()) - 1, words = m_lettersSome ? cue + 1 : -1;
        if (words > 0) names << tx("look.letters");
        auto *s = new Segmented(tx("look.whose"), names, m_lettersOn ? words : int(levels.indexOf(m_level)));
        if (who) { s->setDot(1, people::edge(who->color)); s->setItemEnabled(1, same); s->setToolTip(tx("look.person.tip").arg(QString::fromStdString(who->name))); }
        s->setItemEnabled(cue, !m_picked.empty());
        // Состав панели меняется, а переключатель в ней — поэтому не из его же нажатия
        s->onChange = [this, levels, words](int i) {
            QMetaObject::invokeMethod(this, [this, on = i == words, l = i == words ? m_level : levels[i]] {
                if (on == m_lettersOn) return setLevel(l);
                m_lettersOn = on && m_lettersSome;
                m_level = l;
                m_shape = shape();
                buildRight();
            }, Qt::QueuedConnection);
        };
        v->addWidget(s);
    }
}

core::Project LookTab::withFont(const QString &name) const {
    core::Project p = m_project;
    core::restyleAt(p, m_level, m_picked, place(), [&](core::CueStyle &s) { s.face = name.toStdString(); });
    return p;
}
bool LookTab::setFont(const QString &name, bool recent) {
    if (refuse && refuse()) return false;
    // Тот же шрифт у всех — шага отмены нет
    bool other = name.toStdString() != style().face;
    if (m_level == core::Level::Cue) for (const core::Id &id : m_picked) if (const auto c = m_project.get<core::Cue>(id)) other = other || core::styleOf(m_project, *c).face != name.toStdString();
    if (other) set("step.look.font", [&](core::CueStyle &s) { s.face = name.toStdString(); });
    if (recent && fonts) fonts->used(name);
    return true;
}
QList<MenuItem> LookTab::fontMenu() {
    QList<MenuItem> l;
    if (!fonts) return l;
    const QString now = QString::fromStdString(style().face);
    for (const QString &f : fonts->recent()) {
        MenuItem m;
        m.text = f;
        m.checked = f.compare(now, Qt::CaseInsensitive) == 0;
        m.words = [f](QPainter &p, const QRectF &r, const QColor &c) {
            // Знаковые шрифты своё имя не напишут — его рисует обычный
            const auto all = letters::systemFonts();
            const auto face = all ? all->face({f.toStdString()}) : nullptr;
            const std::u32string s = f.toStdU32String();
            if (!face || !std::all_of(s.begin(), s.end(), [&](char32_t x) { return x == U' ' || face->has(x); })) return theme::text(p, r, Qt::AlignLeft | Qt::AlignVCenter, f, inter(), c, true);
            const FontPicture pic = fontPicture(*all, f, f, 17, r.width());
            const QRectF ink = pic.path.boundingRect();
            p.save();
            p.setRenderHint(QPainter::Antialiasing);
            p.translate(r.left(), std::round(r.center().y() - ink.center().y()));
            p.fillPath(pic.path, c);
            p.restore();
        };
        m.over = [this, f] { if (onLive) onLive(withFont(f)); };
        m.run = [this, f] { setFont(f); };
        l << m;
    }
    if (l.isEmpty()) return l;
    MenuItem head, all;
    head.text = tx("font.recent");
    head.enabled = false;
    head.words = [](QPainter &p, const QRectF &r, const QColor &) { theme::text(p, r.adjusted(-20, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, tx("font.recent"), inter(12), QColor(kGray)); };
    head.over = [this] { if (onLive) onLive(m_project); };
    all.text = tx("font.window");
    all.over = head.over;
    all.run = [this] { if (onFonts) onFonts(); };
    l.prepend(head);
    return l << MenuItem::separator() << all;
}

void LookTab::pickFont(ComboBox *font) {
    font->setToolTip(tx("look.font.tip"));
    font->onOpen = [this, font] {
        if (!fonts || (refuse && refuse())) return;
        const QList<MenuItem> l = fontMenu();
        if (l.isEmpty()) { if (onFonts) onFonts(); return; }
        if (onFontMenu) onFontMenu();
        auto *m = new Menu(font);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->set(l);
        m->setChecks(true);
        m->setMinWidth(qMax(font->width(), 260));
        // Ушли без выбора — на видео прежний; выбранное запишется следом
        connect(m, &Popup::closed, this, [this] { if (onLive) onLive(m_project); });
        m->popupAt(font->mapToGlobal(QPoint(0, font->height() + 4)), font->mapToGlobal(QPoint(0, -4)).y());
    };
    // Стрелки листают шрифты прямо в поле; в недавние такой не попадает
    font->onStep = [this](int by) {
        if (!fonts) return;
        const QStringList all = fonts->names();
        if (all.isEmpty()) return;
        const QString now = QString::fromStdString(style().face);
        qsizetype i = 0;
        while (i < all.size() && core::fontBefore(all[i].toStdString(), now.toStdString())) ++i;
        const bool on = i < all.size() && core::sameFont(all[i].toStdString(), now.toStdString());
        i = by > 0 ? (on ? i + 1 : i) : i - 1;
        if (i >= 0 && i < all.size()) setFont(all[i], false);
    };
    m_fill.push_back([this, font] { const QString f = QString::fromStdString(style().face); font->setShown(!fonts || fonts->here(f) ? f : tx("font.missing").arg(f), 0, false); });
}

void LookTab::settle() {
    static_cast<QVBoxLayout *>(m_page->layout())->insertWidget(0, m_body);
    m_body->show();                                            // сразу, а не через миг: панель не мигает
    m_page->layout()->activate();
}

void LookTab::buildRight() {
    m_fill.clear();
    if (m_body) { m_body->hide(); m_body->deleteLater(); }
    m_body = new QWidget;
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    whose(v);
    v->addSpacing(4);
    if (m_lettersOn) { lettersPage(v); settle(); return fill(); }
    // ---- стиль
    auto *h = line(v, tx("look.style"));
    auto *pick = new ComboBox(tx("look.style"), {});
    pick->setMinimumWidth(40);
    pick->setToolTip(tx("style.tip"));
    pick->onChange = [this](int i) { QMetaObject::invokeMethod(this, [this, i] { pickStyle(i); }, Qt::QueuedConnection); };
    pick->onOver = [this](int i) {                             // мышь над стилем: видно на видео
        const auto mine = own(m_settings);
        if (i < 1 || i > int(mine.size())) { if (onLive) onLive(m_project); return; }
        live([&](core::Project &p) { restyle(p, [&](core::CueStyle &x) { x = mine[std::size_t(i - 1)].style; }); });
    };
    m_fill.push_back([this, pick] {
        QStringList names{tx("style.own")};
        const auto mine = own(m_settings);
        for (const auto &s : mine) names << QString::fromStdString(s.name);
        pick->setItems(names, core::indexOf(mine, style()) + 1);
    });
    h->addWidget(pick, 1);
    auto *more = new Button(Button::Tool, {}, QStringLiteral("more"));
    more->setAccessibleName(tx("style.more"));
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
    weight->setFixedWidth(102);
    weight->onOver = [this](int i) { if (i < 0) { if (onLive) onLive(m_project); } else live([&](core::Project &p) { restyle(p, [&](core::CueStyle &s) { s.bold = i & 1; s.italic = i & 2; }); }); };
    weight->onChange = [this](int i) { set("step.look.weight", [&](core::CueStyle &s) { s.bold = i & 1; s.italic = i & 2; }); };
    m_fill.push_back([this, weight] { const core::CueStyle s = style(); weight->setCurrentQuiet((s.bold ? 1 : 0) + (s.italic ? 2 : 0)); weight->setToolTip(weight->currentText()); });
    h->addWidget(weight);
    // ---- числа. Ползунок — обычные пределы, в поле можно вписать больше
    const auto number = [&](const char *name, double min, double max, double low, double high, const char *title, std::function<double(const core::CueStyle &)> read, std::function<void(core::CueStyle &, double)> write, bool curved = false, const QString &unit = {}) {
        Range r{min, max, 1, 1, unit, {}, {}};
        r.usual = read(core::CueStyle());
        r.place = [=](double x) { const double k = qBound(0., (x - low) / (high - low), 1.); return curved ? std::sqrt(k) : k; };
        r.value = [=](double k) { return std::round(low + (curved ? k * k : k) * (high - low)); };
        return amount(v, tx(name), r, title, [this, read](const core::Project &p) -> std::optional<double> {
            return read(styleIn(p));
        }, [this, write](core::Project &p, double x) { restyle(p, [&](core::CueStyle &s) { write(s, x); }); }, 46);
    };
    h = number("look.size", .1, 2000, 8, 500, "step.look.size", [](const core::CueStyle &s) { return s.size; }, [this](core::CueStyle &s, double x) {
        // Углы перспективы растут вместе с буквами
        resize(s, x);
    }, true);
    color(h, "color.text", "step.look.color", [](core::CueStyle &s) -> std::string & { return s.color; });
    diamond(h, tx("look.size"), {"size", "color"});
    v->addWidget(new board::Rule(4));
    h = number("look.outline", 0, 300, 0, 40, "step.look.outline", [](const core::CueStyle &s) { return s.outline.on ? s.outline.width : 0; }, [](core::CueStyle &s, double x) { s.outline.on = x > 0; if (x > 0) s.outline.width = x; });
    color(h, "color.outline", "step.look.outline.color", [](core::CueStyle &s) -> std::string & { return s.outline.color; });
    diamond(h, tx("look.outline"), {"outline.width", "outline.color"});
    h = number("look.shadow", 0, 300, 0, 40, "step.look.shadow", [](const core::CueStyle &s) { return s.shadow ? s.shadowShift : 0; }, [](core::CueStyle &s, double x) { s.shadow = x > 0; if (x > 0) s.shadowShift = x; });
    color(h, "color.shadow", "step.look.shadow.color", [](core::CueStyle &s) -> std::string & { return s.shadowColor; });
    diamond(h, tx("look.shadow"), {"shadowShift", "shadowColor"});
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
    if (box) diamond(h, tx("look.back"), {"boxOpacity", "boxColor"});
    v->addWidget(new board::Rule(4));
    // ---- место
    h = line(v, tx("look.place"));
    auto *spot = new Segmented(tx("look.place"), {tx("place.top"), tx("place.middle"), tx("place.bottom")}, 2);
    constexpr core::CueStyle::Edge kEdges[] = {core::CueStyle::Top, core::CueStyle::Center, core::CueStyle::Bottom};
    spot->onChange = [this, kEdges](int i) { edit("step.look.place", [&](core::Project &p) { letters::putAt(p, m_level, m_picked, kEdges[i], place(), *letters::systemFonts()); }); };
    m_fill.push_back([this, spot, kEdges] { const core::CueStyle s = style(); int at = -1; for (int i = 0; i < 3; ++i) if (core::placedAt(s, kEdges[i])) at = i; spot->setCurrentQuiet(at); });
    h->addWidget(spot, 1);
    diamond(h, tx("look.place"), {"place"});
    h = line(v, tx("look.motion"));
    auto *appear = new ComboBox(tx("look.motion"), {});
    appear->onOpen = [this, appear] { openAnims(appear); };
    // Видно первое из того, что есть: появление, исчезание, движение всё время
    m_fill.push_back([this, appear] {
        core::CueStyle s = style();
        QString name = animName(core::AnimPart::In, 0);
        for (const auto part : {core::AnimPart::Loop, core::AnimPart::Out, core::AnimPart::In}) if (const int k = core::animOf(s, part); k) name = animName(part, k);
        appear->setShown(name, 0, false);
    });
    h->addWidget(appear, 1);
    v->addSpacing(4);
    this->more(v);
    settle();
    if (closed()) m_body->setEnabled(false);                   // запертая реплика: её вид не меняется
    fill();
}

void LookTab::openAnims(ComboBox *box, core::AnimPart part_) {
    if (refuse && refuse()) return;
    const bool picture = !pictures().empty();
    auto *w = new AnimPopup(box->window(), style(), picture);
    w->parts()->setCurrent(int(part_));
    m_anims = w;
    if (shownAt) w->avoid = shownAt();
    const auto demoOf = [](core::AnimPart part) {              // появление и ещё чуть; исчезание — сначала стоит; кругом — 2,5 с
        return part == core::AnimPart::In ? letters::Demo{core::kIn, 0, 600} : part == core::AnimPart::Out ? letters::Demo{core::kOut, 0, 500} : letters::Demo{core::kLoop, 0, 2500};
    };
    const auto put = [](core::AnimPart part, int kind) { return [part, kind](core::CueStyle &s) { core::animOf(s, part) = kind; }; };
    const auto play = [this](const core::Project &p, letters::Demo d) { d.clips = pictures(); if (onDemo) onDemo(p, d); };
    const auto stop = [this] { if (onDemoEnd) onDemoEnd(); if (onLive) onLive(m_project); };
    w->onTry = [this, put, demoOf, play, stop](core::AnimPart part, int kind) {
        if (kind < 0) return stop();
        core::Project p = m_project;
        restyle(p, put(part, kind));
        if (onLive) onLive(p);
        play(p, demoOf(part));
    };
    w->onPick = [this, put, demoOf, play, picture](core::AnimPart part, int kind) {
        set(part == core::AnimPart::In ? (picture ? "step.picture.appear" : "step.appear") : part == core::AnimPart::Out ? (picture ? "step.picture.vanish" : "step.vanish") : picture ? "step.picture.around" : "step.around", put(part, kind));
        play(m_project, demoOf(part));
    };
    w->onAmount = [this](core::AnimPart part, double v, bool on) {
        const auto f = [part, v](core::CueStyle &s) { (part == core::AnimPart::In ? s.inMs : part == core::AnimPart::Out ? s.outMs : s.loopSpeed) = v; };
        if (on) live([&](core::Project &p) { restyle(p, f); });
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
    const QString name = styleName();
    item("style.save", [this] {
        if (askName) askName([this, s = style()](const QString &typed) {
            const QString n = typed.trimmed();
            if (n.isEmpty() || n == tx("style.own")) return;
            auto all = own(m_settings);
            if (!core::keepStyle(all, n.toStdString(), s)) return;
            keep(all);
            if (m_settings.value(QStringLiteral("cueStyleNew")).toString().isEmpty()) { m_settings.set(QStringLiteral("cueStyleNew"), n); if (onNewStyle) onNewStyle(); }      // первый сохранённый — и для новых проектов
            fill();
        });
    });
    item("style.drop", name.isEmpty() ? std::function<void()>() : [this, name] {
        auto mine = own(m_settings);
        std::erase_if(mine, [&](const core::NamedStyle &s) { return s.name == name.toStdString(); });
        keep(mine);
        if (m_settings.value(QStringLiteral("cueStyleNew")).toString() == name) { m_settings.set(QStringLiteral("cueStyleNew"), QString()); if (onNewStyle) onNewStyle(); }
        fill();
    });
    if (name.isEmpty()) l.last().hint = tx("style.none");
    l << MenuItem::separator();
    const bool fresh = !name.isEmpty() && m_settings.value(QStringLiteral("cueStyleNew")).toString() == name;
    item("style.new", name.isEmpty() ? std::function<void()>() : [this, name, fresh] { m_settings.set(QStringLiteral("cueStyleNew"), fresh ? QString() : name); if (onNewStyle) onNewStyle(); });
    l.last().checked = fresh;
    if (name.isEmpty()) l.last().hint = tx("style.none");
    const auto c = m_current ? m_project.get<core::Cue>(m_current) : nullptr;
    if (core::canReturn(m_project, m_level, m_picked)) {
        const auto who = c ? core::speakerOf(m_project, *c) : nullptr;
        const bool person = m_level == core::Level::Cue && who && !who->style.isNull();
        l << MenuItem::separator();
        item(person ? "style.back.person" : "style.back.all", [this] { edit("step.look.back.to", [this](core::Project &p) { core::giveBack(p, m_level, m_picked); }); });
    }
    return l;
}

