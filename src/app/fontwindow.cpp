#include "fontwindow.h"
#include "fxwindow.h"
#include "report.h"
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScreen>
#include <QWheelEvent>
#include <QWindow>

using namespace theme;

namespace {
constexpr int kLeft = 186, kRight = 262, kHead = 28, kRow = 42, kBar = 36, kTopRow = 86, kSection = 30, kTitle = 32;
constexpr int kName = 35, kNameWide = 118, kSampleAt = 163;        // от левого края строки: название и образец
constexpr double kPx = 21;
constexpr QRgb kPick = 0xff1f3354, kStar = 0xffffcf4a, kOver = 0xff333333;
const char *kGroups[] = {"font.group.video", "font.group.comic", "font.group.cartoon", "font.group.hand"};
QString counted(int n, const char *one, const char *few, const char *many) { const int a = n % 10, b = n % 100; return tx(a == 1 && b != 11 ? one : a >= 2 && a <= 4 && (b < 12 || b > 14) ? few : many).arg(n); }
QString q(const std::string &s) { return QString::fromStdString(s); }
std::vector<std::string> plain(const QStringList &l) { std::vector<std::string> r; for (const QString &s : l) r.push_back(s.toStdString()); return r; }
std::function<void(QPainter &, const QRectF &, const QColor &)> dot(int color, double size) {
    return [color, size](QPainter &p, const QRectF &r, const QColor &) { p.setPen(Qt::NoPen); p.setBrush(QColor::fromRgb(QRgb(color) | 0xff000000u)); p.drawEllipse(r.center(), size / 2, size / 2); };
}

// Поле со значком или словом внутри, слева
class Inside : public TextField {
public:
    Inside(const QString &name, const QString &icon, const QString &word, QWidget *parent) : TextField(name, parent), m_icon(icon), m_word(word) {
        setTextMargins(icon.isEmpty() ? 10 + int(std::ceil(textWidth(word, inter()))) + 8 : 34, 0, 0, 0);
    }

protected:
    void paintEvent(QPaintEvent *e) override {
        TextField::paintEvent(e);
        QPainter p(this);
        if (m_icon.isEmpty()) theme::text(p, QRectF(rect()).adjusted(10, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, m_word, inter(), QColor(kGray));
        else drawIcon(p, m_icon, QRectF(10, (height() - 16) / 2., 16, 16), QColor(kGray));
    }

private:
    QString m_icon, m_word;
};

// Категория в карточке: точка и имя; щелчок убирает шрифт из неё
class Chip : public Button {
public:
    Chip(const QString &name, int color, QWidget *parent) : Button(Tool, {}, {}, parent), m_name(name), m_color(color) {
        setAccessibleName(name);
        setToolTip(tx("font.chip.tip").arg(name));
    }
    QSize sizeHint() const override { return {8 + 8 + 6 + int(std::ceil(std::min(150., textWidth(m_name, inter(12))))) + 8, 24}; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        round(p, rect(), 5, QColor(hot() || down() ? 0xff434343 : 0xff363636));
        dot(m_color, 8)(p, QRectF(8, 8, 8, 8), {});
        theme::text(p, QRectF(rect()).adjusted(22, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter, m_name, inter(12), QColor(kText), true);
        if (ring()) innerLine(p, rect(), 5, 1.5, QColor(kAccent));
    }

private:
    QString m_name;
    int m_color;
};
}  // namespace

QString fontSize(std::uint64_t n) {
    if (n < 1024 * 1024) return tx("size.kb").arg(std::max<std::uint64_t>(1, n / 1024));
    return tx("size.mb").arg(QLocale(QLocale::Russian).toString(double(n) / 1048576, 'f', 1));
}

FontWindow::FontWindow(QWidget *owner, FontShop &shop, Links links) : Dialog(owner, tx("fonts.title"), 940), m_shop(shop), m_links(std::move(links)) {
    setMouseTracking(true);
    m_current = m_links.now;
    m_find = new Inside(tx("font.find"), QStringLiteral("zoom"), {}, this);
    m_find->setPlaceholderText(tx("font.find"));
    m_find->setToolTip(tx("font.find.tip"));
    m_sample = new Inside(tx("font.sample"), {}, tx("font.sample"), this);
    m_sample->setPlaceholderText(tx("font.sample.text"));
    m_sample->setToolTip(tx("font.sample.tip"));
    m_sample->setMaxLength(80);
    m_sample->setText(m_links.sample.trimmed().left(80));
    m_sample->setCursorPosition(0);
    const auto toggle = [this](const char *name, const char *tip, bool on, Label *&text) {
        text = new Label(tx(name), 13, 400, kText, this);
        text->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto *s = new Switch(tx(name), this);
        s->setToolTip(tx(tip));
        s->setChecked(on);
        return s;
    };
    m_russian = toggle("font.russian", "font.russian.tip", m_shop.shelf().russian, m_russianText);
    m_video = toggle("font.video", "font.video.tip", m_shop.shelf().video, m_videoText);
    if (!m_links.live) { m_video->hide(); m_videoText->hide(); }
    m_plus = new Button(Button::Tool, {}, QStringLiteral("plus"), this);
    m_plus->setColor(QColor(kGray));
    m_plus->setAccessibleName(tx("font.category.new"));
    m_plus->setToolTip(tx("font.category.new"));
    const auto link = [this](const char *text, double px, double icon) {
        auto *b = new Button(Button::Link, tx(text), QStringLiteral("plus"), this);
        b->setIconSize(icon);
        b->setFontSize(px, 400);
        return b;
    };
    m_add = link("font.add", 13, 14);
    m_add->setPadding(10, 6);
    m_add->setToolTip(tx("font.add.tip"));
    m_add->setEnabled(bool(m_shop.canAdd()));
    m_to = link("font.to", 12.5, 13);
    m_to->setPadding(0, 0);
    m_to->setGap(4);
    m_to->setToolTip(tx("font.to.tip"));
    m_star = new Button(Button::Tool, {}, QStringLiteral("star"), this);
    m_star->setIconSize(17);
    m_cancel = new Button(Button::Normal, tx("window.close"), {}, this);
    m_cancel->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_cancel->setPadding(11, 11);
    m_apply = new Button(Button::Primary, tx("font.apply"), {}, this);
    m_apply->setFontSize(13, 600);
    m_apply->setPadding(11, 11);
    m_all = new Button(Button::Link, {}, {}, this);
    m_all->setPadding(0, 0);

    m_find->installEventFilter(this);
    m_sample->installEventFilter(this);
    connect(m_find, &QLineEdit::textChanged, this, [this] { m_scroll = 0; rebuild(); });
    connect(m_sample, &QLineEdit::textChanged, this, [this] { m_want.clear(); askPicture(); update(); });
    connect(m_russian, &QAbstractButton::toggled, this, [this](bool on) { m_shop.change([on](core::FontShelf &s) { s.russian = on; }); });
    connect(m_video, &QAbstractButton::toggled, this, [this](bool on) { m_shop.change([on](core::FontShelf &s) { s.video = on; }); settle(); });
    connect(m_plus, &QAbstractButton::clicked, this, [this] { name(tx("font.category.title"), {}, -1); });
    connect(m_add, &QAbstractButton::clicked, this, [this] { m_shop.addFiles(this); });
    connect(m_to, &QAbstractButton::clicked, this, [this] {
        QList<MenuItem> l = categories(m_current);
        open(l, m_to->mapToGlobal(QPoint(0, m_to->height() + 4)), m_to->mapToGlobal(QPoint(0, -4)).y());
    });
    connect(m_star, &QAbstractButton::clicked, this, [this] { setFavorite(target(m_current), !m_shop.shelf().favorite(m_current.toStdString())); });
    connect(m_cancel, &QAbstractButton::clicked, this, [this] { close(); });
    connect(m_apply, &QAbstractButton::clicked, this, [this] { take(); });
    connect(m_all, &QAbstractButton::clicked, this, [this] { m_shop.load(left()); });
    connect(&m_shop, &FontShop::changed, this, [this] { m_lines.clear(); m_want.clear(); ++m_age; rebuild(); askPicture(); });
    connect(&m_shop, &FontShop::shelfChanged, this, [this] { rebuild(); });
    connect(&m_shop, &FontShop::loads, this, [this] { place(); update(); });
    connect(&m_shop, &FontShop::added, this, [this](const QStringList &names) {
        if (names.isEmpty()) return;
        m_find->clear();
        m_section = core::kAllFonts;
        if (const auto *f = m_shop.find(names.first()); f && !f->russian) m_russian->setChecked(false);
        rebuild();
        setCurrent(names.first());
    });
    m_hover.setSingleShot(true);
    m_hover.setInterval(kHover);
    connect(&m_hover, &QTimer::timeout, this, [this] { m_over = m_hot >= 0 ? m_rows[m_hot].name : QString(); settle(); });
    setMinimumSize(860 + 2 * kMargin, 500 + 2 * kMargin);
    setBodyHeight(580);
    if (!m_shop.find(m_current)) m_current.clear();
    if (!m_current.isEmpty()) m_picked = {m_current};
    rebuild();
}

void FontWindow::ask() {
    const QRect a = parentWidget()->screen()->availableGeometry();
    const int w = qMin(qBound(940, int(a.width() * .58), 1700), a.width() - 60), h = qMin(qBound(580, int(a.height() * .7), 1150), a.height() - 80);
    resize(qMax(860, w) + 2 * kMargin, qMax(500, h) + 2 * kMargin);
    const QSize o = parentWidget()->size(), b = body().size();
    // Маленькое окно программы — окошко всё равно целиком на экране
    const QPoint at = parentWidget()->mapToGlobal(QPoint((o.width() - b.width()) / 2, (o.height() - b.height()) / 2));
    const QPoint in(qBound(a.left(), at.x(), qMax(a.left(), a.right() + 1 - b.width())), qBound(a.top(), at.y(), qMax(a.top(), a.bottom() + 1 - b.height())));
    openAt(parentWidget()->mapFromGlobal(in), true, true);
    if (const int r = rowOf(m_current); r >= 0) scrollTo(r);
    m_find->setFocus();
    m_shop.look();
    askPicture();
}

// ---------------------------------------------------------------- места

QRect FontWindow::listRect() const {
    const QRect b = body();
    const int bottom = m_bar ? b.height() - 46 - kBar : b.height() - 12;
    return {b.left() + kLeft + 14, b.top() + kTopRow, b.width() - kLeft - kRight - 18, bottom - kTopRow};
}
QRect FontWindow::ownRect() const {
    const int top = body().top() + kTopRow + 2 * kSection + kTitle + core::kFontGroups * kSection + kTitle;
    return {body().left() + 12, top, kLeft - 12, body().bottom() + 1 - 12 - 28 - 6 - top};
}
QRect FontWindow::sectionRect(int s) const {
    const int x = body().left() + 12, y = body().top() + kTopRow, w = kLeft - 12;
    if (s < core::kCatalogFonts) return {x, y + s * kSection, w, kSection};
    if (s < core::kOwnFonts) return {x, y + s * kSection + kTitle, w, kSection};
    const QRect own = ownRect(), r(x, own.top() + (s - core::kOwnFonts) * kSection - m_ownScroll, w, kSection);
    return own.intersects(r) ? r : QRect();
}
int FontWindow::sectionAt(const QPoint &p) const {
    const int n = core::kOwnFonts + int(m_shop.shelf().own.size());
    for (int s = 0; s < n; ++s) if (sectionRect(s).contains(p) && (s < core::kOwnFonts || ownRect().contains(p))) return s;
    return -1;
}
QRect FontWindow::rowRect(int r) const { const QRect l = listRect(); return r < 0 || r >= m_rows.size() ? QRect() : QRect(l.left(), l.top() + m_rows[r].top - m_scroll, l.width(), m_rows[r].high); }
QRect FontWindow::starRect(int r) const { const QRect b = rowRect(r); return {b.left(), b.top(), 32, b.height()}; }
QRect FontWindow::loadRect(int r) const {
    const auto *f = r < 0 || m_rows[r].line.kind != core::FontLine::Font ? nullptr : &m_shop.fonts()[std::size_t(m_rows[r].line.font)];
    if (!f || f->here || !m_shop.loadable(m_rows[r].name) || m_shop.loading(m_rows[r].name)) return {};
    const QRect b = rowRect(r);
    const int w = 14 + 5 + int(std::ceil(textWidth(fontSize(f->size), inter(12.5))));
    return {b.right() + 1 - 10 - w, b.top() + 7, w, 28};
}
int FontWindow::rowAt(const QPoint &p) const {
    const QRect l = listRect();
    if (!l.contains(p)) return -1;
    const int y = p.y() - l.top() + m_scroll;
    for (int i = 0; i < m_rows.size(); ++i) if (y < m_rows[i].top + m_rows[i].high) return m_rows[i].line.kind == core::FontLine::Font ? i : -1;
    return -1;
}
Qt::Edges FontWindow::edgeAt(const QPoint &p) const {
    const QRect b = body();
    Qt::Edges e;
    if (p.x() < b.left() + 5) e |= Qt::LeftEdge; else if (p.x() > b.right() - 5) e |= Qt::RightEdge;
    if (p.y() < b.top() + 4) e |= Qt::TopEdge; else if (p.y() > b.bottom() - 5) e |= Qt::BottomEdge;
    return b.contains(p) ? e : Qt::Edges();
}

void FontWindow::arrange() {
    const QRect b = body();
    setBodyWidth(b.width());                                   // заголовок и крестик
    const int y = b.top() + kHeader;
    m_find->setGeometry(b.left() + 12, y, 230, 28);
    int x = b.right() + 1 - 16;
    const auto put = [&](Switch *s, Label *t, int gap) {
        if (s->isHidden()) return;
        x -= 26;
        s->setGeometry(x, y + 6, 26, 16);
        x -= 8 + t->sizeHint().width();
        t->setGeometry(x, y, t->sizeHint().width(), 28);
        x -= gap;
    };
    put(m_video, m_videoText, 18);
    put(m_russian, m_russianText, 16);
    m_sample->setGeometry(b.left() + 12 + 230 + 10, y, x - (b.left() + 252), 28);
    m_plus->setGeometry(b.left() + kLeft - 4 - 26, ownRect().top() - 29, 26, 28);
    m_add->setGeometry(b.left() + 12, b.bottom() + 1 - 12 - 28, m_add->sizeHint().width(), 28);
    m_apply->setGeometry(b.right() + 1 - 16 - m_apply->sizeHint().width(), b.bottom() + 1 - 16 - 28, m_apply->sizeHint().width(), 28);
    m_cancel->setGeometry(m_apply->x() - 8 - m_cancel->sizeHint().width(), m_apply->y(), m_cancel->sizeHint().width(), 28);
    const QRect l = listRect();
    m_all->setGeometry(l.right() + 1 - 10 - m_all->sizeHint().width(), l.bottom() + 1 + 4, m_all->sizeHint().width(), 28);
    m_scroll = qBound(0, m_scroll, qMax(0, listHeight() - l.height()));
    m_ownScroll = qBound(0, m_ownScroll, qMax(0, int(m_shop.shelf().own.size()) * kSection - ownRect().height()));
}
void FontWindow::resizeEvent(QResizeEvent *e) {
    Dialog::resizeEvent(e);
    if (e->size().width() != e->oldSize().width()) { m_lines.clear(); m_want.clear(); }
    if (m_all) { arrange(); place(); }
}

// ---------------------------------------------------------------- список

QStringList FontWindow::left() const {
    QStringList r;
    for (const int i : core::fontsLeft(m_shop.fonts(), m_section).fonts) if (const QString n = q(m_shop.fonts()[std::size_t(i)].name); m_shop.loadable(n) && !m_shop.loading(n)) r << n;
    return r;
}

void FontWindow::rebuild() {
    if (m_section >= core::kOwnFonts + int(m_shop.shelf().own.size())) m_section = core::kAllFonts;
    const QString over = m_hot >= 0 && m_hot < m_rows.size() ? m_rows[m_hot].name : QString();
    m_rows.clear();
    int y = 0;
    for (const core::FontLine &l : core::fontLines(m_shop.fonts(), m_shop.shelf(), m_section, m_find->text().trimmed().toStdString())) {
        const bool font = l.kind == core::FontLine::Font;
        m_rows.push_back({l, font ? q(m_shop.fonts()[std::size_t(l.font)].name) : QString(), y, font ? kRow : kHead});
        y += m_rows.last().high;
    }
    // Чего в списке больше нет, то и не выбрано
    QSet<QString> seen;
    for (const Row &r : m_rows) if (!r.name.isEmpty()) seen << r.name;
    m_picked.intersect(seen);
    if (!seen.contains(m_current)) m_current = m_picked.isEmpty() ? QString() : *m_picked.begin();
    if (!seen.contains(m_anchor)) m_anchor = m_current;
    m_hot = over.isEmpty() ? -1 : rowOf(over);
    if (m_hot < 0) m_over.clear();
    m_bar = m_section >= core::kCatalogFonts && m_section < core::kOwnFonts && !core::fontsLeft(m_shop.fonts(), m_section).fonts.empty();
    arrange();
    place();
    settle();
    askPicture();
    update();
}

QStringList FontWindow::shown() const {
    QStringList r;
    for (const Row &x : m_rows) r << (x.name.isEmpty() ? QStringLiteral("#%1 %2").arg(heading(x.line)).arg(x.line.count) : x.name);
    return r;
}
QString FontWindow::heading(const core::FontLine &l) const {
    switch (l.kind) {
    case core::FontLine::Favorites: return tx("font.favorites");
    case core::FontLine::All: return tx("font.all");
    case core::FontLine::Catalog: return tx("font.catalog");
    default: return title(m_section);
    }
}
QString FontWindow::title(int s) const {
    if (s == core::kAllFonts) return tx("font.all");
    if (s == core::kFavoriteFonts) return tx("font.favorite");
    if (s < core::kOwnFonts) return tx(kGroups[s - core::kCatalogFonts]);
    return q(m_shop.shelf().own[std::size_t(s - core::kOwnFonts)].name);
}
int FontWindow::rowOf(const QString &f) const { for (int i = 0; i < m_rows.size(); ++i) if (!f.isEmpty() && m_rows[i].name == f) return i; return -1; }
QStringList FontWindow::picked() const { QStringList r; for (const Row &x : m_rows) if (m_picked.contains(x.name) && !r.contains(x.name)) r << x.name; return r; }
QStringList FontWindow::target(const QString &f) const { return m_picked.contains(f) ? picked() : f.isEmpty() ? QStringList() : QStringList(f); }

void FontWindow::setSection(int s) {
    if (s == m_section) return;
    m_section = s;
    m_scroll = 0;
    rebuild();
}
void FontWindow::setCurrent(const QString &f) {
    const int r = rowOf(f);
    if (r < 0) return;
    m_current = m_anchor = f;
    m_picked = {f};
    scrollTo(r);
    place();
    settle();
    askPicture();
    update();
}
void FontWindow::scrollTo(int r) {
    const int h = listRect().height(), top = r > 0 && m_rows[r - 1].name.isEmpty() ? m_rows[r - 1].top : m_rows[r].top;     // вместе с подзаголовком
    m_scroll = qBound(qMax(0, m_rows[r].top + m_rows[r].high - h), m_scroll, top);
}
void FontWindow::click(int r, Qt::KeyboardModifiers k) {
    const QString f = m_rows[r].name;
    if (k & Qt::ShiftModifier && rowOf(m_anchor) >= 0) {
        if (!(k & Qt::ControlModifier)) m_picked.clear();
        const int a = rowOf(m_anchor);
        for (int i = qMin(a, r); i <= qMax(a, r); ++i) if (!m_rows[i].name.isEmpty()) m_picked << m_rows[i].name;
        m_current = f;
    } else if (k & Qt::ControlModifier) {
        m_anchor = f;
        if (m_picked.remove(f)) { if (m_current == f) m_current = m_picked.isEmpty() ? QString() : picked().last(); }
        else { m_picked << f; m_current = f; }
    } else return setCurrent(f);
    place();
    settle();
    askPicture();
    update();
}
void FontWindow::step(int by) {
    int now = rowOf(m_current);
    if (now < 0 && by < 0) return;
    int to = now, left = qAbs(by);
    for (int i = now + (by > 0 ? 1 : -1); i >= 0 && i < m_rows.size() && left; i += by > 0 ? 1 : -1) if (!m_rows[i].name.isEmpty()) { to = i; --left; }
    if (to >= 0 && to != now) setCurrent(m_rows[to].name);
    else if (to >= 0) setCurrent(m_current);
}

QString FontWindow::emptyText() const {
    if (!m_rows.isEmpty() || !m_shop.ready()) return {};
    if (!core::fontCount(m_shop.fonts(), m_shop.shelf(), m_section)) {
        if (m_section == core::kFavoriteFonts) return tx("font.empty.favorite");
        if (m_section >= core::kOwnFonts) return tx("font.empty.category");
    }
    return tx("font.empty.find");
}

// ---------------------------------------------------------------- примерка и выбор

void FontWindow::settle() {
    if (!m_links.live || m_applied) return;
    const auto can = [&](const QString &f) { const auto *x = m_shop.find(f); return x && x->here; };
    QString to = !m_shop.shelf().video ? QString() : can(m_over) ? m_over : can(m_current) ? m_current : QString();
    if (to == m_links.now) to.clear();
    if (to != m_tried) { m_tried = to; m_links.live(to); }
}

void FontWindow::take() {
    if (m_current.isEmpty() || m_applied || !m_apply->isEnabled()) return;
    const auto *f = m_shop.find(m_current);
    if (!f) return;
    const QString font = m_current;
    if (!f->here) {
        // Скачается — применится сам, даже если окно уже закрыли
        if (m_links.later) m_links.later(font);
        if (!m_shop.loading(font)) m_shop.load({font});
        place();
        return;
    }
    m_applied = true;
    m_hover.stop();
    if (!m_tried.isEmpty() && m_tried != font) m_links.live({});
    const auto run = m_links.apply;
    close();
    if (run) run(font);
}
void FontWindow::closeEvent(QCloseEvent *e) {
    m_hover.stop();
    if (!m_applied && m_links.live && !m_tried.isEmpty()) m_links.live({});
    m_applied = true;
    Dialog::closeEvent(e);
}

void FontWindow::setFavorite(const QStringList &fonts, bool on) { if (!fonts.isEmpty()) m_shop.change([&](core::FontShelf &s) { s.setFavorite(plain(fonts), on); }); }

void FontWindow::name(const QString &what, const QString &now, int category, const QStringList &put) {
    if (m_naming) m_naming->close();
    auto *w = new NameDialog(this, what, tx("font.category.name"));
    m_naming = w;
    w->field()->setMaxLength(core::kFontCategoryName);
    w->field()->setText(now);
    w->field()->selectAll();
    w->onName = [this, what, category, put](const QString &typed) {
        const std::string n = core::FontShelf::tidy(typed.toStdString());
        if (n.empty()) return;
        if (m_shop.shelf().taken(n, category)) {
            m_question = new Question(this, what, tx("font.category.taken").arg(q(n)), {{tx("ok"), [](bool) {}}});
            m_question->ask();
            return;
        }
        m_shop.change([&](core::FontShelf &s) { if (category >= 0) s.own[std::size_t(category)].name = n; else s.put(s.add(n), plain(put), true); });
        if (category < 0 && put.isEmpty()) setSection(core::kOwnFonts + int(m_shop.shelf().own.size()) - 1);
    };
    w->ask();
}

void FontWindow::drop(int c) {
    const auto run = [this, c, was = m_shop.shelf().own[std::size_t(c)].name](bool) {
        if (c >= int(m_shop.shelf().own.size()) || m_shop.shelf().own[std::size_t(c)].name != was) return;
        if (m_section == core::kOwnFonts + c) m_section = core::kAllFonts;
        else if (m_section > core::kOwnFonts + c) --m_section;
        m_shop.change([&](core::FontShelf &s) { s.drop(c); });
    };
    if (m_shop.shelf().own[std::size_t(c)].fonts.empty()) return run(false);
    m_question = new Question(this, tx("font.category.drop.title"), tx("font.category.drop.text").arg(q(m_shop.shelf().own[std::size_t(c)].name)), {{tx("cancel"), {}}, {tx("font.drop"), run}});
    m_question->ask();
}

// ---------------------------------------------------------------- меню

void FontWindow::open(const QList<MenuItem> &items, const QPoint &at, int otherY) {
    auto *m = new Menu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->set(items);
    m->popupAt(at, otherY);
}

QList<MenuItem> FontWindow::categories(const QString &font) {
    QList<MenuItem> l;
    const QStringList who = target(font);
    const auto &own = m_shop.shelf().own;
    for (int i = 0; i < int(own.size()); ++i) {
        const bool all = std::all_of(who.begin(), who.end(), [&](const QString &f) { return m_shop.shelf().in(i, f.toStdString()); });
        MenuItem m;
        m.text = q(own[std::size_t(i)].name);
        m.checked = all;
        m.picture = dot(own[std::size_t(i)].color, 9);
        m.run = [this, i, who, all] { m_shop.change([&](core::FontShelf &s) { s.put(i, plain(who), !all); }); };
        l << m;
    }
    if (!l.isEmpty()) l << MenuItem::separator();
    MenuItem add;
    add.text = tx("font.category.add");
    add.run = [this, who] { name(tx("font.category.title"), {}, -1, who); };
    return l << add;
}

QList<MenuItem> FontWindow::rowMenu(const QString &font) {
    QList<MenuItem> l;
    const QStringList who = target(font);
    const bool star = m_shop.shelf().favorite(font.toStdString());
    MenuItem m;
    m.text = tx(star ? "font.unstar" : "font.star");
    m.run = [this, who, star] { setFavorite(who, !star); };
    l << m;
    MenuItem c;
    c.text = tx("font.categories");
    c.sub = [this, font] { return categories(font); };
    l << c;
    if (m_section >= core::kOwnFonts) {
        MenuItem out;
        out.text = tx("font.category.out");
        out.run = [this, who, i = m_section - core::kOwnFonts] { m_shop.change([&](core::FontShelf &s) { s.put(i, plain(who), false); }); };
        l << out;
    }
    QStringList get;
    for (const QString &f : who) if (const auto *x = m_shop.find(f); x && !x->here && m_shop.loadable(f) && !m_shop.loading(f)) get << f;
    if (!get.isEmpty()) {
        MenuItem d;
        d.text = tx("font.load");
        d.run = [this, get] { m_shop.load(get); };
        l << MenuItem::separator() << d;
    }
    return l;
}

QList<MenuItem> FontWindow::sectionMenu(int s) {
    if (s < core::kOwnFonts) {
        MenuItem add;
        add.text = tx("font.category.add");
        add.run = [this] { name(tx("font.category.title"), {}, -1); };
        return {add};
    }
    const int c = s - core::kOwnFonts;
    const auto &own = m_shop.shelf().own[std::size_t(c)];
    MenuItem r, color, d;
    r.text = tx("font.category.rename");
    r.run = [this, c, now = q(own.name)] { name(tx("font.category.rename.title"), now, c); };
    color.text = tx("font.category.color");
    color.sub = [this, c, now = own.color] {
        static const char *names[] = {"font.color.teal", "font.color.orange", "font.color.violet", "font.color.green", "font.color.red", "font.color.blue", "font.color.yellow", "font.color.pink"};
        QList<MenuItem> l;
        for (int i = 0; i < int(std::size(core::kFontColors)); ++i) {
            MenuItem m;
            m.text = tx(names[i]);
            m.checked = core::kFontColors[i] == now;
            m.picture = dot(core::kFontColors[i], 12);
            m.run = [this, c, i] { m_shop.change([&](core::FontShelf &x) { if (c < int(x.own.size())) x.own[std::size_t(c)].color = core::kFontColors[i]; }); };
            l << m;
        }
        return l;
    };
    d.text = tx("font.category.drop");
    d.run = [this, c] { if (c < int(m_shop.shelf().own.size())) drop(c); };
    return {r, color, MenuItem::separator(), d};
}

// ---------------------------------------------------------------- карточка

QStringList FontWindow::cardLines() const {
    const auto *f = m_shop.find(m_current);
    if (!f) return {};
    QStringList r;
    if (f->faces > 0) r << counted(f->faces, "font.faces.one", "font.faces.few", "font.faces.many") + (f->added ? QStringLiteral(", ") + tx("font.new") : QString());
    r << tx(f->russian ? "font.has" : "font.has.not");
    if (m_picked.size() > 1) r << tx("font.picked").arg(m_picked.size());
    return r;
}

void FontWindow::place() {
    const QRect b = body();
    const int x = b.right() + 1 - 16 - 232;
    const auto *f = m_shop.find(m_current);
    m_star->setVisible(f);
    m_to->setVisible(f);
    const bool star = f && m_shop.shelf().favorite(f->name);
    m_star->setIconName(star ? QStringLiteral("starf") : QStringLiteral("star"));
    m_star->setColor(star ? QColor(kStar) : QColor(0x9a, 0x9a, 0x9a));
    m_star->setAccessibleName(tx("font.favorite"));
    m_star->setToolTip(tx(star ? "font.unstar" : "font.star"));
    m_star->setGeometry(x + 232 - 28, b.top() + kTopRow + 130 + 12, 28, 28);
    for (Button *c : std::exchange(m_chips, {})) { c->hide(); c->deleteLater(); }
    const bool here = f && f->here, loading = f && m_shop.loading(m_current), waits = f && m_links.waits && m_links.waits(m_current);
    if (f) {
        // Строки алфавита: 14 сверху, две по 28 с промежутком 10
        int cx = x, cy = b.top() + kTopRow + 130 + 12 + 28 + int(cardLines().size()) * 19 + 14 + 66 + 14;
        const auto &own = m_shop.shelf().own;
        const auto put = [&](Button *w) {
            const int need = w->sizeHint().width();
            if (cx > x && cx + need > x + 232) { cx = x; cy += 30; }
            w->setGeometry(cx, cy, need, 24);
            cx += need + 6;
        };
        for (int i = 0; i < int(own.size()); ++i) {
            if (!m_shop.shelf().in(i, f->name)) continue;
            auto *c = new Chip(q(own[std::size_t(i)].name), own[std::size_t(i)].color, this);
            connect(c, &QAbstractButton::clicked, this, [this, i] { m_shop.change([&](core::FontShelf &s) { s.put(i, plain(target(m_current)), false); }); });
            put(c);
            // Не поместилось до кнопок — остальные видны в меню
            c->setVisible(c->geometry().bottom() + 30 < m_apply->y() - 8);
            m_chips << c;
        }
        put(m_to);
        if (m_to->geometry().bottom() > m_apply->y() - 8) m_to->move(x, m_apply->y() - 8 - 24);
    }
    m_apply->setText(tx(!f || here ? "font.apply" : loading ? (waits ? "font.loading.waits" : "font.loading.apply") : "font.load.apply"));
    m_apply->setEnabled(f && (here || (!waits && m_shop.loadable(m_current))));
    m_apply->setToolTip(!f ? QString() : !here ? tx("font.load.apply.tip") : m_links.live && m_shop.shelf().video ? tx("font.apply.tip") : QString());
    const QStringList l = left();
    std::uint64_t size = 0;
    for (const QString &n : l) size += m_shop.find(n)->size;
    m_all->setVisible(m_bar);
    m_all->setEnabled(!l.isEmpty());
    m_all->setText(l.isEmpty() ? tx("font.loading") : tx("font.load.all").arg(fontSize(size)));
    arrange();
}

void FontWindow::askPicture() {
    if (!m_links.picture || !isVisible()) return;
    const auto *f = m_shop.find(m_current);
    const QString font = f && f->here ? m_current : QString();
    const QSize px = QSize(232, 130) * devicePixelRatioF();
    const QString key = font + u'|' + text() + QStringLiteral("|%1|%2").arg(px.width()).arg(m_age);
    if (key == m_pictureOf) return;
    m_pictureOf = key;
    m_links.picture(font, text(), px, [w = QPointer<FontWindow>(this), key](const QImage &i) {
        if (!w || w->m_pictureOf != key) return;
        w->m_picture = i;
        w->update();
    });
}

// ---------------------------------------------------------------- образцы

QString FontWindow::text() const { const QString t = m_sample->text().trimmed(); return t.isEmpty() ? tx("font.sample.text") : t; }

const QImage *FontWindow::line(const QString &font, const QString &t, double px, const QSize &size) {
    const qreal dpr = devicePixelRatioF();
    const QString key = font + u'|' + t + QStringLiteral("|%1|%2|%3|%4").arg(px).arg(size.width()).arg(size.height()).arg(dpr);
    if (const auto i = m_lines.constFind(key); i != m_lines.constEnd()) return &*i;
    if (!m_busy.contains(key)) m_want.push_back({key, font, t, px, size});
    return nullptr;
}

void FontWindow::draw() {
    while (m_making < 3 && !m_want.isEmpty()) {
        const Want w = m_want.takeFirst();
        ++m_making;
        m_busy << w.key;
        const auto out = std::make_shared<QImage>();
        report::background(this, [w, out, dpr = devicePixelRatioF(), bold = m_links.bold, italic = m_links.italic] {
            if (const auto fonts = letters::systemFonts()) *out = fontLine(*fonts, w.font, w.text, w.px, w.size, dpr, QColor(0xf0, 0xf0, 0xf0), bold, italic);
        }, [this, key = w.key, out, age = m_age] {
            --m_making;
            m_busy.remove(key);
            if (m_lines.size() >= 500) m_lines.clear();
            if (age == m_age) m_lines.insert(key, *out);
            update();
            draw();
        });
    }
}

void FontWindow::paintSections(QPainter &p) {
    const auto head = [&](const char *t, int y) { theme::text(p, QRectF(body().left() + 22, y + 6, kLeft - 50, kTitle - 6), Qt::AlignLeft | Qt::AlignVCenter, tx(t), inter(12), QColor(kGray)); };
    head("font.free", body().top() + kTopRow + 2 * kSection);
    head("font.own", ownRect().top() - kTitle);
    const auto &own = m_shop.shelf().own;
    for (int s = 0; s < core::kOwnFonts + int(own.size()); ++s) {
        const QRectF r = sectionRect(s);
        if (r.isEmpty()) continue;
        p.save();
        if (s >= core::kOwnFonts) p.setClipRect(ownRect());
        const bool on = s == m_section, to = m_drag && s == m_dropTo;
        if (on || to) round(p, r, 5, QColor(kPick)); else if (s == m_hotSection) round(p, r, 5, QColor(kOver));
        if (to) innerLine(p, r, 5, 1.5, QColor(kAccent));
        double x = r.left() + 10;
        if (s >= core::kOwnFonts) { dot(own[std::size_t(s - core::kOwnFonts)].color, 9)(p, QRectF(x + 3, r.center().y() - 4.5, 9, 9), {}); x += 15 + 8; }
        const QString n = QString::number(core::fontCount(m_shop.fonts(), m_shop.shelf(), s));
        const double w = textWidth(n, inter(12));
        theme::text(p, r.adjusted(0, 0, -10, 0), Qt::AlignRight | Qt::AlignVCenter, n, inter(12), QColor(on ? 0xffc3d2ee : 0xff8b8b8b));
        theme::text(p, QRectF(x, r.top(), r.right() - 10 - w - 8 - x, r.height()), Qt::AlignLeft | Qt::AlignVCenter, title(s), inter(13, on ? 600 : 400), QColor(on ? kWhite : kText), true);
        p.restore();
    }
}

void FontWindow::paintList(QPainter &p) {
    const QRect l = listRect();
    m_want.clear();                                            // нужны образцы только видимых строк
    if (const QString e = emptyText(); !e.isEmpty()) {
        const QStringList parts = e.split(u'\n');
        double y = l.top() + l.height() / 2. - parts.size() * 10;
        for (const QString &s : parts) { theme::text(p, QRectF(l.left() + 10, y, l.width() - 20, 20), Qt::AlignCenter, s, inter(), QColor(kGray), true); y += 20; }
        return;
    }
    p.save();
    p.setClipRect(l);
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row &x = m_rows[i];
        const QRectF r = rowRect(i);
        if (r.bottom() <= l.top()) continue;
        if (r.top() > l.bottom()) break;
        if (x.name.isEmpty()) {
            const QString t = heading(x.line);
            theme::text(p, r.adjusted(10, 0, -10, 0), Qt::AlignLeft | Qt::AlignVCenter, t, inter(12), QColor(kGray));
            theme::text(p, r.adjusted(10 + textWidth(t, inter(12)) + 7, 0, -10, 0), Qt::AlignLeft | Qt::AlignVCenter, QString::number(x.line.count), inter(12), QColor(0x7f, 0x7f, 0x7f));
            continue;
        }
        const core::FontInfo &f = m_shop.fonts()[std::size_t(x.line.font)];
        const bool on = m_picked.contains(x.name), hot = i == m_hot && !m_drag;
        if (on) round(p, r, 6, QColor(kPick)); else if (hot) round(p, r, 6, QColor(kOver));
        const QRectF star(r.left() + 10, r.center().y() - 7.5, 15, 15);
        if (m_shop.shelf().favorite(f.name)) drawIcon(p, QStringLiteral("starf"), star, QColor(kStar));
        else if (on || hot) drawIcon(p, QStringLiteral("star"), star, QColor(0x8f, 0x8f, 0x8f));
        theme::text(p, QRectF(r.left() + kName, r.top(), kNameWide, r.height()), Qt::AlignLeft | Qt::AlignVCenter, x.name, inter(), QColor(f.here ? kText : 0xffc6c6c6), true);
        double right = r.right() - 10;
        if (!f.here && m_shop.loading(x.name)) {
            const QString t = tx("font.loading");
            theme::text(p, QRectF(r.left(), r.top(), right - r.left(), r.height()), Qt::AlignRight | Qt::AlignVCenter, t, inter(12.5), QColor(kGray));
            right -= textWidth(t, inter(12.5)) + 10;
        } else if (const QRectF d = loadRect(i); !f.here && !d.isEmpty()) {
            const QColor c(m_hotLoad && hot ? kLinkHover : kLink);
            drawIcon(p, QStringLiteral("down"), QRectF(d.left(), d.center().y() - 7, 14, 14), c);
            theme::text(p, d, Qt::AlignRight | Qt::AlignVCenter, fontSize(f.size), inter(12.5), c);
            right = d.left() - 10;
        }
        const double wide = right - (r.left() + kSampleAt);
        if (wide < 20) continue;
        if (f.here) {
            // Ширина у всех строк одна: от полоски прокрутки и ссылок образцы не перерисовываются
            if (const QImage *s = line(x.name, text(), kPx, QSize(l.width() - kSampleAt - 10, 40))) p.drawImage(QPointF(r.left() + kSampleAt, r.top() + 1), *s);
        } else if (const QImage s = m_shop.sample(x.name); !s.isNull()) {
            p.save();
            p.setClipRect(QRectF(r.left() + kSampleAt, r.top(), wide, r.height()), Qt::IntersectClip);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.setOpacity(.7);
            p.drawImage(QRectF(QPointF(r.left() + kSampleAt, r.top() + 1), s.deviceIndependentSize()), s);
            p.restore();
        }
    }
    p.restore();
    if (const int m = listHeight() - l.height(); m > 0) {
        const qreal h = qMax(24., double(l.height()) * l.height() / listHeight());
        round(p, QRectF(l.right() + 4, l.top() + (l.height() - h) * m_scroll / m, 4, h), 2, QColor(kOff));
    }
    if (m_bar) theme::text(p, QRectF(l.left(), l.bottom() + 1, l.width(), kBar), Qt::AlignLeft | Qt::AlignVCenter, counted(int(core::fontsLeft(m_shop.fonts(), m_section).fonts.size()), "font.left.one", "font.left.few", "font.left.many"), inter(), QColor(kGray));
}

void FontWindow::paintCard(QPainter &p) {
    const QRect b = body();
    const double x = b.right() + 1 - 16 - 232;
    double y = b.top() + kTopRow;
    const QRectF pic(x, y, 232, 130);
    QPainterPath clip;
    clip.addRoundedRect(pic, 6, 6);
    p.save();
    p.setClipPath(clip);
    p.fillRect(pic, QColor(kTop));
    if (!m_picture.isNull()) {
        const QSizeF s = QSizeF(m_picture.size()) / devicePixelRatioF();
        p.drawImage(QRectF(pic.center().x() - s.width() / 2, pic.center().y() - s.height() / 2, s.width(), s.height()), m_picture);
    }
    const auto *f = m_shop.find(m_current);
    if (f && !f->here) if (const QImage s = m_shop.sample(m_current); !s.isNull()) {
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QSizeF z = s.deviceIndependentSize();
        p.drawImage(QRectF(pic.left() + 2, pic.bottom() - 4 - z.height(), z.width(), z.height()), s);
    }
    p.restore();
    y += 130 + 12;
    if (!f) return theme::text(p, QRectF(x, y, 232, 28), Qt::AlignLeft | Qt::AlignVCenter, tx("font.choose"), inter(), QColor(kGray));
    theme::text(p, QRectF(x, y, 232 - 34, 28), Qt::AlignLeft | Qt::AlignVCenter, m_current, inter(16, 600), QColor(kText), true);
    y += 28;
    for (const QString &s : cardLines()) { theme::text(p, QRectF(x, y, 232, 19), Qt::AlignLeft | Qt::AlignVCenter, s, inter(12.5), QColor(kGray)); y += 19; }
    y += 14;
    if (!f->here) return theme::text(p, QRectF(x, y, 232, 20), Qt::AlignLeft | Qt::AlignVCenter, tx("font.absent"), inter(), QColor(kGray));
    p.setOpacity(.9);
    for (const char *s : {"font.letters", "font.digits"}) {
        if (const QImage *i = line(m_current, tx(s), 19, {232, 28})) p.drawImage(QPointF(x, y), *i);
        y += 38;
    }
    p.setOpacity(1);
}

void FontWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    paintSections(p);
    paintList(p);
    paintCard(p);
    if (m_drag && m_press) {
        // Что несут: имя или сколько
        const QStringList who = target(m_rows.value(m_pressRow).name);
        const QString t = who.size() == 1 ? who.first() : counted(int(who.size()), "font.n.one", "font.n.few", "font.n.many");
        const QRectF r(m_at.x() + 12, m_at.y() + 14, textWidth(t, inter(12.5)) + 20, 26);
        round(p, r, 5, QColor(kToolOn));
        theme::text(p, r, Qt::AlignCenter, t, inter(12.5), QColor(kText));
    }
    draw();
}

// ---------------------------------------------------------------- мышь и клавиши

void FontWindow::hover(const QPoint &at) {
    const int r = rowAt(at), s = sectionAt(at);
    const bool load = r >= 0 && loadRect(r).contains(at);
    if (r != m_hot || s != m_hotSection || load != m_hotLoad) update();
    m_hotLoad = load;
    m_hotSection = s;
    if (r == m_hot) return;
    m_hot = r;
    m_hover.start();                                           // и ушла со списка — тоже не мгновенно: рядом может быть следующая строка
}

void FontWindow::mousePressEvent(QMouseEvent *e) {
    const QPoint at = e->position().toPoint();
    if (e->button() == Qt::LeftButton) if (const Qt::Edges d = edgeAt(at); d && windowHandle() && windowHandle()->startSystemResize(d)) return;
    if (const QRect l = listRect(); e->button() == Qt::LeftButton && listHeight() > l.height() && at.x() >= l.right() - 9 && at.x() <= l.right() + 9 && l.top() <= at.y() && at.y() < l.bottom()) { m_barAt = at.y(); m_barFrom = m_scroll; return; }
    const int r = rowAt(at), s = sectionAt(at);
    if (e->button() == Qt::RightButton) {
        const QPoint g = e->globalPosition().toPoint();
        if (r >= 0) { if (!m_picked.contains(m_rows[r].name)) setCurrent(m_rows[r].name); return open(rowMenu(m_rows[r].name), g, g.y()); }
        if (at.x() < body().left() + kLeft && at.y() > body().top() + kTopRow) return open(sectionMenu(qMax(0, s)), g, g.y());
        return;
    }
    if (e->button() != Qt::LeftButton) return;
    if (s >= 0) return setSection(s);
    if (r < 0) return Dialog::mousePressEvent(e);
    m_find->setFocus();                                        // стрелки листают и после щелчка
    if (starRect(r).contains(at)) return setFavorite({m_rows[r].name}, !m_shop.shelf().favorite(m_rows[r].name.toStdString()));
    if (loadRect(r).contains(at)) return m_shop.load({m_rows[r].name});
    m_press = at;
    m_pressRow = r;
    // Выделенные могут потащить: остальные снимаются, только когда отпустят
    m_late = m_picked.size() > 1 && m_picked.contains(m_rows[r].name) && !(e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier));
    if (!m_late) click(r, e->modifiers());
}

void FontWindow::mouseMoveEvent(QMouseEvent *e) {
    const QPoint at = e->position().toPoint();
    if (m_barAt >= 0 && e->buttons() & Qt::LeftButton) {      // тянут полоску прокрутки
        const int seen = listRect().height(), all = listHeight();
        m_scroll = qBound(0, m_barFrom + (at.y() - m_barAt) * all / qMax(1, seen), qMax(0, all - seen));
        return update();
    }
    m_barAt = -1;
    if (m_press && e->buttons() & Qt::LeftButton) {
        if (!m_drag && (at - *m_press).manhattanLength() < QApplication::startDragDistance()) return;
        m_drag = true;
        m_at = at;
        const int s = sectionAt(at);
        m_dropTo = s == core::kFavoriteFonts || s >= core::kOwnFonts ? s : -1;
        setCursor(m_dropTo >= 0 ? Qt::DragCopyCursor : s >= 0 ? Qt::ForbiddenCursor : Qt::ArrowCursor);
        return update();
    }
    if (!e->buttons()) {
        const Qt::Edges d = edgeAt(at);
        const bool one = (d & (Qt::LeftEdge | Qt::TopEdge)) == (Qt::LeftEdge | Qt::TopEdge) || (d & (Qt::RightEdge | Qt::BottomEdge)) == (Qt::RightEdge | Qt::BottomEdge);
        const bool across = d & (Qt::LeftEdge | Qt::RightEdge), down = d & (Qt::TopEdge | Qt::BottomEdge);
        hover(d ? QPoint(-1, -1) : at);
        setCursor(across && down ? (one ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor) : across ? Qt::SizeHorCursor : down ? Qt::SizeVerCursor
            : m_hot >= 0 && (m_hotLoad || starRect(m_hot).contains(at)) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }
    Dialog::mouseMoveEvent(e);
}

void FontWindow::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || !m_press) return Dialog::mouseReleaseEvent(e);
    m_press.reset();
    setCursor(Qt::ArrowCursor);
    const QString f = m_rows.value(m_pressRow).name;
    if (std::exchange(m_drag, false)) {
        const QStringList who = target(f);
        const int to = std::exchange(m_dropTo, -1);
        if (to == core::kFavoriteFonts) setFavorite(who, true);
        else if (to >= core::kOwnFonts) m_shop.change([&](core::FontShelf &s) { s.put(to - core::kOwnFonts, plain(who), true); });
        update();
    } else if (m_late && rowOf(f) >= 0) setCurrent(f);
    m_late = false;
}

void FontWindow::mouseDoubleClickEvent(QMouseEvent *e) {
    const QPoint at = e->position().toPoint();
    const int r = e->button() == Qt::LeftButton ? rowAt(at) : -1;
    if (r < 0) { if (const int s = sectionAt(at); s >= 0) setSection(s); return; }
    if (starRect(r).contains(at) || loadRect(r).contains(at) || e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) return;
    m_press.reset();
    setCurrent(m_rows[r].name);
    take();
}
void FontWindow::leaveEvent(QEvent *) { hover({-1, -1}); }

void FontWindow::wheelEvent(QWheelEvent *e) {
    const QPoint at = e->position().toPoint();
    const int d = e->angleDelta().y();
    if (at.x() < body().left() + kLeft) m_ownScroll -= d * kSection / 120;
    else m_scroll -= d * kRow * 3 / 120;
    m_scroll = qBound(0, m_scroll, qMax(0, listHeight() - listRect().height()));
    m_ownScroll = qBound(0, m_ownScroll, qMax(0, int(m_shop.shelf().own.size()) * kSection - ownRect().height()));
    hover(at);
    update();
    e->accept();
}

void FontWindow::keyPressEvent(QKeyEvent *e) {
    switch (e->key()) {
    case Qt::Key_Down: return step(1);
    case Qt::Key_Up: return step(-1);
    case Qt::Key_PageDown: return step(8);
    case Qt::Key_PageUp: return step(-8);
    case Qt::Key_Return: case Qt::Key_Enter: return take();
    case Qt::Key_Escape: if (m_drag) { m_drag = false; m_press.reset(); setCursor(Qt::ArrowCursor); return update(); } break;
    case Qt::Key_F: if (e->modifiers() == Qt::ControlModifier) { m_find->setFocus(); m_find->selectAll(); return; } break;
    default: break;
    }
    Dialog::keyPressEvent(e);
}
bool FontWindow::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::KeyPress) {
        auto *k = static_cast<QKeyEvent *>(e);
        const bool move = k->key() == Qt::Key_Down || k->key() == Qt::Key_Up || k->key() == Qt::Key_PageDown || k->key() == Qt::Key_PageUp;
        if ((move && o == m_find) || k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter || (k->key() == Qt::Key_F && k->modifiers() == Qt::ControlModifier)) { keyPressEvent(k); return true; }
    }
    return Dialog::eventFilter(o, e);
}
