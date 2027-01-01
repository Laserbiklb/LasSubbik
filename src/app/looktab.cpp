#include "looktab.h"
#include "letterlook.h"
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
// Верх списка: общий вид автосубтитров, персонаж, только эта надпись. У букв — только сами буквы
QList<core::Level> LookTab::scopes() const {
    if (m_lettersOn) return {core::Level::Cue};
    bool same = false;
    const auto who = person(&same);
    QList<core::Level> l{core::Level::All};
    if (who && same) l << core::Level::Person;
    return l << core::Level::Cue;
}
// Общий ли вид у выбранных; у разных — каждая надпись правится сама
core::Level LookTab::scopeOf(const core::Project &p) const {
    const auto c = m_current ? p.get<core::Cue>(m_current) : nullptr;
    if (!c) return core::Level::All;
    const core::Level l = core::levelOf(p, *c);
    if (!m_along.empty()) return core::Level::Cue;             // вместе с картинками: общего вида у них нет
    for (const core::Id &id : m_picked) if (const auto x = p.get<core::Cue>(id); x && (core::levelOf(p, *x) != l || (l == core::Level::Person && !(x->speaker == c->speaker)))) return core::Level::Cue;
    return l;
}
void LookTab::pickStyle(int i) {
    const auto mine = own(m_settings);
    const auto all = scopes();
    const int saved = i - int(all.size());
    if (saved >= int(mine.size()) || i < 0) return fill();
    const auto apart = [this](core::Project &p) {              // вид тот же, но теперь свой
        for (const core::Id &id : m_picked) if (const auto c = p.get<core::Cue>(id); c && c->style.isNull()) { core::Cue n = *c; n.style = core::toJson(core::styleOf(p, *c)); p.put(std::move(n)); }
    };
    if (saved >= 0) {                                          // сохранённый — только выбранным надписям
        if (styleName().isEmpty()) m_before[whose_()] = style();       // было своё оформление — к нему можно вернуться
        const core::CueStyle s = mine[std::size_t(saved)].style;
        if (m_lettersOn) return put(s);
        return edit("step.look.style", [&](core::Project &p) {
            apart(p);
            if (s.bend) letters::dropMesh(p, core::Level::Cue, m_picked);
            core::restyleAt(p, core::Level::Cue, m_picked, {place().time, false, true}, [&](core::CueStyle &x) { x = s; });
        });
    }
    if (all[i] == core::Level::Cue) {
        if (const auto was = m_before.find(whose_()); (m_lettersOn || m_level == core::Level::Cue) && was != m_before.end() && !(was->second == style())) return put(was->second);
        if (m_lettersOn || m_level == core::Level::Cue) return fill();
        return edit("step.look.style", apart);
    }
    const auto who = person();
    if (all[i] == core::Level::Person && who) return edit("step.look.style", [&](core::Project &p) {
        if (who->style.isNull()) { core::Person n = *who; const auto c = p.get<core::Cue>(m_current); n.style = core::toJson(c ? core::styleOf(p, *c) : core::generalStyle(p)); p.put(std::move(n)); }
        core::giveBack(p, core::Level::Cue, m_picked);
    });
    edit("step.look.style", [&](core::Project &p) { core::giveBack(p, core::Level::Cue, m_picked); core::giveBack(p, core::Level::Person, m_picked); });
}

// Чей вид выбран, и поверх него — ключи реплики на этом кадре: правка этих настроек уйдёт в них же
core::CueStyle LookTab::styleIn(const core::Project &p) const {
    if (m_lettersOn) if (const CueField *f = field ? field() : nullptr) {
        const core::RichText t = f->rich();
        return core::letterStyle(lineStyle(p, typed ? typed() : core::Id()), t.at(f->byteAt(f->textCursor().selectionStart())));
    }
    const auto c = m_current ? p.get<core::Cue>(m_current) : nullptr;
    if (!c) return core::generalStyle(p);
    const auto who = m_level == core::Level::Person ? core::speakerOf(p, *c) : nullptr;
    const core::CueStyle s = m_level == core::Level::Cue ? core::styleOf(p, *c) : who && !who->style.isNull() ? core::styleFrom(who->style) : core::generalStyle(p);
    return c->keys.empty() ? s : core::withKeys(s, *c, place().time);
}
void LookTab::resize(core::CueStyle &s, double size) const {
    if (m_lettersOn) { s.size = size; return; }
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
    if (m_lettersOn && onLetters(p, [&](core::Project &q, const core::Id &id, std::size_t a, std::size_t b) { core::restyleLetters(q, id, a, b, lineStyle(q, id), f); })) return;
    core::restyleAt(p, m_level, m_picked, place(), f);
    if (const auto also = along(); !also.empty()) core::restyleLook(p, also, place(), core::sharedOnly(f));
}
void LookTab::set(const char *title, const core::Restyle &f, const QString &merge) { edit(title, [&](core::Project &p) { restyle(p, f); }, merge); }
// Стиль — всё оформление целиком. Ключей он не ставит, а движение, что уже есть, остаётся
void LookTab::put(const core::CueStyle &s) { edit("step.look.style", [&](core::Project &p) { if (m_lettersOn) return restyle(p, [&](core::CueStyle &x) { x = s; }); if (s.bend) letters::dropMesh(p, m_level, m_picked); core::restyleAt(p, m_level, m_picked, {place().time, false, true}, [&](core::CueStyle &x) { x = s; }); }); }
void LookTab::setLevel(core::Level l) { if (l == m_level) return; m_level = l; m_shape = shape(); buildRight(); }

std::shared_ptr<const core::Person> LookTab::person(bool *all) const {
    const auto of = [this](const core::Id &id) { const auto c = id ? m_project.get<core::Cue>(id) : nullptr; return c ? core::speakerOf(m_project, *c) : nullptr; };
    auto who = of(m_current);
    for (const core::Id &id : m_picked) if (!who) who = of(id);
    if (all) { *all = who && !m_picked.empty(); for (const core::Id &id : m_picked) { const auto x = of(id); *all = *all && x && x->id == who->id; } }
    return who;
}

// Выбрана одна незапертая реплика, и у неё есть английский текст
bool LookTab::translated() const {
    const auto c = onOriginal && m_all == 1 && !m_picked.empty() ? m_project.get<core::Cue>(m_current) : nullptr;
    return c && c->original.find_first_not_of(" \t\r\n") != std::string::npos;
}

QString LookTab::shape() const {
    bool same = false;
    const auto who = person(&same);
    QString r = QStringLiteral("%1 %2 %3 %4 ").arg(int(m_level)).arg(qMin(m_all, 2)).arg(qMin<std::size_t>(m_picked.size(), 2)).arg(m_project.table(core::Kind::Cue).size() ? 1 : 0);
    if (who) r += QString::fromStdString(who->name) + QStringLiteral(" %1 %2 ").arg(who->color).arg(same);
    const core::CueStyle s = style();
    r += s.box ? u'1' : u'0';
    if (translated()) r += u'E';
    return r + (m_lettersOn ? QStringLiteral("L") : m_lettersSome ? QStringLiteral("l") : QString());
}

void LookTab::show(const core::Project &p, const core::Picked &picked, const core::Id &current) {
    m_project = p;
    m_moving.reset();
    m_along.clear();
    for (const core::Id &id : picked) if (const auto c = p.get<core::Clip>(id)) if (const auto t = p.get<core::Track>(c->track); t && t->type == int(core::TrackType::Image)) m_along.push_back(id);
    core::Picked open;
    int all = 0;
    for (const core::Id &id : picked) if (const auto c = p.get<core::Cue>(id)) { ++all; if (const auto t = p.get<core::Track>(c->track); t && !t->locked) open.insert(id); }
    core::Id now = p.get<core::Cue>(current) && picked.contains(current) ? current : core::Id{};
    if (!now && all) for (const core::Id &id : picked) if (p.get<core::Cue>(id)) { now = id; break; }
    if (open != m_picked || !(now == m_current) || all != m_all) {
        m_picked = open;
        m_all = all;
        m_current = now;
    }
    m_level = scopeOf(p);
    m_shut = open.empty();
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
    if (some == m_lettersSome && part == m_lettersPart) {
        if (!m_lettersOn || !m_body) return;
        // Выделение растёт влево — первая буква другая, и оформление у неё своё
        if (const QString s = shape(); s != m_shape) { m_shape = s; buildRight(); } else fill();
        return;
    }
    // Выделили часть — панель сразу о ней. Выделено всё, как при открытии поля, — вид пока у всей реплики
    if (part != m_lettersPart || !some) m_lettersOn = part;
    if (some && placed && placed()) m_lettersOn = true;        // прямо в надписи всё сразу выделяет только сам человек
    m_lettersSome = some;
    m_lettersPart = part;
    if (!m_body) return;
    if (const QString s = shape(); s != m_shape) { m_shape = s; buildRight(); } else fill();
}

core::CueStyle LookTab::lineStyle(const core::Project &p, const core::Id &cue) const {
    const auto c = cue ? p.get<core::Cue>(cue) : nullptr;
    return c ? core::styleAt(p, *c, place().time) : core::generalStyle(p);
}

bool LookTab::onLetters(core::Project &p, const std::function<void(core::Project &, const core::Id &, std::size_t, std::size_t)> &f) const {
    const CueField *e = field ? field() : nullptr;
    const core::Id id = typed ? typed() : core::Id();
    const auto was = e && id ? p.get<core::Cue>(id) : nullptr;
    if (!was) return false;
    const core::RichText now = e->rich();
    core::Cue c = *was;
    c.text = now.text;
    c.words = now.words.empty() ? core::Json() : core::toJson(now.words);
    if (c.text != was->text || c.words.dump() != was->words.dump()) p.put(std::move(c));
    const QTextCursor s = e->textCursor();
    f(p, id, e->byteAt(s.selectionStart()), e->byteAt(s.selectionEnd()));
    return true;
}

// Черта и маркер: у выделенных букв, а без выделения — у всего текста выбранных реплик
void LookTab::relook(const char *title, const std::function<void(core::WordLook &)> &f, const QString &merge) {
    edit(title, [&](core::Project &p) {
        if (m_lettersOn && onLetters(p, [&](core::Project &q, const core::Id &id, std::size_t a, std::size_t b) { core::relook(q, id, a, b, f); })) return;
        for (const core::Id &id : m_picked) core::relook(p, id, 0, std::string::npos, f);
    }, merge);
}

void LookTab::wholeOnly(QLayout *l) {
    if (!m_lettersOn || !l) return;
    for (int i = 0; i < l->count(); ++i) {
        if (QLayout *in = l->itemAt(i)->layout()) wholeOnly(in);
        if (QWidget *w = l->itemAt(i)->widget()) {
            m_fill.push_back([w = QPointer<QWidget>(w)] { if (w) w->setEnabled(false); });
            w->setEnabled(false);
            w->setToolTip(tx("letters.whole"));
        }
    }
}

void LookTab::onlyLetters(QBoxLayout *v) {
    auto *h = new QHBoxLayout;
    h->setSpacing(8);
    auto *l = new Label(tx("letters.now"), 13, 600);
    l->setFixedHeight(28);
    h->addWidget(l, 1);
    auto *clear = new Button(Button::Link, tx("letters.clear"));
    clear->setPadding(0, 0);
    clear->setToolTip(tx("letters.clear.tip"));
    connect(clear, &QAbstractButton::clicked, this, [this] { QMetaObject::invokeMethod(this, [this] { edit("mark.clear", [this](core::Project &p) { onLetters(p, [](core::Project &q, const core::Id &id, std::size_t a, std::size_t b) { core::plainLetters(q, id, a, b); }); }); }, Qt::QueuedConnection); });
    h->addWidget(clear);
    v->addLayout(h);
}

void LookTab::words(QBoxLayout *v) {
    // Как у всех: у выделенных букв — первая из них, у реплик — первая буква текста
    const auto look = [this]() -> core::WordLook {
        if (const CueField *f = m_lettersOn && field ? field() : nullptr) {
            const core::RichText t = f->rich();
            return t.at(f->byteAt(f->textCursor().selectionStart()));
        }
        const auto c = m_current ? m_project.get<core::Cue>(m_current) : nullptr;
        return c ? core::richOf(*c).at(0) : core::WordLook();
    };
    const bool can = m_lettersOn || (m_level == core::Level::Cue && !m_picked.empty());
    auto *h = line(v, tx("letters.line"));
    for (const auto m : {CueField::Under, CueField::Strike}) {
        const bool strike = m == CueField::Strike;
        auto *b = new LineButton(tx(strike ? "mark.strike.tip" : "mark.under.tip"), strike);
        connect(b, &QAbstractButton::clicked, this, [this, strike, look] { const core::WordLook k = look(); const bool on = !(strike ? k.strike : k.under); relook(strike ? "mark.strike" : "mark.under", [strike, on](core::WordLook &x) { (strike ? x.strike : x.under) = on; }); fill(); });
        m_fill.push_back([b, strike, look] { const core::WordLook k = look(); b->setChecked(strike ? k.strike : k.under); });
        b->setEnabled(can);
        h->addWidget(b);
    }
    h->addStretch();
    h = line(v, tx("mark.back"));
    auto *back = new ComboBox(tx("mark.back"), {});
    back->setMinimumWidth(40);
    back->setToolTip(tx(can ? "mark.back.tip" : "letters.cue.only"));
    back->setEnabled(can);
    const auto put = [this](const std::string &color, const QString &merge = {}) { relook("mark.back", [color](core::WordLook &x) { x.back = color; }, merge); };
    back->more = [this, back, look, put] {
        QList<MenuItem> l;
        const std::string own = look().back;
        MenuItem none, mine;
        none.text = tx("letters.none");
        none.checked = own.empty();
        none.run = [put] { put({}); };
        l << none;
        for (const Marker &x : kMarkers) {
            MenuItem m;
            m.text = tx(x.name);
            m.checked = own == x.color;
            m.picture = [c = QColor(QLatin1String(x.color))](QPainter &p, const QRectF &r, const QColor &) { const QRectF b(r.center().x() - 7, r.center().y() - 7, 14, 14); round(p, b, 3, c); innerLine(p, b, 3, 1, QColor(255, 255, 255, 90)); };
            m.run = [put, s = std::string(x.color)] { put(s); };
            l << m;
        }
        mine.text = tx("mark.own");
        mine.run = [this, back, own, put] {
            auto *c = new ColorPopup(back->window(), m_settings, own.empty() ? QStringLiteral("#ffe14d") : QString::fromStdString(own));
            c->onHint = onHint;
            c->onDone = [put](const QString &s) { put(s.toStdString()); };
            c->openAt(back);
        };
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
}

// Шапка, как у звука и видео: что выбрано и чей вид меняется
void LookTab::whose(QBoxLayout *v) {
    if (m_lettersOn) return;                                   // у выделенных букв шапка своя
    auto *h = new QHBoxLayout;
    h->setSpacing(8);
    auto *title = new Label({}, 13, 600);
    title->setObjectName(QStringLiteral("cueTitle"));
    title->setFixedHeight(28);
    title->setElide(true);
    h->addWidget(title, 1);
    auto *of = new Label({}, 13, 400, kGray);
    of->setObjectName(QStringLiteral("cueOf"));
    h->addWidget(of);
    v->addLayout(h);
    if (translated()) {
        auto *b = new Button(Button::Normal, tx("cue.original.edit"));
        connect(b, &QAbstractButton::clicked, this, [this] { if (m_current) onOriginal(m_current); });
        v->addWidget(b);
    }
    v->addWidget(new board::Rule(4));
    m_fill.push_back([this, title, of] {
        const auto c = m_current ? m_project.get<core::Cue>(m_current) : nullptr;
        const QString text = c ? QString::fromStdString(c->text).simplified() : QString();
        title->setText(m_all > 1 ? tx("look.head.many").arg(m_all) : c ? text : tx("look.head.none"));
        title->setToolTip(m_all == 1 ? text : QString());
        of->setText(tx(!m_all ? "look.of.none" : m_picked.empty() ? "look.of.locked" : m_level == core::Level::All ? "look.of.auto" : m_level == core::Level::Person ? "look.of.person" : m_all > 1 ? "look.of.these" : "look.of.this"));
        of->updateGeometry();
    });
}

core::Project LookTab::withFont(const QString &name) const {
    core::Project p = m_project;
    restyle(p, [&](core::CueStyle &s) { s.face = name.toStdString(); });
    return p;
}
bool LookTab::setFont(const QString &name, bool recent) {
    if (refuse && refuse()) return false;
    // Тот же шрифт у всех — шага отмены нет
    bool other = name.toStdString() != style().face;
    if (m_level == core::Level::Cue && !m_lettersOn) for (const core::Id &id : m_picked) if (const auto c = m_project.get<core::Cue>(id)) other = other || core::styleOf(m_project, *c).face != name.toStdString();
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
    board::settle(m_page);
}

void LookTab::buildRight() {
    m_fill.clear();
    if (m_body) { m_body->hide(); m_body->deleteLater(); }
    m_body = new QWidget;
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    whose(v);
    if (m_lettersOn) { onlyLetters(v); v->addWidget(new board::Rule(4)); }
    // ---- стиль
    auto *h = line(v, tx("look.style"));
    auto *pick = new ComboBox(tx("look.style"), {});
    pick->setMinimumWidth(40);
    pick->onChange = [this](int i) { QMetaObject::invokeMethod(this, [this, i] { pickStyle(i); }, Qt::QueuedConnection); };
    pick->onOver = [this](int i) {                             // мышь над стилем: видно на видео
        const auto mine = own(m_settings);
        const int at = i - int(scopes().size());
        if (at < 0 || at >= int(mine.size())) { if (onLive) onLive(m_project); return; }
        live([&](core::Project &p) { if (m_lettersOn) restyle(p, [&](core::CueStyle &x) { x = mine[std::size_t(at)].style; }); else core::restyle(p, core::Level::Cue, m_picked, [&](core::CueStyle &x) { x = mine[std::size_t(at)].style; }); });
    };
    m_fill.push_back([this, pick] {
        QStringList names;
        const auto all = scopes();
        const auto who = person();
        for (const core::Level l : all) names << (l == core::Level::All ? tx("style.auto") : l == core::Level::Person ? QString::fromStdString(who->name) : tx("style.own"));
        const auto mine = own(m_settings);
        for (const auto &s : mine) names << QString::fromStdString(s.name);
        const int saved = m_lettersOn || m_level == core::Level::Cue ? core::indexOf(mine, style()) : -1;
        pick->setItems(names, saved >= 0 ? int(all.size()) + saved : m_lettersOn ? 0 : int(qMax(qsizetype(0), all.indexOf(m_level))));
        pick->setToolTip(m_lettersOn ? tx("style.tip") : m_level == core::Level::All ? tx("style.tip.auto") : m_level == core::Level::Person && who ? tx("style.tip.person").arg(QString::fromStdString(who->name)) : tx("style.tip.own"));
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
    // ---- место
    h = line(v, tx("look.place"));
    auto *spot = new Segmented(tx("look.place"), {tx("place.top"), tx("place.middle"), tx("place.bottom")}, 2);
    constexpr core::CueStyle::Edge kEdges[] = {core::CueStyle::Top, core::CueStyle::Center, core::CueStyle::Bottom};
    spot->onChange = [this, kEdges](int i) { edit("step.look.place", [&](core::Project &p) { letters::putAt(p, m_level, m_picked, kEdges[i], place(), *letters::systemFonts()); }); };
    m_fill.push_back([this, spot, kEdges] { const core::CueStyle s = style(); int at = -1; for (int i = 0; i < 3; ++i) if (core::placedAt(s, kEdges[i])) at = i; spot->setCurrentQuiet(at); });
    h->addWidget(spot, 1);
    diamond(h, tx("look.place"), {"place"});
    wholeOnly(h);
    motionLine(v);
    auto *lead = new QVBoxLayout;
    v->addLayout(lead);
    stick(lead);
    wholeOnly(lead);
    v->addWidget(new board::Rule(4));
    adorn(v);
    v->addSpacing(4);
    this->more(v);
    settle();
    if (closed() && !m_lettersOn) m_body->setEnabled(false);                   // запертая реплика: её вид не меняется
    fill();
}

// Анимация одной строкой: появление, исчезание и движение — в её окошке
void LookTab::motionLine(QBoxLayout *v) {
    auto *h = line(v, tx("look.motion"));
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
    wholeOnly(h);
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
    // Вид этой надписи — всем автосубтитрам, и она снова среди них
    if (!m_lettersOn && m_level == core::Level::Cue && m_current && !m_picked.empty()) {
        l << MenuItem::separator();
        item("style.to.auto", [this] { edit("step.look.style", [this](core::Project &p) {
            const core::CueStyle s = core::styleOf(p, *p.get<core::Cue>(m_current));
            core::restyle(p, core::Level::All, {}, [&](core::CueStyle &x) { x = s; });
            core::giveBack(p, core::Level::Cue, m_picked);
        }); });
    }
    return l;
}

