#include "renderwindow.h"
#include "fxwindow.h"
#include <climits>
#include <QDir>
#include <QKeyEvent>
#include <QLocale>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <cmath>

using namespace theme;
using core::RenderBox;
using core::RenderCodec;
using core::RenderNorm;
using core::RenderQuality;
using core::RenderSetup;
using core::RenderSize;
using core::RenderSound;

namespace {
constexpr int kWide = 480, kSide = 20, kName = 96, kRow = 28, kGap = 8, kField = kSide + kName + kGap, kFieldWide = kWide - kField - kSide;
constexpr int kNameMost = 40;
constexpr RenderBox kBoxes[] = {RenderBox::Mp4, RenderBox::Mov, RenderBox::Mkv, RenderBox::WebM};
constexpr RenderSize kSizes[] = {RenderSize::Project, RenderSize::P720, RenderSize::P1080, RenderSize::P1440, RenderSize::P2160, RenderSize::Hd, RenderSize::Uhd, RenderSize::Tall};
constexpr int kFps[] = {0, 24, 25, 30, 50, 60};
enum Check { Subs, Ten, Quick, Clear, Off };

QString q(const std::string &s) { return QString::fromStdString(s); }
QString boxName(RenderBox b) { return tx(b == RenderBox::Mp4 ? "render.mp4" : b == RenderBox::Mov ? "render.mov" : b == RenderBox::Mkv ? "render.mkv" : "render.webm"); }
QString codecName(RenderCodec c) {
    constexpr const char *n[] = {"render.h264", "render.h265", "render.av1", "render.vp9", "render.prores422", "render.prores4444"};
    return tx(n[int(c)]);
}
QString soundName(RenderSound s) { return tx(s == RenderSound::Aac ? "render.aac" : s == RenderSound::Opus ? "render.opus" : "render.plain"); }
QString builtName(core::BuiltIn b) {
    constexpr const char *n[] = {"render.set.youtube", "render.set.youtube4k", "render.set.shorts", "render.set.telegram"};
    return tx(n[int(b)]);
}
// Два числа или одно, вписанные самим. Enter или щелчок мимо — записать, Esc — нет
class NumbersPopup : public Popup {
public:
    struct Number { QString name; double now, min, max; int decimals; };
    NumbersPopup(QWidget *parent, const QList<Number> &all, std::function<void(const QList<double> &)> done) : Popup(parent), m_done(std::move(done)) {
        setAttribute(Qt::WA_DeleteOnClose);
        setBodySize({220, 12 + int(all.size()) * 34 + 6});
        const QPoint o = body().topLeft();
        for (int i = 0; i < all.size(); ++i) {
            auto *l = new Label(all[i].name, 13, 400, kGray, this);
            l->setGeometry(o.x() + 14, o.y() + 12 + i * 34, 90, 28);
            auto *f = new NumberField(all[i].name, all[i].now, all[i].min, all[i].max, all[i].decimals, this);
            f->setGeometry(o.x() + 108, o.y() + 12 + i * 34, 98, 28);
            f->installEventFilter(this);
            m_fields << f;
        }
    }
    void openAt(QWidget *box) {
        const QRect screen = box->screen()->availableGeometry();
        const QPoint at = box->mapToGlobal(QPoint(0, box->height() + 4));
        placeBody({qBound(screen.left() + 4, at.x(), screen.right() - body().width() - 4), at.y() + body().height() > screen.bottom() ? box->mapToGlobal(QPoint(0, -4)).y() - body().height() : at.y()});
        show();
        m_fields.first()->setFocus();
        m_fields.first()->selectAll();
    }

protected:
    void mousePressEvent(QMouseEvent *e) override { if (body().contains(e->position().toPoint())) return Popup::mousePressEvent(e); apply(); }
    bool eventFilter(QObject *o, QEvent *e) override {
        if (e->type() == QEvent::KeyPress) {
            const int k = static_cast<QKeyEvent *>(e)->key();
            if (k == Qt::Key_Escape) { close(); return true; }
            if (k == Qt::Key_Return || k == Qt::Key_Enter) { apply(); return true; }
        }
        return Popup::eventFilter(o, e);
    }

private:
    void apply() {
        QList<double> r;
        for (NumberField *f : m_fields) { f->commit(); r << f->value(); }
        const auto done = std::move(m_done);
        close();
        if (done) done(r);
    }
    std::function<void(const QList<double> &)> m_done;
    QList<NumberField *> m_fields;
};

QString joined(int w, int h) { return QStringLiteral("%1×%2").arg(w).arg(h); }

Button *plain(const QString &t, QWidget *p) {
    auto *b = new Button(Button::Normal, t, {}, p);
    b->setFill(QColor(0x3d, 0x3d, 0x3d));
    b->setPadding(11, 11);
    return b;
}
}  // namespace

QString renderFps(std::int64_t num, std::int64_t den) {
    QString s = QLocale(QLocale::Russian).toString(double(num) / double(qMax<std::int64_t>(1, den)), 'f', 3);
    while (s.endsWith(u'0')) s.chop(1);
    if (s.endsWith(u',')) s.chop(1);
    return s;
}

QString renderLength(double seconds) {
    const qint64 s = qRound64(seconds);
    const QString tail = QStringLiteral(":%1").arg(s % 60, 2, 10, QLatin1Char('0'));
    return s < 3600 ? QString::number(s / 60) + tail : QStringLiteral("%1:%2").arg(s / 3600).arg(s / 60 % 60, 2, 10, QLatin1Char('0')) + tail;
}

RenderWindow::RenderWindow(QWidget *owner, RenderAsk ask) : Dialog(owner, tx("top.render"), kWide), m_ask(std::move(ask)) {
    const auto size = m_ask.project.settings();
    m_w = size->width;
    m_h = size->height;
    m_range = core::renderPart(m_ask.project);
    m_open = m_ask.more;
    m_chosen = m_ask.preset;

    const auto name = [this](const char *id, QList<Label *> &to) { to << new Label(tx(id), 13, 400, kGray, this); };
    for (const char *id : {"render.for", "render.size", "render.quality", "render.name", "render.folder"}) name(id, m_names);
    for (const char *id : {"render.format", "render.fps", "render.maker", "render.sound"}) name(id, m_rare);

    m_preset = new ComboBox(tx("render.for"), {}, 0, this);
    m_sets = new Button(Button::Tool, {}, QStringLiteral("more"), this);
    m_sets->setFill(QColor(kButton));
    m_sets->setToolTip(tx("render.sets"));
    m_sets->setAccessibleName(tx("render.sets"));
    m_size = new ComboBox(tx("render.size"), {}, 0, this);
    m_size->setToolTip(tx("render.size.tip"));
    m_quality = new Segmented(tx("render.quality"), {tx("render.high"), tx("render.usual"), tx("render.small")}, 1, this);
    m_part = new CheckBox(m_range ? tx("render.part").arg(renderLength(double(m_range->from) / double(core::kFlicks)), renderLength(double(m_range->to) / double(core::kFlicks))) : QString(), this);
    m_part->setToolTip(tx("render.part.tip"));
    m_part->setChecked(m_range.has_value());
    m_part->setVisible(m_range.has_value());
    m_name = new TextField(tx("render.name"), this);
    m_name->setText(q(core::renderPartName(m_ask.name.toStdString(), m_range.has_value())));
    m_folder = new TextField(tx("render.folder"), this);
    m_folder->setText(m_ask.folder);
    m_browse = plain(tx("render.browse"), this);
    m_box = new ComboBox(tx("render.format"), {}, 0, this);
    m_codec = new ComboBox(tx("render.codec"), {}, 0, this);
    m_codec->setToolTip(tx("render.codec.tip"));
    m_fps = new ComboBox(tx("render.fps"), {}, 0, this);
    m_maker = new Segmented(tx("render.maker"), {tx("render.gpu"), tx("render.cpu")}, 0, this);
    m_sound = new ComboBox(tx("render.sound"), {}, 0, this);
    m_norm = new ComboBox(tx("render.norm"), {tx("render.norm.keep"), tx("render.norm.net"), tx("render.norm.tv")}, 0, this);
    m_norm->setToolTip(tx("render.norm.tip"));
    constexpr const char *checks[] = {"render.subs", "render.ten", "render.quick", "render.clear", "render.off"};
    for (std::size_t i = 0; i < m_checks.size(); ++i) m_checks[i] = new CheckBox(tx(checks[i]), this);
    constexpr const char *heads[] = {"render.file", "render.time", "render.length"};
    for (std::size_t i = 0; i < m_heads.size(); ++i) {
        m_heads[i] = new Label(tx(heads[i]), 12, 400, kGray, this);
        m_values[i] = new Label({}, 13, 600, kText, this);
    }
    m_values[1]->setToolTip(tx("render.time.tip"));
    m_note = new Label({}, 12.5, 400, kGray, this);
    m_note->setWrap(1.4);
    m_more = new Button(Button::Link, {}, QStringLiteral("dn"), this);
    m_more->setIconSize(14);
    m_more->setIconRight();
    m_more->setPadding(0, 0);
    m_more->setGap(5);
    m_extra = new Label({}, 12.5, 400, kGray, this);
    m_extra->setElide(true);
    m_cancel = plain(tx("cancel"), this);
    m_start = new Button(Button::Primary, tx("render.start"), {}, this);
    m_start->setBright();
    m_start->setFontSize(13, 600);

    drop(m_preset, [this] { return presetItems(); });
    drop(m_size, [this] { return sizeItems(); });
    drop(m_codec, [this] { return codecItems(); });
    connect(m_sets, &QAbstractButton::clicked, this, [this] {
        auto *m = new ::Menu(this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->set(setsItems());
        m_sets->setOpen(true);
        connect(m, &::Menu::closed, this, [this] { m_sets->setOpen(false); });
        m->popupAt(m_sets->mapToGlobal(QPoint(0, m_sets->height() + 4)), m_sets->mapToGlobal(QPoint(0, -4)).y());
    });
    m_quality->onChange = [this](int i) { change([i](RenderSetup &s) { s.quality = RenderQuality(i); }); };
    m_box->onChange = [this](int i) {
        change([i](RenderSetup &s) {
            s.box = kBoxes[i];
            if (const auto c = core::renderCodecs(s.box); std::find(c.begin(), c.end(), s.codec) == c.end()) s.codec = c[0];
        });
    };
    m_fps->onChange = [this](int i) { change([i](RenderSetup &s) { s.fpsNum = kFps[i]; s.fpsDen = 1; }); };
    m_fps->more = [this] {
        MenuItem m;
        m.text = tx("size.own");
        m.checked = m_fps->current() < 0;
        m.run = [this] {
            const auto own = m_ask.project.settings();
            const double now = m_s.fpsNum ? double(m_s.fpsNum) / double(m_s.fpsDen) : double(own->fpsNum) / double(own->fpsDen);
            QTimer::singleShot(0, this, [this, now] { (new NumbersPopup(this, {{tx("render.fps"), std::round(now * 1000) / 1000, 1, 240, 3}}, [this](const QList<double> &v) { change([&](RenderSetup &s) { core::renderRate(v[0], s.fpsNum, s.fpsDen); }); }))->openAt(m_fps); });
        };
        return QList<MenuItem>{m};
    };
    m_maker->onChange = [this](int i) { change([this, i](RenderSetup &s) { s.cpu = m_cpu = i == 1; }); };
    m_sound->onChange = [this](int i) { change([i](RenderSetup &s) { s.sound = core::renderSounds(s.box)[std::size_t(i)]; }); };
    m_norm->onChange = [this](int i) { change([i](RenderSetup &s) { s.norm = RenderNorm(i); }); };
    const auto flag = [this](Check i, bool RenderSetup::*at) {
        connect(m_checks[std::size_t(i)], &QAbstractButton::clicked, this, [this, at](bool on) { change([=](RenderSetup &s) { s.*at = on; }); });
    };
    flag(Subs, &RenderSetup::subs);
    flag(Ten, &RenderSetup::ten);
    flag(Quick, &RenderSetup::quick);
    flag(Clear, &RenderSetup::clear);
    connect(m_part, &QAbstractButton::clicked, this, [this](bool on) {
        m_name->setText(q(core::renderPartName(m_name->text().trimmed().toStdString(), on)));
        m_why.clear();
        refresh();
    });
    // Поправили то, из-за чего не начиналось, — причина уходит
    for (TextField *f : {m_name, m_folder}) {
        connect(f, &QLineEdit::textEdited, this, [this, f] { f->setError({}); if (!m_why.isEmpty()) { m_why.clear(); refresh(); } });
        connect(f, &QLineEdit::returnPressed, this, [this] { start(); });
    }
    connect(m_browse, &QAbstractButton::clicked, this, [this] {
        const QString to = pickFolder ? pickFolder(m_folder->text()) : QString();
        if (to.isEmpty()) return;
        m_folder->setText(to);
        m_folder->setError({});
        m_why.clear();
        refresh();
    });
    connect(m_more, &QAbstractButton::clicked, this, [this] {
        m_open = !m_open;
        if (onMore) onMore(m_open);
        refresh();
    });
    connect(m_cancel, &QAbstractButton::clicked, this, [this] { close(); });
    connect(m_start, &QAbstractButton::clicked, this, [this] { start(); });

    const bool known = m_ask.known;
    setCan(m_ask.can);
    m_ask.known = known;
    refresh();
}

// ---------------------------------------------------------------- настройки

void RenderWindow::setCan(const core::RenderCan &can) {
    m_ask.can = can;
    RenderSetup want = m_touched ? m_s : m_ask.setup;
    if (m_touched) want.cpu = m_cpu;
    else m_cpu = want.cpu;
    fit(want);
    // Сохранённое здесь невозможно: берётся ближайшее, и об этом сказано
    RenderSetup was = m_ask.setup, now = m_s;
    was.cpu = now.cpu;
    m_replaced = !m_touched && !(was == now);
    m_ask.known = true;
    refresh();
}

void RenderWindow::fit(RenderSetup want) {
    m_s = core::renderFit(want, m_ask.can, m_w, m_h);
}

bool RenderWindow::gpuCan(RenderSetup s) const {
    const core::RenderFrame f = core::renderFrame(s, m_w, m_h);
    return !core::renderCpuOnly(s.codec) && core::renderGpu(s, m_ask.can, f.w, f.h) == core::GpuNo::Fine;
}

void RenderWindow::change(const std::function<void(RenderSetup &)> &f) {
    RenderSetup s = m_s;
    s.cpu = m_cpu;
    f(s);
    m_touched = true;
    m_replaced = false;
    m_why.clear();
    fit(s);
    refresh();
}

void RenderWindow::usePreset(const QString &name, const RenderSetup &p) {
    m_chosen = name;
    m_cpu = p.cpu;
    change([&](RenderSetup &s) { const bool subs = s.subs; s = p; s.subs = subs; });
}

int RenderWindow::ownAt(const QString &name) const {
    for (std::size_t i = 0; i < m_ask.own.size(); ++i) if (!q(m_ask.own[i].name).compare(name, Qt::CaseInsensitive)) return int(i);
    return -1;
}

QString RenderWindow::presetName() const {
    QStringList same;
    for (const core::BuiltIn b : core::kRenderPresets) if (core::renderSame(m_s, core::renderPreset(b, m_ask.can, m_w, m_h))) same << builtName(b);
    for (const core::RenderPreset &p : m_ask.own) if (core::renderSame(m_s, core::renderFit(p.setup, m_ask.can, m_w, m_h))) same << q(p.name);
    return same.contains(m_chosen) ? m_chosen : same.value(0);
}

core::RenderSpan RenderWindow::span() const { return m_range && m_part->isChecked() ? *m_range : core::renderWhole(m_ask.project); }

QString RenderWindow::typed() const { return q(core::renderName(m_name->text().toStdString())); }

RenderOrder RenderWindow::order() const {
    RenderOrder o;
    o.setup = m_s;
    o.span = span();
    o.part = m_part && !m_part->isHidden() && m_part->isChecked();
    o.frame = core::renderFrame(m_s, m_w, m_h);
    o.clock = core::renderClock(m_ask.project, m_s, o.span);
    o.preset = presetName();
    o.off = m_checks[Off]->isChecked();
    const QString name = typed();
    o.name = q(core::renderPartName(name.toStdString(), false));
    o.folder = m_folder->text().trimmed();
    o.file = QDir::cleanPath(QDir::fromNativeSeparators(o.folder) + u'/' + name + q(core::renderSuffix(m_s.box)));
    const core::RenderJob job{m_s, o.frame, o.clock, m_ask.sound};
    o.bytes = m_copy ? *m_copy + core::renderSoundBytes(job) : core::renderBytes(job, m_ask.lessons);
    return o;
}

// ---------------------------------------------------------------- списки

void RenderWindow::drop(ComboBox *box, const std::function<QList<MenuItem>()> &items) {
    box->onOpen = [this, box, items] {
        auto *m = new ::Menu(this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->set(items());
        m->setChecks(true);
        m->setMinWidth(box->width());
        m->popupAt(box->mapToGlobal(QPoint(0, box->height() + 4)), box->mapToGlobal(QPoint(0, -4)).y());
    };
    // Стрелки идут по списку мимо серого
    box->onStep = [items](int by) {
        const QList<MenuItem> l = items();
        int at = -1;
        for (int i = 0; i < l.size(); ++i) if (l[i].checked) at = i;
        if (at < 0 && by < 0) return;
        for (int i = at + by; i >= 0 && i < l.size(); i += by) if (!l[i].line && l[i].enabled && l[i].run) return l[i].run();
    };
}

QList<MenuItem> RenderWindow::presetItems() {
    const QString now = presetName();
    QList<MenuItem> r;
    for (const core::BuiltIn b : core::kRenderPresets) {
        const RenderSetup s = core::renderPreset(b, m_ask.can, m_w, m_h);
        r << MenuItem{builtName(b), {}, true, builtName(b) == now, [this, b, s] { usePreset(builtName(b), s); }};
    }
    if (!m_ask.own.empty()) r << MenuItem::separator();
    for (const core::RenderPreset &p : m_ask.own) r << MenuItem{q(p.name), {}, true, q(p.name) == now, [this, p] { usePreset(q(p.name), p.setup); }};
    return r;
}

QList<MenuItem> RenderWindow::sizeItems() {
    constexpr const char *names[] = {"render.size.project", "render.size.720", "render.size.1080", "render.size.1440", "render.size.2160", "render.size.hd", "render.size.uhd", "render.size.tall"};
    QList<MenuItem> r;
    for (const RenderSize s : kSizes) {
        const core::RenderFrame f = core::renderFrame(s, m_w, m_h);
        MenuItem m{s == RenderSize::Project ? tx(names[0]).arg(joined(f.w, f.h)) : tx(names[int(s)]), {}, core::renderSizeFits(s, m_s.codec, m_w, m_h), s == m_s.size, [this, s] { change([s](RenderSetup &x) { x.size = s; }); }};
        if (!m.enabled) m.hint = tx("render.size.no").arg(codecName(m_s.codec)).arg(core::renderMost(m_s.codec));
        r << m;
    }
    const bool own = m_s.size == RenderSize::Own;
    r << MenuItem{own ? tx("size.own") + QStringLiteral(" ") + joined(m_s.ownW, m_s.ownH) : tx("size.own"), {}, true, own, [this] {
        const core::RenderFrame f = core::renderFrame(m_s, m_w, m_h);
        const double most = core::renderMost(m_s.codec);
        // Меню ещё закрывается: своё окошко — сразу после него
        QTimer::singleShot(0, this, [this, f, most] {
            (new NumbersPopup(this, {{tx("size.width"), double(f.w), 16, most, 0}, {tx("size.height"), double(f.h), 16, most, 0}}, [this](const QList<double> &v) {
                change([&](RenderSetup &x) { x.size = RenderSize::Own; x.ownW = int(v[0]) / 2 * 2; x.ownH = int(v[1]) / 2 * 2; });
            }))->openAt(m_size);
        });
    }};
    return r;
}

QList<MenuItem> RenderWindow::codecItems() {
    QList<MenuItem> r;
    for (const RenderCodec c : core::renderCodecs(m_s.box)) {
        r << MenuItem{codecName(c), {}, true, c == m_s.codec, [this, c] { change([c](RenderSetup &s) { s.codec = c; }); }};
    }
    return r;
}

QList<MenuItem> RenderWindow::setsItems() {
    const QString now = presetName();
    const bool own = ownAt(now) >= 0;
    return {{tx("render.sets.save"), {}, true, false, [this] { savePreset({}); }},
            {tx("render.sets.rename"), {}, own, false, [this, now] { savePreset(now); }},
            {tx("render.sets.drop"), {}, own, false, [this, now] {
                (new Question(this, tx("render.sets.drop.ask").arg(now), tx("render.sets.drop.text"), {{tx("cancel"), {}}, {tx("render.sets.drop"), [this, now](bool) {
                    if (const int i = ownAt(now); i >= 0) m_ask.own.erase(m_ask.own.begin() + i);
                    if (onPresets) onPresets(m_ask.own);
                    refresh();
                }}}))->ask();
            }}};
}

void RenderWindow::savePreset(const QString &was) {
    auto *w = new NameDialog(this, tx(was.isEmpty() ? "render.sets.save.title" : "render.sets.rename.title"), tx("render.sets.name"));
    w->field()->setMaxLength(kNameMost);
    w->field()->setText(was);
    w->field()->selectAll();
    w->onName = [this, was](const QString &name) { storePreset(was, name); };
    w->ask();
}

void RenderWindow::storePreset(const QString &was, const QString &name) {
    bool taken = !name.compare(tx("render.set.own"), Qt::CaseInsensitive);
    for (const core::BuiltIn b : core::kRenderPresets) taken = taken || !name.compare(builtName(b), Qt::CaseInsensitive);
    if (taken) return (new Question(this, tx("render.sets.builtin"), tx("render.sets.builtin.text"), {{tx("ok"), [](bool) {}}}))->ask();
    const auto put = [this, was, name] {
        core::RenderPreset p{name.toStdString(), m_s};
        p.setup.cpu = m_cpu;
        p.setup.subs = true;
        if (const int i = ownAt(was); !was.isEmpty() && i >= 0) { p.setup = m_ask.own[std::size_t(i)].setup; m_ask.own.erase(m_ask.own.begin() + i); }
        if (const int i = ownAt(name); i >= 0) m_ask.own[std::size_t(i)] = p;
        else m_ask.own.push_back(p);
        m_chosen = name;
        if (onPresets) onPresets(m_ask.own);
        refresh();
    };
    if (ownAt(name) >= 0 && name.compare(was, Qt::CaseInsensitive))
        return (new Question(this, tx("render.sets.there").arg(name), tx("render.sets.there.text"), {{tx("cancel"), {}}, {tx("render.replace"), [put](bool) { put(); }}}))->ask();
    put();
}

// ---------------------------------------------------------------- вид

QStringList RenderWindow::differs() const {
    QStringList r;
    if (m_s.box != RenderBox::Mp4) r << boxName(m_s.box);
    if (m_s.codec != core::renderCodecs(m_s.box)[0]) r << codecName(m_s.codec);
    if (m_s.fpsNum) r << tx("render.fps.short").arg(renderFps(m_s.fpsNum, m_s.fpsDen));
    if (m_s.cpu && !core::renderCpuOnly(m_s.codec)) r << tx("render.cpu.short");
    if (m_s.sound != core::renderSounds(m_s.box)[0]) r << soundName(m_s.sound);
    if (m_s.norm != RenderNorm::Keep) r << tx(m_s.norm == RenderNorm::Net ? "render.net.short" : "render.tv.short");
    if (!m_s.subs) r << tx("render.nosubs.short");
    if (m_s.ten && core::renderTen(m_s) == core::TenBits::Free) r << tx("render.ten");
    if (m_s.quick) r << tx("render.quick.short");
    if (m_s.clear) r << tx("render.clear.short");
    return r;
}

// Ответ приходит чуть позже: пока его нет, числа — обычного рендера
void RenderWindow::askOriginal() {
    if (!m_ask.original) return;
    const std::pair now{m_s, span()};
    if (m_copyFor == now) return;
    m_copyFor = now;
    m_copy.reset();
    m_ask.original(now.first, now.second, [w = QPointer<RenderWindow>(this), now](std::optional<double> bytes) {
        if (!w || w->m_copyFor != now || w->m_copy == bytes) return;
        w->m_copy = bytes;
        w->refresh();
    });
}

void RenderWindow::refresh() {
    askOriginal();
    const bool best = m_s.codec == RenderCodec::ProRes4444, only = core::renderCpuOnly(m_s.codec);
    const QString set = presetName();
    m_preset->setShown(set.isEmpty() ? tx("render.set.own") : set, -1, false);
    if (m_s.size == RenderSize::Own) m_size->setShown(joined(m_s.ownW, m_s.ownH), -1, false);
    else for (const MenuItem &m : sizeItems()) if (m.checked) m_size->setShown(m.text, -1, false);
    m_codec->setShown(codecName(m_s.codec), -1, false);
    m_quality->setCurrentQuiet(int(m_s.quality));
    m_quality->setEnabled(!best);
    m_quality->setToolTip(tx(best ? "render.quality.no" : "render.quality.tip"));
    QStringList boxes, sounds, fps;
    for (const RenderBox b : kBoxes) boxes << boxName(b);
    m_box->setItems(boxes, int(m_s.box));
    const auto own = m_ask.project.settings();
    for (const int f : kFps) fps << (f ? QString::number(f) : tx("render.fps.project").arg(renderFps(own->fpsNum, own->fpsDen)));
    const auto at = std::find_if(std::begin(kFps), std::end(kFps), [&](int f) { return m_s.fpsNum == f && (!f || m_s.fpsDen == 1); });
    m_fps->setItems(fps, at == std::end(kFps) ? -1 : int(at - std::begin(kFps)));
    m_fps->setShown(at == std::end(kFps) ? renderFps(m_s.fpsNum, m_s.fpsDen) : QString(), m_fps->current(), false);
    const auto s = core::renderSounds(m_s.box);
    for (const RenderSound x : s) sounds << soundName(x);
    m_sound->setItems(sounds, int(std::find(s.begin(), s.end(), m_s.sound) - s.begin()));
    m_norm->setCurrentQuiet(int(m_s.norm));

    // «Кодирует»: чего нельзя — серое, почему — в подсказке
    const core::RenderFrame f = core::renderFrame(m_s, m_w, m_h);
    const bool gpu = gpuCan(m_s);
    m_maker->setEnabled(!only);
    m_maker->setCurrentQuiet(m_s.cpu || only);
    m_maker->setItemEnabled(0, gpu);
    const core::GpuNo no = core::renderGpu(m_s, m_ask.can, f.w, f.h);
    const core::RenderCan::One *one = m_ask.can.of(m_s.codec);
    m_maker->setToolTip(only ? tx("render.maker.only").arg(codecName(m_s.codec))
                        : !gpu ? no == core::GpuNo::Size && one ? tx("render.gpu.size").arg(codecName(m_s.codec)).arg(one->most) : tx(no == core::GpuNo::Ten ? "render.gpu.ten" : "render.gpu.codec").arg(codecName(m_s.codec))
                        : QString());

    const core::TenBits ten = core::renderTen(m_s);
    m_checks[Subs]->setChecked(m_s.subs);
    m_checks[Ten]->setChecked(m_s.ten);
    m_checks[Ten]->setEnabled(ten == core::TenBits::Free);
    m_checks[Ten]->setToolTip(tx(ten == core::TenBits::Never ? "render.ten.no" : ten == core::TenBits::Always ? "render.ten.always" : "render.ten.tip"));
    m_checks[Quick]->setChecked(m_s.quick);
    m_checks[Quick]->setEnabled(!best);
    const bool clear = core::renderCanClear(m_s.box, m_s.codec);
    m_checks[Clear]->setChecked(m_s.clear);
    m_checks[Clear]->setEnabled(clear);
    m_checks[Clear]->setToolTip(clear ? QString() : tx("render.clear.no"));

    // Числа
    const RenderOrder o = order();
    const core::RenderJob job{m_s, o.frame, o.clock, m_ask.sound};
    const core::ShownSize b = core::renderShownSize(o.bytes);
    m_values[0]->setText(tx(b.giga ? "render.about.gb" : "render.about.mb").arg(QLocale(QLocale::Russian).toString(b.value, 'f', b.giga ? 1 : 0)));
    core::RenderTime t = core::renderTime(job, m_ask.lessons);
    if (const double more = m_ask.erasing ? m_ask.erasing(o.span) : 0; more > 0) t = {t.seconds + more, false};
    const core::ShownTime v = core::renderShownTime(t.seconds);
    const QString time = v.hours ? v.minutes ? tx("render.about.hm").arg(v.hours).arg(v.minutes) : tx("render.about.h").arg(v.hours) : v.minutes ? tx("render.about.m").arg(v.minutes) : tx("render.about.s").arg(v.seconds);
    m_values[1]->setText(m_copy ? tx("render.about.few") : t.known ? time : tx("render.guess").arg(time));
    m_values[2]->setText(renderLength(qMax(1., job.seconds())));

    QStringList notes;
    if (m_copy) notes << tx("render.copy");
    if (m_replaced && m_ask.known) notes << tx("render.replaced");
    if (o.frame.bars()) notes << tx("render.bars").arg(joined(o.frame.picW, o.frame.picH));
    if (o.frame.picW > m_w || o.frame.picH > m_h) notes << tx("render.bigger");
    if (!m_s.subs) notes << tx("render.nosubs");
    m_note->setText(m_why.isEmpty() ? notes.join(u' ') : m_why);
    m_note->setColor(m_why.isEmpty() ? kGray : kError);
    m_start->setEnabled(m_ask.known && !m_busy);
    m_more->setText(tx(m_open ? "render.less" : "render.more"));
    m_more->setIconName(m_open ? QStringLiteral("up") : QStringLiteral("dn"));
    m_extra->setText(m_open ? QString() : differs().join(QStringLiteral(" · ")));
    arrange();
}

// На низком экране (крупный масштаб) строки чуть ближе: «Начать рендер» всегда видно
void RenderWindow::arrange() {
    const int was = height(), most = parentWidget() ? parentWidget()->screen()->availableGeometry().height() : INT_MAX;
    int high = 0;
    for (int tight = 0; tight < 3; ++tight) if ((high = arrange(tight)) <= most) break;
    setBodyHeight(high);
    // «Ещё» открыли — окно растёт вниз, но не за край программы
    if (isVisible() && height() != was && parentWidget()) {
        const int bottom = parentWidget()->mapToGlobal(QPoint(0, parentWidget()->height())).y(), top = parentWidget()->mapToGlobal(QPoint()).y();
        const int over = pos().y() + kMargin + body().height() - bottom;
        if (over > 0) move(pos().x(), qMax(top - kMargin, pos().y() - over));
    }
    update();
}
int RenderWindow::arrange(int tight) {
    const int row = tight ? 24 : kRow, gap = tight ? 4 : kGap, line = tight > 1 ? 22 : 26, under = tight > 1 ? 10 : 18;
    const int left = body().left(), x = left + kField, right = left + kWide - kSide, half = (kFieldWide - gap) / 2;
    int y = body().top() + kHeader + 4;
    const auto name = [&](Label *l) { l->setGeometry(left + kSide, y, kName, row); };
    name(m_names[0]);
    m_preset->setGeometry(x, y, kFieldWide - 28 - gap, row);
    m_sets->setGeometry(right - 28, y, 28, row);
    y += row + gap;
    name(m_names[1]);
    m_size->setGeometry(x, y, kFieldWide, row);
    y += row + gap;
    name(m_names[2]);
    m_quality->setGeometry(x, y, kFieldWide, row);
    y += row + gap;
    if (m_range) {
        m_part->setGeometry(x, y, qMin(kFieldWide, m_part->sizeHint().width()), 26);
        y += 26 + gap;
    }
    y += 3 + gap;
    name(m_names[3]);
    m_name->setGeometry(x, y, kFieldWide, row);
    y += row + gap;
    name(m_names[4]);
    const int browse = m_browse->sizeHint().width();
    m_browse->setGeometry(right - browse, y, browse, row);
    m_folder->setGeometry(x, y, kFieldWide - browse - gap, row);
    y += row + gap;

    for (QWidget *w : std::initializer_list<QWidget *>{m_box, m_codec, m_fps, m_maker, m_sound, m_norm}) w->setVisible(m_open);
    for (Label *l : m_rare) l->setVisible(m_open);
    for (CheckBox *c : m_checks) c->setVisible(m_open);
    m_line = 0;
    if (m_open) {
        y += 6;
        m_line = y;
        y += 1 + 13;
        name(m_rare[0]);
        m_box->setGeometry(x, y, half, row);
        m_codec->setGeometry(right - half, y, half, row);
        y += row + 7;
        name(m_rare[1]);
        m_fps->setGeometry(x, y, kFieldWide, row);
        y += row + 7;
        name(m_rare[2]);
        m_maker->setGeometry(x, y, kFieldWide, row);
        y += row + 7;
        name(m_rare[3]);
        m_sound->setGeometry(x, y, half, row);
        m_norm->setGeometry(right - half, y, half, row);
        y += row + 7 + 3;
        const int second = left + kSide + qRound((kWide - 2 * kSide - 14) * 1.25 / 2.25) + 14;
        for (int i = 0; i < int(m_checks.size()); ++i) {
            CheckBox *c = m_checks[std::size_t(i)];
            c->setGeometry(i % 2 ? second : left + kSide, y + i / 2 * line, c->sizeHint().width(), line);
        }
        y += 3 * line + gap;
    }
    y += 6;
    // Числа в ряд, под ними — предупреждение, если есть о чём
    const int wide = kWide - 2 * kSide;
    int at = left + kSide + 14, high = 10 + 16 + 2 + 17;
    for (std::size_t i = 0; i < m_heads.size(); ++i) {
        const int w = qMax(m_heads[i]->sizeHint().width(), m_values[i]->sizeHint().width());
        m_heads[i]->setGeometry(at, y + 10, w, 16);
        m_values[i]->setGeometry(at, y + 10 + 16 + 2, w, 17);
        at += w + 26;
    }
    m_note->setVisible(!m_note->text().isEmpty());
    if (!m_note->text().isEmpty()) {
        const int h = tight > 1 ? qMin(18, m_note->heightForWidth(wide - 28)) : m_note->heightForWidth(wide - 28);
        m_note->setToolTip(tight > 1 ? m_note->text() : QString());
        m_note->setGeometry(left + kSide + 14, y + high + 6, wide - 28, h);
        high += 6 + h;
    }
    high += 10;
    m_plate = QRect(left + kSide, y, wide, high);
    y += high + under;
    const int start = m_start->sizeHint().width(), cancel = m_cancel->sizeHint().width(), more = m_more->sizeHint().width();
    m_start->setGeometry(right - start, y, start, row);
    m_cancel->setGeometry(right - start - gap - cancel, y, cancel, row);
    m_more->setGeometry(left + kSide, y, more, row);
    m_extra->setGeometry(left + kSide + more + gap, y, qMax(0, m_cancel->x() - gap - (left + kSide + more + gap)), row);
    m_extra->setToolTip(m_extra->sizeHint().width() > m_extra->width() ? m_extra->text() : QString());
    return y + row + under - body().top();
}

void RenderWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_line) p.fillRect(QRect(body().left() + kSide, m_line, kWide - 2 * kSide, 1), QColor(0x3d, 0x3d, 0x3d));
    round(p, m_plate, 8, QColor(0x32, 0x32, 0x32));
}

// ---------------------------------------------------------------- начать

void RenderWindow::open() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qMax(0, (o.height() - b.height()) / 2)}, true, true);
    m_name->setFocus();
    m_name->selectAll();
}

void RenderWindow::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) return start();
    Dialog::keyPressEvent(e);
}

void RenderWindow::setBusy(bool on) {
    m_busy = on;
    m_start->setEnabled(m_ask.known && !m_busy);
}

void RenderWindow::refuse(const QString &why, Field field) {
    m_why = why;
    refresh();
    if (field == Field::None) return;
    TextField *f = field == Field::Name ? m_name : m_folder;
    f->setError(why);
    f->setFocus();
    f->selectAll();
}

void RenderWindow::start() {
    if (!m_start->isEnabled()) return;
    m_why.clear();
    m_name->setError({});
    m_folder->setError({});
    refresh();
    const QString name = typed();
    if (name.isEmpty()) return refuse(tx("render.no.name"), Field::Name);
    if (!core::renderNameFits(name.toStdString(), m_s.box)) return refuse(tx("render.long"), Field::Name);
    if (onStart) onStart(order());
}
