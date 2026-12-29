#include "protab.h"
#include "colorpopup.h"
#include "procue.h"
#include "propicture.h"
#include "compound.h"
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
bool isVideo(const core::Project &p, const core::Clip &c) { const auto m = p.get<core::Media>(c.media); return m && (m->type == int(core::MediaType::Video) || core::isCompound(*m)); }
bool locked(const core::Project &p, const core::Clip &c) { const auto t = p.get<core::Track>(c.track); return t && t->locked; }
}  // namespace

core::Speed speedOf(double shown) { return {std::max<std::int64_t>(1, std::llround(shown * 100)), 100}; }

// ---------------------------------------------------------------- строка списка

FrameRow::FrameRow(const QString &icon, const QString &name, const core::Id &id, const QString &right) : m_icon(icon), m_right(right), m_id(id) {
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
    theme::text(p, QRectF(33, 0, width() - (m_right.isEmpty() ? 41 : 66), height()), Qt::AlignLeft | Qt::AlignVCenter, text(), inter(), QColor(kText), true);
    if (!m_right.isEmpty()) theme::text(p, QRectF(0, 0, width() - 8, height()), Qt::AlignRight | Qt::AlignVCenter, m_right, inter(12), QColor(kGray));
    if (ring()) innerLine(p, rect(), 5, 1.5, QColor(kAccent));
}

KeyButton::KeyButton(const QString &name) {
    setAccessibleName(tx("pro.key.of").arg(name));
    setToolTip(tx("pro.key"));
    setFixedSize(14, 28);
}
void KeyButton::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (dim()) p.setOpacity(kDisabled);
    const bool none = m_mark == core::KeyMark::None;
    drawIcon(p, m_mark == core::KeyMark::Elsewhere ? QStringLiteral("keyo") : QStringLiteral("key"), QRectF(1.5, 8.5, 11, 11), none ? QColor(hot() ? 0xffa6a6a6 : 0xff6b6b6b) : QColor(0xff, 0xd1, 0x5c));
    if (ring()) innerLine(p, rect(), 4, 1.5, QColor(kAccent));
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
    return r > 0 || (m_zero && !r) ? std::optional(r) : std::nullopt;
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
// Щёлкнули мимо — число записывается, как в любом другом поле
void SpeedPopup::mousePressEvent(QMouseEvent *e) {
    if (body().contains(e->position().toPoint()) || ((m_length->isModified()) && !m_length->read())) return Popup::mousePressEvent(e);
    apply();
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

ProTab::ProTab(SidePanel &right, Settings &settings, QObject *parent) : Board(settings, QStringLiteral("videoOpen"), [&right] {
    auto *w = new QWidget;
    w->setObjectName(QStringLiteral("clips"));
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    w->hide();
    static_cast<QVBoxLayout *>(right.page(Tab::Decor)->layout())->addWidget(w, 1);
    return w;
}(), parent) {
    m_usual = {QStringLiteral("place")};
    buildRight();
}

bool ProTab::frames() const { return optionOn(m_settings, "timeInFrames"); }

std::int64_t ProTab::at() const { return core::Grid(m_project).snap(m_at); }

std::optional<double> ProTab::same(const core::Project &p, const std::function<double(const core::Clip &)> &get) const {
    std::optional<double> r;
    for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id)) { const double x = get(*c); if (r && std::abs(*r - x) > 1e-9) return {}; r = x; }
    return r;
}

void ProTab::show(const core::Project &p, const core::Picked &picked, std::int64_t time) {
    m_project = p;
    m_picked = picked;
    m_at = time;
    std::vector<std::pair<std::int64_t, core::Id>> order;
    for (const core::Id &id : picked) if (const auto c = p.get<core::Clip>(id)) if (const auto t = p.get<core::Track>(c->track); t && t->type == int(core::TrackType::Video) && isVideo(p, *c)) order.push_back({c->start, c->id});
    std::sort(order.begin(), order.end());
    m_clips.clear();
    for (const auto &x : order) m_clips.push_back(x.second);
    // Картинки — когда не выбрано видео
    order.clear();
    if (pictures && m_clips.empty()) for (const core::Id &id : picked) if (const auto c = p.get<core::Clip>(id)) if (const auto t = p.get<core::Track>(c->track); t && t->type == int(core::TrackType::Image)) order.push_back({c->start, c->id});
    std::sort(order.begin(), order.end());
    m_images.clear();
    for (const auto &x : order) m_images.push_back(x.second);
    const Shown now = m_images.empty() ? Shown::Videos : Shown::Pictures;
    if (now != m_shown) {                                      // страница одна на всех
        if (m_shown == Shown::Pictures) pictures->leave();
        m_shown = now;
        m_built.clear();
        if (now != Shown::Videos) { m_fill.clear(); board::clear(m_right->layout()); m_body = nullptr; m_title.clear(); }
    }
    if (now == Shown::Pictures) pictures->showPictures(p, m_images);
    else if (signature() != m_built) buildRight();
    else fill();
}

void ProTab::setTime(std::int64_t time) {
    if (time == m_at) return;
    m_at = time;
    if (onPictures()) pictures->timeMoved(); else fill();
}

void ProTab::refresh() { if (onPictures()) pictures->refresh(); else fill(); }

bool ProTab::points() const {
    for (const QJsonValue &x : opened()) if (x.toString() == u"points") return true;
    return PointsBox::count(m_project, m_clips) > 0;
}

std::string ProTab::signature() const {
    std::string s = std::to_string(m_picked.size()) + (m_picked.empty() ? std::string() : m_picked.begin()->text());
    for (const core::Id &id : m_clips) if (const auto c = m_project.get<core::Clip>(id)) s += "|" + id.text() + c->media.text() + (m_project.get<core::Media>(c->media) ? m_project.get<core::Media>(c->media)->name : std::string()) + (locked(m_project, *c) ? "L" : "l");
    if (m_clips.size() == 1) if (const auto c = m_project.get<core::Clip>(m_clips.front())) for (const core::Effect &e : c->effects) s += "/" + std::to_string(e.id) + (e.on ? "+" : "-") + e.file;
    for (const QJsonValue &v : opened()) s += "o" + v.toString().toStdString();
    return s + (points() ? "*" : "");
}

KeyButton *ProTab::keyButton(const QString &name, const std::string &row) {
    auto *b = new KeyButton(name);
    connect(b, &QAbstractButton::clicked, this, [this, b, row, name] {
        const bool put = b->mark() != core::KeyMark::Here;
        const core::Grid g(m_project);
        bool on = false;
        for (const core::Id &id : m_clips) if (const auto c = m_project.get<core::Clip>(id)) on = on || (at() >= c->start && at() < c->start + c->length);
        if (!on) { if (say) say(tx("pro.key.away"), tx("pro.key.away.text")); return; }
        edit(put ? "step.key" : "step.key.drop", [&](core::Project &p) { for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id); c && (core::keyMark(p, *c, row, at()) != core::KeyMark::Here) == put) core::toggleKey(p, id, row, at()); });
    });
    m_fill.push_back([this, b, row] {
        std::size_t here = 0, none = 0;
        for (const core::Id &id : m_clips) if (const auto c = m_project.get<core::Clip>(id)) { const auto m = core::keyMark(m_project, *c, row, at()); here += m == core::KeyMark::Here; none += m == core::KeyMark::None; }
        b->setMark(here == m_clips.size() ? core::KeyMark::Here : none == m_clips.size() ? core::KeyMark::None : core::KeyMark::Elsewhere);
    });
    return b;
}

void ProTab::setting(QBoxLayout *v, const QString &name, const Range &r, const char *title, const Part &part) {
    QHBoxLayout *h = amount(v, name, r, title,
        [this, part, r](const core::Project &p) { return same(p, [&](const core::Clip &c) { const auto x = core::valueNow(c, part.row, at()); const double k = std::pow(10., r.decimals); return std::size_t(part.n) < x.n.size() ? std::round(x.n[std::size_t(part.n)] * part.k * k) / k : 0.; }); },
        [this, part](core::Project &p, double x) {
            for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id)) {
                core::Value now = core::valueNow(*c, part.row, at());
                if (std::size_t(part.n) >= now.n.size()) continue;
                now.n[std::size_t(part.n)] = part.bound ? part.bound(*c, x / part.k) : x / part.k;
                core::changePlace(p, id, part.row, now, at(), recording());
            }
        }, 50);
    if (points()) h->addWidget(keyButton(name, part.row));
}

void ProTab::place(QBoxLayout *v) {
    const auto fit = [this](const core::Project &p) -> std::optional<double> {
        return same(p, [&](const core::Clip &c) { const double k = shape ? shape(c.media) : 0; return double(int(core::fitOf(*p.settings(), core::placementAt(c, at()), k > 0 ? k : 1e-3))); });
    };
    QBoxLayout *in = section(v, QStringLiteral("place"), tx("pro.place"), [this, fit](const core::Project &p) {
        const auto f = fit(p);
        if (f && *f != double(int(core::Fit::Own))) return tx(*f == double(int(core::Fit::Whole)) ? "pro.whole.s" : "pro.fill.s");
        const auto size = same(p, [this](const core::Clip &c) { return std::round(core::placementAt(c, at()).size * 100); });
        return size ? QString::number(*size) + QStringLiteral(" %") : QStringLiteral("—");
    });
    if (!in) return;
    auto *h = line(in, tx("pro.fit"));
    auto *box = new Segmented(tx("pro.fit"), {tx("pro.whole"), tx("pro.fill")});
    h->addWidget(box, 1);
    box->onChange = [this](int i) {
        edit("step.video.place", [&](core::Project &p) { for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id)) core::changeFit(p, id, i ? core::Fit::Fill : core::Fit::Whole, shape ? shape(c->media) : 0, at(), recording()); });
        fill();
    };
    m_fill.push_back([this, box, fit] {
        bool known = true;
        for (const core::Id &id : m_clips) if (const auto c = m_project.get<core::Clip>(id)) known = known && shape && shape(c->media) > 0;
        const auto f = fit(m_project);
        box->setItemEnabled(1, known);                     // размер картинки ещё читается
        box->setCurrentQuiet(f && *f != double(int(core::Fit::Own)) ? int(*f) : -1);
    });
    const auto whole = [](double a, double b) { return [a, b](double k) { return std::round(a + k * (b - a)); }; };
    const auto part = [](double a, double b) { return [a, b](double x) { return (x - a) / (b - a); }; };
    setting(in, tx("pro.size"), {1, 1000, 1, 1, tx("unit.percent"), part(10, 300), whole(10, 300)}, "step.video.size", {"size", 0, 100, {}});
    setting(in, tx("pro.turn"), {-180, 180, 1, 1, QStringLiteral("°"), {}, whole(-180, 180)}, "step.video.turn", {"turn", 0, 1, {}});
    // Ползунок — от края до края кадра, дальше — числом
    const auto size = m_project.settings();
    const double unit = 540. / std::min(size->width, size->height), wide = size->width * unit, high = size->height * unit;
    setting(in, tx("pro.x"), {-6000, 6000, 1, 1, {}, part(-wide, wide), whole(-wide, wide)}, "step.video.place", {"place", 0, 1, {}});
    setting(in, tx("pro.y"), {-6000, 6000, 1, 1, {}, part(-high, high), whole(-high, high)}, "step.video.place", {"place", 1, 1, {}});
    setting(in, tx("pro.opacity"), {0, 100, 1, 1, tx("unit.percent"), {}, whole(0, 100)}, "step.video.opacity", {"opacity", 0, 100, {}});
}

void ProTab::crop(QBoxLayout *v) {
    using P = core::Placement;
    QBoxLayout *in = section(v, QStringLiteral("crop"), tx("pro.crop"), [this](const core::Project &p) {
        bool any = false;
        for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id)) { const P x = core::placementAt(*c, at()); any = any || x.left > 0 || x.right > 0 || x.top > 0 || x.bottom > 0; }
        return tx(any ? "sound.yes" : "sound.no");
    });
    if (!in) return;
    // Противоположные вместе — не больше 99 %
    const auto side = [&](const char *name, const char *what, double P::*other) {
        setting(in, tx(name), {0, 100, 1, 1, {}, {}, [](double k) { return std::round(k * 100); }}, "step.video.crop",
                {what, 0, 100, [this, other](const core::Clip &c, double x) { return std::min(x, .99 - core::placementAt(c, at()).*other); }});
    };
    side("pro.left", "left", &P::right);
    side("pro.right.side", "right", &P::left);
    side("pro.top", "top", &P::bottom);
    side("pro.bottom", "bottom", &P::top);
}

void ProTab::speed(QBoxLayout *v) {
    const auto rate = [this](const core::Project &p) { return same(p, [](const core::Clip &c) { return double(c.speedNum) / double(c.speedDen); }); };
    const auto back = [this](const core::Project &p) { return same(p, [](const core::Clip &c) { return double(c.reversed); }); };
    QBoxLayout *in = section(v, QStringLiteral("speed"), tx("pro.speed"), [rate, back](const core::Project &p) {
        const auto s = rate(p), b = back(p);
        return s && b ? *s == 1 && *b == 0 ? tx("pro.speed.usual") : *b > 0 ? tx("pro.speed.back").arg(times(*s)) : times(*s) : QStringLiteral("—");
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
        const auto c = m_clips.empty() ? nullptr : m_project.get<core::Clip>(m_clips.front());
        if (!c) return;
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
        for (const core::Id &id : m_clips) if (const auto k = m_project.get<core::Clip>(id); k && core::isCompound(m_project, *k)) sound = sound || core::soundInside(m_project, k->media);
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

namespace {
constexpr const char *kFxNames[] = {"vfx.color", "vfx.cube", "vfx.sharpen", "vfx.blur", "vfx.grain", "vfx.edges", "vfx.key", "vfx.mirror"};
constexpr const char *kFxNotes[] = {"vfx.color.note", "vfx.cube.note", "vfx.sharpen.note", "vfx.blur.note", "vfx.grain.note", "vfx.edges.note", "vfx.key.note", "vfx.mirror.note"};
// Подписи настроек, по порядку core::effectKind
const char *fxLabel(core::EffectType t, std::size_t i) {
    using T = core::EffectType;
    static const std::map<T, std::vector<const char *>> all{{T::Color, {"vfx.brightness", "vfx.contrast", "vfx.saturation", "vfx.warmth", "vfx.shadows", "vfx.highlights"}}, {T::Cube, {"vfx.amount"}}, {T::Sharpen, {"vfx.amount"}}, {T::Blur, {"vfx.amount"}},
        {T::Grain, {"vfx.amount", "vfx.size"}}, {T::Edges, {"vfx.amount", "vfx.size", "vfx.soft"}}, {T::Key, {"vfx.reach", "vfx.soft.edge", "vfx.spill"}}, {T::Mirror, {"vfx.how"}}};
    return all.at(t)[i];
}
}  // namespace

QString keyName(const core::Cue &, const std::string &row) {
    if (const int n = core::strokeOfName(row); n > 1) return keyName(core::Cue{}, "outline" + row.substr(row.find('.'))) + QStringLiteral(" %1").arg(n + 1);
    static const std::map<std::string, const char *> own{{"face", "look.font"}, {"color", "color.text"}, {"size", "look.size"}, {"bold", "look.bold"}, {"italic", "look.italic"}, {"column", "look.column"}, {"high", "key.high"}, {"wide", "key.wide"}, {"letters", "look.between"}, {"lines", "key.lines"},
        {"outline.on", "look.outline"}, {"outline.width", "key.outline.width"}, {"outline.color", "color.outline"}, {"second.on", "look.second"}, {"second.width", "key.second.width"}, {"second.color", "color.second"},
        {"shadow", "look.shadow"}, {"shadowShift", "key.shadow.shift"}, {"shadowBlur", "key.shadow.blur"}, {"shadowColor", "color.shadow"}, {"shadowAngle", "key.shadow.angle"}, {"shadowSpread", "key.shadow.spread"}, {"outline.place", "key.outline.place"}, {"second.place", "key.second.place"},
        {"box", "look.back"}, {"boxOpacity", "key.box.opacity"}, {"boxPad", "key.box.pad"}, {"boxRadius", "key.box.radius"}, {"boxColor", "color.back"},
        {"glow", "look.glow"}, {"glowPower", "key.glow.power"}, {"glowWidth", "key.glow.width"}, {"glowColor", "color.glow"}, {"glowSpread", "key.glow.spread"},
        {"place", "look.place"}, {"turn", "pro.turn"}, {"opacity", "pro.opacity"}, {"corners", "step.form.corners"}, {"mesh", "step.form.mesh"}, {"bend", "look.bend"}, {"bendPower", "key.bend.power"}, {"bendUpright", "key.bend.upright"},
        {"blend", "look.blend"}, {"wear", "look.wear"}, {"wearSeed", "key.wear.seed"},
        {"innerGlow", "look.inner.glow"}, {"innerGlowPower", "key.inner.glow.power"}, {"innerGlowWidth", "key.inner.glow.width"}, {"innerGlowColor", "color.inner.glow"}, {"innerGlowChoke", "key.inner.glow.choke"}, {"innerGlowCenter", "key.inner.glow.source"},
        {"innerShadow", "look.inner.shadow"}, {"innerShadowShift", "key.inner.shadow.shift"}, {"innerShadowBlur", "key.inner.shadow.blur"}, {"innerShadowColor", "color.inner.shadow"}, {"innerShadowChoke", "key.inner.shadow.choke"}, {"innerShadowOwn", "key.inner.shadow.from"}, {"innerShadowAngle", "key.inner.shadow.angle"},
        {"bevel", "look.bevel"}, {"bevelSize", "key.bevel.size"}, {"bevelDepth", "key.bevel.depth"}, {"bevelSoft", "key.bevel.soft"}, {"bevelHigh", "look.high.light"}, {"bevelDown", "key.bevel.direction"}, {"bevelLight", "color.bevel.light"}, {"bevelDark", "color.bevel.dark"},
        {"volume", "look.volume"}, {"volumeDepth", "key.volume.depth"}, {"volumeColor", "color.volume"}, {"light", "look.light"}};
    if (const auto i = own.find(row); i != own.end()) return tx(i->second);
    static const std::map<std::string, const char *> parts{{"on", "key.grad.on"}, {"kind", "grad.kind"}, {"angle", "grad.angle"}, {"scale", "grad.scale"}, {"reversed", "grad.back"}};
    for (const auto &[head, name] : {std::pair("outline.gradient.", "grad.outline"), {"second.gradient.", "grad.second"}, {"gradient.", "grad.letters"}}) if (row.starts_with(head)) {
        const auto i = parts.find(row.substr(std::string_view(head).size()));
        return i == parts.end() ? tx(name) : tx(name) + QStringLiteral(": ") + tx(i->second);          // точки — сам градиент
    }
    return QString::fromStdString(row);
}

QString keyName(const core::Mask &, const std::string &row) {
    static const std::map<std::string, const char *> own{{"place", "look.place"}, {"size", "look.size"}, {"turn", "pro.turn"}, {"corners", "mask.corners"}, {"form", "clean.form"}};
    const auto i = own.find(row);
    return i == own.end() ? QString::fromStdString(row) : tx(i->second);
}

// Как называется настройка с ключами: «Размер», «Обрезка: слева», «Размытие: Сила»
QString keyName(const core::Clip &c, const std::string &row) {
    static const std::map<std::string, const char *> own{{"size", "pro.size"}, {"turn", "pro.turn"}, {"place", "look.place"}, {"opacity", "pro.opacity"}, {"left", "pro.crop.left"}, {"right", "pro.crop.right"}, {"top", "pro.crop.top"}, {"bottom", "pro.crop.bottom"}};
    if (const auto i = own.find(row); i != own.end()) return tx(i->second);
    if (core::isLook(row)) return keyName(core::Cue{}, row.substr(core::kLook.size()));
    int id;
    std::string set;
    if (core::splitRow(row, id, set)) for (const core::Effect &e : c.effects) if (e.id == id) {
        QString label = tx("vfx.tint");
        const auto &all = core::effectKind(e.type).settings;
        for (std::size_t i = 0; i < all.size(); ++i) if (set == all[i].name) label = tx(fxLabel(e.type, i));
        return tx(kFxNames[int(e.type)]) + QStringLiteral(": ") + label;
    }
    return QString::fromStdString(row);
}

namespace {
// Заголовок эффекта: выключатель, имя, «…» у раскрытого и стрелка. За имя строку переставляют
class FxHead : public Control {
public:
    FxHead(const QString &name, bool on, bool open, bool locked) : m_switch(new Switch(name, this)), m_open(open), m_locked(locked) {
        setText(name);
        setAccessibleName(tx("vfx.fold").arg(name));
        setFixedHeight(30);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_switch->setChecked(on);
        m_switch->setGeometry(0, 7, 26, 16);
        if (!open) return;
        m_more = new Button(Button::Tool, {}, QStringLiteral("more"), this);
        m_more->setAccessibleName(tx("vfx.menu"));
        m_more->setToolTip(tx("vfx.menu"));
        m_more->setProperty("edits", true);
    }
    Switch *onOff() const { return m_switch; }
    Button *more() const { return m_more; }
    std::function<void(int by)> onDrag;                       // на сколько точек утащили
    std::function<void(int by)> onOver;                       // тащат; 0 — отпустили

protected:
    void resizeEvent(QResizeEvent *) override { if (m_more) m_more->setGeometry(width() - 22 - 24, 1, 24, 28); }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (m_by) { round(p, rect(), 5, QColor(0x3a, 0x3a, 0x3a)); innerLine(p, rect(), 4, 1.5, QColor(kAccent)); }
        theme::text(p, QRectF(34, 0, width() - 34 - 50, height()), Qt::AlignLeft | Qt::AlignVCenter, text(), inter(13, m_open ? 600 : 400), QColor(hot() ? kWhite : kText), true);
        p.translate(width() - 6.5, 15);
        if (m_open) p.rotate(180);
        drawIcon(p, QStringLiteral("dn"), QRectF(-6.5, -6.5, 13, 13), QColor(kGray));
        if (ring()) { p.resetTransform(); innerLine(p, rect(), 4, 1.5, QColor(kAccent)); }
    }
    void mousePressEvent(QMouseEvent *e) override { m_from = e->button() == Qt::LeftButton && !m_locked ? e->globalPosition().toPoint().y() : INT_MIN; Control::mousePressEvent(e); }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_from == INT_MIN || !(e->buttons() & Qt::LeftButton)) return Control::mouseMoveEvent(e);
        const int by = e->globalPosition().toPoint().y() - m_from;
        if (!m_by && std::abs(by) < 6) return;
        setDown(false);                                       // это уже не щелчок
        move(x(), y() + by - m_by);
        m_by = by;
        raise();
        update();
        if (onOver) onOver(by);
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        const int by = std::exchange(m_by, 0);
        m_from = INT_MIN;
        if (!by) return Control::mouseReleaseEvent(e);
        move(x(), y() - by);
        if (onOver) onOver(0);
        update();
        if (onDrag) onDrag(by);
    }

private:
    Switch *m_switch;
    Button *m_more = nullptr;
    const bool m_open, m_locked;
    int m_from = INT_MIN, m_by = 0;
};
}  // namespace

// ---------------------------------------------------------------- движение по точкам

PointsBox::PointsBox(QWidget *parent) : QWidget(parent) {
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    auto *how = new Label(tx("points.how"), 12.5, 400, kGray);
    how->setWrap(1.45);
    v->addWidget(how);
    auto *here = new Button(Button::Normal, tx("points.here"));
    here->setToolTip(tx("points.here.tip"));
    connect(here, &QAbstractButton::clicked, this, [] { if (links.here) links.here(); });
    v->addWidget(here, 0, Qt::AlignLeft);
    m_each = new CheckBox(tx("points.each"));
    m_each->setToolTip(tx("points.each.tip"));
    connect(m_each, &QAbstractButton::clicked, this, [](bool on) { if (links.each) links.each(on); });
    v->addWidget(m_each, 0, Qt::AlignLeft);
    m_list = new QWidget;
    auto *l = new QVBoxLayout(m_list);
    l->setContentsMargins(0, 4, 0, 0);
    l->setSpacing(4);
    v->addWidget(m_list);
    m_list->hide();
}

namespace {
template <class F> void keyedOf(const core::Project &p, const core::Id &id, F f) {
    if (const auto c = p.get<core::Clip>(id)) return f(*c);
    if (const auto c = p.get<core::Cue>(id)) f(*c);
}
}  // namespace

int PointsBox::count(const core::Project &p, const std::vector<core::Id> &ids) {
    int n = 0;
    for (const core::Id &id : ids) keyedOf(p, id, [&](const auto &c) { n += int(c.keys.frames().size()); });
    return n;
}

void PointsBox::show(const core::Project &p, const std::vector<core::Id> &ids) {
    { const QSignalBlocker quiet(m_each); m_each->setChecked(links.eachOn && links.eachOn()); }
    std::vector<std::pair<std::string, int>> seen;
    QStringList names;
    const core::Id owner = ids.size() == 1 ? ids.front() : core::Id();
    if (owner) keyedOf(p, owner, [&](const auto &c) { for (const core::KeyedSetting &k : core::keyedSettings(c)) { seen.push_back({k.name, k.count}); names << keyName(c, k.name); } });
    if (seen != m_seen || !(owner == m_owner)) {
        m_seen = seen;
        m_owner = owner;
        m_rows.clear();
        auto *l = m_list->layout();
        board::clear(l);
        for (std::size_t i = 0; i < seen.size(); ++i) {
            auto *row = new FrameRow(QStringLiteral("key"), names[int(i)], owner, QString::number(seen[i].second));
            row->setToolTip(tx("points.row.tip"));
            connect(row, &QAbstractButton::clicked, this, [owner, name = seen[i].first] { if (links.curve) links.curve(owner, name); });
            l->addWidget(row);
            m_rows << row;
        }
        m_list->setVisible(!seen.empty());
    }
    const std::string open = links.curveOf && owner ? links.curveOf(owner) : std::string();
    for (int i = 0; i < m_rows.size(); ++i) m_rows[i]->setPicked(!open.empty() && m_seen[std::size_t(i)].first == open);
}

void ProTab::changeFx(const char *title, const std::function<void(core::Clip &)> &f) {
    edit(title, [&](core::Project &p) { if (const auto c = p.get<core::Clip>(m_clips.front())) { core::Clip n = *c; f(n); p.put(n); } });
}

void ProTab::effects(QBoxLayout *v) {
    const core::Id id = m_clips.front();
    QBoxLayout *in = section(v, QStringLiteral("effects"), tx("pro.effects"), [id](const core::Project &p) { const auto c = p.get<core::Clip>(id); return c && !c->effects.empty() ? QString::number(c->effects.size()) : tx("sound.no"); });
    if (!in) return;
    const auto c = m_project.get<core::Clip>(id);
    const int count = int(c->effects.size());
    for (int i = 0; i < count; ++i) effect(in, c->effects[std::size_t(i)], i, count);
    auto *add = new Button(Button::Link, tx("fx.add"), QStringLiteral("plus"));
    add->setIconSize(15);
    add->setPadding(0, 4);
    add->setProperty("edits", true);
    const bool full = count >= core::kMostEffects;
    add->setEnabled(!full);
    if (full) add->setToolTip(tx("vfx.full"));
    connect(add, &QAbstractButton::clicked, this, [this, add] { addMenu(add); });
    in->addWidget(add, 0, Qt::AlignLeft);
}

void ProTab::addMenu(QWidget *under) {
    QList<MenuItem> l;
    const auto put = [this](core::EffectType t, const core::Id &file, const std::optional<core::Media> &media) {
        int id = 0;
        edit("step.fx.add", [&](core::Project &p) {
            if (media && !p.get<core::Media>(media->id)) p.put(*media);
            core::Clip c = *p.get<core::Clip>(m_clips.front());
            if (!(id = core::addEffect(c, t, file))) return;
            m_openFx.insert({c.id, id});
            p.put(c);
        });
    };
    for (int k = 0; k < core::kEffectTypes; ++k) {
        MenuItem m;
        m.text = tx(kFxNames[k]);
        m.right = tx(kFxNotes[k]);
        const auto t = core::EffectType(k);
        if (t != core::EffectType::Cube) m.run = [put, t] { put(t, {}, {}); };
        else m.run = [this, put] { if (onCube && !(refuse && refuse())) onCube([this, put, id = m_clips.front()](const core::Media &f) { if (m_clips.size() == 1 && m_clips.front() == id) put(core::EffectType::Cube, f.id, f); }); };
        l << m;
    }
    if (m_copied) {
        MenuItem m;
        m.text = tx("vfx.paste");
        m.right = tx(kFxNames[int(m_copied->effect.type)]);
        m.run = [this] { changeFx("step.fx.add", [this](core::Clip &c) { if (const int id = core::pasteEffect(c, *m_copied)) m_openFx.insert({c.id, id}); }); };
        l << MenuItem::separator() << m;
    }
    auto *m = new Menu(m_right->window());
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->setMinWidth(330);
    m->set(l);
    const QPoint at = under->mapToGlobal(QPoint(0, 0));
    m->popupAt(at + QPoint(0, under->height()), at.y());
}

void ProTab::effect(QBoxLayout *v, const core::Effect &e, int index, int count) {
    using T = core::EffectType;
    const core::Id clip = m_clips.front();
    const int id = e.id;
    const bool open = m_openFx.contains({clip, id});
    auto *head = new FxHead(tx(kFxNames[int(e.type)]), e.on, open, locked(m_project, *m_project.get<core::Clip>(clip)));
    head->setObjectName(QStringLiteral("fxHead"));
    v->addWidget(head);
    connect(head, &QAbstractButton::clicked, this, [this, id, open] { openEffect(id, !open); });
    connect(head->onOff(), &QAbstractButton::clicked, this, [this, id] { changeFx("step.fx.toggle", [id](core::Clip &c) { if (auto *x = core::effectOf(c, id)) x->on = !x->on; }); });
    const auto moveTo = [this, id](int to) { changeFx("step.fx.order", [id, to](core::Clip &c) { core::moveEffect(c, id, to); }); };
    // Синяя черта — куда эффект встанет, если отпустить сейчас
    head->onOver = [this, head, index](int by) {
        if (!by) { delete m_dropLine; return; }
        QList<QWidget *> others;
        for (QWidget *o : m_body->findChildren<QWidget *>(QStringLiteral("fxHead"))) if (o != head) others << o;
        const auto top = [this](const QWidget *o) { return o->mapTo(m_body, QPoint(0, 0)).y(); };
        std::sort(others.begin(), others.end(), [&](const QWidget *a, const QWidget *b) { return top(a) < top(b); });
        const int y = top(head) + head->height() / 2;          // заголовок уже сдвинут за мышью
        int to = 0;
        for (const QWidget *o : others) if (top(o) + o->height() / 2 < y) ++to;
        if (to == index) { delete m_dropLine; return; }
        if (!m_dropLine) {
            m_dropLine = new QWidget(m_body);
            m_dropLine->setAttribute(Qt::WA_TransparentForMouseEvents);
            m_dropLine->setAutoFillBackground(true);
            QPalette c;
            c.setColor(QPalette::Window, QColor(kAccent));
            m_dropLine->setPalette(c);
        }
        const int at = to < others.size() ? top(others[to]) - 3 : top(others.last()) + others.last()->height() + 1;
        m_dropLine->setGeometry(head->mapTo(m_body, QPoint(0, 0)).x(), at, head->width(), 2);
        m_dropLine->show();
        m_dropLine->raise();
    };
    head->onDrag = [this, head, moveTo, index](int by) {
        // Встаёт туда, сколько чужих заголовков прошла его середина
        int to = 0;
        const int y = head->mapTo(m_body, QPoint(0, head->height() / 2)).y() + by;
        for (QWidget *o : m_body->findChildren<QWidget *>(QStringLiteral("fxHead"))) if (o != head && o->mapTo(m_body, QPoint(0, o->height() / 2)).y() < y) ++to;
        if (to != index) moveTo(to);
    };
    if (!open) return;
    connect(head->more(), &QAbstractButton::clicked, this, [this, head, id, index, count, moveTo] {
        QList<MenuItem> l;
        const auto item = [&](const char *text, std::function<void()> run, bool on = true) { MenuItem m; m.text = tx(text); m.enabled = on; m.run = std::move(run); l << m; };
        item("vfx.up", [moveTo, index] { moveTo(index - 1); }, index > 0);
        item("vfx.down", [moveTo, index] { moveTo(index + 1); }, index + 1 < count);
        item("vfx.copy", [this, id] { if (const auto c = m_project.get<core::Clip>(m_clips.front())) m_copied = core::copyEffect(*c, id); });
        item("vfx.reset", [this, id] { changeFx("step.fx.set", [id](core::Clip &c) { core::resetEffect(c, id); }); });
        item("fx.drop", [this, id] { changeFx("step.fx.drop", [id](core::Clip &c) { core::dropEffect(c, id); }); });
        auto *m = new Menu(m_right->window());
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->set(l);
        const QPoint at = head->more()->mapToGlobal(QPoint(0, 0));
        m->popupAt(at + QPoint(0, head->more()->height()), at.y());
    });
    const auto now = [this, clip, id] { const auto c = m_project.get<core::Clip>(clip); if (c) for (const core::Effect &x : c->effects) if (x.id == id) return x; return core::Effect{}; };
    if (e.type == T::Cube) {
        auto *h = line(v, tx("vfx.file"));
        QStringList names;
        std::vector<core::Id> files;
        m_project.each<core::Media>([&](const core::Media &m) { if (m.type == int(core::MediaType::Cube)) { files.push_back(m.id); names << QString::fromStdString(m.path).section(u'/', -1).section(u'\\', -1); } });
        int at = -1;
        for (std::size_t i = 0; i < files.size(); ++i) if (files[i].text() == e.file) at = int(i);
        auto *box = new ComboBox(tx("vfx.file"), names, at);
        h->addWidget(box, 1);
        auto *room = new QWidget;                             // под ромбом: у файла ключей нет
        room->setFixedSize(14, 28);
        h->addWidget(room);
        const auto use = [this, id](const core::Id &file, const std::optional<core::Media> &media) {
            edit("step.fx.set", [&](core::Project &p) { if (media && !p.get<core::Media>(media->id)) p.put(*media); core::Clip c = *p.get<core::Clip>(m_clips.front()); if (auto *x = core::effectOf(c, id)) x->file = file.text(); p.put(c); });
        };
        box->onChange = [use, files](int i) { if (i >= 0 && i < int(files.size())) use(files[std::size_t(i)], {}); };
        box->more = [this, use, clip] {
            MenuItem m;
            m.text = tx("vfx.file.other");
            m.run = [this, use, clip] { if (onCube && !(refuse && refuse())) onCube([this, use, clip](const core::Media &f) { if (m_clips.size() == 1 && m_clips.front() == clip) use(f.id, f); }); };
            return QList<MenuItem>{m};
        };
        auto *gone = new Label(tx("vfx.file.lost"), 12.5, 400, 0xffff8a80);
        gone->setObjectName(QStringLiteral("cubeLost"));
        v->addWidget(gone);
        m_fill.push_back([this, gone, now] { gone->setVisible(lost && lost(core::Id::parse(now().file))); });
    }
    if (e.type == T::Key) {
        const std::string row = core::effectRow(id, "color");
        auto *h = line(v, tx("vfx.tint"));
        auto *color = new ColorButton(tx("vfx.tint"), QColor());
        color->setProperty("edits", true);
        connect(color, &QAbstractButton::clicked, this, [this, color, clip, row] {
            if (refuse && refuse()) return;
            const auto c = m_project.get<core::Clip>(clip);
            const auto x = c ? core::valueNow(*c, row, at()) : core::Value();
            if (x.n.size() != 3) return;
            auto *pick = new ColorPopup(color->window(), m_settings, QColor(qBound(0, qRound(x.n[0]), 255), qBound(0, qRound(x.n[1]), 255), qBound(0, qRound(x.n[2]), 255)).name());
            pick->onLive = [this, clip, row](const QString &s) {
                const QColor q(s.left(7));
                if (q.isValid()) live([&](core::Project &p) { core::changePlace(p, clip, row, {{double(q.red()), double(q.green()), double(q.blue())}, {}}, at(), recording()); });
            };
            pick->onDone = [this, clip, row](const QString &s) {
                const QColor q(s.left(7));
                if (q.isValid()) edit("step.fx.set", [&](core::Project &p) { core::changePlace(p, clip, row, {{double(q.red()), double(q.green()), double(q.blue())}, {}}, at(), recording()); });
            };
            pick->openAt(color);
        });
        h->addWidget(color);
        auto *take = new Button(Button::Normal, tx("vfx.take"));
        take->setFill(QColor(kButton));
        take->setProperty("edits", true);
        take->setPadding(6, 6);
        take->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        take->setMinimumWidth(60);
        connect(take, &QAbstractButton::clicked, this, [this, clip, id] { if (onPickColor && !(refuse && refuse())) onPickColor(clip, id); });
        h->addWidget(take);
        h->addStretch();
        h->addWidget(keyButton(tx("vfx.tint"), row));
        m_fill.push_back([this, color, clip, row] { if (const auto c = m_project.get<core::Clip>(clip)) if (const auto x = core::valueNow(*c, row, at()); x.n.size() == 3) color->setColor(QColor(qRound(x.n[0]), qRound(x.n[1]), qRound(x.n[2]))); });
    }
    if (e.type == T::Mirror) {
        auto *h = line(v, tx("vfx.how"));
        auto *box = new Segmented(tx("vfx.how"), {tx("vfx.aside"), tx("vfx.upside")}, 0);
        h->addWidget(box, 1);
        box->onChange = [this, id](int i) { changeFx("step.fx.set", [id, i](core::Clip &c) { if (auto *x = core::effectOf(c, id)) x->v[0] = i; }); };
        m_fill.push_back([box, now] { box->setCurrentQuiet(now().v[0] > .5); });
        return;
    }
    const auto &all = core::effectKind(e.type).settings;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const core::EffectSetting &s = all[i];
        const bool grain = e.type == T::Grain && i == 1, blur = e.type == T::Blur, color = e.type == T::Color;
        const double top = blur ? 100 : s.max;                 // «Размытие»: ползунок до 100, дальше — числом
        Range r{s.min, s.max, grain ? .1 : 1, 1, grain || blur || color ? QString() : tx("unit.percent"), [a = s.min, top](double x) { return (x - a) / (top - a); },
                [a = s.min, top, grain](double k) { const double x = a + k * (top - a); return grain ? std::round(x * 10) / 10 : std::round(x); }};
        r.plus = color;
        setting(v, tx(fxLabel(e.type, i)), r, "step.fx.set", {core::effectRow(id, s.name), 0, 1, {}});
    }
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
    if (!m_clips.empty()) {
        const auto first = m_project.get<core::Clip>(m_clips.front());
        const auto media = m_project.get<core::Media>(first->media);
        const bool one = m_clips.size() == 1;
        bool closed = false;
        for (const core::Id &id : m_clips) closed = closed || locked(m_project, *m_project.get<core::Clip>(id));
        const bool comp = one && media && core::isCompound(*media);
        m_title = comp ? QString::fromStdString(media->name) : one ? QString::fromStdString(media ? media->path : std::string()).section(u'/', -1).section(u'\\', -1) : tx("pro.many").arg(m_clips.size());
        auto *h = new QHBoxLayout;
        h->setSpacing(8);
        auto *title = new Label(m_title, 13, 600);
        title->setFixedHeight(28);
        title->setElide(true);
        title->setToolTip(m_title);
        h->addWidget(title, 1);
        if (one) {
            auto *b = new Button(Button::Link, tx(comp ? "comp.open" : "pro.replace"));
            b->setPadding(0, 0);
            b->setEnabled(comp || !closed);
            if (comp) connect(b, &QAbstractButton::clicked, this, [this] { if (onCompound) onCompound(m_clips.front()); });
            else connect(b, &QAbstractButton::clicked, this, [this] { if (onReplace && !(refuse && refuse())) onReplace(m_clips.front()); });
            h->addWidget(b);
        }
        v->addLayout(h);
        v->addSpacing(4 - 6);
        // Разделы идут вплотную, между ними только черта
        auto *all = new QVBoxLayout;
        all->setSpacing(0);
        v->addLayout(all);
        place(all);
        speed(all);
        crop(all);
        if (one) effects(all);
        else {
            auto *l = new Label(tx("pro.effects.one"), 12.5, 400, kGray);
            l->setWrap(1.45);
            all->addWidget(new board::Rule(0));
            all->addSpacing(8);
            all->addWidget(l);
        }
        if (QBoxLayout *in = section(all, QStringLiteral("points"), tx("points"), [this](const core::Project &p) { const int n = PointsBox::count(p, m_clips); return n ? QString::number(n) : tx("sound.no"); })) {
            auto *box = new PointsBox;
            in->addWidget(box);
            m_fill.push_back([this, box] { box->show(m_project, m_clips); });
        }
        v->addStretch();
        if (closed) m_fill.push_back([this] {
            for (QWidget *w : m_body->findChildren<QWidget *>()) if (dynamic_cast<Slider *>(w) || dynamic_cast<TextField *>(w) || dynamic_cast<Segmented *>(w) || dynamic_cast<CheckBox *>(w) || dynamic_cast<KeyButton *>(w) || dynamic_cast<Switch *>(w) || dynamic_cast<ColorButton *>(w) || dynamic_cast<ComboBox *>(w) || w->property("edits").toBool()) w->setEnabled(false);
        });
    }
    page->addWidget(m_body, 1);
    m_built = signature();
    fill();
}
