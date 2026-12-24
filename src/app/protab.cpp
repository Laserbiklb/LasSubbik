#include "protab.h"
#include "options.h"
#include "placing.h"
#include "timecode.h"
#include <QJsonArray>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <cmath>
#include <set>

using namespace theme;

namespace {
QString times(double v) { QString s = QString::number(v, 'f', 2); while (s.endsWith(u'0')) s.chop(1); if (s.endsWith(u'.')) s.chop(1); return s.replace(u'.', u',') + QStringLiteral("×"); }
double round1(double v) { return std::round(v * 10) / 10; }
bool isVideo(const core::Project &p, const core::Clip &c) { const auto m = p.get<core::Media>(c.media); return m && m->type == int(core::MediaType::Video); }
bool locked(const core::Project &p, const core::Clip &c) { const auto t = p.get<core::Track>(c.track); return t && t->locked; }
}  // namespace

core::Speed speedOf(double shown) { return {std::max<std::int64_t>(1, std::llround(shown * 100)), 100}; }

// ---------------------------------------------------------------- строка списка

FrameRow::FrameRow(const QString &icon, const QString &name, const core::Id &id) : m_icon(icon), m_id(id) {
    setText(name);
    setAccessibleName(name);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void FrameRow::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (dim()) p.setOpacity(kDisabled);
    if (m_picked) round(p, rect(), 5, QColor(0x1f, 0x33, 0x54));
    else if (hot()) round(p, rect(), 5, QColor(kButton));
    drawIcon(p, m_icon, QRectF(8, (height() - 16) / 2., 16, 16), QColor(m_picked ? kText : kGray));
    theme::text(p, QRectF(33, 0, width() - 41, height()), Qt::AlignLeft | Qt::AlignVCenter, text(), inter(), QColor(kText), true);
    if (ring()) innerLine(p, rect(), 5, 1.5, QColor(kAccent));
}

// ---------------------------------------------------------------- поле длины

LengthField::LengthField(const QString &name, bool gray, QWidget *parent) : TextField(name, parent), m_grid(core::Project()) {
    m_number = gray;
    if (gray) setAlignment(Qt::AlignCenter);
    connect(this, &QLineEdit::textEdited, this, [this] { if (hasError()) setError({}); });
}
void LengthField::set(const core::Grid &g, bool frames) { m_grid = g; m_frames = frames; }
void LengthField::setLength(std::int64_t from, std::int64_t length) {
    m_from = from;
    m_length = length;
    m_shown = m_frames ? QString::number(m_grid.nearest(from + length) - m_grid.nearest(from)) : QString::fromStdString(core::formatTime(double(length) / double(core::kFlicks)));
    if (!hasFocus() || !isModified()) { setText(m_shown); setModified(false); }
}
void LengthField::setMixed() { m_shown = QStringLiteral("—"); setText(m_shown); setModified(false); }
std::optional<std::int64_t> LengthField::read() const {
    QString s = text().trimmed();
    bool digits = !s.isEmpty();
    for (const QChar c : s) digits = digits && c.isDigit();
    if (m_frames && digits) s += QLatin1Char('k');             // счётчик в кадрах: простое число — тоже кадры
    const auto t = core::parseTime(s.toStdString());
    if (!t) return {};
    const std::int64_t by = t->frame >= 0 ? m_grid.time(t->frame) : std::int64_t(std::llround(std::min(t->seconds, 1e6) * double(core::kFlicks)));
    const std::int64_t r = t->relative ? m_length + t->relative * by : by;
    return r > 0 ? std::optional(r) : std::nullopt;
}
void LengthField::commit() {
    if (!isModified()) return;
    const auto r = read();
    if (!r) return setError(tx("time.bad"));
    setModified(false);
    if (onChange) onChange(*r);
}
void LengthField::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) { commit(); if (!hasError()) clearFocus(); return; }
    if (e->key() == Qt::Key_Escape) { setError({}); setText(m_shown); setModified(false); clearFocus(); return; }
    TextField::keyPressEvent(e);
}
void LengthField::focusOutEvent(QFocusEvent *e) {
    if (isModified() && !read()) { setError({}); setText(m_shown); setModified(false); }      // ушли, не дописав
    commit();
    TextField::focusOutEvent(e);
}

// ---------------------------------------------------------------- окошко скорости

SpeedPopup::SpeedPopup(const core::Project &p, std::vector<core::Id> clips, bool frames, QWidget *parent) : Popup(parent), m_project(p), m_clips(std::move(clips)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setBodySize({252, 86});
    m_speed = new NumberField(tx("pro.speed"), 1, core::kSlowest, core::kFastest, 2, this);
    m_speed->setUnit(QStringLiteral("×"));
    m_speed->setStep(.05);
    m_length = new LengthField(tx("pro.length"), true, this);
    m_length->set(core::Grid(p), frames);
    m_speed->setGeometry(kShadow + 110, kShadow + 12, 110, 28);
    m_length->setGeometry(kShadow + 110, kShadow + 46, 110, 28);
    std::set<double> all;
    for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id)) { all.insert(double(c->speedNum) / double(c->speedDen)); m_now = core::Speed{c->speedNum, c->speedDen}; }
    const auto first = m_clips.empty() ? nullptr : p.get<core::Clip>(m_clips.front());
    if (all.size() == 1) m_speed->setQuiet(std::round(*all.begin() * 100) / 100); else { m_speed->setMixed(); m_now.reset(); }
    const bool one = m_clips.size() == 1 && first;
    if (one) m_length->setLength(first->start, first->length); else { m_length->setMixed(); m_length->setEnabled(false); }
    m_speed->onChange = [this, one, first](double v) {
        core::Speed s = speedOf(v);
        if (one) m_length->setLength(first->start, core::lengthAt(m_project, *first, s));
        m_now = s;
    };
    m_length->onChange = [this, first](std::int64_t v) {
        core::Speed s = core::speedFor(m_project, *first, v);
        m_length->setLength(first->start, core::lengthAt(m_project, *first, s));
        m_speed->setQuiet(std::round(s.value() * 100) / 100);
        m_now = s;
    };
    for (QWidget *w : {static_cast<QWidget *>(m_speed), static_cast<QWidget *>(m_length)}) w->installEventFilter(this);
}
void SpeedPopup::apply() {
    // Число записывает уход из поля
    if (m_length->hasFocus() && m_length->isModified() && !m_length->read()) return m_length->setError(tx("time.bad"));
    if (m_speed->isModified()) m_speed->commit();
    m_length->commit();
    const auto now = m_now;
    const auto done = onDone;
    close();
    if (now && done) done(*now);
}
bool SpeedPopup::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::KeyPress) {
        const int k = static_cast<QKeyEvent *>(e)->key();
        if (k == Qt::Key_Escape) { close(); return true; }
        if (k == Qt::Key_Return || k == Qt::Key_Enter) { apply(); return true; }
    }
    return Popup::eventFilter(o, e);
}
void SpeedPopup::paintEvent(QPaintEvent *e) {
    Popup::paintEvent(e);
    QPainter p(this);
    for (int i = 0; i < 2; ++i) theme::text(p, QRectF(kShadow + 15, kShadow + 12 + i * 34, 90, 28), Qt::AlignLeft | Qt::AlignVCenter, tx(i ? "pro.length" : "pro.speed"), inter(), QColor(kGray));
}

// ---------------------------------------------------------------- вкладка

ProTab::ProTab(SidePanel &left, SidePanel &right, Settings &settings, QObject *parent) : Board(settings, QStringLiteral("proOpen"), right.page(Tab::Pro), parent) {
    auto *v = static_cast<QVBoxLayout *>(left.page(Tab::Pro)->layout());
    m_list = new QWidget;
    auto *l = new QVBoxLayout(m_list);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(6);
    v->insertWidget(1, m_list);
    buildRight();
}

bool ProTab::frames() const { return optionOn(m_settings, "timeInFrames"); }

std::int64_t ProTab::at(const core::Clip &c) const {
    const core::Grid g(m_project);
    return qBound(c.start, g.snap(m_at), std::max(c.start, c.start + c.length - g.time(1)));
}

std::optional<double> ProTab::same(const core::Project &p, const std::function<double(const core::Clip &)> &get) const {
    std::optional<double> r;
    for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id)) { const double x = get(*c); if (r && std::abs(*r - x) > 1e-9) return {}; r = x; }
    return r;
}

void ProTab::show(const core::Project &p, const core::Rows &rows, const core::Picked &picked, std::int64_t time) {
    m_project = p;
    m_picked = picked;
    m_at = time;
    std::vector<std::pair<std::int64_t, core::Id>> order;
    for (const core::Id &id : picked) if (const auto c = p.get<core::Clip>(id)) if (const auto t = p.get<core::Track>(c->track); t && t->type == int(core::TrackType::Video) && isVideo(p, *c)) order.push_back({c->start, c->id});
    std::sort(order.begin(), order.end());
    m_clips.clear();
    for (const auto &x : order) m_clips.push_back(x.second);
    buildLeft(rows);
    if (signature() != m_built) buildRight(); else fill();
}

void ProTab::setTime(std::int64_t time, const core::Rows &rows) {
    if (time == m_at) return;
    m_at = time;
    buildLeft(rows);
    fill();
}

void ProTab::buildLeft(const core::Rows &rows) {
    // Сверху вниз по слоям; масок в списке нет: это не то, что видно, а то, чем прячут
    std::vector<std::pair<core::Id, QString>> seen;
    std::vector<std::pair<QString, bool>> looks;
    for (const auto &r : rows.rows) {
        if (!r->track->visible || r->track->type == int(core::TrackType::Audio) || r->track->type == int(core::TrackType::Mask)) continue;
        const core::Bar *b = r->at(m_at);
        if (!b) continue;
        seen.push_back({b->id, QString::fromStdString(core::barName(*b))});
        looks.push_back({b->look == core::Look::Subs ? QStringLiteral("sub") : b->look == core::Look::Image ? QStringLiteral("frm") : QStringLiteral("film"), r->track->locked});
    }
    if (seen != m_seen || m_rows.size() != qsizetype(seen.size())) {
        m_seen = seen;
        m_rows.clear();
        auto *l = static_cast<QVBoxLayout *>(m_list->layout());
        board::clear(l);
        for (std::size_t i = 0; i < seen.size(); ++i) {
            auto *row = new FrameRow(looks[i].first, seen[i].second, seen[i].first);
            connect(row, &QAbstractButton::clicked, this, [this, id = seen[i].first] { if (onPick) onPick(id); });
            auto *h = new QHBoxLayout;
            h->setContentsMargins(-4, 0, -4, 0);
            h->addWidget(row);
            l->addLayout(h);
            m_rows << row;
        }
    }
    for (int i = 0; i < m_rows.size(); ++i) { m_rows[i]->setPicked(m_picked.contains(m_rows[i]->id())); m_rows[i]->setEnabled(!looks[std::size_t(i)].second); }
}

std::string ProTab::signature() const {
    std::string s = std::to_string(m_picked.size()) + (m_picked.empty() ? std::string() : m_picked.begin()->text());
    for (const core::Id &id : m_clips) if (const auto c = m_project.get<core::Clip>(id)) s += "|" + id.text() + c->media.text() + (locked(m_project, *c) ? "L" : "l");
    for (const QJsonValue &v : m_settings.value(m_key).toArray()) s += "o" + v.toString().toStdString();
    return s;
}

// Строка настройки места; справа — пустое место под ромб ключа, его ставит следующий шаг
void ProTab::setting(QBoxLayout *v, const char *name, const Range &r, const char *title, const std::function<double(const core::Placement &)> &get, const std::function<void(core::Project &, const core::Clip &, double)> &set) {
    QHBoxLayout *h = amount(v, tx(name), r, title,
        [this, get](const core::Project &p) { return same(p, [&](const core::Clip &c) { return round1(get(core::placementAt(c, at(c)))); }); },
        [this, set](core::Project &p, double x) { for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id)) set(p, *c, x); }, 50);
    auto *key = new Button(Button::Tool, {}, QStringLiteral("key"));
    key->setIconSize(11);
    key->setFixedSize(14, 28);
    key->setNotReady();
    key->setAccessibleName(tx("pro.key"));
    key->setToolTip(tx("not.ready.named").arg(tx("pro.key")));
    h->addWidget(key);
}

void ProTab::place(QBoxLayout *v) {
    using P = core::Placement;
    const auto fit = [this](const core::Project &p) -> std::optional<double> {
        return same(p, [&](const core::Clip &c) { const double k = shape ? shape(c.media) : 0; return double(int(core::fitOf(*p.settings(), core::placementAt(c, at(c)), k > 0 ? k : 1e-3))); });
    };
    QBoxLayout *in = section(v, QStringLiteral("place"), tx("pro.place"), [this, fit](const core::Project &p) {
        const auto f = fit(p);
        if (f && *f != double(int(core::Fit::Own))) return tx(*f == double(int(core::Fit::Whole)) ? "pro.whole.s" : "pro.fill.s");
        const auto size = same(p, [this](const core::Clip &c) { return std::round(core::placementAt(c, at(c)).size * 100); });
        return size ? QString::number(*size) + QStringLiteral(" %") : QStringLiteral("—");
    });
    if (!in) return;
    auto *h = line(in, tx("pro.fit"));
    auto *box = new Segmented(tx("pro.fit"), {tx("pro.whole"), tx("pro.fill")});
    h->addWidget(box, 1);
    box->onChange = [this](int i) {
        edit("step.video.place", [&](core::Project &p) { for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id)) core::changeFit(p, id, i ? core::Fit::Fill : core::Fit::Whole, shape ? shape(c->media) : 0, at(*c)); });
        fill();
    };
    m_fill.push_back([this, box, fit] {
        bool known = true;
        for (const core::Id &id : m_clips) if (const auto c = m_project.get<core::Clip>(id)) known = known && shape && shape(c->media) > 0;
        const auto f = fit(m_project);
        box->setItemEnabled(1, known);                     // размер картинки ещё читается
        box->setCurrentQuiet(f && *f != double(int(core::Fit::Own)) ? int(*f) : -1);
    });
    const auto one = [this](const char *what, double k) { return [this, what, k](core::Project &p, const core::Clip &c, double x) { core::changePlace(p, c.id, what, {{x / k}, {}}, at(c)); }; };
    const auto whole = [](double a, double b) { return [a, b](double k) { return std::round(a + k * (b - a)); }; };
    const auto part = [](double a, double b) { return [a, b](double x) { return (x - a) / (b - a); }; };
    setting(in, "pro.size", {1, 1000, 1, 1, tx("unit.percent"), part(10, 300), whole(10, 300)}, "step.video.size", [](const P &p) { return p.size * 100; }, one("size", 100));
    setting(in, "pro.turn", {-180, 180, 1, 1, QStringLiteral("°"), {}, whole(-180, 180)}, "step.video.turn", [](const P &p) { return p.turn; }, one("turn", 1));
    // Ползунок — от края до края кадра, дальше — числом
    const auto size = m_project.settings();
    const double unit = 540. / std::min(size->width, size->height), wide = size->width * unit, high = size->height * unit;
    setting(in, "pro.x", {-6000, 6000, 1, 1, {}, part(-wide, wide), whole(-wide, wide)}, "step.video.place", [](const P &p) { return p.x; },
            [this](core::Project &p, const core::Clip &c, double x) { core::changePlace(p, c.id, "place", {{x, core::placementAt(c, at(c)).y}, {}}, at(c)); });
    setting(in, "pro.y", {-6000, 6000, 1, 1, {}, part(-high, high), whole(-high, high)}, "step.video.place", [](const P &p) { return p.y; },
            [this](core::Project &p, const core::Clip &c, double x) { core::changePlace(p, c.id, "place", {{core::placementAt(c, at(c)).x, x}, {}}, at(c)); });
    setting(in, "pro.opacity", {0, 100, 1, 1, tx("unit.percent"), {}, whole(0, 100)}, "step.video.opacity", [](const P &p) { return p.opacity * 100; }, one("opacity", 100));
}

void ProTab::crop(QBoxLayout *v) {
    using P = core::Placement;
    QBoxLayout *in = section(v, QStringLiteral("crop"), tx("pro.crop"), [this](const core::Project &p) {
        bool any = false;
        for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id)) { const P x = core::placementAt(*c, at(*c)); any = any || x.left > 0 || x.right > 0 || x.top > 0 || x.bottom > 0; }
        return tx(any ? "sound.yes" : "sound.no");
    });
    if (!in) return;
    // Противоположные вместе — не больше 99 %
    const auto side = [&](const char *name, const char *what, double P::*own, double P::*other) {
        setting(in, name, {0, 100, 1, 1, {}, {}, [](double k) { return std::round(k * 100); }}, "step.video.crop", [own](const P &p) { return p.*own * 100; },
                [this, what, other](core::Project &p, const core::Clip &c, double x) { core::changePlace(p, c.id, what, {{std::min(x / 100, .99 - core::placementAt(c, at(c)).*other)}, {}}, at(c)); });
    };
    side("pro.left", "left", &P::left, &P::right);
    side("pro.right.side", "right", &P::right, &P::left);
    side("pro.top", "top", &P::top, &P::bottom);
    side("pro.bottom", "bottom", &P::bottom, &P::top);
}

void ProTab::speed(QBoxLayout *v) {
    const auto rate = [this](const core::Project &p) { return same(p, [](const core::Clip &c) { return double(c.speedNum) / double(c.speedDen); }); };
    const auto back = [this](const core::Project &p) { return same(p, [](const core::Clip &c) { return double(c.reversed); }); };
    QBoxLayout *in = section(v, QStringLiteral("speed"), tx("pro.speed"), [rate, back](const core::Project &p) {
        const auto s = rate(p), b = back(p);
        return s && b ? *b > 0 ? tx("pro.speed.back").arg(times(*s)) : times(*s) : QStringLiteral("—");
    });
    if (!in) return;
    const auto change = [this](const Change &f, bool drop = true, const QString &merge = {}) {
        if (drop && refuse && refuse()) return fill();
        if (onPace) onPace(m_clips, f, drop, merge);
        if (drop) fill();
    };
    auto *h = line(in, tx("pro.speed"));
    auto *s = new Slider(tx("pro.speed"), 0, 1000);
    auto *f = new NumberField(tx("pro.speed"), 1, core::kSlowest, core::kFastest, 2);
    f->setUnit(QStringLiteral("×"));
    f->setStep(.05);
    f->setFixedSize(50, 28);
    h->addWidget(s, 1);
    h->addWidget(f);
    auto *reset = new Button(Button::Tool, {}, QStringLiteral("undo"));
    reset->setIconSize(12);
    reset->setPadding(0, 0);
    reset->setFixedSize(14, 28);
    reset->setAccessibleName(tx("pro.speed.reset"));
    reset->setToolTip(tx("pro.speed.reset"));
    auto *slot = new QWidget;                              // место под ↺ есть всегда: ползунок не прыгает
    slot->setFixedSize(14, 28);
    reset->setParent(slot);
    h->addWidget(slot);
    // 0,25…4×: ускорение и замедление — равным шагом, посередине прилипает к 1×
    const auto value = [](int at) { const double k = at / 1000. * 4 - 2; return std::abs(k) < .06 ? 1. : std::round(std::pow(2., k) * 100) / 100; };
    const auto put = [](double x) { return [x](core::Pace &p) { p.speed = speedOf(x); }; };
    connect(s, &QSlider::valueChanged, this, [=](int at) {
        const double x = value(at);
        if (s->isSliderDown()) { f->setQuiet(x); return change(put(x), false); }
        change(put(x), true, QStringLiteral("slider speed"));
    });
    connect(s, &QSlider::sliderReleased, this, [=, this] {
        const double x = value(s->value());
        if (const auto was = rate(m_project); was && std::abs(*was - x) < 1e-9) { if (onLive) onLive(m_project); return fill(); }
        change(put(x));
    });
    f->onChange = [=](double x) { change(put(x)); };
    connect(reset, &QAbstractButton::clicked, this, [=] { change(put(1)); });

    auto *l = line(in, tx("pro.length"));
    auto *length = new LengthField(tx("pro.length"), true);
    length->setFixedSize(88, 28);
    l->addWidget(length);
    auto *was = new Label({}, 12.5, 400, kGray);
    was->setObjectName(QStringLiteral("was"));
    l->addWidget(was);
    l->addStretch();
    const bool one = m_clips.size() == 1;
    length->setEnabled(one);
    length->onChange = [this, change](std::int64_t to) {
        const auto c = m_project.get<core::Clip>(m_clips.front());
        const core::Speed x = core::speedFor(m_project, *c, to);
        change([x](core::Pace &p) { p.speed = x; });
    };
    const auto check = [&](const char *name) { auto *b = new CheckBox(tx(name)); b->setCheckable(true); b->setFixedHeight(26); in->addWidget(b, 0, Qt::AlignLeft); return b; };
    auto *pitch = check("pro.pitch"), *together = check("pro.together"), *reversed = check("pro.reversed");
    connect(pitch, &QAbstractButton::clicked, this, [change](bool on) { change([on](core::Pace &p) { p.keepPitch = on; }); });
    connect(reversed, &QAbstractButton::clicked, this, [change](bool on) { change([on](core::Pace &p) { p.reversed = on; }); });
    connect(together, &QAbstractButton::clicked, this, [this](bool on) { m_settings.set(QStringLiteral("paceTogether"), on); fill(); });
    m_fill.push_back([=, this] {
        const auto x = rate(m_project);
        if (!s->isSliderDown()) { const QSignalBlocker quiet(s); s->setValue(qRound(qBound(0., (std::log2(x.value_or(1)) + 2) / 4, 1.) * 1000)); }
        if (x) f->setQuiet(std::round(*x * 100) / 100); else f->setMixed();      // точная скорость — дробь, видна округлённая
        reset->setVisible(!x || std::abs(*x - 1) > 1e-9);
        const auto c = m_project.get<core::Clip>(m_clips.front());
        was->setVisible(one && c && c->speedNum != c->speedDen);
        length->set(core::Grid(m_project), frames());
        if (one && c) {
            length->setLength(c->start, c->length);
            const double full = double(core::pieceEnd(*c) - c->in) / double(core::kFlicks);
            was->setText(tx("pro.was").arg(QString::fromStdString(core::formatMark(full, 1))));
        } else length->setMixed();
        bool sound = false;                                // без звука высоту менять не у чего
        m_project.each<core::Clip>([&](const core::Clip &a) { if (sound || !a.link) return; for (const core::Id &id : m_clips) if (const auto k = m_project.get<core::Clip>(id); k && k->link == a.link && a.id != k->id) sound = true; });
        const auto keep = same(m_project, [](const core::Clip &k) { return double(k.keepPitch); }), b = back(m_project);
        pitch->setChecked(keep.value_or(0) > 0);
        pitch->setEnabled(sound);
        reversed->setChecked(b.value_or(0) > 0);
        const bool alone = core::onlyItself(m_project, m_clips);
        together->setChecked(optionOn(m_settings, "paceTogether"));
        together->setEnabled(!alone);
        together->setToolTip(alone ? tx("pro.together.other") : QString());
        for (QWidget *w : {static_cast<QWidget *>(pitch), static_cast<QWidget *>(together), static_cast<QWidget *>(reversed)}) w->update();
    });
}

void ProTab::buildRight() {
    auto *page = static_cast<QVBoxLayout *>(m_right->layout());
    board::clear(page);
    m_fill.clear();
    m_title.clear();
    m_body = new QWidget;
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(page->spacing());
    std::erase_if(m_clips, [this](const core::Id &id) { return !m_project.get<core::Clip>(id); });
    const auto words = [v](const QString &text) {
        auto *l = new Label(text, 13, 400, kGray);
        l->setAlignment(Qt::AlignCenter);
        l->setWrap(1.45);
        v->addStretch();
        auto *h = new QHBoxLayout;
        h->setContentsMargins(30, 0, 30, 0);
        h->addWidget(l);
        v->addLayout(h);
        v->addStretch();
    };
    if (m_clips.empty()) words(tx(m_picked.empty() ? "pro.right" : "pro.later"));
    else {
        const auto first = m_project.get<core::Clip>(m_clips.front());
        const auto media = m_project.get<core::Media>(first->media);
        const bool one = m_clips.size() == 1;
        bool closed = false;
        for (const core::Id &id : m_clips) closed = closed || locked(m_project, *m_project.get<core::Clip>(id));
        m_title = one ? QString::fromStdString(media ? media->path : std::string()).section(u'/', -1).section(u'\\', -1) : tx("pro.many").arg(m_clips.size());
        auto *h = new QHBoxLayout;
        h->setSpacing(8);
        auto *title = new Label(m_title, 13, 600);
        title->setFixedHeight(28);
        title->setElide(true);
        title->setToolTip(m_title);
        h->addWidget(title, 1);
        if (one) {
            auto *b = new Button(Button::Link, tx("pro.replace"));
            b->setPadding(0, 0);
            b->setEnabled(!closed);
            connect(b, &QAbstractButton::clicked, this, [this] { if (onReplace && !(refuse && refuse())) onReplace(m_clips.front()); });
            h->addWidget(b);
        }
        v->addLayout(h);
        v->addSpacing(4 - 6);
        // Разделы идут вплотную, между ними только черта
        auto *all = new QVBoxLayout;
        all->setSpacing(0);
        v->addLayout(all);
        place(all);
        crop(all);
        speed(all);
        if (one) later(all, tx("pro.effects"));
        else {
            auto *l = new Label(tx("pro.effects.one"), 12.5, 400, kGray);
            l->setWrap(1.45);
            all->addWidget(new board::Rule(0));
            all->addSpacing(8);
            all->addWidget(l);
        }
        v->addStretch();
        if (closed) m_fill.push_back([this] {
            for (QWidget *w : m_body->findChildren<QWidget *>()) if (dynamic_cast<Slider *>(w) || dynamic_cast<TextField *>(w) || dynamic_cast<Segmented *>(w) || dynamic_cast<CheckBox *>(w)) w->setEnabled(false);
        });
    }
    page->addWidget(m_body, 1);
    m_built = signature();
    fill();
}
