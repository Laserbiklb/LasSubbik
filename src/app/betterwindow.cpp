#include "betterwindow.h"
#include "popup.h"
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>
#include <cmath>

using namespace theme;

namespace {
constexpr int kOneWide = 356, kManyWide = 606, kPad = 12, kInner = 332, kList = 232, kGap = 18, kRow = 50, kRows = 7;       // kRows — столько голосов видно, дальше список прокручивается
const QString kSets = QStringLiteral("betterSets");
const char *const kStyleIds[] = {"better.clean", "better.announcer", "better.dub", "better.podcast", "better.narrator", "better.trailer"};
const char *const kStyleHints[] = {"better.clean.hint", "better.announcer.hint", "better.dub.hint", "better.podcast.hint", "better.narrator.hint", "better.trailer.hint"};
QJsonObject toJson(const core::BetterUse &u) { return {{"style", QString::fromLatin1(core::styleName(u.style))}, {"strength", u.strength}, {"clean", u.clean}, {"tone", u.tone}, {"density", u.density}, {"ess", u.ess}, {"loudness", u.loudness}}; }
void fromJson(core::BetterUse &u, const QJsonObject &o) {
    for (int k = 0; k < core::kStyles; ++k) if (o["style"].toString() == QLatin1String(core::styleName(core::Style(k)))) u.style = core::Style(k);
    u.strength = qBound(0, o["strength"].toInt(70), 150);
    u.clean = qBound(0, o["clean"].toInt(80), 100);
    u.tone = qBound(0, o["tone"].toInt(100), 100);
    u.density = qBound(0, o["density"].toInt(100), 100);
    u.ess = qBound(0, o["ess"].toInt(100), 100);
    u.loudness = qBound(0, o["loudness"].toInt(100), 100);
}
bool plainParts(const core::BetterUse &u) { return u.clean == 80 && u.tone == 100 && u.density == 100 && u.ess == 100 && u.loudness == 100; }
}  // namespace

QString styleWords(core::Style s) { return tx(kStyleIds[int(s)]); }
QString betterWords(const core::BetterUse &u) { return !u.own.empty() ? QString::fromStdString(u.own) : plainParts(u) ? styleWords(u.style) : tx("voice.changed").arg(styleWords(u.style)); }
QString mannerWords(core::Manner m) { return tx(m == core::Manner::Whisper ? "manner.whisper" : m == core::Manner::Shout ? "manner.shout" : "manner.usual"); }

// Вариант: имя и пояснение под ним
class BetterWindow::StyleTile : public Control {
public:
    explicit StyleTile(QWidget *parent) : Control(parent) {}
    void set(const QString &name, const QString &hint) { m_hint = hint; setText(name); setAccessibleName(name); update(); }
    void setOn(bool on) { m_on = on; update(); }
    bool on() const { return m_on; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled()) p.setOpacity(kDisabled);
        round(p, rect(), 6, m_on ? QColor(0x1f, 0x33, 0x54) : QColor(down() ? kButtonDown : hot() ? kButtonHover : 0xff3a3a3a));
        if (m_on || ring()) innerLine(p, rect(), 6, 1.5, QColor(kAccent));
        const auto line = [&](const QString &s, qreal px, int weight, const QColor &c, int y) {
            while (px > 9 && textWidth(s, inter(px, weight)) > width() - 6) px -= .25;
            theme::text(p, QRectF(3, y, width() - 6, 18), Qt::AlignCenter, s, inter(px, weight), c);
        };
        line(text(), 13, m_on ? 600 : 400, QColor(m_on ? kWhite : kText), 11);
        line(m_hint, 11.5, 400, m_on ? QColor(0xb3, 0xc6, 0xe8) : QColor(kGray), 30);
    }

private:
    QString m_hint;
    bool m_on = false;
};

BetterWindow::BetterWindow(QWidget *owner, Settings &settings, std::vector<Voice> voices, const core::BetterUse &all, const QString &what) : Dialog(owner, tx("sound.better"), voices.size() > 1 ? kManyWide : kOneWide), m_settings(settings), m_voices(std::move(voices)), m_all(all) {
    setAttribute(Qt::WA_DeleteOnClose);
    setSide(kPad);
    setMouseTracking(true);
    if (many()) m_now = -1;
    const auto label = [this](const char *id, qreal px = 13, int weight = 400, QRgb c = kText) { return new Label(id ? tx(id) : QString(), px, weight, c, this); };
    const auto link = [this](const char *id) { auto *b = new Button(Button::Link, id ? tx(id) : QString(), {}, this); b->setPadding(0, 0); return b; };
    m_what = label(nullptr, 13, 400, kGray);
    m_what->setText(what);
    m_what->setElide(true);
    m_ownText = label(nullptr, 13, 400, kGray);
    m_ownText->setElide(true);
    m_like = link("better.like");
    connect(m_like, &QAbstractButton::clicked, this, [this] { if (m_now >= 0) { m_voices[std::size_t(m_now)].own = false; m_voices[std::size_t(m_now)].touched = 0; } fill(); arrange(); if (onChange) onChange(); });
    m_title = label("better.fix", 13, 600);
    m_more = link("duck.more");
    connect(m_more, &QAbstractButton::clicked, this, [this] { m_open = !m_open; fill(); arrange(); });
    static const char *const names[kKinds] = {"better.noise", "better.echo", "better.hum", "better.clipped", "better.hiss", "better.clicks", "better.quiet", "better.breath"};
    for (int k = 0; k < kKinds; ++k) {
        Row &r = m_rows[std::size_t(k)];
        r.box = new CheckBox(tx(names[k]), this);
        r.amount = label(nullptr, 13, 400, kGray);
        r.amount->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(r.box, &QAbstractButton::clicked, this, [this, k](bool on) { toggle(Kind(k), on); });
    }
    m_breath = new ComboBox(tx("better.breath"), {tx("breath.softer"), tx("breath.cut"), tx("breath.keep")}, 0, this);
    m_breath->onChange = [this](int i) {
        if (m_now < 0 || !many()) { m_allTouched |= 1u << kKinds; for (Voice &v : m_voices) if (!v.own) v.touched &= ~(1u << kKinds); }
        else m_voices[std::size_t(m_now)].touched |= 1u << kKinds;
        change([i](core::BetterUse &u) { u.fix.how = core::Breath(i); }, true);
    };
    m_none = label(nullptr, 12, 400, kGray);
    m_none->setWrap(1.35);
    m_cleanerName = label("better.cleaner", 13, 400, kGray);
    m_cleaner = new ComboBox(tx("better.cleaner"), {tx("cleaner.light"), tx("cleaner.gentle"), tx("cleaner.strong")}, 0, this);
    m_cleaner->onChange = [this](int i) { change([i](core::BetterUse &u) { u.cleaner = core::Cleaner(i); }, true); arrange(); };
    const auto line = [&](const char *name, int core::BetterUse::*value, int most) {
        const QString words = tx(name);
        Line l{new Label(words, 13, 400, kGray, this), new Slider(words, 0, most, this), new NumberField(words, 100, 0, most, 0, this), value, most};
        l.field->setUnit(QStringLiteral("%"));
        connect(l.slider, &QSlider::valueChanged, this, [this, s = l.slider, value](int v) { change([&](core::BetterUse &u) { u.*value = v; }, true); });
        connect(l.slider, &QSlider::sliderReleased, this, [this] { if (onChange) onChange(); });
        l.field->onChange = [this, value](double v) { change([&](core::BetterUse &u) { u.*value = qRound(v); }, true); };
        return l;
    };
    m_lines << line("better.clean.part", &core::BetterUse::clean, 100) << line("better.tone", &core::BetterUse::tone, 100) << line("better.density", &core::BetterUse::density, 100) << line("better.ess", &core::BetterUse::ess, 100) << line("better.loudness", &core::BetterUse::loudness, 100);
    const Line s = line("sound.strength", &core::BetterUse::strength, 150);
    m_strengthName = s.name;
    m_strength = s.slider;
    m_strengthField = s.field;
    m_doTitle = label("better.style", 13, 600);
    m_advice = label(nullptr, 13, 400, kGray);
    m_advice->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    for (std::size_t i = 0; i < m_styles.size(); ++i) {
        m_styles[i] = new StyleTile(this);
        connect(m_styles[i], &QAbstractButton::clicked, this, [this, i] { applyStyle(core::Style(i), {}); });
    }
    m_dots = new Button(Button::Tool, {}, QStringLiteral("more"), this);
    m_dots->setAccessibleName(tx("better.other"));
    m_dots->setFill(QColor(0x3a, 0x3a, 0x3a));
    connect(m_dots, &QAbstractButton::clicked, this, [this] {
        auto *m = new Menu(m_dots);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->set(stylesMenu());
        m->setMinWidth(228);
        m->popupAt(m_dots->mapToGlobal(QPoint(m_dots->width() - 228, m_dots->height() + 2)), m_dots->mapToGlobal(QPoint(0, -2)).y());
    });
    m_modelText = label("better.model", 13);
    m_modelText->setWrap(1.45);
    m_modelSize = label(nullptr, 13, 400, kGray);
    m_load = new Button(Button::Normal, tx("better.download"), {}, this);
    connect(m_load, &QAbstractButton::clicked, this, [this] { if (onModel) onModel(); });
    m_note = label(nullptr, 12.5, 400, kGray);
    m_note->setWrap(1.45);
    m_lead = label(nullptr, 13, 600);
    m_percent = label(nullptr, 13, 400, kGray);
    m_percent->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_noStrength = label("better.nostrength", 12.5, 400, kGray);
    m_noStrength->setWrap(1.45);
    m_worse = label("better.worse", 12.5, 400, kGray);
    m_split = new Button(Button::Normal, tx("sound.split"), {}, this);
    connect(m_split, &QAbstractButton::clicked, this, [this] { if (onSplit) onSplit(); });
    m_play = new Button(Button::Tool, {}, QStringLiteral("play"), this);
    m_play->setAccessibleName(tx("scene.listen"));
    m_play->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_play->setIconSize(13);
    connect(m_play, &QAbstractButton::clicked, this, [this] { if (onPlay) onPlay(); });
    m_which = new Segmented(tx("scene.which"), {tx("scene.before"), tx("scene.after")}, 1, this);
    m_which->onChange = [this](int) { if (onHow) onHow(); };
    m_how = new ComboBox(tx("scene.how"), {tx("scene.only"), tx("scene.film")}, 1, this);
    m_how->onChange = [this](int) { if (onHow) onHow(); };
    m_hear = label("better.preparing", 12.5, 400, kGray);
    m_hear->hide();
    m_drop = link("better.drop");
    connect(m_drop, &QAbstractButton::clicked, this, [this] { if (onDrop) onDrop(); });
    m_apply = new Button(Button::Primary, tx(many() ? "better.apply.all" : "scene.apply"), {}, this);
    m_apply->setFontSize(13, 600);
    connect(m_apply, &QAbstractButton::clicked, this, [this] { if (onApply) onApply(); });
    fill();
    arrange();
}

// ---------------------------------------------------------------- что выбрано

core::BetterUse BetterWindow::useOf(std::size_t i) const {
    const Voice &v = m_voices[i];
    core::BetterUse u = v.use;
    if (!v.own) {
        const core::BetterUse &a = m_all;
        u.style = a.style; u.own = a.own; u.strength = a.strength; u.clean = a.clean; u.tone = a.tone; u.density = a.density; u.ess = a.ess; u.loudness = a.loudness; u.cleaner = a.cleaner;
        const unsigned mine = v.touched;
        const core::BetterFix usual = core::usualFix(v.use.found, a.style, v.seconds);
        // Галочки — свои у каждой записи: что нашлось. Тронутое рукой главнее, сначала у голоса, потом у всех
        const auto one = [&](Kind k, bool core::BetterFix::*m) { if (!(mine >> k & 1)) u.fix.*m = (m_allTouched >> k & 1) ? a.fix.*m && usual.*m : usual.*m; };
        one(Noise, &core::BetterFix::noise); one(Echo, &core::BetterFix::echo); one(Hum, &core::BetterFix::hum); one(Clipped, &core::BetterFix::clipped); one(Hiss, &core::BetterFix::hiss); one(Clicks, &core::BetterFix::clicks); one(Loud, &core::BetterFix::loud); one(Breathing, &core::BetterFix::breath);
        if (!(mine >> kKinds & 1)) u.fix.how = m_allTouched >> kKinds & 1 ? a.fix.how : usual.how;
    }
    if (!u.byHand) u.manner = u.style == core::Style::Dub ? v.use.found.manner : core::Manner::Usual;
    return u;
}
core::BetterUse BetterWindow::shown() const {
    if (m_now >= 0) return useOf(std::size_t(m_now));
    core::BetterUse u = m_all;
    u.fix = {};
    for (std::size_t i = 0; i < m_voices.size(); ++i) if (heard(m_voices[i])) {
        const core::BetterFix x = useOf(i).fix;
        u.fix.noise |= x.noise; u.fix.echo |= x.echo; u.fix.hum |= x.hum; u.fix.clipped |= x.clipped; u.fix.hiss |= x.hiss; u.fix.clicks |= x.clicks; u.fix.loud |= x.loud; u.fix.breath |= x.breath;
        u.fix.how = x.how;
    }
    return u;
}

void BetterWindow::change(const std::function<void(core::BetterUse &)> &f, bool done) {
    if (m_now < 0 || !many()) {
        f(m_all);
        for (Voice &v : m_voices) if (!v.own) f(v.use);
        if (!m_all.own.empty()) m_all.own.clear();
    } else {
        Voice &v = m_voices[std::size_t(m_now)];
        if (!v.own) { v.use = useOf(std::size_t(m_now)); v.own = true; }
        f(v.use);
        v.use.own.clear();
    }
    fill();
    if (done && onChange) onChange();
}

void BetterWindow::toggle(Kind k, bool on) {
    static constexpr bool core::BetterFix::*const all[kKinds] = {&core::BetterFix::noise, &core::BetterFix::echo, &core::BetterFix::hum, &core::BetterFix::clipped, &core::BetterFix::hiss, &core::BetterFix::clicks, &core::BetterFix::loud, &core::BetterFix::breath};
    if (m_now < 0) { m_all.fix.*all[k] = on; m_allTouched |= 1u << k; for (Voice &v : m_voices) if (!v.own) v.touched &= ~(1u << k); }
    else { Voice &v = m_voices[std::size_t(m_now)]; v.use.fix.*all[k] = on; v.touched |= 1u << k; }
    fill();
    if (onChange) onChange();
}

void BetterWindow::applyStyle(core::Style s, const QString &own) {
    change([&](core::BetterUse &u) { if (own.isEmpty()) u.style = s; else fromJson(u, m_settings.value(kSets).toObject()[own].toObject()); }, false);
    if (m_now < 0 || !many()) m_all.own = own.toStdString(); else m_voices[std::size_t(m_now)].use.own = own.toStdString();
    if (m_now >= 0 && m_voices[std::size_t(m_now)].own) {      // галочки, которых не трогали, — как принято у нового
        Voice &v = m_voices[std::size_t(m_now)];
        const core::BetterFix x = core::usualFix(v.use.found, v.use.style, v.seconds), was = v.use.fix;
        v.use.fix = x;
        if (v.touched >> kKinds & 1) v.use.fix.how = was.how;
        const auto keep = [&](Kind k, bool core::BetterFix::*m) { if (v.touched >> k & 1) v.use.fix.*m = was.*m; };
        keep(Noise, &core::BetterFix::noise); keep(Echo, &core::BetterFix::echo); keep(Hum, &core::BetterFix::hum); keep(Clipped, &core::BetterFix::clipped); keep(Hiss, &core::BetterFix::hiss); keep(Clicks, &core::BetterFix::clicks); keep(Loud, &core::BetterFix::loud); keep(Breathing, &core::BetterFix::breath);
    }
    fill();
    arrange();
    if (onChange) onChange();
}

bool BetterWindow::has(Kind k) const {
    const auto one = [&](const Voice &v) {
        if (!heard(v)) return false;
        const core::BetterFound &f = v.use.found;
        const core::BetterUse u = useOf(std::size_t(&v - m_voices.data()));
        switch (k) {
        case Noise: return core::noiseAmount(f) != core::Amount::None;
        case Echo: return core::echoAmount(f) != core::Amount::None;
        case Hum: return f.hum > 0;
        case Clipped: return f.clipped > 0;
        case Hiss: return core::hissing(f);
        case Clicks: return core::clicking(f, v.seconds);
        case Loud: return core::loudAmount(f, u.style, u.manner) != core::Amount::None;
        default: return core::breathy(f);
        }
    };
    return m_now >= 0 ? one(m_voices[std::size_t(m_now)]) : std::any_of(m_voices.begin(), m_voices.end(), one);
}

// label — надпись строки («Голос тихий»), иначе — слова справа («заметный»)
QString BetterWindow::words(Kind k, bool label) const {
    if (m_now < 0) {
        if (label) {                                           // кто-то тихий, кто-то громкий — просто «Громкость»
            bool quiet = false, loud = false;
            for (std::size_t i = 0; i < m_voices.size(); ++i) if (heard(m_voices[i])) { const core::BetterUse u = useOf(i); if (core::loudAmount(u.found, u.style, u.manner) != core::Amount::None) (u.found.lufs < core::loudGoal(u.style, u.manner) ? quiet : loud) = true; }
            return tx(quiet && loud ? "better.loudness" : loud ? "better.loud" : "better.quiet");
        }
        int n = 0;
        for (const Voice &v : m_voices) { BetterWindow &me = const_cast<BetterWindow &>(*this); const int was = std::exchange(me.m_now, int(&v - m_voices.data())); n += has(k); me.m_now = was; }
        return tx("better.some").arg(n).arg(m_voices.size());
    }
    const core::BetterFound &f = m_voices[std::size_t(m_now)].use.found;
    const core::BetterUse u = useOf(std::size_t(m_now));
    const auto amount = [](core::Amount a, const char *weak, const char *clear, const char *strong) { return tx(a == core::Amount::Strong ? strong : a == core::Amount::Clear ? clear : weak); };
    switch (k) {
    case Noise: return !m_ready ? tx("better.simple") : amount(core::noiseAmount(f), "amount.noise.weak", "amount.noise.clear", "amount.noise.strong");
    case Echo: return u.cleaner != core::Cleaner::Light ? tx("better.onlylight") : m_ready ? amount(core::echoAmount(f), "amount.echo.weak", "amount.echo.weak", "amount.echo.strong") : tx("better.needs");
    case Clipped: return tx("amount.places").arg(f.clipped);
    case Loud: if (label) return tx(f.lufs < core::loudGoal(u.style, u.manner) ? "better.quiet" : "better.loud"); return amount(core::loudAmount(f, u.style, u.manner), "amount.loud.weak", "amount.loud.clear", "amount.loud.strong");
    case Breathing: return {};
    default: return tx("amount.there");
    }
}

// ---------------------------------------------------------------- показать

void BetterWindow::setAdvice(core::Style s) { m_adviceStyle = s; fill(); }
void BetterWindow::setModels(const Sizes &missing) { m_missing = missing; fill(); arrange(); }
void BetterWindow::setPlaying(bool on) { m_playing = on; m_play->setIconName(on ? QStringLiteral("pause") : QStringLiteral("play")); m_play->setAccessibleName(tx(on ? "scene.stop" : "scene.listen")); }
void BetterWindow::setFast(bool on) { m_cleaner->setItems({tx("cleaner.light"), tx("cleaner.gentle"), tx(on ? "cleaner.strong.fast" : "cleaner.strong")}, m_cleaner->current()); }
void BetterWindow::setPreparing(bool on) { if (m_hear->isVisibleTo(this) != on) { m_hear->setVisible(on); arrange(); } }
void BetterWindow::setExisting(bool on) { m_was = on; fill(); arrange(); }
void BetterWindow::listened(const core::Id &clip, double part) { for (Voice &v : m_voices) if (v.clip == clip && v.state == Voice::Listening) v.part = part; fill(); QWidget::update(); }
void BetterWindow::found(const core::Id &clip, Voice::State s, const core::BetterFound &f) {
    for (Voice &v : m_voices) if (v.clip == clip) { v.state = s; v.use.found = f; if (!v.own && !v.touched) v.use.fix = core::usualFix(f, m_all.style, v.seconds); }
    fill();
    arrange();
}

void BetterWindow::fill() {
    const core::BetterUse u = shown();
    m_ready = m_missing[std::size_t(u.cleaner)].isEmpty();
    const Voice *one = m_now >= 0 ? &m_voices[std::size_t(m_now)] : nullptr;
    const bool done = one ? one->state == Voice::Ready : std::any_of(m_voices.begin(), m_voices.end(), [](const Voice &v) { return v.state == Voice::Ready; });
    const bool ready = one ? heard(*one) : done;               // есть что показать в «Что исправить»
    const bool waiting = std::any_of(m_voices.begin(), m_voices.end(), [](const Voice &v) { return v.state == Voice::Listening; });
    static constexpr bool core::BetterFix::*const all[kKinds] = {&core::BetterFix::noise, &core::BetterFix::echo, &core::BetterFix::hum, &core::BetterFix::clipped, &core::BetterFix::hiss, &core::BetterFix::clicks, &core::BetterFix::loud, &core::BetterFix::breath};
    QStringList none;
    static const char *const noneOf[kKinds] = {"none.noise", "none.echo", "none.hum", "none.clipped", "none.hiss", "none.clicks", nullptr, nullptr};
    bool any = false;
    for (int k = 0; k < kKinds; ++k) {
        const bool there = ready && has(Kind(k));
        const Row &r = m_rows[std::size_t(k)];
        r.box->setVisible(there);
        r.amount->setVisible(there && k != Breathing);
        any = any || there;
        if (!there) { if (ready && noneOf[k]) none << tx(noneOf[k]); continue; }
        // Эхо без нейросети не убрать
        const bool can = k != Echo || (m_ready && u.cleaner == core::Cleaner::Light);
        r.box->setEnabled(can);
        r.box->setChecked(can && u.fix.*all[k]);
        if (k == Loud) { r.box->setText(words(Loud, true)); r.box->setAccessibleName(r.box->text()); }
        r.amount->setText(words(Kind(k), false));
    }
    m_breath->setVisible(ready && has(Breathing));
    m_breath->setEnabled(u.fix.breath);
    m_breath->setCurrentQuiet(int(u.fix.how));
    m_more->setText(tx(m_open ? "duck.less" : "duck.more"));
    m_none->setText(none.isEmpty() ? QString() : tx("none.there").arg([&] { QString s = none.size() == 1 ? none[0] : none.mid(0, none.size() - 1).join(QStringLiteral(", ")) + tx("none.and") + none.last(); return s; }()));
    if (!m_none->text().isEmpty()) m_none->setText(m_none->text().left(1).toUpper() + m_none->text().mid(1));
    m_noneThere = m_open && done && !none.isEmpty();
    for (const Line &l : m_lines) {
        for (QWidget *w : {static_cast<QWidget *>(l.name), static_cast<QWidget *>(l.slider), static_cast<QWidget *>(l.field)}) w->setVisible(m_open && done);
        if (!l.slider->isSliderDown()) { const QSignalBlocker quiet(l.slider); l.slider->setValue(u.*l.value); }
        l.field->setQuiet(u.*l.value);
    }
    const bool clean = u.style == core::Style::Clean;
    const bool uses[] = {u.fix.noise || u.fix.echo, !clean, !clean, u.fix.hiss, u.fix.loud};
    for (int i = 0; i < m_lines.size(); ++i) { m_lines[i].slider->setEnabled(uses[i]); m_lines[i].field->setEnabled(uses[i]); }
    m_cleanerName->setVisible(m_open && done);
    m_cleaner->setVisible(m_open && done);
    m_cleaner->setCurrentQuiet(int(u.cleaner));
    // Каким сделать
    const bool other = int(u.style) > 2 || !u.own.empty();
    for (int i = 0; i < 3; ++i) { m_styles[std::size_t(i)]->set(styleWords(core::Style(i)), tx(kStyleHints[i])); m_styles[std::size_t(i)]->setOn(!other && int(u.style) == i); m_styles[std::size_t(i)]->setVisible(done); }
    m_other = done && other;                                   // выбранное из «…»: подсвечена сама кнопка, имя — справа от заголовка
    m_dots->setFill(other ? QColor(0x1f, 0x33, 0x54) : QColor(0x3a, 0x3a, 0x3a));
    for (QWidget *w : {static_cast<QWidget *>(m_dots), static_cast<QWidget *>(m_doTitle), static_cast<QWidget *>(m_advice), static_cast<QWidget *>(m_which), static_cast<QWidget *>(m_how), static_cast<QWidget *>(m_play)}) w->setVisible(done);
    m_advice->setText(other ? tx("better.chosen").arg(u.own.empty() ? styleWords(u.style) : QString::fromStdString(u.own)) : many() && m_now >= 0 ? QString() : tx("better.advice").arg(styleWords(m_adviceStyle)));
    if (!m_strength->isSliderDown()) { const QSignalBlocker quiet(m_strength); m_strength->setValue(u.strength); }
    m_strengthField->setQuiet(u.strength);
    for (QWidget *w : {static_cast<QWidget *>(m_strength), static_cast<QWidget *>(m_strengthField), static_cast<QWidget *>(m_strengthName)}) w->setVisible(done && !clean);
    m_noStrength->setVisible(done && clean);
    m_ownText->setText(one ? tx(one->own ? "better.own" : "better.common").arg(one->name) : tx("better.everyone"));
    m_like->setVisible(many() && one && one->own);
    m_ownText->setVisible(many());
    // Состояния по листу SoundStates: слушаю, не слышно, запись хорошая
    QString lead, note;
    const bool listening = one ? one->state == Voice::Listening : !done && waiting;
    m_good = false;
    if (listening) { lead = tx(one ? "better.listening" : "better.listening.all"); if (one && one->part < 1) note = tx("better.order"); }
    else if (one && one->state == Voice::Lost) lead = tx("scene.gone");
    else if (!done) { lead = tx("better.silent"); note = tx("better.silent.text"); }
    else if (!any) { m_good = true; lead = tx("better.good"); note = tx("better.good.text"); }
    m_lead->setText(lead);
    m_lead->setVisible(!lead.isEmpty());
    m_percent->setText(tx("better.percent").arg(one ? qRound(one->part * 100) : 0));
    m_percent->setVisible(listening && one);
    m_note->setText(note);
    m_note->setVisible(!note.isEmpty());
    m_split->setVisible(one && one->state == Voice::Silent);
    m_title->setText(tx(listening ? "better.already" : "better.fix"));
    m_title->setVisible(any);
    m_more->setVisible(done);
    const bool need = !m_ready && done && (has(Noise) || (has(Echo) && u.cleaner == core::Cleaner::Light));
    for (QWidget *w : {static_cast<QWidget *>(m_modelSize), static_cast<QWidget *>(m_load)}) w->setVisible(need);
    m_modelSize->setText(tx("better.size").arg(m_missing[std::size_t(u.cleaner)]));
    m_needThere = need;
    m_modelText->setText(tx(u.cleaner == core::Cleaner::Light ? "better.model" : "better.model.noise"));
    m_worse->setText(tx(u.cleaner == core::Cleaner::Light ? "better.worse" : "better.worse.noise"));
    m_drop->setVisible(m_was && !listening);
    showNotes();
    m_apply->setEnabled(!waiting && std::any_of(m_voices.begin(), m_voices.end(), [](const Voice &v) { return v.state == Voice::Ready; }));
    QWidget::update();
}

QRect BetterWindow::listRect() const {
    const QRect b = body();
    return {b.left() + kPad, b.top() + kHeader + 2 + 48 + 11, kList, std::min(int(m_voices.size()), kRows) * kRow - 2};
}
QRect BetterWindow::voiceRect(int i) const {
    const QRect l = listRect();
    return i < 0 ? QRect(l.left(), l.top() - 59, kList, 48) : QRect(l.left(), l.top() + i * kRow - m_scroll, kList, 48);
}
void BetterWindow::scrollTo(int y) {
    m_scroll = std::clamp(y, 0, std::max(0, int(m_voices.size()) - kRows) * kRow);
    QWidget::update();
}
void BetterWindow::wheelEvent(QWheelEvent *e) {
    if (many() && listRect().contains(e->position().toPoint())) scrollTo(m_scroll - e->angleDelta().y() * kRow / 120);
    e->accept();
}
QString BetterWindow::hint() const {
    if (many() && m_now < 0) return tx("better.hint.all");
    if (m_open && !m_settings.value(kSets).toObject().isEmpty()) return tx("better.hint.sets");
    return tx("better.hint");
}

void BetterWindow::showNotes() {
    m_none->setVisible(m_noneThere && !m_tight);
    m_worse->setVisible(m_needThere && !m_tight);
    m_modelText->setVisible(m_needThere && !m_tight);
    // Совсем низкий экран: пока открыто «Подробнее», «Каким сделать» ждёт
    const bool style = m_play->isVisibleTo(this) && !(m_tight == 2 && m_open), clean = shown().style == core::Style::Clean;
    for (StyleTile *t : m_styles) t->setVisible(style);
    for (QWidget *w : {static_cast<QWidget *>(m_dots), static_cast<QWidget *>(m_doTitle), static_cast<QWidget *>(m_advice)}) w->setVisible(style);
    for (QWidget *w : {static_cast<QWidget *>(m_strength), static_cast<QWidget *>(m_strengthField), static_cast<QWidget *>(m_strengthName)}) w->setVisible(style && !clean);
    m_noStrength->setVisible(style && clean);
}
// Не помещается в окно программы — строки плотнее и без пояснений
void BetterWindow::arrange() {
    for (const int tight : {0, 1, 2}) {
        m_tight = tight;
        showNotes();
        layOut();
        if (body().height() + 8 <= parentWidget()->height()) break;
    }
    if (isVisible()) if (const int low = parentWidget()->mapToGlobal(QPoint(0, parentWidget()->height())).y() - mapToGlobal(body().bottomLeft()).y(); low < 0) move(x(), y() + low);
}
void BetterWindow::layOut() {
    const QRect b = body();
    const int head = int(textWidth(windowTitle(), inter(15, 600))) + 10;
    m_what->setGeometry(b.left() + kPad + head, b.top() + 1, qMax(0, b.width() - 2 * kPad - head - 28), kHeader);
    const int x = b.left() + kPad + (many() ? kList + kGap : 0), w = kInner;
    m_right = x;
    m_rules.clear();
    const int row = m_tight ? 24 : 28, line = m_tight ? 26 : 30;
    int y = b.top() + kHeader;
    if (many()) {
        const int l = m_like->sizeHint().width();
        m_ownText->setGeometry(x, y, w - (m_like->isVisibleTo(this) ? l + 8 : 0), 26);
        m_like->setGeometry(x + w - l, y, l, 26);
        y += 26;
    }
    m_modelBox = {};
    if (m_load->isVisibleTo(this)) {
        const int h = m_tight ? -4 : m_modelText->heightForWidth(w - 24), lw = m_load->sizeHint().width();
        m_modelBox = {x, y, w, h + 28 + 24};
        m_modelText->setGeometry(x + 12, y + 8, w - 24, h);
        m_modelSize->setGeometry(x + 12, y + 8 + h + 4, 150, 28);
        m_load->setGeometry(x + w - 12 - lw, y + 8 + h + 4, lw, 28);
        y += m_modelBox.height() + 10;
    }
    m_track = {};
    m_icon = {};
    const bool order = m_percent->isVisibleTo(this);           // слушает: пояснение — под найденным
    if (m_lead->isVisibleTo(this)) {
        const int dx = m_good ? 27 : 0;
        if (m_good) m_icon = {x, y + 5, 16, 16};
        m_lead->setGeometry(x + dx, y, w - dx - (order ? 60 : 0), 26);
        m_percent->setGeometry(x + w - 60, y, 60, 26);
        y += 26;
        if (order) { m_track = {x, y + 1, w, 4}; y += 16; }
        if (m_note->isVisibleTo(this) && !order) { const int h = m_note->heightForWidth(w); m_note->setGeometry(x, y, w, h); y += h + 6; }
        if (m_split->isVisibleTo(this)) { m_split->setGeometry(x, y + 2, m_split->sizeHint().width(), 28); y += 36; }
    }
    const int link = m_more->sizeHint().width();
    if (m_title->isVisibleTo(this) || m_more->isVisibleTo(this)) {
        m_title->setGeometry(x, y, w - link - 8, 26);
        m_more->setGeometry(x + w - link, y, link, 26);
        y += 26;
    }
    for (int k = 0; k < kKinds; ++k) {
        const Row &r = m_rows[std::size_t(k)];
        if (!r.box->isVisibleTo(this)) continue;
        r.box->setGeometry(x, y, 200, row);
        r.amount->setGeometry(x + 200, y, w - 200, row);
        if (k == Breathing) m_breath->setGeometry(x + w - 122, y, 122, row);
        y += row;
    }
    if (m_worse->isVisibleTo(this)) { m_worse->setGeometry(x, y + 2, w, 20); y += 24; }
    if (order && m_note->isVisibleTo(this)) { const int h = m_note->heightForWidth(w); m_note->setGeometry(x, y + 2, w, h); y += h + 4; }
    if (m_none->isVisibleTo(this)) { const int h = m_none->heightForWidth(w); m_none->setGeometry(x, y + 3, w, h); y += h + 8; }
    if (m_cleaner->isVisibleTo(this)) {
        m_cleanerName->setGeometry(x, y, 96, row);
        m_cleaner->setGeometry(x + 96, y, w - 96, row);
        y += line;
        for (const Line &l : m_lines) {
            l.name->setGeometry(x, y, 76, row);
            l.slider->setGeometry(x + 86, y, w - 86 - 68, row);
            l.field->setGeometry(x + w - 58, y, 58, row);
            y += line;
        }
    }
    const auto rule = [&] { m_rules << y + 9; y += 18; };
    const bool done = m_play->isVisibleTo(this);
    const int left = b.left() + kPad, all = b.width() - 2 * kPad;
    if (m_dots->isVisibleTo(this)) {
        rule();
        const int advice = qMin(170, m_advice->sizeHint().width());
        m_doTitle->setGeometry(x, y, w - advice, 26);
        m_advice->setGeometry(x + w - advice, y, advice, 26);
        y += 26;
        const int tiles = 3, wide = (w - 28 - tiles * 6) / tiles;
        for (int i = 0; i < tiles; ++i) m_styles[std::size_t(i)]->setGeometry(x + i * (wide + 6), y, wide, 58);
        m_dots->setGeometry(x + w - 28, y, 28, 58);
        y += 58 + 6;
        if (m_noStrength->isVisibleTo(this)) { const int h = m_noStrength->heightForWidth(w); m_noStrength->setGeometry(x, y + 2, w, h); y += h + 2; }
        else {
            m_strengthName->setGeometry(x, y, 62, 28);
            m_strength->setGeometry(x + 72, y, w - 72 - 68, 28);
            m_strengthField->setGeometry(x + w - 58, y, 58, 28);
            y += 28;
        }
    }
    if (many()) y = qMax(y, listRect().bottom() + 1);
    if (done) {
        rule();
        m_play->setGeometry(left, y, 28, 28);
        m_which->setGeometry(left + 36, y, m_which->sizeHint().width(), 28);
        m_how->setGeometry(left + all - 122, y, 122, 28);
        y += 28;
    }
    y += 12;
    const int a = m_apply->sizeHint().width();
    m_apply->setGeometry(left + all - a, y, a, 28);
    m_drop->setGeometry(left, y, m_drop->sizeHint().width(), 28);
    y += 28;
    // Под кнопками, а не над ними: появится во время прослушивания — «Применить» не уедет из-под мыши
    if (m_hear->isVisibleTo(this)) { m_hear->setGeometry(left, y + 6, all, 18); y += 24; }
    setBodyHeight(y + 12 - b.top());
    update();
}

void BetterWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect b = body();
    for (int i = 0; i < m_rules.size(); ++i) { const bool last = i + 1 == m_rules.size() && m_rules.size() > 1; p.fillRect(QRect(last ? b.left() + kPad : m_right, m_rules[i], last ? b.width() - 2 * kPad : kInner, 1), QColor(0x44, 0x44, 0x44)); }
    if (!m_modelBox.isEmpty()) round(p, m_modelBox, 6, QColor(0x33, 0x33, 0x33));
    if (!m_track.isEmpty()) { round(p, m_track, 2, QColor(0x48, 0x48, 0x48)); QRectF done = m_track; done.setWidth(done.width() * m_voices[std::size_t(m_now)].part); if (done.width() > 3) round(p, done, 2, QColor(kAccent)); }
    if (m_other && m_dots->isVisibleTo(this)) innerLine(p, QRectF(m_dots->geometry()).adjusted(-1.5, -1.5, 1.5, 1.5), 7, 1.5, QColor(kAccent));
    if (!m_icon.isEmpty()) iconCentered(p, QStringLiteral("spk"), m_icon, 16, QColor(0x3e, 0xcf, 0x8e));
    if (!many()) return;
    const auto row = [&](int i, const QString &name, const QString &under, const QString &right, bool menu) {
        const QRect r = voiceRect(i);
        const bool on = i == m_now;
        if (on) round(p, r, 5, QColor(0x1f, 0x33, 0x54));
        const QColor soft = on ? QColor(0xb3, 0xc6, 0xe8) : QColor(kGray);
        const int w = int(textWidth(right, inter(12))) + (menu ? 17 : 0);
        theme::text(p, QRectF(r.left() + 8, r.top() + 6, r.width() - 24 - w, 18), Qt::AlignLeft | Qt::AlignVCenter, name, inter(), QColor(kText), true);
        theme::text(p, QRectF(r.left() + 8, r.top() + 24, r.width() - 24 - w, 17), Qt::AlignLeft | Qt::AlignVCenter, under, inter(12), soft, true);
        theme::text(p, QRectF(r.right() - 8 - w, r.top(), w, r.height()), Qt::AlignLeft | Qt::AlignVCenter, right, inter(12), soft);
        if (menu) iconCentered(p, QStringLiteral("dn"), QRectF(r.right() - 22, r.top() + 17, 14, 14), 14, soft);
    };
    row(-1, tx("better.everyone"), tx("voice.at.clips").arg(m_voices.size()), betterWords(m_all), false);
    p.fillRect(QRect(b.left() + kPad + 8, voiceRect(-1).bottom() + 6, kList - 16, 1), QColor(0x44, 0x44, 0x44));
    static const char *const shorts[kKinds] = {"short.noise", "short.echo", "short.hum", "short.clipped", "short.hiss", "short.clicks", nullptr, "short.breath"};
    const QRect list = listRect();
    p.setClipRect(list.adjusted(0, -1, 0, 1));
    for (int i = 0; i < int(m_voices.size()); ++i) {
        if (!voiceRect(i).intersects(list)) continue;
        const Voice &v = m_voices[std::size_t(i)];
        QString under = v.state == Voice::Listening ? tx("short.listening").arg(qRound(v.part * 100)) : v.state == Voice::Silent ? tx("short.silent") : tx("scene.gone");
        if (v.state == Voice::Ready) {
            QStringList l;
            const int was = std::exchange(m_now, i);
            for (int k = 0; k < kKinds; ++k) if (has(Kind(k))) l << (k == Loud ? tx(v.use.found.lufs < -14 ? "short.quiet" : "short.loud") : tx(shorts[k]));
            m_now = was;
            under = l.isEmpty() ? tx("short.good") : l.join(QStringLiteral(", "));
        }
        const core::BetterUse u = useOf(std::size_t(i));
        const bool dub = u.style == core::Style::Dub && v.state == Voice::Ready;
        row(i, v.name, under, dub ? mannerWords(u.manner) : v.own ? betterWords(u) : QString(), dub);
    }
    p.setClipping(false);
    if (const int whole = int(m_voices.size()) * kRow; whole > list.height() + kRow / 2) round(p, QRectF(list.right() + 6, list.top() + double(m_scroll) * list.height() / whole, 4, double(list.height()) * list.height() / whole), 2, QColor(0x55, 0x55, 0x55));
}

void BetterWindow::pick(int voice) {
    m_now = voice;
    if (voice >= 0) { if (const int y = voice * kRow; y < m_scroll) scrollTo(y); else if (y + kRow > m_scroll + kRows * kRow) scrollTo(y + kRow - kRows * kRow); }
    fill();
    arrange();
    if (onHow) onHow();
}
void BetterWindow::setManner(int voice, core::Manner m) {
    Voice &v = m_voices[std::size_t(voice)];
    v.use.manner = m;
    v.use.byHand = true;
    fill();
    if (onChange) onChange();
}
void BetterWindow::mousePressEvent(QMouseEvent *e) {
    if (many() && e->button() == Qt::LeftButton) for (int i = -1; i < int(m_voices.size()); ++i) {
        const QRect r = voiceRect(i);
        if (!r.contains(e->position().toPoint()) || (i >= 0 && !listRect().contains(e->position().toPoint()))) continue;
        const bool menu = i >= 0 && useOf(std::size_t(i)).style == core::Style::Dub && m_voices[std::size_t(i)].state == Voice::Ready && e->position().x() > r.right() - 80;
        if (!menu) return pick(i);
        // Шёпот, обычно или крик: программа могла ошибиться
        auto *m = new Menu(this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        for (const core::Manner k : {core::Manner::Whisper, core::Manner::Usual, core::Manner::Shout}) { MenuItem x; x.text = mannerWords(k); x.checked = useOf(std::size_t(i)).manner == k; x.run = [this, i, k] { setManner(i, k); }; m->add(x); }
        m->setChecks(true);
        m->popupAt(mapToGlobal(QPoint(r.right() - 120, r.bottom())), mapToGlobal(r.topLeft()).y());
        return;
    }
    Dialog::mousePressEvent(e);
}

void BetterWindow::askName(const QString &title, const std::function<void(const QString &)> &run) {
    m_name = new NameDialog(this, title, tx("fx.set.name"));
    m_name->onName = [this, run](const QString &n) {
        for (int k = 0; k < core::kStyles; ++k) if (styleWords(core::Style(k)) == n) { if (say) say(tx("fx.set.usual").arg(n), tx("fx.set.usual.text")); return; }
        if (!m_settings.value(kSets).toObject().contains(n)) return run(n);
        (new Question(this, tx("fx.set.there").arg(n), tx("fx.set.there.text"), {{tx("cancel"), {}}, {tx("fx.set.replace"), [run, n](bool) { run(n); }}}))->ask();
    };
    m_name->ask();
}
Menu *BetterWindow::setMenu(const QString &name) {
    auto *m = new Menu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    const auto rid = [this](core::BetterUse &u, const QString &was, const QString &now) { if (QString::fromStdString(u.own) == was) u.own = now.toStdString(); };
    const auto everywhere = [this, rid, name](const QString &now) { rid(m_all, name, now); for (Voice &v : m_voices) rid(v.use, name, now); fill(); arrange(); };
    MenuItem again, drop;
    again.text = tx("better.rename");
    again.run = [this, name, everywhere] { askName(tx("better.rename.title").arg(name), [this, name, everywhere](const QString &n) { QJsonObject all = m_settings.value(kSets).toObject(); const auto was = all[name]; all.remove(name); all[n] = was; m_settings.set(kSets, all); everywhere(n); }); };
    drop.text = tx("better.erase");
    drop.run = [this, name, everywhere] { QJsonObject all = m_settings.value(kSets).toObject(); all.remove(name); m_settings.set(kSets, all); everywhere({}); };
    m->set({again, drop});
    return m;
}
QList<MenuItem> BetterWindow::stylesMenu() {
    QList<MenuItem> l;
    const core::BetterUse u = shown();
    for (int k = 3; k < core::kStyles; ++k) { MenuItem m; m.text = styleWords(core::Style(k)); m.right = tx(kStyleHints[k]); m.checked = u.own.empty() && int(u.style) == k; m.run = [this, k] { applyStyle(core::Style(k), {}); }; l << m; }
    const QJsonObject mine = m_settings.value(kSets).toObject();
    if (!mine.isEmpty()) l << MenuItem::separator();
    for (const QString &n : mine.keys()) { MenuItem m; m.text = n; m.right = tx("better.mine"); m.checked = QString::fromStdString(u.own) == n; m.run = [this, n] { applyStyle(core::Style::Clean, n); }; m.other = [this, n](const QPoint &at) { setMenu(n)->popupAt(at); }; l << m; }
    l << MenuItem::separator();
    MenuItem save;
    save.text = tx("better.save");
    save.run = [this] { askName(tx("fx.set.save.title"), [this](const QString &n) { QJsonObject all = m_settings.value(kSets).toObject(); all[n] = toJson(shown()); m_settings.set(kSets, all); applyStyle(core::Style::Clean, n); }); };
    l << save;
    return l;
}

QWidget *BetterWindow::styleButton(int i) const { return m_styles[std::size_t(i)]; }
CheckBox *BetterWindow::fix(const QString &name) const { for (const Row &r : m_rows) if (r.box->text() == name && r.box->isVisibleTo(this)) return r.box; return nullptr; }
QString BetterWindow::amount(const QString &name) const { for (const Row &r : m_rows) if (r.box->text() == name && r.box->isVisibleTo(this)) return r.amount->text(); return {}; }
NumberField *BetterWindow::field(const QString &name) const { if (m_strengthField->accessibleName() == name) return m_strengthField; for (const Line &l : m_lines) if (l.field->accessibleName() == name) return l.field; return nullptr; }

void BetterWindow::open(const QPoint &panel) {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({qBound(0, panel.x() - 6 - b.width(), qMax(0, o.width() - b.width())), qBound(0, panel.y(), qMax(0, o.height() - b.height()))}, false, false);
}
void BetterWindow::keyPressEvent(QKeyEvent *e) {
    const bool ctrl = e->modifiers() == Qt::ControlModifier;
    if (many() && !e->modifiers() && (e->key() == Qt::Key_Up || e->key() == Qt::Key_Down)) return pick(qBound(-1, m_now + (e->key() == Qt::Key_Up ? -1 : 1), int(m_voices.size()) - 1));
    if (e->key() == Qt::Key_Space && !e->modifiers()) { if (m_play->isEnabled()) m_play->click(); return; }
    const char *c = ctrl && e->key() == Qt::Key_Z ? "undo" : ctrl && e->key() == Qt::Key_Y ? "redo" : ctrl && e->key() == Qt::Key_S ? "save" : nullptr;
    if (c && onCommand) return onCommand(c);
    Dialog::keyPressEvent(e);
}
void BetterWindow::closeEvent(QCloseEvent *e) { if (onClosed) onClosed(); Dialog::closeEvent(e); }
