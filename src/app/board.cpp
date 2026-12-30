#include "board.h"
#include <QJsonArray>
#include <QAbstractScrollArea>
#include <algorithm>
#include <cstring>
#include <QCoreApplication>
#include <QPainter>
#include <cmath>

using namespace theme;

namespace board {
Button *flat(const QString &text, QWidget *parent) {
    auto *b = new Button(Button::Normal, text, {}, parent);
    b->setFill(QColor(0x2d, 0x2d, 0x2d));
    b->setFontSize(12.5, 400);
    b->setPadding(8, 8);
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return b;
}

namespace {
class WideItem : public QWidgetItem {
public:
    WideItem(QWidget *w, int by) : QWidgetItem(w), m_by(by) {}
    void setGeometry(const QRect &r) override { QWidgetItem::setGeometry(r.adjusted(-m_by, 0, m_by, 0)); }
    QSize sizeHint() const override { return QWidgetItem::sizeHint() - QSize(2 * m_by, 0); }
    QSize minimumSize() const override { return (QWidgetItem::minimumSize() - QSize(2 * m_by, 0)).expandedTo({0, 0}); }
    int heightForWidth(int w) const override { return QWidgetItem::heightForWidth(w + 2 * m_by); }

private:
    const int m_by;
};
}  // namespace

void addWide(QBoxLayout *to, QWidget *w, int by, int stretch) {
    // Раскладка без окна родителя ещё не знает: его поставит addLayout или setLayout
    to->addWidget(w, stretch);
    const int at = to->indexOf(w);
    delete to->takeAt(at);
    to->insertItem(at, new WideItem(w, by));
    to->setStretch(at, stretch);
}

void clear(QLayout *l) {
    while (QLayoutItem *i = l->takeAt(0)) {
        if (QWidget *w = i->widget()) { w->hide(); w->setParent(nullptr); w->deleteLater(); }      // нажатая кнопка ещё может быть в деле
        else if (QLayout *k = i->layout()) clear(k);
        delete i;
    }
}

void Rule::paintEvent(QPaintEvent *) { QPainter(this).fillRect(0, height() / 2, width(), 1, QColor(kLine)); }
}  // namespace board

void board::settle(QWidget *page) {
    for (QWidget *w = page; w && !qobject_cast<QAbstractScrollArea *>(w); w = w->parentWidget()) {
        if (w->layout()) { w->layout()->invalidate(); w->layout()->activate(); }
        QCoreApplication::sendPostedEvents(w, QEvent::LayoutRequest);      // прокрутка узнаёт новую высоту
    }
}

class Board::Section : public Control {
public:
    Section(const QString &name, bool open, QWidget *parent = nullptr) : Control(parent), m_open(open) { setText(name); setAccessibleName(name); setFixedHeight(32); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); }
    void setRight(const QString &s) { if (s != m_right) { m_right = s; update(); } }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        if (dim()) p.setOpacity(theme::kDisabled);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(0, 0, width(), 1, QColor(kLine));
        const QRectF r(0, 1, width(), 31);
        theme::text(p, r, Qt::AlignLeft | Qt::AlignVCenter, text(), inter(13, m_open ? 600 : 400), QColor(hot() ? kWhite : kText));
        theme::text(p, r.adjusted(0, 0, -21, 0), Qt::AlignRight | Qt::AlignVCenter, m_right, inter(), QColor(kGray));
        p.translate(width() - 6.5, 16.5);
        if (m_open) p.rotate(180);
        drawIcon(p, QStringLiteral("dn"), QRectF(-6.5, -6.5, 13, 13), QColor(kGray));
        if (ring()) { p.resetTransform(); innerLine(p, rect(), 4, 1.5, QColor(kAccent)); }
    }

private:
    bool m_open;
    QString m_right;
};

void Board::edit(const char *title, const std::function<void(core::Project &)> &f, const QString &merge) {
    if (refuse && refuse()) return fill();
    if (before) before();
    // Эффект добавили или убрали: строки раздвигаются или смыкаются
    static constexpr const char *kRows[] = {"step.fx.add", "step.fx.drop", "step.adorn.remove"};
    std::optional<motion::Flow> flow;
    if (std::ranges::any_of(kRows, [title](const char *x) { return !std::strcmp(x, title); })) flow.emplace(m_right);
    core::Project p = m_project;
    f(p);
    if (onEdit) onEdit(std::move(p), tx(title), merge.isEmpty() || !whose ? merge : merge + QLatin1Char(' ') + whose());
    else fill();
}
void Board::live(const std::function<void(core::Project &)> &f) { core::Project p = m_project; f(p); if (onLive) onLive(p); }

void Board::fill() { const bool was = std::exchange(m_filling, true); if (!was) ++m_fillNo; for (const auto &f : m_fill) f(); m_filling = was; }

void Board::openSection(const QString &key, bool on) {
    const motion::Flow flow(m_right, key);
    QJsonArray a = opened();
    for (qsizetype i = a.size(); i-- > 0;) if (a[i].toString() == key) a.removeAt(i);
    if (on) a.append(key);
    m_settings.set(m_key, a);
    buildRight();
}

QHBoxLayout *Board::line(QBoxLayout *v, const QString &name) {
    auto *h = new QHBoxLayout;
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);
    auto *l = new Label(name, 13, 400, kGray);
    // Длинное название видно целиком: ползунку рядом хватит и меньшего
    const int need = int(std::ceil(theme::textWidth(name, inter(13)))) + 2;
    if (need > 80) l->setFixedSize(qMin(need, 122), 28);
    else {
        l->setFixedSize(m_right && m_right->window()->isVisible() && m_right->width() < 240 ? 72 : 80, 28);
        l->setObjectName(QStringLiteral("name"));
    }
    h->addWidget(l);
    v->addLayout(h);
    return h;
}

QHBoxLayout *Board::amount(QBoxLayout *v, const QString &name, const Range &r, const char *title, std::function<std::optional<double>(const core::Project &)> read, std::function<void(core::Project &, double)> write, int wide, const QString &tip) {
    auto *h = line(v, name);
    auto *s = new Slider(name, 0, 1000);
    auto *f = new NumberField(name, 0, r.min, r.max, r.decimals);
    f->setUnit(r.unit);
    f->setPlus(r.plus);
    f->setStep(r.step);
    f->setFixedSize(wide, 28);
    if (!tip.isEmpty()) { s->setToolTip(tip); f->setToolTip(tip); }
    h->addWidget(s, 1);
    h->addWidget(f);
    const auto place = r.place ? r.place : [r](double x) { return (x - r.min) / (r.max - r.min); };
    const auto value = r.value ? r.value : [r](double k) { return r.min + k * (r.max - r.min); };
    {
        const double middle = (r.min + r.max) / 2, one = std::max(r.step, std::pow(10., -r.decimals));
        s->setSingleStep(qBound(1, int(std::ceil(1000 * std::abs(place(middle + one) - place(middle)) + .5)), 100));
    }
    const auto rounded = [r](double x) { const double k = std::pow(10., r.decimals); return std::round(x * k) / k; };
    connect(s, &QSlider::valueChanged, this, [this, s, f, value, rounded, write, title, name](int at) {
        const double x = rounded(value(at / 1000.));
        if (s->isSliderDown()) { f->setQuiet(x); return live([&](core::Project &p) { write(p, x); }); }
        edit(title, [&](core::Project &p) { write(p, x); }, QStringLiteral("slider ") + name);       // стрелками
    });
    connect(s, &QSlider::sliderReleased, this, [this, s, value, rounded, write, title, read] {
        const double x = rounded(value(s->value() / 1000.));
        if (const auto was = read(m_project); was && std::abs(*was - x) < 1e-9) { if (onLive) onLive(m_project); return fill(); }
        edit(title, [&](core::Project &p) { write(p, x); });
    });
    if (r.usual) { f->setUsual(*r.usual); s->onTwice = [f, usual = *r.usual] { f->setValue(usual); }; }
    f->onChange = [this, write, title, f, name](double x) { edit(title, [&](core::Project &p) { write(p, x); }, f->held() ? QStringLiteral("number %1 ").arg(f->held()) + name : QString()); };
    m_fill.push_back([this, s, f, place, read] {
        const auto x = read(m_project);
        if (!s->isSliderDown()) { const QSignalBlocker quiet(s); s->setValue(qRound(qBound(0., place(x.value_or(0)), 1.) * 1000)); }
        if (x) f->setQuiet(*x); else f->setMixed();
    });
    return h;
}

QBoxLayout *Board::section(QBoxLayout *v, const QString &key, const QString &name, std::function<QString(const core::Project &)> right) {
    bool open = false;
    for (const QJsonValue &x : opened()) open = open || x.toString() == key;
    auto *head = new Section(name, open);
    connect(head, &QAbstractButton::clicked, this, [this, key, open] { openSection(key, !open); });
    v->addWidget(head);
    head->setProperty("section", key);                         // отсюда раздел раскрывается
    m_fill.push_back([this, head, right, open] { head->setRight(open && !right ? QString() : right ? right(m_project) : QString()); });
    if (!open) return nullptr;
    auto *in = new QVBoxLayout;
    in->setContentsMargins(0, 0, 0, 8);
    in->setSpacing(5);
    v->addLayout(in);
    return in;
}
