#include "decortab.h"
#include "picturelook.h"
#include "cutout.h"
#include "keyrules.h"
#include "options.h"
#include "timecode.h"
#include <QPainterPath>
#include <cmath>
#include <QApplication>
#include <QLineEdit>

using namespace theme;

namespace {
constexpr QRgb kRowPick = 0xff1f3354, kRowTime = 0xffb3c6e8, kSmall = 0xff3a3f45, kRowOver = 0xff2b2b2b;

Button *plain(const QString &text) { auto *b = new Button(Button::Normal, text); b->setFill(QColor(0x2d, 0x2d, 0x2d)); return b; }
bool isPicture(const core::Project &p, const core::Clip &c) {
    const auto m = p.get<core::Media>(c.media);
    return m && m->type == int(core::MediaType::Image);
}
QString nameOf(const core::Project &p, const core::Clip &c) {
    const auto m = p.get<core::Media>(c.media);
    return m ? QString::fromStdString(m->path).section(u'/', -1).section(u'\\', -1) : QString();
}
bool lockedOn(const core::Project &p, const core::Id &track) { const auto t = p.get<core::Track>(track); return !t || t->locked; }
// Картинка целиком в маленьком кадре
void paintInto(QPainter &p, const QRectF &r, const QImage &i) {
    if (i.isNull()) return;
    const QSizeF s = QSizeF(i.size()).scaled(r.size(), Qt::KeepAspectRatio);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(r.center() - QPointF(s.width() / 2, s.height() / 2), s), i);
}
}  // namespace

void paintStrokes(QPainter &p, const QRectF &r, const core::Strokes &all, double aspect) {
    double l = 1e9, t = 1e9, rr = -1e9, b = -1e9;
    for (const auto &s : all) for (const auto &d : s.dots) { l = std::min(l, d.x * aspect); rr = std::max(rr, d.x * aspect); t = std::min(t, d.y); b = std::max(b, d.y); }
    if (l > rr) return;
    const QRectF in = r.adjusted(5, 5, -5, -5);
    const double k = std::min(in.width() / std::max(1e-3, rr - l), in.height() / std::max(1e-3, b - t));
    const auto at = [&](const core::Dot &d) { return QPointF(in.center().x() + (d.x * aspect - (l + rr) / 2) * k, in.center().y() + (d.y - (t + b) / 2) * k); };
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    for (const auto &s : all) {
        if (s.dots.empty()) continue;
        QPolygonF line;
        for (const auto &d : s.dots) line << at(d);
        QColor c(QString::fromStdString(s.color).left(7));
        if (s.color.size() == 9) c.setAlpha(QString::fromStdString(s.color).right(2).toInt(nullptr, 16));
        p.setPen(QPen(c, qBound(1.8, s.width / 1080 * k, 4.), Qt::SolidLine, Qt::RoundCap, s.sharp ? Qt::MiterJoin : Qt::RoundJoin));
        p.setBrush(s.fill && s.dots.size() > 2 ? QBrush(c) : QBrush(Qt::NoBrush));
        if (line.size() == 1) p.drawPoint(line[0]);
        else if (s.fill) p.drawPolygon(line);
        else p.drawPolyline(line);
    }
    p.restore();
}

// ---------------------------------------------------------------- строки слева

DecorRow::DecorRow(const core::Id &id, const QString &name, const QString &time) : m_id(id), m_name(name), m_time(time) {
    setAccessibleName(name);
    setFixedHeight(37);
}
void DecorRow::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_picked) round(p, rect(), 5, QColor::fromRgb(kRowPick));
    else if (hot()) round(p, rect(), 5, QColor::fromRgb(kRowOver));
    const QRectF pic(8, 5, 48, 27);
    round(p, pic, 3, QColor::fromRgb(kSmall));
    if (picture) { p.save(); QPainterPath c; c.addRoundedRect(pic, 3, 3); p.setClipPath(c); picture(p, pic); p.restore(); }
    const double time = std::ceil(textWidth(m_time, inter(12)));
    theme::text(p, QRectF(width() - 8 - time - 2, 0, time + 2, height()), Qt::AlignRight | Qt::AlignVCenter, m_time, inter(12), QColor::fromRgb(m_picked ? kRowTime : kGray));
    theme::text(p, QRectF(66, 0, width() - 66 - 8 - time - 10, height()), Qt::AlignLeft | Qt::AlignVCenter, m_name, inter(), QColor(kText), true);
    if (ring()) innerLine(p, rect(), 5, 1.5, QColor(kAccent));
}

WholeRow::WholeRow(const QString &name) : m_name(name), m_switch(new Switch(name, this)) {
    setAccessibleName(name);
    setFixedHeight(41);
    m_switch->setCheckable(true);
    connect(m_switch, &QAbstractButton::clicked, this, [this](bool on) { if (onTurn) onTurn(on); });
}
void WholeRow::set(const QString &state, bool on) {
    m_state = state;
    m_on = on;
    { const QSignalBlocker quiet(m_switch); m_switch->setChecked(on); }
    m_switch->setEnabled(isEnabled());
    update();
}
void WholeRow::resizeEvent(QResizeEvent *) { m_switch->setGeometry(width() - 8 - 26, (height() - 16) / 2, 26, 16); }
void WholeRow::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_picked) round(p, rect(), 5, QColor::fromRgb(kRowPick));
    else if (hot()) round(p, rect(), 5, QColor::fromRgb(kRowOver));
    const QRectF pic(8, 7, 48, 27);
    round(p, pic, 3, m_on ? QColor::fromRgb(kSmall) : QColor(0x2c, 0x3a, 0x43));
    if (m_on && picture) { p.save(); QPainterPath c; c.addRoundedRect(pic, 3, 3); p.setClipPath(c); picture(p, pic); p.restore(); }
    if (!m_on) {
        QPen pen(QColor(0x5a, 0x5a, 0x5a), 1);
        pen.setDashPattern({3, 2.5});
        pen.setCapStyle(Qt::FlatCap);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(pic.adjusted(.7, .7, -.7, -.7), 2.5, 2.5);
    }
    const double w = width() - 66 - 8 - 26 - 10;
    theme::text(p, QRectF(66, 4, w, 17), Qt::AlignLeft | Qt::AlignVCenter, m_name, inter(), QColor(kText), true);
    theme::text(p, QRectF(66, 21, w, 16), Qt::AlignLeft | Qt::AlignVCenter, m_state, inter(12), QColor::fromRgb(m_picked ? kRowTime : kGray), true);
    if (ring()) innerLine(p, rect(), 5, 1.5, QColor(kAccent));
}

// ---------------------------------------------------------------- водяной знак

void MarkTab::showMark(const core::Project &p) {
    m_whole = p;
    m_mark = core::markOf(p);
    onEdit = [this](core::Project stage, const QString &title, const QString &merge) {
        // Шрифт и анимации пишет общая панель надписи: у знака свои названия шагов
        const QString own = tx("decor.mark");
        if (onMark) onMark(typed(core::markFrom(stage, m_mark)), title.startsWith(own) ? title : title == tx("step.look.font") ? tx("step.mark.font") : tx("step.mark.anim"), merge);
    };
    onLive = [this](const core::Project &stage) { if (onMarkLive) onMarkLive(typed(core::markFrom(stage, m_mark))); };
    m_project = core::markStage(p, m_mark);
    m_picked = {core::kMark};
    m_current = core::kMark;
    m_level = core::Level::Cue;
    m_all = 1;
    if (const QString s = shape(); s != m_shape || !m_body) { m_shape = s; buildRight(); } else fill();
}
QString MarkTab::shape() const { return QStringLiteral("%1%2%3").arg(m_mark.corners ? 1 : m_whole.get<core::Mask>(core::bindFrom(m_mark.bind).mask) ? 2 : 0).arg(style().box).arg(style().glow); }
void MarkTab::follow(const core::Id &mask) {
    change("step.mark.follow", [&](core::WaterMark &m) {
        core::Project p = m_whole;
        m.corners = false;
        core::setMark(p, m);
        core::bindTo(p, {core::kMark}, mask, place().time);
        m.bind = core::markOf(p).bind;
    });
}
// Текст печатают, а меняют размер: на видео остаётся то, что в поле
core::WaterMark MarkTab::typed(core::WaterMark m) const { if (m_text && m_text->isModified()) m.text = m_text->text().trimmed().toStdString(); return m; }
void MarkTab::focusText() { if (m_text) { m_text->setFocus(); m_text->selectAll(); } }

void MarkTab::change(const char *title, const std::function<void(core::WaterMark &)> &f, const QString &merge) {
    if (refuse && refuse()) return fill();
    core::WaterMark m = typed(m_mark);
    f(m);
    if (m == m_mark) return fill();
    if (onMark) onMark(m, tx(title), merge);
}

QHBoxLayout *MarkTab::number(QBoxLayout *v, const char *name, double min, double max, double low, double high, const char *title, std::function<double(const core::CueStyle &)> read, std::function<void(core::CueStyle &, double)> write, const QString &unit, bool curved) {
    Range r{min, max, 1, 1, unit, {}, {}};
    r.place = [=](double x) { const double k = qBound(0., (x - low) / (high - low), 1.); return curved ? std::sqrt(k) : k; };
    r.value = [=](double k) { return std::round(low + (curved ? k * k : k) * (high - low)); };
    return amount(v, tx(name), r, title, [this, read](const core::Project &p) -> std::optional<double> { return read(styleIn(p)); },
                  [this, write](core::Project &p, double x) { core::restyleAt(p, m_level, m_picked, place(), [&](core::CueStyle &s) { write(s, x); }); }, 46);
}

void MarkTab::buildRight() {
    using S = core::CueStyle;
    m_fill.clear();
    if (m_body) { m_body->hide(); m_body->deleteLater(); }
    m_body = new QWidget;
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    auto *h = new QHBoxLayout;
    auto *title = new Label(tx("decor.mark"), 13, 600);
    title->setFixedHeight(28);
    h->addWidget(title, 1);
    auto *on = new Switch(tx("decor.mark"));
    on->setCheckable(true);
    connect(on, &QAbstractButton::clicked, this, [this](bool x) { if (onTurn) onTurn(x); });
    m_fill.push_back([this, on] { const QSignalBlocker quiet(on); on->setChecked(m_mark.on); });
    h->addWidget(on);
    v->addLayout(h);
    // ---- текст: на видео сразу, шаг отмены — когда вышли из поля
    h = line(v, tx("mark.text"));
    m_text = new TextField(tx("mark.text"));
    m_text->setPlaceholderText(tx("mark.text.hint"));
    m_text->setMaxLength(300);
    m_text->setMinimumWidth(40);
    connect(m_text, &QLineEdit::textEdited, this, [this](const QString &t) { core::WaterMark m = m_mark; m.text = t.toStdString(); if (onMarkLive) onMarkLive(m); });
    const auto write = [this] {
        if (!m_text || !m_text->isModified()) return;
        m_text->setModified(false);
        change("step.mark.text", [t = m_text->text().trimmed().toStdString()](core::WaterMark &m) { m.text = t; });
    };
    connect(m_text, &QLineEdit::editingFinished, this, write);
    m_fill.push_back([this] { if (m_text && !m_text->isModified()) { if (const QString t = QString::fromStdString(m_mark.text); m_text->text() != t) m_text->setText(t); } });
    h->addWidget(m_text, 1);
    // ---- шрифт
    h = line(v, tx("look.font"));
    auto *font = new ComboBox(tx("look.font"), {});
    font->setMinimumWidth(40);
    pickFont(font);
    h->addWidget(font, 1);
    auto *weight = new ComboBox(tx("look.weight"), {tx("look.plain"), tx("look.bold"), tx("look.italic"), tx("look.bold.italic")});
    weight->setFixedWidth(88);
    weight->onChange = [this](int i) { set("step.mark.weight", [&](S &s) { s.bold = i & 1; s.italic = i & 2; }); };
    m_fill.push_back([this, weight] { const S s = style(); weight->setCurrentQuiet((s.bold ? 1 : 0) + (s.italic ? 2 : 0)); weight->setToolTip(weight->currentText()); });
    h->addWidget(weight);
    h = number(v, "look.size", .1, 2000, 8, 200, "step.mark.size", [](const S &s) { return s.size; }, [](S &s, double x) { S n = s; n.size = x; s = core::dressed(s, n); });
    color(h, "color.mark", "step.mark.color", [](S &s) -> std::string & { return s.color; });
    number(v, "pro.opacity", 0, 100, 0, 100, "step.mark.opacity", [](const S &s) { return s.opacity; }, [](S &s, double x) { s.opacity = x; }, tx("unit.percent"));
    v->addWidget(new board::Rule(4));
    // ---- где
    h = line(v, tx("mark.where"));
    auto *where_ = new ComboBox(tx("mark.where"), {tx("mark.still"), tx("mark.corners")});
    where_->setToolTip(tx("mark.corners.tip"));
    const auto led = [this] { const core::Id m = core::bindFrom(m_mark.bind).mask; return !m_mark.corners && m_whole.get<core::Mask>(m) ? m : core::Id(); };
    where_->more = [this, led] {
        MenuItem m;
        m.text = tx("mark.follow");
        m.checked = bool(led());
        const auto near_ = leadItems(m_whole, {core::kMark}, place().time, led(), [this](const core::Id &mask) { QMetaObject::invokeMethod(this, [this, mask] { follow(mask); }, Qt::QueuedConnection); });
        m.enabled = near_.first().enabled;                     // масок нет — ехать не за кем
        if (!m.enabled) m.hint = tx("mark.follow.none");
        else if (!m.checked) m.run = [this] {                  // ближайшая к курсору; другую выбирают строкой ниже
            const std::int64_t t = place().time;
            core::Id best;
            std::int64_t least = 0;
            for (const core::Id &id : core::leadsFor(m_whole, {core::kMark})) { const auto k = m_whole.get<core::Mask>(id); const std::int64_t away = t < k->start ? k->start - t : t >= k->end ? t - k->end + 1 : 0; if (!best || away < least) { best = id; least = away; } }
            QMetaObject::invokeMethod(this, [this, best] { follow(best); }, Qt::QueuedConnection);
        };
        return QList<MenuItem>{m};
    };
    where_->onChange = [this](int i) { QMetaObject::invokeMethod(this, [this, i] { change("step.mark.where", [i](core::WaterMark &m) { m.corners = i == 1; m.bind = {}; }); }, Qt::QueuedConnection); };
    m_fill.push_back([this, where_, led] { if (led()) where_->setShown(tx("mark.follow"), -1, false); else where_->setShown({}, m_mark.corners ? 1 : 0, false); });
    h->addWidget(where_, 1);
    if (led()) {
        h = line(v, tx("mark.behind"));
        auto *behind = new ComboBox(tx("mark.behind"), {});
        behind->setMinimumWidth(40);
        behind->more = [this, led] { return leadItems(m_whole, {core::kMark}, place().time, led(), [this](const core::Id &mask) { QMetaObject::invokeMethod(this, [this, mask] { follow(mask); }, Qt::QueuedConnection); }); };
        behind->onStep = [](int) {};
        m_fill.push_back([this, behind, led] { behind->setShown(leadName(m_whole, led()), -1, false); });
        h->addWidget(behind, 1);
        auto *how = new Label(tx("mark.follow.how"), 12.5, 400, kGray);
        how->setWrap(1.45);
        v->addWidget(how);
    }
    if (m_mark.corners) {
        h = line(v, tx("mark.every"));
        auto *n = new NumberField(tx("mark.every"), 10, 1, 3600);
        n->setUnit(tx("unit.s"));
        n->setFixedSize(74, 28);
        n->onChange = [this](double x) { change("step.mark.every", [x](core::WaterMark &m) { m.seconds = int(x); }); };
        m_fill.push_back([this, n] { n->setQuiet(m_mark.seconds); });
        h->addWidget(n);
        h->addStretch();
    }
    h = line(v, tx("look.appear"));
    auto *appear = new ComboBox(tx("look.appear"), {});
    appear->onOpen = [this, appear] { openAnims(appear); };
    m_fill.push_back([this, appear] {
        S s = style();
        QString name = animName(core::AnimPart::In, 0);
        for (const auto part : {core::AnimPart::Loop, core::AnimPart::Out, core::AnimPart::In}) if (const int k = core::animOf(s, part); k) name = animName(part, k);
        appear->setShown(name, 0, false);
    });
    h->addWidget(appear, 1);
    // ---- закрытые разделы
    v->addSpacing(4);
    auto *all = new QVBoxLayout;
    all->setSpacing(0);
    v->addLayout(all);
    const auto yes = [](bool x) { return tx(x ? "sound.yes" : "sound.no"); };
    if (auto *in = section(all, QStringLiteral("outline"), tx("look.outline"), [this, yes](const core::Project &p) { const S s = styleIn(p); return yes(s.outline.on && s.outline.width > 0); })) {
        h = number(in, "look.thick", 0, 300, 0, 40, "step.mark.outline", [](const S &s) { return s.outline.on ? s.outline.width : 0; }, [](S &s, double x) { s.outline.on = x > 0; if (x > 0) s.outline.width = x; });
        color(h, "color.outline", "step.mark.outline", [](S &s) -> std::string & { return s.outline.color; });
    }
    if (auto *in = section(all, QStringLiteral("shadow"), tx("look.shadow"), [this, yes](const core::Project &p) { const S s = styleIn(p); return yes(s.shadow && s.shadowShift > 0); })) {
        h = number(in, "look.shift", 0, 300, 0, 40, "step.mark.shadow", [](const S &s) { return s.shadow ? s.shadowShift : 0; }, [](S &s, double x) { s.shadow = x > 0; if (x > 0) s.shadowShift = x; });
        color(h, "color.shadow", "step.mark.shadow", [](S &s) -> std::string & { return s.shadowColor; });
    }
    if (auto *in = section(all, QStringLiteral("back"), tx("mark.fill"), [this, yes](const core::Project &p) { const S s = styleIn(p); return yes(s.box || s.glow); })) {
        const auto toggle = [&](const char *name, const char *step, bool S::*what) {
            auto *row = line(in, tx(name));
            row->addStretch();
            auto *k = new Switch(tx(name));
            k->setCheckable(true);
            k->setChecked(style().*what);
            // Состав панели меняется, а выключатель в ней — поэтому не из его же нажатия
            connect(k, &QAbstractButton::clicked, this, [this, step, what](bool x) { QMetaObject::invokeMethod(this, [this, step, what, x] { set(step, [&](S &s) { s.*what = x; }); }, Qt::QueuedConnection); });
            row->addWidget(k);
            return style().*what;
        };
        if (toggle("look.back", "step.mark.back", &S::box)) {
            h = number(in, "pro.opacity", 0, 100, 0, 100, "step.mark.back", [](const S &s) { return s.boxOpacity; }, [](S &s, double x) { s.boxOpacity = x; }, tx("unit.percent"));
            color(h, "color.back", "step.mark.back", [](S &s) -> std::string & { return s.boxColor; });
            number(in, "look.pad", 0, 600, 0, 120, "step.mark.back", [](const S &s) { return s.boxPad; }, [](S &s, double x) { s.boxPad = x; });
            number(in, "look.radius", 0, 600, 0, 80, "step.mark.back", [](const S &s) { return s.boxRadius; }, [](S &s, double x) { s.boxRadius = x; });
        }
        if (toggle("look.glow", "step.mark.glow", &S::glow)) {
            h = number(in, "look.power", 0, 100, 0, 100, "step.mark.glow", [](const S &s) { return s.glowPower; }, [](S &s, double x) { s.glowPower = x; }, tx("unit.percent"));
            color(h, "color.glow", "step.mark.glow", [](S &s) -> std::string & { return s.glowColor; });
            number(in, "look.wide", 0, 500, 0, 80, "step.mark.glow", [](const S &s) { return s.glowWidth; }, [](S &s, double x) { s.glowWidth = x; });
        }
    }
    if (auto *in = section(all, QStringLiteral("turn"), tx("mark.turn"), [this](const core::Project &p) { return QString::number(std::round(styleIn(p).turn * 10) / 10).replace(u'.', u',') + QStringLiteral("°"); })) {
        number(in, "pro.turn", -180, 180, -180, 180, "step.mark.turn", [](const S &s) { return s.turn; }, [](S &s, double x) { s.turn = x; }, QStringLiteral("°"));
        number(in, "look.between", -50, 500, -20, 100, "step.mark.between", [](const S &s) { return s.letters; }, [](S &s, double x) { s.letters = x; });
    }
    settle();
    fill();
}

// ---------------------------------------------------------------- вкладка

DecorTab::DecorTab(SidePanel &left, SidePanel &right, Settings &settings, QObject *parent) : Board(settings, QStringLiteral("decorOpen"), right.page(Tab::Decor), parent), m_small(this) {
    QWidget *page = left.page(Tab::Decor);
    m_picture = dynamic_cast<Button *>(page->findChild<QWidget *>(QStringLiteral("picture")));
    m_draw = dynamic_cast<Button *>(page->findChild<QWidget *>(QStringLiteral("draw")));
    m_empty = page->findChild<QWidget *>(QStringLiteral("empty"));
    m_list = page->findChild<QWidget *>(QStringLiteral("list"));
    connect(m_picture, &QAbstractButton::clicked, this, [this] { if (onPicture) onPicture(); });
    connect(m_draw, &QAbstractButton::clicked, this, [this] { if (onPencil) onPencil(); });
    auto *l = new QVBoxLayout(m_list);
    l->setContentsMargins(0, 0, 0, 14);
    l->setSpacing(6);
    m_listTitle = new Label(tx("decor.list"), 12, 400, kGray);
    m_listTitle->setFixedHeight(24);
    auto *head = new QHBoxLayout;
    head->setContentsMargins(4, 0, 4, 0);
    head->addWidget(m_listTitle);
    l->addLayout(head);
    m_listBox = new QWidget;
    auto *box = new QVBoxLayout(m_listBox);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(6);
    l->addWidget(m_listBox);
    m_list->hide();
    auto *whole = static_cast<QVBoxLayout *>(page->findChild<QWidget *>(QStringLiteral("whole"))->layout());
    m_markRow = new WholeRow(tx("decor.mark"));
    m_coverRow = new WholeRow(tx("decor.cover"));
    for (auto [row, w] : {std::pair(m_markRow, What::Mark), std::pair(m_coverRow, What::Cover)}) {
        whole->addWidget(row);
        connect(row, &QAbstractButton::clicked, this, [this, w = w] { choose(w); });
    }
    m_markRow->onTurn = [this](bool on) { choose(What::Mark); if (onMarkTurn) onMarkTurn(on); };
    m_coverRow->onTurn = [this](bool on) { choose(What::Cover); if (onCoverTurn) onCoverTurn(on); };
    m_markRow->picture = [this](QPainter &p, const QRectF &r) { theme::text(p, r.adjusted(3, 0, -3, 0), Qt::AlignCenter, QString::fromStdString(core::markOf(m_project).text).left(4), inter(8, 700), QColor(kWhite), true); };
    m_coverRow->picture = [this](QPainter &p, const QRectF &r) {
        if (const auto m = m_project.get<core::Media>(core::coverOf(m_project).media)) paintInto(p, r, m_small.get(*m, qRound(48 * p.device()->devicePixelRatioF())));
    };
    m_markPage = new QWidget;
    auto *mv = new QVBoxLayout(m_markPage);
    mv->setContentsMargins(0, 0, 0, 0);
    mv->setSpacing(6);
    mv->addStretch();
    m_markPage->hide();
    m_mark = new MarkTab(m_markPage, settings, this);
    m_mark->refuse = [this] { return refuse && refuse(); };
    m_mark->onTurn = [this](bool on) { if (onMarkTurn) onMarkTurn(on); };
    static_cast<QVBoxLayout *>(m_right->layout())->addWidget(m_markPage, 1);
    connect(&m_small, &SmallPictures::changed, this, [this] { for (DecorRow *r : m_rows) r->update(); m_coverRow->update(); fill(); });
    buildRight();
    fillWhole();
}

double DecorTab::unitHigh(const core::Clip &c) const {
    const auto s = m_project.settings();
    const double unit = 1080. / std::min(s->width, s->height), shape = pictureShape ? pictureShape(c.media) : 0;
    return shape > 0 ? std::min(s->height * unit, s->width * unit / shape) : s->height * unit;
}

void DecorTab::show(const core::Project &p, const core::Picked &picked, const core::Id &taken, std::int64_t time) {
    m_project = p;
    m_at = time;
    m_clips.clear();
    m_drawing = {};
    std::vector<std::pair<std::int64_t, core::Id>> order;
    for (const core::Id &id : picked) {
        if (const auto c = p.get<core::Clip>(id); c && isPicture(p, *c)) order.push_back({c->start, id});
        if (p.get<core::Drawing>(id) && (!m_drawing || id == taken)) m_drawing = id;
    }
    std::sort(order.begin(), order.end());
    for (const auto &x : order) m_clips.push_back(x.second);
    if (p.get<core::Drawing>(taken) && picked.contains(taken)) m_clips.clear();
    const What was = m_what;
    // Знак и обложка остаются открытыми, пока не выбрали клип
    if (!m_clips.empty() && (picked != m_picked || (m_what != What::Mark && m_what != What::Cover))) m_what = What::Clips;
    else if (m_drawing && (picked != m_picked || (m_what != What::Mark && m_what != What::Cover))) m_what = What::Drawing;
    else if (m_what == What::Clips || m_what == What::Drawing) m_what = What::None;
    if (p.at && (m_what == What::Mark || m_what == What::Cover)) m_what = What::None;       // внутри составного их нет
    m_picked = picked;
    m_taken = taken;
    buildLeft();
    fillWhole();
    if (signature() != m_built) buildRight(); else if (m_what == What::Mark) m_mark->showMark(m_project); else fill();
    if (was != m_what && onWhat) onWhat();
}

void DecorTab::setTime(std::int64_t time) {
    if (time == m_at) return;
    m_at = time;
    if (m_what == What::Clips) fill();
}

void DecorTab::choose(What w) {
    if (w == m_what || !m_markRow->isEnabled()) return;
    if (auto *f = qobject_cast<QLineEdit *>(QApplication::focusWidget())) f->clearFocus();       // набранное — прежнему выделению
    m_what = w;
    m_picked.clear();
    m_clips.clear();
    m_drawing = {};
    if (onPick) onPick({});
    for (DecorRow *r : m_rows) r->setPicked(false);
    fillWhole();
    if (signature() != m_built) buildRight();
    if (onWhat) onWhat();
}

void DecorTab::setPencil(bool on) {
    if (on == m_pencil) return;
    m_pencil = on;
    if (on && (m_what == What::Mark || m_what == What::Cover)) m_what = What::None;
    fillWhole();
    if (signature() != m_built) buildRight();
}

void DecorTab::fillMark(const core::WaterMark &m) { m_markRow->set(m.on ? m.text.empty() ? tx("mark.text.none") : QString::fromStdString(m.text) : tx("decor.mark.off"), m.on); }

void DecorTab::fillWhole() {
    const core::Cover c = core::coverOf(m_project);
    const auto file = m_project.get<core::Media>(c.media);
    for (WholeRow *r : {m_markRow, m_coverRow}) r->setEnabled(!m_project.at);
    fillMark(core::markOf(m_project));
    m_coverRow->set(!c.on ? tx("decor.cover.off") : !file ? tx("cover.none") : m_small.lost(*file) ? tx("cover.lost") : tx(c.own ? "cover.own" : "cover.frame"), c.on);
    m_markRow->setPicked(m_what == What::Mark);
    m_coverRow->setPicked(m_what == What::Cover);
}

void DecorTab::buildLeft() {
    struct One { std::int64_t start; core::Id id; QString name; };
    std::vector<One> all;
    m_project.each<core::Clip>([&](const core::Clip &c) { if (isPicture(m_project, c)) all.push_back({c.start, c.id, nameOf(m_project, c)}); });
    m_project.each<core::Drawing>([&](const core::Drawing &d) { all.push_back({d.start, d.id, QString::fromStdString(d.name)}); });
    std::sort(all.begin(), all.end(), [](const One &a, const One &b) { return std::pair(a.start, a.id) < std::pair(b.start, b.id); });
    std::string now;
    for (const One &x : all) now += x.id.text() + std::to_string(x.start) + x.name.toStdString() + "|";
    m_empty->setVisible(all.empty());
    m_list->setVisible(!all.empty());
    if (now != m_listed) {
        m_listed = now;
        auto *l = static_cast<QVBoxLayout *>(m_listBox->layout());
        board::clear(l);
        m_rows.clear();
        for (const One &x : all) {
            auto *r = new DecorRow(x.id, x.name, QString::fromStdString(core::formatMark(double(x.start) / double(core::kFlicks), 1)));
            r->picture = [this, id = x.id](QPainter &p, const QRectF &box) {
                if (const auto d = m_project.get<core::Drawing>(id)) { if (d->strokes) paintStrokes(p, box, *d->strokes, double(m_project.settings()->width) / m_project.settings()->height); return; }
                const auto c = m_project.get<core::Clip>(id);
                if (const auto m = c ? m_project.get<core::Media>(c->media) : nullptr) paintInto(p, box.adjusted(8, 5, -8, -5), m_small.get(*m, qRound(48 * p.device()->devicePixelRatioF())));
            };
            r->onMenu = [this, id = x.id](const QPoint &at) { if (onMenu) onMenu(id, at); };
            connect(r, &QAbstractButton::clicked, this, [this, id = x.id] { if (onPick) onPick(id); });
            l->addWidget(r);
            m_rows << r;
        }
    }
    for (DecorRow *r : m_rows) { r->setPicked(m_picked.contains(r->id())); r->update(); }
}

std::string DecorTab::signature() const {
    std::string s = std::to_string(int(m_what)) + (m_pencil ? "p" : "");
    if (m_what == What::Clips) for (const core::Id &id : m_clips) if (const auto c = m_project.get<core::Clip>(id)) s += id.text() + c->media.text() + (lockedOn(m_project, c->track) ? "-" : "+");
    if (m_what == What::Drawing) if (const auto d = m_project.get<core::Drawing>(m_drawing)) s += m_drawing.text() + d->name + (lockedOn(m_project, d->track) ? "-" : "+") + (optionOn(m_settings, "timeInFrames") ? "f" : "");
    return s;
}

void DecorTab::buildRight() {
    m_built = signature();
    m_fill.clear();
    auto *page = static_cast<QVBoxLayout *>(m_right->layout());
    for (QWidget *w : m_right->findChildren<QWidget *>(QStringLiteral("hint"), Qt::FindDirectChildrenOnly)) w->setVisible(m_what == What::None && !m_pencil);
    if (m_body) { m_body->hide(); m_body->deleteLater(); m_body = nullptr; }
    m_markPage->setVisible(m_what == What::Mark);
    if (m_what == What::Mark) return m_mark->showMark(m_project);
    if (m_what == What::None && !m_pencil) return;
    m_body = new QWidget;
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    if (m_what == What::Clips) picture(v);
    else if (m_what == What::Cover) cover(v);
    else drawing(v);
    page->addWidget(m_body, 1);
    m_body->show();
    page->activate();
    fill();
}

void DecorTab::picture(QBoxLayout *v) {
    const bool one = m_clips.size() == 1;
    bool closed = false;
    for (const core::Id &id : m_clips) closed = closed || lockedOn(m_project, m_project.get<core::Clip>(id)->track);
    const QString name = one ? nameOf(m_project, *m_project.get<core::Clip>(m_clips[0])) : tx("decor.many").arg(m_clips.size());
    auto *title = new Label(name, 13, 600);
    title->setFixedHeight(28);
    title->setElide(true);
    title->setToolTip(name);
    v->addWidget(title);
    auto *h = new QHBoxLayout;
    h->setSpacing(6);
    auto *cut = plain(tx("decor.cut"));
    connect(cut, &QAbstractButton::clicked, this, [this] { if (onCut) onCut(); });
    m_fill.push_back([this, cut] {
        bool can = false, back = false;
        for (const core::Id &id : m_clips) if (const auto c = m_project.get<core::Clip>(id)) { can = can || core::canCut(m_project, *c); back = back || core::canUncut(m_project, *c); }
        const bool busy = can && cutting && cutting();
        cut->setText(tx(!can && back ? "decor.uncut" : "decor.cut"));
        cut->setEnabled((can || back) && !busy);
        cut->setToolTip(busy ? tx("cut.busy") : QString());
    });
    auto *swap = plain(tx("pro.replace"));
    swap->setEnabled(one && !closed);
    connect(swap, &QAbstractButton::clicked, this, [this] { if (onReplace && !(refuse && refuse())) onReplace(m_clips.front()); });
    h->addWidget(cut);
    h->addWidget(swap);
    h->addStretch();
    v->addLayout(h);
    v->addWidget(new board::Rule(4));
    // Числа с ключами правятся по общим правилам: в ключах, если они есть
    const auto row = [&](const char *text, const Range &r, const char *step, const std::string &key, std::function<double(const core::Clip &)> k) {
        amount(v, tx(text), r, step, [this, key, k, d = r.decimals](const core::Project &p) -> std::optional<double> {
            std::optional<double> x;
            for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id)) { const double p10 = std::pow(10., d), y = std::round(core::valueNow(*c, key, at()).n.at(0) * k(*c) * p10) / p10; if (x && std::abs(*x - y) > 1e-9) return {}; x = y; }
            return x;
        }, [this, key, k](core::Project &p, double x) {
            for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id)) core::changePlace(p, id, key, {{x / k(*c)}, {}}, at(), record && record());
        }, 46);
    };
    const auto sizeAt = [](double x) { return std::sqrt(qBound(0., (x - 8) / (2160 - 8), 1.)); };
    const auto sizeOf = [](double k) { return std::round(8 + k * k * (2160 - 8)); };
    row("look.size", {8, 6000, 1, 0, {}, sizeAt, sizeOf}, "step.picture.size", "size", [this](const core::Clip &c) { return unitHigh(c); });
    row("pro.turn", {-180, 180, 1, 1, QStringLiteral("°"), {}, [](double k) { return std::round(-180 + k * 360); }}, "step.picture.turn", "turn", [](const core::Clip &) { return 1.; });
    row("pro.opacity", {0, 100, 1, 0, tx("unit.percent"), {}, [](double k) { return std::round(k * 100); }}, "step.picture.opacity", "opacity", [](const core::Clip &) { return 100.; });
    v->addWidget(new board::Rule(4));
    // Обводка и тень: включаются с исходными числами, остальное — во «Всех настройках»
    struct Toggle { const char *text, *step; bool (*on)(const core::CueStyle &); void (*set)(core::CueStyle &, bool); };
    static const Toggle toggles[] = {
        {"look.outline", "step.picture.outline", [](const core::CueStyle &s) { return s.outline.on && s.outline.width > 0; }, [](core::CueStyle &s, bool x) { s.outline.on = x; if (x && s.outline.width <= 0) s.outline.width = core::pictureStyle().outline.width; }},
        {"look.shadow", "step.picture.shadow", [](const core::CueStyle &s) { return s.shadow && (s.shadowShift > 0 || s.shadowBlur > 0); }, [](core::CueStyle &s, bool x) { s.shadow = x; if (x && s.shadowShift <= 0 && s.shadowBlur <= 0) s.shadowShift = core::pictureStyle().shadowShift; }}};
    const auto first = [this] { const auto c = m_project.get<core::Clip>(m_clips.front()); return c ? core::lookOf(*c) : core::pictureStyle(); };
    for (const Toggle &t : toggles) {
        h = line(v, tx(t.text));
        h->addStretch();
        auto *s = new Switch(tx(t.text));
        s->setCheckable(true);
        s->setEnabled(!closed);
        connect(s, &QAbstractButton::clicked, this, [this, t](bool on) { edit(t.step, [&](core::Project &p) { dress(p, [&](core::CueStyle &x) { t.set(x, on); }); }); });
        m_fill.push_back([this, s, t] {                        // включена, если есть у всех выделенных
            bool on = !m_clips.empty();
            for (const core::Id &id : m_clips) if (const auto c = m_project.get<core::Clip>(id)) on = on && t.on(core::lookOf(*c));
            const QSignalBlocker quiet(s);
            s->setChecked(on);
        });
        h->addWidget(s);
    }
    h = line(v, tx("look.appear"));
    auto *appear = new ComboBox(tx("look.appear"), {});
    appear->setEnabled(!closed);
    appear->onOpen = [this, appear] { openAnims(appear); };
    m_fill.push_back([appear, first] {
        core::CueStyle s = first();
        QString shown = animName(core::AnimPart::In, 0);
        for (const auto part : {core::AnimPart::Loop, core::AnimPart::Out, core::AnimPart::In}) if (const int k = core::animOf(s, part); k) shown = animName(part, k);
        appear->setShown(shown, 0, false);
    });
    h->addWidget(appear, 1);
    v->addStretch();
    auto *all = new Button(Button::Link, tx("look.all"));
    connect(all, &QAbstractButton::clicked, this, [this] { if (onAll) onAll(); });
    v->addWidget(all, 0, Qt::AlignLeft);
    if (closed) m_fill.push_back([this] { for (QWidget *w : m_body->findChildren<QWidget *>()) if (dynamic_cast<Slider *>(w) || dynamic_cast<TextField *>(w)) w->setEnabled(false); });
}

void DecorTab::dress(core::Project &p, const Restyle &f) const {
    for (const core::Id &id : m_clips) if (const auto c = p.get<core::Clip>(id); c && !lockedOn(p, c->track)) {
        core::CueStyle s = core::lookOf(*c);
        f(s);
        core::Clip n = *c;
        core::setLook(n, s);
        p.put(std::move(n));
    }
}

void DecorTab::openAnims(ComboBox *box) {
    if ((refuse && refuse()) || m_clips.empty()) return;
    const auto c = m_project.get<core::Clip>(m_clips.front());
    if (!c) return;
    using Part = core::AnimPart;
    auto *w = new AnimPopup(box->window(), core::lookOf(*c), true);
    m_anims = w;
    const auto demoOf = [](Part part) { return part == Part::In ? letters::Demo{core::kIn, 0, 600, false, {}} : part == Part::Out ? letters::Demo{core::kOut, 0, 500, false, {}} : letters::Demo{core::kLoop, 0, 2500, false, {}}; };
    const auto play = [this](const core::Project &p, letters::Demo d) { d.clips = m_clips; if (onDemo) onDemo(p, d); };
    const auto stop = [this] { if (onDemoEnd) onDemoEnd(); if (onLive) onLive(m_project); };
    w->onTry = [this, demoOf, play, stop](Part part, int kind) {
        if (kind < 0) return stop();
        core::Project p = m_project;
        dress(p, [&](core::CueStyle &s) { core::animOf(s, part) = kind; });
        if (onLive) onLive(p);
        play(p, demoOf(part));
    };
    w->onPick = [this, demoOf, play](Part part, int kind) {
        edit(part == Part::In ? "step.picture.appear" : part == Part::Out ? "step.picture.vanish" : "step.picture.around", [&](core::Project &p) { dress(p, [&](core::CueStyle &s) { core::animOf(s, part) = kind; }); });
        play(m_project, demoOf(part));
    };
    w->onAmount = [this](Part part, double x, bool on) {
        const auto f = [&](core::Project &p) { dress(p, [&](core::CueStyle &s) { (part == Part::In ? s.inMs : part == Part::Out ? s.outMs : s.loopSpeed) = x; }); };
        if (on) live(f);
        else edit(part == Part::Loop ? "step.around.speed" : "step.appear.lasts", f, QStringLiteral("anim picture %1").arg(int(part)));
    };
    w->onPlay = [this, play] {
        const auto now = m_clips.empty() ? nullptr : m_project.get<core::Clip>(m_clips.front());
        play(m_project, {core::kAllParts, 0, now && core::lookOf(*now).loop ? 2000. : 600., false, {}});
    };
    box->setOpen(true);
    connect(w, &Popup::closed, this, [stop, b = QPointer<ComboBox>(box)] { stop(); if (b) b->setOpen(false); });
    w->openAt(box);
}

void DecorTab::drawing(QBoxLayout *v) {
    const auto d = m_what == What::Drawing ? m_project.get<core::Drawing>(m_drawing) : nullptr;
    auto *title = new Label(d ? QString::fromStdString(d->name) : tx("draw.new"), 13, 600);
    title->setFixedHeight(28);
    title->setElide(true);
    v->addWidget(title);
    auto *tip = new Label(tx("draw.tip"), 13, 400, kGray);
    tip->setWrap(1.45);
    v->addWidget(tip);
    if (d) {
        v->addWidget(new board::Rule(4));
        const bool frames = optionOn(m_settings, "timeInFrames");
        auto *h = line(v, tx("draw.start"));
        auto *start = new LengthField(tx("draw.start"), true);
        start->setZero(true);
        start->setFixedSize(88, 28);
        h->addWidget(start);
        h->addStretch();
        h = line(v, tx("pro.length"));
        auto *length = new NumberField(tx("pro.length"), 1, frames ? 1 : .001, frames ? 1e7 : 1e6, frames ? 0 : 3);
        length->setUnit(tx(frames ? "unit.frames" : "unit.s"));
        length->setStep(frames ? 1 : .1);
        length->setFixedSize(88, 28);
        h->addWidget(length);
        h->addStretch();
        start->onChange = [this](std::int64_t t) { if (const auto x = m_project.get<core::Drawing>(m_drawing)) edit("step.draw.time", [&](core::Project &p) { core::timeDrawing(p, m_drawing, t, x->end - x->start); }); };
        length->onChange = [this, frames](double n) {
            if (const auto x = m_project.get<core::Drawing>(m_drawing)) edit("step.draw.time", [&](core::Project &p) {
                const core::Grid g(p);
                core::timeDrawing(p, m_drawing, x->start, frames ? g.time(g.nearest(x->start) + std::int64_t(n)) - x->start : std::int64_t(std::llround(n * double(core::kFlicks))));
            });
        };
        m_fill.push_back([=, this] {
            const auto x = m_project.get<core::Drawing>(m_drawing);
            if (!x) return;
            const core::Grid g(m_project);
            start->set(g, frames);
            start->setLength(0, x->start);
            length->setQuiet(frames ? double(g.nearest(x->end) - g.nearest(x->start)) : std::round(double(x->end - x->start) / double(core::kFlicks) * 1000) / 1000);
            const bool open = !lockedOn(m_project, x->track);
            start->setEnabled(open);
            length->setEnabled(open);
        });
        h = line(v, tx("draw.stick"));
        auto *stick = new ComboBox(tx("draw.stick"), {});
        stick->setMinimumWidth(40);
        stick->more = [this] {
            const core::Id now = core::bindOf(m_project, m_drawing).mask;
            const auto to = [this](const core::Id &mask) { if (onBind) ::follow(onBind, {m_drawing}, mask, m_at); };
            MenuItem no;
            no.text = tx("draw.stick.no");
            no.checked = !m_project.get<core::Mask>(now);
            no.run = [to] { to({}); };
            return QList<MenuItem>{no} << leadItems(m_project, {m_drawing}, m_at, now, to);
        };
        stick->onStep = [](int) {};
        m_fill.push_back([this, stick] {
            const QString name = leadName(m_project, core::bindOf(m_project, m_drawing).mask);
            stick->setShown(name.isEmpty() ? tx("draw.stick.no") : name, -1, false);
            stick->setEnabled(rideable(m_project, m_drawing));
        });
        h->addWidget(stick, 1);
    }
    v->addStretch();
}

namespace {
class CoverPicture : public QWidget {
public:
    std::function<QImage(int)> image;
    std::function<QString()> why;
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override { return qRound(w * 9 / 16.); }
    QSize sizeHint() const override { return {276, 155}; }

protected:
    void resizeEvent(QResizeEvent *) override { if (height() != heightForWidth(width())) setFixedHeight(heightForWidth(width())); }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        round(p, rect(), 6, QColor(kTop));
        const QImage i = image(qRound(qMax(width(), height()) * devicePixelRatioF()));
        if (i.isNull()) return theme::text(p, rect(), Qt::AlignCenter, why(), inter(), QColor(kGray));
        QPainterPath c;
        c.addRoundedRect(rect(), 6, 6);
        p.setClipPath(c);
        paintInto(p, rect(), i);
    }
};
}  // namespace

void DecorTab::cover(QBoxLayout *v) {
    auto *h = new QHBoxLayout;
    auto *title = new Label(tx("decor.cover"), 13, 600);
    title->setFixedHeight(28);
    h->addWidget(title, 1);
    auto *on = new Switch(tx("decor.cover"));
    on->setCheckable(true);
    connect(on, &QAbstractButton::clicked, this, [this](bool x) { if (onCoverTurn) onCoverTurn(x); });
    m_fill.push_back([this, on] { const QSignalBlocker quiet(on); on->setChecked(core::coverOf(m_project).on); });
    h->addWidget(on);
    v->addLayout(h);
    auto *pic = new CoverPicture;
    pic->image = [this](int side) { const auto m = m_project.get<core::Media>(core::coverOf(m_project).media); return m ? m_small.get(*m, side) : QImage(); };
    pic->why = [this] { const auto m = m_project.get<core::Media>(core::coverOf(m_project).media); return !m ? tx("cover.none") : m_small.lost(*m) ? tx("cover.lost") : QString(); };
    m_fill.push_back([pic] { pic->update(); });
    v->addWidget(pic);
    v->addSpacing(2);
    h = new QHBoxLayout;
    h->setSpacing(6);
    const auto button = [this](const char *text, const char *tip, std::function<void()> DecorTab::*run) {
        auto *b = plain(tx(text));
        if (tip) b->setToolTip(tx(tip));
        connect(b, &QAbstractButton::clicked, this, [this, run] { if (this->*run && !(refuse && refuse())) (this->*run)(); });
        return b;
    };
    h->addWidget(button("cover.take", "cover.take.tip", &DecorTab::onFrame));
    h->addWidget(button("cover.pick", nullptr, &DecorTab::onOwn));
    h->addStretch();
    v->addLayout(h);
    v->addWidget(button("cover.chat", "cover.chat.tip", &DecorTab::onChat), 0, Qt::AlignLeft);
    auto *tip = new Label(tx("cover.text"), 13, 400, kGray);
    tip->setWrap(1.45);
    v->addSpacing(6);
    v->addWidget(tip);
    v->addStretch();
}
