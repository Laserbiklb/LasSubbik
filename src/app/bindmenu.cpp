#include "bindmenu.h"
#include "cleantab.h"
#include "timecode.h"
#include <QRegularExpression>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>

using namespace theme;

namespace {
constexpr int kCalms[]{0, 25, 50, 100};
struct Part { const char *name; bool core::Bind::*at; };
constexpr Part kParts[]{{"bind.place", &core::Bind::place}, {"bind.turn", &core::Bind::turn}, {"bind.size", &core::Bind::size}, {"bind.lean", &core::Bind::lean}};

// Привязка, у которой маска на месте: удалили её — объект стоит как не привязанный
core::Bind live(const core::Project &p, const core::Id &id) { const core::Bind b = core::bindOf(p, id); return p.get<core::Mask>(b.mask) ? b : core::Bind(); }
struct Common { bool any = false, all = true, mixed = false; core::Id mask; bool parts[4]{true, true, true, true}; std::optional<int> calm; };
Common commonOf(const core::Project &p, const std::vector<core::Id> &ids) {
    Common r;
    bool first = true, firstCalm = true;
    for (const core::Id &id : ids) {
        const core::Bind b = live(p, id);
        if (first) r.mask = b.mask; else if (!(r.mask == b.mask)) r.mixed = true;
        first = false;
        if (!b) { r.all = false; continue; }
        r.any = true;
        for (int i = 0; i < 4; ++i) r.parts[i] = r.parts[i] && b.*kParts[i].at;
        if (firstCalm) r.calm = b.calm; else if (r.calm && *r.calm != b.calm) r.calm.reset();
        firstCalm = false;
    }
    if (r.mixed) r.mask = {};
    if (!r.any) for (bool &x : r.parts) x = false;
    return r;
}
void repeat(const BindEdit &edit, const std::vector<core::Id> &ids, int part, bool on) {
    edit("step.bind.part", [=](core::Project &q) { core::changeBind(q, ids, [=](core::Bind &b) { b.*kParts[part].at = on; }); }, "bind.part.done");
}
void soothe(const BindEdit &edit, const std::vector<core::Id> &ids, int calm) {
    edit("step.bind.calm", [=](core::Project &q) { core::changeBind(q, ids, [=](core::Bind &b) { b.calm = calm; }); }, nullptr);
}
QString nameOf(const core::Mask &m, const std::map<core::Id, int> &numbers) {
    const auto n = numbers.find(m.id);
    QString s = maskName(core::lookOf(m), n == numbers.end() ? 0 : n->second);
    if (s.size() > 32) s = s.left(31).trimmed() + QStringLiteral("…");
    return s + QStringLiteral(", ") + QString::fromStdString(core::formatMark(double(m.start) / double(core::kFlicks), 1));
}
}  // namespace

QString leadName(const core::Project &p, const core::Id &mask) { const auto m = p.get<core::Mask>(mask); return m ? nameOf(*m, core::maskNumbers(p)) : QString(); }

QString riderName(const core::Project &p, const core::Id &id) {
    if (id == core::kMark) return tx("decor.mark");
    if (const auto c = p.get<core::Cue>(id)) return QString::fromStdString(c->text).simplified();
    if (const auto d = p.get<core::Drawing>(id)) return QString::fromStdString(d->name);
    if (const auto m = p.get<core::Mask>(id)) return leadName(p, id);
    if (const auto k = p.get<core::Clip>(id)) if (const auto f = p.get<core::Media>(k->media)) return QString::fromStdString(f->path).section(QRegularExpression(QStringLiteral("[/\\\\]")), -1);
    return {};
}
QString riderIcon(const core::Project &p, const core::Id &id) {
    if (p.get<core::Cue>(id) || id == core::kMark) return QStringLiteral("sub");
    if (p.get<core::Drawing>(id)) return QStringLiteral("pen");
    return p.get<core::Mask>(id) ? QStringLiteral("mask") : QStringLiteral("frm");
}

bool rideable(const core::Project &p, const core::Id &id) {
    if (!core::canBind(p, id)) return false;
    core::Id track;
    if (const auto c = p.get<core::Cue>(id)) track = c->track;
    else if (const auto d = p.get<core::Drawing>(id)) track = d->track;
    else if (const auto m = p.get<core::Mask>(id)) track = m->track;
    else if (const auto k = p.get<core::Clip>(id)) track = k->track;
    const auto t = p.get<core::Track>(track);
    return !t || !t->locked;
}

QList<MenuItem> leadItems(const core::Project &p, const std::vector<core::Id> &ids, std::int64_t time, const core::Id &now, std::function<void(const core::Id &)> pick) {
    std::vector<core::Id> all = core::leadsFor(p, ids);        // по времени
    if (all.size() > std::size_t(kLeadsShown)) {
        const auto away = [&](const core::Id &id) { if (id == now) return std::int64_t(-1); const auto m = p.get<core::Mask>(id); return time < m->start ? m->start - time : time >= m->end ? time - m->end + 1 : std::int64_t(0); };
        std::vector<core::Id> close = all;
        std::stable_sort(close.begin(), close.end(), [&](const core::Id &a, const core::Id &b) { return away(a) < away(b); });
        close.resize(std::size_t(kLeadsShown));
        std::erase_if(all, [&](const core::Id &id) { return std::find(close.begin(), close.end(), id) == close.end(); });
    }
    const auto numbers = core::maskNumbers(p);
    QList<MenuItem> l;
    for (const core::Id &id : all) {
        MenuItem m;
        m.text = nameOf(*p.get<core::Mask>(id), numbers);
        m.checked = id == now;
        m.run = [pick, id] { pick(id); };
        l << m;
    }
    if (l.isEmpty()) { MenuItem m; m.text = tx("bind.none"); m.enabled = false; l << m; }
    return l;
}

void follow(const BindEdit &edit, const std::vector<core::Id> &ids, const core::Id &mask, std::int64_t time) {
    if (mask) edit("step.bind", [=](core::Project &q) { core::bindTo(q, ids, mask, time); }, "bind.done");
    else edit("step.unbind", [=](core::Project &q) { core::unbind(q, ids); }, "bind.off");
}

MenuItem bindItem(const core::Project &p, const std::vector<core::Id> &picked, std::int64_t time, const BindEdit &edit) {
    std::vector<core::Id> ids;
    for (const core::Id &id : picked) if (rideable(p, id)) ids.push_back(id);
    MenuItem item;
    item.text = tx("mask.attach");
    item.enabled = !ids.empty();
    if (ids.empty()) return item;
    item.subWidth = 210;
    item.sub = [p, ids, time, edit] {
        const Common now = commonOf(p, ids);
        const auto head = [](const char *text) { MenuItem m; m.text = tx(text); m.enabled = false; return m; };
        QList<MenuItem> l{head("bind.masks")};
        l << leadItems(p, ids, time, now.mask, [=](const core::Id &mask) { follow(edit, ids, mask, time); });
        if (!now.any) return l;
        l << MenuItem::separator() << head("bind.what");
        for (int i = 0; i < 4; ++i) {
            MenuItem m;
            m.text = tx(kParts[i].name);
            m.checked = now.parts[i];
            m.run = [=, on = !now.parts[i]] { repeat(edit, ids, i, on); };
            l << m;
        }
        l << MenuItem::separator();
        MenuItem calm;
        calm.text = tx("bind.calm");
        calm.sub = [=] {
            QList<MenuItem> k;
            constexpr const char *names[]{"bind.calm.no", "bind.calm.low", "bind.calm.mid", "bind.calm.high"};
            for (int i = 0; i < 4; ++i) { MenuItem m; m.text = tx(names[i]); m.checked = now.calm == kCalms[i]; m.run = [=] { soothe(edit, ids, kCalms[i]); }; k << m; }
            return k;
        };
        MenuItem off;
        off.text = tx("bind.free");
        off.run = [=] { follow(edit, ids, {}, time); };
        l << calm << off;
        return l;
    };
    return item;
}

// ---------------------------------------------------------------- строки в панели

BindBox::BindBox(QWidget *parent) : QWidget(parent) {
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(5);
    const auto row = [](QBoxLayout *to, const QString &name) {
        auto *h = new QHBoxLayout;
        h->setSpacing(8);
        auto *l = new Label(name, 13, 400, kGray);
        l->setFixedSize(80, 28);
        h->addWidget(l);
        to->addLayout(h);
        return h;
    };
    m_mask = new ComboBox(tx("pro.stick.to"), {});
    m_mask->setMinimumWidth(40);
    m_mask->more = [this] {
        const Common now = commonOf(m_project, m_ids);
        MenuItem no;
        no.text = tx("bind.no");
        no.checked = !now.any;
        no.run = [this] { follow(onEdit, m_ids, {}, m_time); };
        return QList<MenuItem>{no} << leadItems(m_project, m_ids, m_time, now.mask, [this](const core::Id &mask) { follow(onEdit, m_ids, mask, m_time); });
    };
    m_mask->onStep = [](int) {};                               // список не свой: стрелками маску не сменить нечаянно
    row(v, tx("pro.stick.to"))->addWidget(m_mask, 1);
    m_more = new QWidget;
    v->addWidget(m_more);
    auto *in = new QVBoxLayout(m_more);
    in->setContentsMargins(0, 0, 0, 0);
    in->setSpacing(5);
    in->addWidget(new Label(tx("bind.what.panel"), 12.5, 400, kGray));
    auto *grid = new QGridLayout;
    grid->setSpacing(0);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    for (int i = 0; i < 4; ++i) {
        m_parts[i] = new CheckBox(tx(kParts[i].name));
        m_parts[i]->setFixedHeight(26);
        connect(m_parts[i], &QAbstractButton::clicked, this, [this, i](bool on) { repeat(onEdit, m_ids, i, on); });
        grid->addWidget(m_parts[i], i / 2, i % 2, Qt::AlignLeft);
    }
    in->addLayout(grid);
    m_calm = new ComboBox(tx("bind.calm"), {tx("bind.soft.no"), tx("bind.soft.low"), tx("bind.soft.mid"), tx("bind.soft.high")});
    m_calm->setMinimumWidth(40);
    m_calm->onChange = [this](int i) { soothe(onEdit, m_ids, kCalms[i]); };
    row(in, tx("bind.calm"))->addWidget(m_calm, 1);
    auto *h = row(in, {});
    m_free = new Button(Button::Normal, tx("bind.free"));
    m_free->setFill(QColor(0x2d, 0x2d, 0x2d));
    connect(m_free, &QAbstractButton::clicked, this, [this] { follow(onEdit, m_ids, {}, m_time); });
    h->addWidget(m_free);
    h->addStretch();
}

void BindBox::show(const core::Project &p, std::vector<core::Id> ids, std::int64_t time) {
    m_project = p;
    std::erase_if(ids, [&](const core::Id &id) { return !rideable(p, id); });
    m_ids = std::move(ids);
    m_time = time;
    const Common now = commonOf(p, m_ids);
    m_mask->setShown(now.mixed ? QStringLiteral("—") : now.any ? leadName(p, now.mask) : tx("bind.no"), -1, false);
    m_mask->setEnabled(!m_ids.empty());
    m_more->setVisible(now.any);
    for (int i = 0; i < 4; ++i) { const QSignalBlocker quiet(m_parts[i]); m_parts[i]->setChecked(now.parts[i]); }
    int at = -1;
    for (int i = 0; i < 4; ++i) if (now.calm == kCalms[i]) at = i;
    if (at < 0) m_calm->setShown(QStringLiteral("—"), -1, false); else m_calm->setShown({}, at, false);
}

// ---------------------------------------------------------------- кто едет

RiderList::RiderList(QWidget *parent) : QWidget(parent) { setMouseTracking(true); setAccessibleName(tx("clean.attached")); }
void RiderList::show(const core::Project &p, std::vector<core::Id> ids) {
    m_project = p;
    m_ids = std::move(ids);
    setFixedHeight(int(m_ids.size()) * kRow);
    setVisible(!m_ids.empty());
    update();
}
void RiderList::paintEvent(QPaintEvent *e) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = std::max(0, e->rect().top() / kRow); i < int(m_ids.size()) && i * kRow <= e->rect().bottom(); ++i) {
        const QRect box(0, i * kRow, width(), kRow);
        const core::Id &id = m_ids[std::size_t(i)];
        if (i == m_hot) round(p, box, 5, QColor(kButton));
        drawIcon(p, riderIcon(m_project, id), QRectF(4, box.top() + (kRow - 16) / 2., 16, 16), QColor(kGray));
        theme::text(p, QRectF(29, box.top(), width() - 59, kRow), Qt::AlignLeft | Qt::AlignVCenter, riderName(m_project, id), inter(), QColor(kText), true);
        const QRect x = cross(i);
        const bool on = i == m_hot && m_crossHot;
        if (on) round(p, x, 4, QColor(kButtonHover));
        drawIcon(p, QStringLiteral("x"), QRectF(x.center().x() - 5.5, x.center().y() - 5.5, 13, 13), QColor(on ? kText : kGray));
    }
}
void RiderList::mousePressEvent(QMouseEvent *e) {
    const QPoint at_ = e->position().toPoint();
    const int i = at(at_);
    if (i < 0) return;
    const core::Id id = m_ids[std::size_t(i)];                 // список сейчас сменится
    if (e->button() == Qt::LeftButton) { if (cross(i).contains(at_)) { if (onFree) onFree(id); } else if (onPick) onPick(id); return; }
    if (e->button() != Qt::RightButton || !onFree) return;
    MenuItem free;
    free.text = tx("bind.free");
    free.run = [this, id] { if (onFree) onFree(id); };
    auto *m = new Menu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->set({free});
    m->popupAt(e->globalPosition().toPoint());
}
void RiderList::mouseMoveEvent(QMouseEvent *e) {
    const QPoint p = e->position().toPoint();
    const int i = at(p);
    const bool over = i >= 0 && cross(i).contains(p);
    if (i == m_hot && over == m_crossHot) return;
    m_hot = i;
    m_crossHot = over;
    setToolTip(over ? tx("bind.free") : QString());
    update();
}
