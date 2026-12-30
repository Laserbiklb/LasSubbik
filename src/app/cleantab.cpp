#include "cleantab.h"
#include "colorpopup.h"
#include "keyrules.h"
#include "keywindows.h"
#include "montage.h"
#include "options.h"
#include "timecode.h"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainterPath>
#include <QScrollArea>
#include <cmath>

using namespace theme;

namespace {
constexpr QRgb kRowPick = 0xff1f3354, kRowTime = 0xffb3c6e8, kSmall = 0xff2c3a43, kRowOver = 0xff2b2b2b;
constexpr const char *kForms[] = {"rect", "oval", "poly", "obj"};
constexpr const char *kEases[] = {"ease.linear", "ease.smooth", "ease.in", "ease.out", "ease.hold", "ease.custom"};

Button *plain(const QString &text, const QString &icon = {}) {
    auto *b = new Button(Button::Normal, text, icon);
    b->setFill(QColor(0x2d, 0x2d, 0x2d));
    b->setProperty("edits", true);
    return b;
}
void press(Button *b, bool on) { b->setFill(on ? QColor(0x43, 0x43, 0x43) : QColor(0x2d, 0x2d, 0x2d)); b->setColor(on ? QColor(kWhite) : QColor()); b->setProperty("on", on); b->update(); }
QString counted(int n) { const int a = n % 10, b = n % 100; return tx(a == 1 && b != 11 ? "clean.count.one" : a >= 2 && a <= 4 && (b < 12 || b > 14) ? "clean.count.few" : "clean.count.many").arg(n); }
bool lockedOn(const core::Project &p, const core::Id &track) { const auto t = p.get<core::Track>(track); return !t || t->locked; }
QColor colorOf(const std::string &s) {                         // «#rrggbb» или «#rrggbbaa»
    const QString t = QString::fromStdString(s);
    QColor c(t.left(7));
    if (t.size() == 9) c.setAlpha(t.mid(7).toInt(nullptr, 16));
    return c;
}
}  // namespace

core::WayNames wayNames() { return {tx("mask.erase").toStdString(), tx("mask.blur").toStdString(), tx("mask.color").toStdString(), tx("mask.lead").toStdString()}; }
QString maskName(const core::MaskLook &l, int number) {
    QString s = l.text.empty() ? QString::fromStdString(wayNames()[std::size_t(l.way)]) : QString::fromStdString(l.text).simplified();
    if (number > 0) s += QStringLiteral(" (%1)").arg(number);
    return s;
}

// ---------------------------------------------------------------- список

MaskList::MaskList(QWidget *parent) : QWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::TabFocus);
    setAccessibleName(tx("clean.list"));
}
void MaskList::setRows(std::vector<Row> rows) {
    if (rows == m_rows) return;
    m_rows = std::move(rows);
    setFixedHeight(int(m_rows.size()) * kStep);
    update();
}
void MaskList::setPicked(const core::Picked &p) {
    if (p == m_picked) return;
    m_picked = p;
    for (int i = 0; i < int(m_rows.size()); ++i) if (p.contains(m_rows[std::size_t(i)].id)) { reveal(i); break; }
    update();
}
// Выбрали на таймлайне или на видео — строка на виду
void MaskList::reveal(int i) {
    for (QWidget *w = parentWidget(); w; w = w->parentWidget()) if (auto *s = qobject_cast<QScrollArea *>(w)) { const QPoint p = mapTo(s->widget(), rowRect(i).center()); s->ensureVisible(p.x(), p.y(), 0, kRow / 2 + 4); return; }
}
void MaskList::paintEvent(QPaintEvent *e) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = std::max(0, e->rect().top() / kStep); i < int(m_rows.size()) && i * kStep <= e->rect().bottom(); ++i) {
        const Row &r = m_rows[std::size_t(i)];
        const QRect box = rowRect(i);
        const bool picked = m_picked.contains(r.id);
        if (picked) round(p, box, 5, QColor::fromRgb(kRowPick));
        else if (i == m_hot) round(p, box, 5, QColor::fromRgb(kRowOver));
        p.setOpacity(r.on ? 1 : .45);
        const QRectF pic(8, box.top() + 5, 48, 27);
        round(p, pic, 3, QColor::fromRgb(kSmall));
        if (const QImage im = picture ? picture(r.id) : QImage(); !im.isNull()) {
            p.save();
            QPainterPath c;
            c.addRoundedRect(pic, 3, 3);
            p.setClipPath(c);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(pic, im);
            p.restore();
        }
        const double time = std::ceil(textWidth(r.time, inter(12)));
        theme::text(p, QRectF(width() - 8 - time - 2, box.top(), time + 2, kRow), Qt::AlignRight | Qt::AlignVCenter, r.time, inter(12), QColor::fromRgb(picked ? kRowTime : kGray));
        theme::text(p, QRectF(66, box.top(), width() - 66 - 8 - time - 10, kRow), Qt::AlignLeft | Qt::AlignVCenter, r.name, inter(), QColor(kText), true);
        p.setOpacity(1);
        if (picked && hasFocus()) innerLine(p, box, 5, 1.5, QColor(kAccent));
    }
}
void MaskList::mousePressEvent(QMouseEvent *e) {
    const int i = at(e->position().toPoint());
    if (i < 0) return e->ignore();
    if (e->button() == Qt::LeftButton && onPick) onPick(m_rows[std::size_t(i)].id, e->modifiers() & Qt::ControlModifier);
}
void MaskList::mouseMoveEvent(QMouseEvent *e) {
    const int i = at(e->position().toPoint());
    if (i == m_hot) return;
    m_hot = i;
    const QString name = i < 0 ? QString() : m_rows[std::size_t(i)].name;
    setToolTip(i >= 0 && textWidth(name, inter()) > width() - 66 - 8 - 45 ? name : QString());
    update();
}
void MaskList::contextMenuEvent(QContextMenuEvent *e) {
    int i = at(e->pos());
    if (e->reason() == QContextMenuEvent::Keyboard) { i = -1; for (int k = 0; k < int(m_rows.size()) && i < 0; ++k) if (m_picked.contains(m_rows[std::size_t(k)].id)) i = k; }
    if (i < 0) return e->ignore();
    const core::Id id = m_rows[std::size_t(i)].id;             // выбор может перестроить строки
    if (onMenu) onMenu(id, e->reason() == QContextMenuEvent::Keyboard ? mapToGlobal(rowRect(i).center()) : e->globalPos());
}
void MaskList::keyPressEvent(QKeyEvent *e) {
    const int by = e->key() == Qt::Key_Up ? -1 : e->key() == Qt::Key_Down ? 1 : 0;
    if (!by || e->modifiers() || m_rows.empty()) return QWidget::keyPressEvent(e);
    int now = by > 0 ? -1 : int(m_rows.size());
    for (int i = 0; i < int(m_rows.size()); ++i) if (m_picked.contains(m_rows[std::size_t(i)].id)) { now = i; if (by < 0) break; }
    if (onPick) onPick(m_rows[std::size_t(std::clamp(now + by, 0, int(m_rows.size()) - 1))].id, false);
}

// ---------------------------------------------------------------- вкладка

CleanTab::CleanTab(SidePanel &left, SidePanel &right, Settings &settings, QObject *parent) : Board(settings, QStringLiteral("cleanOpen"), right.page(Tab::Clean), parent) {
    QWidget *page = left.page(Tab::Clean);
    for (int i = 0; i < 4; ++i) {
        m_shapes[i] = dynamic_cast<Button *>(page->findChild<QWidget *>(QString::fromLatin1(kForms[i])));
        connect(m_shapes[i], &QAbstractButton::clicked, this, [this, i] { if (i == 3) { if (onObject) onObject(); } else if (onDraw) onDraw(core::MaskForm(i)); });
    }
    m_empty = page->findChild<QWidget *>(QStringLiteral("empty"));
    m_box = page->findChild<QWidget *>(QStringLiteral("list"));
    auto *l = new QVBoxLayout(m_box);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(6);
    m_count = new Label({}, 12, 400, kGray);
    m_count->setFixedHeight(24);
    auto *head = new QHBoxLayout;
    head->setContentsMargins(4, 2, 4, 0);
    head->addWidget(m_count, 1);
    l->addLayout(head);
    m_list = new MaskList;
    l->addWidget(m_list);
    l->addStretch();
    m_box->hide();
    m_list->onPick = [this](const core::Id &id, bool more) { if (onPick) onPick(id, more); };
    m_list->onMenu = [this](const core::Id &id, const QPoint &p) { if (onMenu) onMenu(id, p); };
    m_list->picture = [this](const core::Id &id) { return smallOf(id); };
    buildRight();
}

double CleanTab::brush() const { return option(m_settings, "maskBrush").toDouble(); }

void CleanTab::show(const core::Project &p, const core::Picked &picked, const core::Id &taken, std::int64_t time) {
    m_project = p;
    m_picked = picked;
    m_at = time;
    m_masks.clear();
    std::vector<std::pair<std::int64_t, core::Id>> order;
    for (const core::Id &id : picked) if (const auto m = p.get<core::Mask>(id)) order.push_back({m->start, id});
    std::sort(order.begin(), order.end());
    for (const auto &x : order) m_masks.push_back(x.second);
    m_main = m_masks.empty() ? core::Id() : std::find(m_masks.begin(), m_masks.end(), taken) != m_masks.end() ? taken : m_masks.back();
    m_keyed = m_masks.size() == 1 && !main_()->keys.empty();
    std::erase_if(m_small, [&](const auto &x) { return !p.get<core::Mask>(x.first); });
    buildLeft();
    if (signature() != m_built) buildRight(); else fill();
}

void CleanTab::setTime(std::int64_t time) { if (time != m_at) { m_at = time; if (!m_masks.empty() && !m_draw) fill(); } }
void CleanTab::setDraw(std::optional<core::MaskForm> form, bool object) {
    object = object && form;
    if (form == m_draw && object == m_object) return;
    m_draw = form;
    m_object = object;
    for (int i = 0; i < 4; ++i) press(m_shapes[i], form && (object ? 3 : int(*form)) == i);
    if (signature() != m_built) buildRight();
}
void CleanTab::setPen(Pen p) { if (p != m_pen) { m_pen = p; if (signature() != m_built) buildRight(); else fill(); } }
void CleanTab::setDots(bool on) { if (on != m_dots) { m_dots = on; fill(); } }
void CleanTab::setFollowing(std::optional<Following> f) {
    m_following = std::move(f);
    if (signature() != m_built) buildRight(); else fill();
}
void CleanTab::setPull(Pull p) { if (p != m_pull) { m_pull = p; fill(); } }

void CleanTab::buildLeft() {
    const auto numbers = core::maskNumbers(m_project);
    struct One { std::int64_t start; MaskList::Row row; };
    std::vector<One> all;
    m_project.each<core::Mask>([&](const core::Mask &m) {
        const core::MaskLook l = core::lookOf(m);
        const auto n = numbers.find(m.id);
        all.push_back({m.start, {m.id, maskName(l, n == numbers.end() ? 0 : n->second), QString::fromStdString(core::formatMark(double(m.start) / double(core::kFlicks), 1)), l.on}});
    });
    std::sort(all.begin(), all.end(), [](const One &a, const One &b) { return std::pair(a.start, a.row.id) < std::pair(b.start, b.row.id); });
    std::vector<MaskList::Row> rows;
    for (One &x : all) rows.push_back(std::move(x.row));
    m_empty->setVisible(rows.empty());
    m_box->setVisible(!rows.empty());
    m_count->setText(counted(int(rows.size())));
    m_list->setRows(std::move(rows));
    m_list->setPicked(m_picked);
    m_list->update();                                          // маленькие кадры могли устареть
}

std::string CleanTab::signature() const {
    if (m_draw) return "draw" + std::to_string(m_object ? 3 : int(*m_draw));
    if (m_masks.empty()) return "empty";
    std::string s;
    s += std::to_string(int(trackWay()));
    s += m_pen == Pen::None ? "" : "pen";
    s += busy() ? "go" : "";
    s += m_asked == m_main ? "ask" : "";
    for (const core::Id &id : m_masks) if (const auto m = m_project.get<core::Mask>(id)) s += id.text() + std::to_string(int(core::wayOf(*m))) + (lockedOn(m_project, m->track) ? "l" : "u") + (m->keys.empty() ? "" : "k") + (core::formed(*m) ? "f" : "") + (core::tracked(*m) ? "t" : "");
    return s + m_main.text();
}

void CleanTab::every(core::Project &p, const std::function<void(core::MaskLook &)> &f) const { for (const core::Id &id : m_masks) core::changeMask(p, id, f); }
void CleanTab::change(const char *title, const std::function<void(core::MaskLook &)> &f, const QString &merge) { edit(title, [&](core::Project &p) { every(p, f); }, merge); }
template <class T> std::optional<T> CleanTab::same(const core::Project &p, const std::function<T(const core::MaskLook &)> &get) const {
    std::optional<T> x;
    for (const core::Id &id : m_masks) if (const auto m = p.get<core::Mask>(id)) { const T y = get(core::lookOf(*m)); if (x && !(*x == y)) return {}; x = y; }
    return x;
}

void CleanTab::buildRight() {
    m_built = signature();
    m_fill.clear();
    auto *page = static_cast<QVBoxLayout *>(m_right->layout());
    const bool none = m_masks.empty() && !m_draw;
    for (QWidget *w : m_right->findChildren<QWidget *>(QStringLiteral("hint"), Qt::FindDirectChildrenOnly)) w->setVisible(none);
    if (m_body) { m_body->hide(); m_body->deleteLater(); m_body = nullptr; }
    if (none) return;
    m_body = new QWidget;
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    if (m_draw) {                                              // лист StCleanDraw
        v->setContentsMargins(16, 0, 16, 30);
        v->setSpacing(8);
        v->addStretch();
        auto *t = new Label(tx("clean.new"), 14, 600);
        t->setAlignment(Qt::AlignCenter);
        v->addWidget(t);
        static constexpr const char *how[] = {"clean.draw.rect", "clean.draw.oval", "clean.draw.poly", "clean.draw.object"};
        auto *tip = new Label(tx(how[m_object ? 3 : int(*m_draw)]), 13, 400, kGray);
        tip->setAlignment(Qt::AlignCenter);
        tip->setWrap(1.45);
        v->addWidget(tip);
        auto *no = plain(tx("clean.draw.cancel"));
        connect(no, &QAbstractButton::clicked, this, [this] { if (onCancel) onCancel(); });
        v->addWidget(no, 0, Qt::AlignHCenter);
        v->addStretch();
    } else {
        settings(v);
        v->addStretch();
    }
    page->addWidget(m_body, 1);
    m_body->show();
    page->activate();
    fill();
}

void CleanTab::settings(QBoxLayout *v) {
    const bool one = m_masks.size() == 1;
    auto *title = new Label({}, 13, 600);
    title->setFixedHeight(28);
    title->setElide(true);
    v->addWidget(title);
    m_fill.push_back([this, title, one] {
        const auto m = main_();
        if (!m) return;
        QString name = tx("clean.many").arg(m_masks.size());
        if (one) { const auto n = core::maskNumbers(m_project); const auto i = n.find(m->id); name = maskName(core::lookOf(*m), i == n.end() ? 0 : i->second); }
        title->setText(name);
        title->setToolTip(name);
    });
    using Way = core::MaskWay;
    const auto way = same<int>(m_project, [](const core::MaskLook &l) { return int(l.way); });
    auto *h = line(v, tx("clean.way"));
    auto *ways = new Segmented(tx("clean.way"), {tx("mask.erase"), tx("mask.blur"), tx("mask.color")});
    ways->onChange = [this](int i) { change("step.mask.way", [i](core::MaskLook &l) { l.way = Way(i); }); };
    m_fill.push_back([this, ways] { const auto w = same<int>(m_project, [](const core::MaskLook &l) { return int(l.way); }); ways->setCurrentQuiet(w && *w < int(Way::Lead) ? *w : -1); });
    h->addWidget(ways, 1);
    leadBoxes(v);                                          // всегда здесь: ниже строки меняются, и галочка уезжала бы из-под мыши
    if (way == int(Way::Erase)) {
        h = line(v, tx("clean.quality"));
        auto *q = new ComboBox(tx("clean.quality"), {tx("quality.fast"), tx("quality.good"), tx("quality.best")});
        const bool good = canGood && canGood();
        if (!good) q->setNotReady();
        const bool best = canBest && canBest();
        q->can = [good, best](int i) { return i == 0 || (i == 1 && good) || (i == 2 && best); };
        if (good && !best) q->setToolTip(tx("quality.best.need"));
        q->onChange = [this](int i) { change("step.mask.quality", [i](core::MaskLook &l) { l.quality = i; }); };
        m_fill.push_back([this, q] { q->setCurrentQuiet(same<int>(m_project, [](const core::MaskLook &l) { return l.quality; }).value_or(-1)); });
        h->addWidget(q, 1);
    }
    if (way == int(Way::Blur))
        amount(v, tx("clean.strength"), {1, 400, 1, 1, {}, [](double x) { return (x - 1) / 119; }, [](double k) { return std::round(1 + k * 119); }}, "step.mask.strength",
               [this](const core::Project &p) { return same<double>(p, [](const core::MaskLook &l) { return l.strength; }); },
               [this](core::Project &p, double x) { every(p, [x](core::MaskLook &l) { l.strength = x; }); }, 46, tx("clean.strength.tip"));
    if (way == int(Way::Color)) {
        h = line(v, tx("clean.color"));
        auto *b = new ColorButton(tx("clean.color"), QColor());
        connect(b, &QAbstractButton::clicked, this, [this, b] {
            if (refuse && refuse()) return;
            auto *c = new ColorPopup(b->window(), m_settings, QString::fromStdString(look().color));
            const auto write = [this](const QString &x) { return [this, x](core::Project &p) { every(p, [&](core::MaskLook &l) { l.color = x.toStdString(); }); }; };
            c->onLive = [this, write](const QString &x) { live(write(x)); };
            c->onDone = [this, write](const QString &x) { edit("step.mask.color", write(x)); };
            c->onHint = onHint;
            c->openAt(b);
        });
        m_fill.push_back([this, b] { b->setColor(colorOf(look().color)); });
        h->addWidget(b);
        auto *take = plain(tx("vfx.take"));
        connect(take, &QAbstractButton::clicked, this, [this] { if (onTake && !(refuse && refuse())) onTake(); });
        h->addWidget(take);
        h->addStretch();
    }
    if (way != int(Way::Lead))
        amount(v, tx("clean.soft"), {0, 200, 1, 1, {}, [](double x) { return x / 60; }, [](double k) { return std::round(k * 60); }}, "step.mask.soft",
               [this](const core::Project &p) { return same<double>(p, [](const core::MaskLook &l) { return l.soft; }); },
               [this](core::Project &p, double x) { every(p, [x](core::MaskLook &l) { l.soft = x; }); }, 46, tx("clean.soft.tip"));
    const bool followed = one && (busy() || core::tracked(*main_()));
    if (busy()) {                                              // лист StTrackGo: карандаш и «Движение» не нужны
        v->addSpacing(2);
        auto *box = new QVBoxLayout;
        box->setSpacing(0);
        v->addLayout(box);
        tracking(box);
        keys(box);
        corners(box);
        attached(box);
        m_fill.push_back([this] { for (QWidget *w : m_body->findChildren<QWidget *>()) if (w->property("edits").toBool() || dynamic_cast<Slider *>(w) || dynamic_cast<TextField *>(w) || dynamic_cast<Segmented *>(w) || dynamic_cast<ComboBox *>(w) || dynamic_cast<CheckBox *>(w) || dynamic_cast<ColorButton *>(w)) w->setEnabled(false); });
        return;
    }
    h = line(v, tx("clean.form"));
    for (const auto &[text, pen, tip] : {std::tuple("clean.pencil", Pen::Pencil, "clean.pencil.tip"), std::tuple("clean.eraser", Pen::Eraser, "clean.eraser.tip")}) {
        auto *b = plain(tx(text));
        b->setToolTip(tx(tip));
        b->setEnabled(one);
        connect(b, &QAbstractButton::clicked, this, [this, pen = pen] { if (onPen) onPen(m_pen == pen ? Pen::None : pen); });
        m_fill.push_back([this, b, pen = pen] { press(b, m_pen == pen); });
        h->addWidget(b);
    }
    h->addStretch();
    if (m_pen != Pen::None) {
        h = line(v, tx("clean.brush"));
        auto *s = new Slider(tx("clean.brush"), 0, 198);
        auto *f = new NumberField(tx("clean.brush"), 20, 2, 200, 0);
        f->setFixedSize(46, 28);
        for (QWidget *w : std::initializer_list<QWidget *>{s, f}) w->setProperty("always", true);
        const auto put = [this, s, f](double x) { m_settings.set(QStringLiteral("maskBrush"), x); const QSignalBlocker quiet(s); s->setValue(qRound(x) - 2); f->setQuiet(x); };
        connect(s, &QSlider::valueChanged, this, [put](int k) { put(k + 2); });
        f->onChange = put;
        put(brush());
        h->addWidget(s, 1);
        h->addWidget(f);
        auto *tip = new Label({}, 12.5, 400, kGray);
        tip->setWrap(1.45);
        m_fill.push_back([this, tip] { tip->setText(tx(m_pen == Pen::Eraser ? "clean.eraser.how" : "clean.pencil.how")); });
        v->addWidget(tip);
    }
    if (one) {
        const bool frames = optionOn(m_settings, "timeInFrames");
        const auto field = [&](const char *name) {
            auto *r = line(v, tx(name));
            auto *f = new NumberField(tx(name), 0, 0, frames ? 1e7 : 1e6, frames ? 0 : 3);
            f->setUnit(tx(frames ? "unit.frames" : "unit.s"));
            f->setStep(frames ? 1 : .1);
            f->setFixedSize(72, 28);
            r->addWidget(f);
            return std::pair(f, r);
        };
        const auto flicks = [this, frames](double x) { return frames ? core::Grid(m_project).time(std::int64_t(x)) : std::int64_t(std::llround(x * double(core::kFlicks))); };
        const auto [start, first] = field("draw.start");
        first->addStretch();
        const auto [length, second] = field("pro.length");
        auto *whole = plain(tx("film.whole"));
        whole->setProperty("edits", true);
        whole->setPadding(6, 6);                   // строка помещается и в узкой панели
        second->addWidget(whole);
        second->addStretch();
        const core::Names names{.masks = tx("track.masks").toStdString()};
        start->onChange = [this, flicks, names](double x) { if (const auto m = main_()) edit("step.mask.time", [&](core::Project &p) { const std::int64_t at = flicks(x); core::timePiece(p, m->id, at, at + m->end - m->start, true, names); }); };
        length->onChange = [this, flicks, names](double x) { if (const auto m = main_()) edit("step.mask.time", [&](core::Project &p) { core::timePiece(p, m->id, m->start, m->start + flicks(x), false, names); }); };
        connect(whole, &QAbstractButton::clicked, this, [this, names] { if (const auto m = main_()) edit("film.whole", [&](core::Project &p) { core::wholeFilm(p, m->id, names); }); });
        m_fill.push_back([this, start, length, frames] {
            const auto m = main_();
            if (!m) return;
            const core::Grid g(m_project);
            const auto shown = [&](std::int64_t t) { return frames ? double(g.nearest(t)) : std::round(double(t) / double(core::kFlicks) * 1000) / 1000; };
            start->setQuiet(shown(m->start));
            length->setQuiet(frames ? double(g.nearest(m->end) - g.nearest(m->start)) : shown(m->end - m->start));
        });
    }
    const bool section_ = followed || (one && m_asked == m_main);
    if (!section_) {
        h = line(v, tx("clean.motion"));
        auto *go = plain(tx("clean.follow"));
        go->setEnabled(one);
        connect(go, &QAbstractButton::clicked, this, [this] { m_asked = m_main; openSection(QStringLiteral("follow"), true); });
        h->addWidget(go);
        h->addStretch();
    }
    v->addSpacing(2);
    auto *box = new QVBoxLayout;                               // разделы вплотную, каждый со своей чертой
    box->setSpacing(0);
    v->addLayout(box);
    bool any = false;
    for (const core::Id &id : m_masks) any = any || !m_project.get<core::Mask>(id)->keys.empty();
    if (section_) tracking(box);
    keys(box);
    corners(box);
    attached(box);
    m_fill.push_back([this] {                                  // запертые не меняются
        bool open = false;
        for (const core::Id &id : m_masks) if (const auto m = m_project.get<core::Mask>(id)) open = open || !lockedOn(m_project, m->track);
        if (open) return;
        for (QWidget *w : m_body->findChildren<QWidget *>()) if (w->property("edits").toBool() || dynamic_cast<Slider *>(w) || dynamic_cast<TextField *>(w) || dynamic_cast<Segmented *>(w) || dynamic_cast<ComboBox *>(w) || dynamic_cast<CheckBox *>(w) || dynamic_cast<ColorButton *>(w)) w->setEnabled(false);
    });
}

CleanTab::Track CleanTab::trackWay() const {
    const QString s = option(m_settings, "trackWay").toString();
    return s == QStringLiteral("form") ? Track::Form : s == QStringLiteral("plane") ? Track::Plane : Track::Object;
}

// Раздел «Слежение». Листы TabCleanTrack и StTrackGo. Точки подсказывают форму, поэтому они только у «По форме»
void CleanTab::tracking(QBoxLayout *v) {
    QBoxLayout *b = section(v, QStringLiteral("follow"), tx("track"), [this](const core::Project &p) {
        const auto m = p.get<core::Mask>(m_main);
        return busy() ? tx("track.percent").arg(int(m_following->part * 100)) : m && core::tracked(*m) ? tx("track.ready") : QString();
    });
    if (!b) return;
    if (busy()) return followGo(b);
    auto *h = line(b, tx("track.how"));
    const Track way = trackWay();
    auto *how = new ComboBox(tx("track.how"), {tx("track.object"), tx("track.plane"), tx("track.form")}, int(way));
    how->onChange = [this](int i) {
        if (m_dots && onDots) onDots(false);
        m_settings.set(QStringLiteral("trackWay"), QStringLiteral("object plane form").section(QLatin1Char(' '), i, i));
        QTimer::singleShot(0, this, [this] { if (signature() != m_built) buildRight(); });    // список ещё закрывается
    };
    h->addWidget(how, 1);
    auto *note = new Label(tx(way == Track::Form ? "track.form.note" : way == Track::Plane ? "track.plane.note" : "track.object.note"), 12.5, 400, kGray);
    note->setWrap(1.45);
    b->addWidget(note);
    Button *dots = nullptr, *none = nullptr, *test = nullptr;
    Label *count = nullptr;
    if (way == Track::Form) {
        h = line(b, tx("track.wrong"));
        dots = plain(tx("track.dots"));
        dots->setToolTip(tx("track.dots.tip"));
        connect(dots, &QAbstractButton::clicked, this, [this] { if (onDots) onDots(!m_dots); });
        none = plain(tx("track.dots.drop"));
        connect(none, &QAbstractButton::clicked, this, [this] { edit("step.track.dots.drop", [this](core::Project &p) { core::dropHints(p, m_main); }); });
        h->addWidget(dots);
        h->addWidget(none);
        h->addStretch();
        h = line(b, {});
        test = plain(tx("track.try"));
        test->setToolTip(tx("track.try.tip"));
        connect(test, &QAbstractButton::clicked, this, [this] { if (onTry) onTry(); });
        h->addWidget(test);
        h->addStretch();
        count = new Label({}, 12.5, 400, kGray);
        b->addWidget(count);
    }
    h = new QHBoxLayout;
    h->setSpacing(6);
    h->setContentsMargins(0, 3, 0, 0);
    auto *back = plain(tx("track.back"));
    auto *go = new Button(Button::Primary, tx("track.go"));
    go->setProperty("edits", true);
    connect(back, &QAbstractButton::clicked, this, [this] { if (onFollow) onFollow(true); });
    connect(go, &QAbstractButton::clicked, this, [this] { if (onFollow) onFollow(false); });
    h->addWidget(back, 1);
    h->addWidget(go, 1);
    b->addLayout(h);
    if (const auto m = main_(); m && core::tracked(*m)) {
        h = new QHBoxLayout;
        auto *drop = plain(tx("track.drop"));
        connect(drop, &QAbstractButton::clicked, this, [this] { edit("step.track.drop", [this](core::Project &p) { core::dropMaskKeys(p, m_main, at()); }); });
        h->addWidget(drop);
        h->addStretch();
        b->addLayout(h);
    }
    m_fill.push_back([=, this] {
        const auto m = main_();
        if (!m) return;
        if (dots) {
            const core::MaskLook l = core::lookOf(*m);
            int yes = 0, no = 0;
            if (l.hints) for (const core::HintDot &d : l.hints->dots) ++(d.yes ? yes : no);
            const bool any = yes + no;
            press(dots, m_dots);
            none->setEnabled(any);
            test->setEnabled(any);
            count->setVisible(any || m_dots);
            count->setText(any ? tx("track.count").arg(yes).arg(no) : tx("track.count.none"));
        }
        const std::int64_t least = core::kFlicks / 25;
        const bool inside = at() >= m->start && at() < m->end, all = !(m_following && !busy());
        go->setEnabled(all && inside && m->end - at() > least);
        back->setEnabled(all && inside && at() - m->start > least);
    });
}

void CleanTab::followGo(QBoxLayout *b) {
    auto *in = new QVBoxLayout;
    in->setContentsMargins(0, 4, 0, 4);
    in->setSpacing(7);
    auto *h = new QHBoxLayout;
    auto *part = new Label({}, 13, 400, kGray);
    h->addWidget(new Label(tx("track.task")), 1);
    h->addWidget(part);
    in->addLayout(h);
    auto *bar = new ProgressBar(0);
    in->addWidget(bar);
    b->addLayout(in);
    auto *left = new Label({}, 12.5, 400, kGray);
    left->setWrap(1.45);
    b->addWidget(left);
    h = line(b, {});
    auto *stop = plain(tx("track.stop"));
    stop->setProperty("edits", false);                         // остальное у занятой маски серое
    connect(stop, &QAbstractButton::clicked, this, [this] { if (onStopFollow) onStopFollow(); });
    h->addWidget(stop);
    h->addStretch();
    m_fill.push_back([=, this] {
        if (!busy()) return;
        part->setText(tx("track.percent").arg(int(m_following->part * 100)));
        bar->setValue(m_following->part);
        QString s = m_following->left;
        if (!s.isEmpty()) s = s.left(1).toUpper() + s.mid(1) + QStringLiteral(". ");
        left->setText(s + tx("track.wait"));
    });
}

void CleanTab::leadBoxes(QBoxLayout *v) {
    using Way = core::MaskWay;
    auto *lead = new CheckBox(tx("mask.lead"));
    lead->setToolTip(tx("clean.lead"));
    const auto leads = [this] { return same<int>(m_project, [](const core::MaskLook &l) { return int(l.way); }) == int(Way::Lead); };
    lead->setChecked(leads());
    // Сняли — способ прежний, каким был до неё; не помнится — «Размытие». Состав панели меняется — поэтому не из самого нажатия
    connect(lead, &QAbstractButton::clicked, this, [this](bool on) {
        QMetaObject::invokeMethod(this, [this, on] {
            edit("step.mask.way", [&](core::Project &p) {
                for (const core::Id &id : m_masks) core::changeMask(p, id, [&](core::MaskLook &l) {
                    if (on && l.way != Way::Lead) { m_before[id] = l.way; l.way = Way::Lead; }
                    else if (!on && l.way == Way::Lead) { const auto was = m_before.find(id); l.way = was == m_before.end() ? Way::Blur : was->second; }
                });
            });
        }, Qt::QueuedConnection);
    });
    m_fill.push_back([lead, leads] { const QSignalBlocker quiet(lead); lead->setChecked(leads()); });
    v->addWidget(lead, 0, Qt::AlignLeft);
    if (!leads()) return;
    auto *tip = new Label(tx("clean.lead.how"), 12.5, 400, kGray);
    tip->setWrap(1.45);
    v->addWidget(tip);
    auto *hides = new CheckBox(tx("clean.hides"));
    hides->setToolTip(tx("clean.hides.tip"));
    connect(hides, &QAbstractButton::clicked, this, [this](bool on) { change("step.mask.hides", [on](core::MaskLook &l) { l.hides = on; }); });
    m_fill.push_back([this, hides] { const QSignalBlocker quiet(hides); hides->setChecked(same<bool>(m_project, [](const core::MaskLook &l) { return l.hides; }).value_or(false)); });
    v->addWidget(hides, 0, Qt::AlignLeft);
}

// Начало отрезка, на котором стоит курсор: плавность записана у ключа перед ним
std::int64_t CleanTab::segment(const core::Mask &m) const {
    const std::vector<std::int64_t> all = core::keyFrames(m_project, m);
    const std::int64_t here = core::keyPlace(m_project, m, at() - m.start);
    std::int64_t r = all.empty() ? 0 : all.front();
    for (const std::int64_t x : all) if (x <= here) r = x;
    return r;
}

void CleanTab::keys(QBoxLayout *v) {
    const bool one = m_masks.size() == 1;
    QBoxLayout *b = section(v, QStringLiteral("keys"), tx("clean.keys"), [this, one](const core::Project &p) {
        const auto m = p.get<core::Mask>(m_main);
        const int n = m && one ? int(core::keyFrames(p, *m).size()) : 0;
        return !one ? QString() : n ? QString::number(n) : tx("clean.none.right");
    });
    if (!b) return;
    if (!one) {
        auto *l = new Label(tx("clean.one.only"), 12.5, 400, kGray);
        l->setWrap(1.45);
        b->addWidget(l);
        return;
    }
    auto *h = new QHBoxLayout;
    h->setSpacing(6);
    auto *add = plain(tx("clean.key.add"), QStringLiteral("key"));
    add->setIconSize(15);
    add->setPadding(8, 11);
    connect(add, &QAbstractButton::clicked, this, [this] { edit("step.key", [this](core::Project &p) { core::keyHere(p, m_main, at()); }); });
    auto *drop = plain(tx("clean.key.drop"));
    connect(drop, &QAbstractButton::clicked, this, [this] { if (const auto m = main_()) edit("step.key.drop", [&](core::Project &p) { core::dropKeysAt(p, m_main, core::keyPlace(p, *m, at() - m->start)); }); });
    auto *all = new Button(Button::Link, tx("clean.key.drop.all"));
    all->setProperty("edits", true);
    connect(all, &QAbstractButton::clicked, this, [this] { edit("step.keys.drop", [this](core::Project &p) { core::dropMaskKeys(p, m_main, at()); }); });
    h->addWidget(add);
    h->addWidget(drop);
    h->addStretch();
    h->addWidget(all);
    b->addLayout(h);
    QStringList names;
    for (const char *n : kEases) names << tx(n);
    h = line(b, tx("clean.key.ease"));
    auto *ease = new ComboBox(tx("clean.key.ease"), names);
    const auto put = [this](core::Ease e, const core::Curve &c, bool every) { if (const auto m = main_()) { const std::int64_t k = segment(*m); edit("step.ease", [&](core::Project &p) { core::setEase(p, m_main, k, e, c, every); }); } };
    ease->onChange = [this, put, ease](int i) {
        const auto m = main_();
        if (!m) return;
        if (core::Ease(i) != core::Ease::Custom) return put(core::Ease(i), core::Curve{.25, .25, .75, .75}, false);
        fill();                                                // до «Готово» кривая ещё прежняя
        if (refuse && refuse()) return;
        const core::EaseNow now = core::easeAt(m_project, *m, segment(*m));
        auto *w = new CurveWindow(ease->window(), now.ease == core::Ease::Custom ? now.curve : core::Curve{.5, 0, .5, 1});
        w->onLive = [this, k = segment(*m)](const core::Curve &z) { live([&](core::Project &p) { core::setEase(p, m_main, k, core::Ease::Custom, z, false); }); };
        w->onCancel = [this] { if (onLive) onLive(m_project); };
        w->onDone = [put](const core::Curve &z) { put(core::Ease::Custom, z, false); };
        w->open();
    };
    h->addWidget(ease, 1);
    h = line(b, {});
    auto *every = plain(tx("clean.key.every"));
    connect(every, &QAbstractButton::clicked, this, [this, put] { if (const auto m = main_()) if (const core::EaseNow now = core::easeAt(m_project, *m, segment(*m)); now.ease) put(*now.ease, now.curve, true); });
    h->addWidget(every);
    h->addStretch();
    m_fill.push_back([=, this] {
        const auto m = main_();
        if (!m) return;
        const bool inside = at() >= m->start && at() <= m->end, here = core::keyedHere(m_project, *m, at()), any = !m->keys.empty();
        const auto now = any ? core::easeAt(m_project, *m, segment(*m)) : core::EaseNow{};
        add->setEnabled(inside && !here);
        drop->setEnabled(here);
        all->setEnabled(any);
        ease->setEnabled(any);
        every->setEnabled(any && now.ease);
        if (now.ease) ease->setCurrentQuiet(int(*now.ease)); else ease->setShown(any ? QStringLiteral("—") : names[0], -1, false);
        if (now.ease) ease->setShown({}, int(*now.ease), false);
    });
}

void CleanTab::corners(QBoxLayout *v) {
    const bool one = m_masks.size() == 1;
    const auto turn = [this](const core::Project &p) -> std::optional<double> {
        std::optional<double> x;
        for (const core::Id &id : m_masks) if (const auto m = p.get<core::Mask>(id)) {
            double y = std::remainder(core::maskBox(*m, core::lookOf(*m), at(), p.settings()->width, p.settings()->height).turn, 360);
            y = std::round(y * 10) / 10 + 0.;
            if (x && *x != y) return {};
            x = y;
        }
        return x;
    };
    bool open = false;
    QBoxLayout *b = section(v, QStringLiteral("corners"), tx("clean.corners"), [turn](const core::Project &p) { const auto x = turn(p); return x ? QLocale(QLocale::Russian).toString(*x, 'f', *x == std::round(*x) ? 0 : 1) + QStringLiteral("°") : QStringLiteral("—"); });
    open = b;
    if (!open) return;
    amount(b, tx("pro.turn"), {-180, 180, 1, 1, QStringLiteral("°"), {}, [](double k) { return std::round(-180 + k * 360); }}, "step.mask.turn", turn,
           [this](core::Project &p, double x) { for (const core::Id &id : m_masks) core::turnMask(p, id, x, at(), record && record()); }, 58);
    auto *h = line(b, tx("clean.form"));
    for (const auto &[text, pull, tip] : {std::tuple("mask.corners", Pull::Corners, "form.corners.pull"), std::tuple("mask.mesh", Pull::Mesh, "form.mesh.pull")}) {
        auto *k = plain(tx(text));
        k->setToolTip(tx(tip));
        connect(k, &QAbstractButton::clicked, this, [this, pull = pull] { if (onPull) onPull(m_pull == pull ? Pull::None : pull); });
        // У формы, найденной слежением, отдельных углов нет: на каждом кадре она своя
        m_fill.push_back([this, k, one, pull = pull, tip = tip] {
            const auto m = m_project.get<core::Mask>(m_main);
            const bool own = pull == Pull::Corners && m && core::formed(*m);
            k->setEnabled(one && !own);
            k->setToolTip(tx(own ? "form.corners.formed" : tip));
            press(k, m_pull == pull);
        });
        h->addWidget(k);
    }
    h->addStretch();
    h = line(b, {});
    auto *flat = plain(tx("form.flat"));
    connect(flat, &QAbstractButton::clicked, this, [this] { edit("step.form.flat", [this](core::Project &p) { for (const core::Id &id : m_masks) core::straighten(p, id); }); });
    m_fill.push_back([this, flat] { bool any = false; for (const core::Id &id : m_masks) if (const auto m = m_project.get<core::Mask>(id)) { const core::MaskLook l = core::lookOf(*m); any = any || l.corners || l.mesh.bent() || !(l.mesh == core::Mesh()); } flat->setEnabled(any); });
    h->addWidget(flat);
    h->addStretch();
}

void CleanTab::attached(QBoxLayout *v) {
    QBoxLayout *b = section(v, QStringLiteral("attached"), tx("clean.attached"), [this](const core::Project &p) { std::size_t n = 0; for (const core::Id &id : m_masks) n += core::ridersOf(p, id).size(); return n ? QString::number(n) : tx("clean.none.right"); });
    if (!b) return;
    auto *add = new Button(Button::Link, tx("clean.attach"), QStringLiteral("plus"));
    add->setIconSize(15);
    const bool one = m_masks.size() == 1;
    if (!one) { add->setEnabled(false); add->setToolTip(tx("clean.one.only")); }
    m_riders = new RiderList;
    m_riders->onPick = [this](const core::Id &id) { if (onRider) onRider(id); };
    m_riders->onFree = [this](const core::Id &id) { QMetaObject::invokeMethod(this, [this, id] { if (onBind) follow(onBind, {id}, {}, at()); }, Qt::QueuedConnection); };
    m_fill.push_back([this, one] { if (m_riders) m_riders->show(m_project, one ? core::ridersOf(m_project, m_main) : std::vector<core::Id>()); });
    board::addWide(b, m_riders, 4);
    connect(add, &QAbstractButton::clicked, this, [this, add] {
        auto *m = new Menu(add);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->set(attachMenu());
        m->popupAt(add->mapToGlobal(QPoint(0, add->height() + 4)), add->mapToGlobal(QPoint(0, -4)).y());
    });
    b->addWidget(add, 0, Qt::AlignLeft);
}

// Надписи, картинки, рисунки, маски этого кадра и водяной знак — кроме тех, кто уже едет за ней, и тех, за кем едет она сама
QList<MenuItem> CleanTab::attachMenu() const {
    const std::int64_t time = at();
    std::vector<core::Id> all;
    const auto add = [&](const core::Id &id, std::int64_t a, std::int64_t b, const core::Id &track) { const auto t = m_project.get<core::Track>(track); if (time >= a && time < b && t && t->visible && !t->locked) all.push_back(id); };
    m_project.each<core::Cue>([&](const core::Cue &c) { add(c.id, c.start, c.end, c.track); });
    m_project.each<core::Clip>([&](const core::Clip &c) { if (core::canBind(m_project, c.id)) add(c.id, c.start, c.start + c.length, c.track); });
    m_project.each<core::Drawing>([&](const core::Drawing &d) { add(d.id, d.start, d.end, d.track); });
    m_project.each<core::Mask>([&](const core::Mask &m) { add(m.id, m.start, m.end, m.track); });
    if (core::markOf(m_project).seen()) all.push_back(core::kMark);
    QList<MenuItem> l;
    for (const core::Id &id : all) {
        if (core::bindOf(m_project, id).mask == m_main) continue;
        const auto leads = core::leadsFor(m_project, {id});
        if (std::find(leads.begin(), leads.end(), m_main) == leads.end()) continue;
        MenuItem m;
        m.text = riderName(m_project, id);
        if (m.text.size() > 40) m.text = m.text.left(39).trimmed() + QStringLiteral("…");
        m.picture = [icon = riderIcon(m_project, id)](QPainter &p, const QRectF &r, const QColor &c) { drawIcon(p, icon, QRectF(r.center().x() - 8, r.center().y() - 8, 16, 16), c); };
        m.run = [this, id, time] {
            if (!onBind) return;
            if (!(id == core::kMark)) return follow(onBind, {id}, m_main, time);
            onBind("step.mark.follow", [mask = m_main, time](core::Project &p) { core::WaterMark w = core::markOf(p); w.corners = false; core::setMark(p, w); core::bindTo(p, {core::kMark}, mask, time); }, "bind.done");
        };
        l << m;
    }
    if (l.isEmpty()) { MenuItem m; m.text = tx("bind.here.none"); m.enabled = false; l << m; }
    return l;
}

// ---------------------------------------------------------------- маленькие кадры

void CleanTab::framesLost() { m_asking = false; for (auto &x : m_small) x.second.busy = false; }
int CleanTab::smalls() const { int n = 0; for (const auto &[id, s] : m_small) n += !s.image.isNull(); return n; }

// Место маски на её первом кадре. Готовится по одной, только для строк на виду; пока новая не готова — прежняя
QImage CleanTab::smallOf(const core::Id &id) {
    const auto m = m_project.get<core::Mask>(id);
    if (!m) return {};
    std::vector<std::shared_ptr<const core::Clip>> under;
    for (const core::Layer &l : core::layersAt(m_project, m->start)) under.push_back(l.clip);
    Small &s = m_small[id];
    if (s.busy || (s.mask == m && s.under == under)) return s.image;
    if (m_asking || !shoot) return s.image;
    if (under.empty()) { s = {m, under, {}, false}; return {}; }
    const core::MaskLook l = core::lookOf(*m);
    core::Project p = m_project;
    // Закрывает надпись — видно, какую: маска снята
    if (!l.text.empty() || l.way == core::MaskWay::Erase) { core::Mask off = *m; core::MaskLook x = l; x.on = false; core::setLook(off, x); p.put(std::move(off)); }
    const double W = p.settings()->width, H = p.settings()->height, k = std::min(1., 960 / std::max(W, H));
    const core::FrameBox b = core::frameOf(core::maskBox(*m, l, m->start, W, H));
    const auto [x0, x1] = std::minmax({b.x[0], b.x[1], b.x[2], b.x[3]});
    const auto [y0, y1] = std::minmax({b.y[0], b.y[1], b.y[2], b.y[3]});
    constexpr double kShape = 48. / 27;
    double h = std::max((y1 - y0) * 1.5, H * .1);
    if (l.text.empty()) h = std::max(h, (x1 - x0) * 1.25 / kShape);        // фигура видна целиком, у надписи — начало текста
    h = std::min({h, H, W / kShape});
    const double w = h * kShape, cx = x1 - x0 > w ? x0 - h * .1 + w / 2 : (x0 + x1) / 2;
    const QRectF part(std::clamp(cx - w / 2, 0., W - w), std::clamp((y0 + y1) / 2 - h / 2, 0., H - h), w, h);
    const bool asked = shoot(p, m->start, int(std::lround(W * k)), int(std::lround(H * k)), [this, id, m, under, part, W, H](const QImage &i) {
        m_asking = false;
        if (const auto x = m_small.find(id); x != m_small.end()) {
            const double kx = i.width() / W, ky = i.height() / H;
            x->second = {m, under, i.isNull() ? QImage() : i.copy(QRectF(part.x() * kx, part.y() * ky, part.width() * kx, part.height() * ky).toRect()).scaled(192, 108, Qt::IgnoreAspectRatio, Qt::SmoothTransformation), false};
        }
        m_list->update();
    });
    s.busy = m_asking = asked;
    return s.image;
}
