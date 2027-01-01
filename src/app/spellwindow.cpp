#include "spellwindow.h"
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QTextLayout>
#include <cmath>

using namespace theme;

namespace {
constexpr int kSidePad = 20, kInner = 480, kHigh = 28, kPhraseLine = 21;
constexpr QRgb kButtonFill = 0xff3d3d3d;
QString pieceOf(const SpellRow &r) { return QString::fromStdString(r.text.substr(r.slip.from, r.slip.to - r.slip.from)); }
// Пробелы видны, пустое место тоже
QString seen(QString s) {
    s.replace(u'\n', u' ');
    if (s.trimmed().isEmpty()) return s.isEmpty() ? QStringLiteral("␣") : s.replace(u' ', u'␣').replace(QChar(0xA0), u'␣');
    return s;
}
QString shown(QString s) {                                 // на кнопке: края-пробелы видны
    if (s.isEmpty()) return tx("spell.erase");
    if (s.trimmed().isEmpty()) return seen(s);
    if (s.startsWith(u' ')) s[0] = u'␣';
    if (s.endsWith(u' ')) s[s.size() - 1] = u'␣';
    return s.replace(u'\n', u' ');
}
}  // namespace

// ---------------------------------------------------------------- список

SpellRows::SpellRows(QWidget *parent) : QAbstractScrollArea(parent) {
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFocusPolicy(Qt::NoFocus);
    setAccessibleName(tx("spell.list"));
    viewport()->setMouseTracking(true);
    viewport()->setAutoFillBackground(false);
    verticalScrollBar()->setSingleStep(kRow);
}
void SpellRows::range() {
    const int all = m_rows ? int(m_rows->size()) * kRow + 2 * kPad : 0;
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, std::max(0, all - viewport()->height()));
}
void SpellRows::set(const std::vector<SpellRow> *rows, int current) {
    m_rows = rows;
    m_current = current;
    m_hover = -1;
    range();
    if (current >= 0) {
        auto *s = verticalScrollBar();
        const int top = current * kRow, bottom = top + kRow + 2 * kPad;
        if (top < s->value()) s->setValue(top); else if (bottom > s->value() + viewport()->height()) s->setValue(bottom - viewport()->height());
    }
    viewport()->update();
}
int SpellRows::rowAt(const QPoint &p) const {
    const int y = p.y() + verticalScrollBar()->value() - kPad;
    return m_rows && y >= 0 && y / kRow < int(m_rows->size()) ? y / kRow : -1;
}
QString SpellRows::lineAt(int i) const { const SpellRow &r = (*m_rows)[std::size_t(i)]; return QStringLiteral("%1 | %2 | %3").arg(r.number).arg(seen(pieceOf(r)), TextCheck::kindName(r.slip)); }

void SpellRows::paintEvent(QPaintEvent *) {
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing);
    round(p, viewport()->rect(), 8, QColor(0x30, 0x30, 0x30));
    if (!m_rows) return;
    QPainterPath clip;
    clip.addRoundedRect(viewport()->rect(), 8, 8);
    p.setClipPath(clip);
    const int w = viewport()->width(), from = std::max(0, (verticalScrollBar()->value() - kPad) / kRow);
    for (int i = from; i < int(m_rows->size()); ++i) {
        const QRect b(0, kPad + i * kRow - verticalScrollBar()->value(), w, kRow);
        if (b.top() >= viewport()->height()) break;
        const SpellRow &r = (*m_rows)[std::size_t(i)];
        if (i == m_current) p.fillRect(b, QColor(kPicked)); else if (i == m_hover) p.fillRect(b, QColor(0x3a, 0x3a, 0x3a));
        const QColor gray = i == m_current ? QColor(0xb3, 0xc6, 0xe8) : QColor(kGray);
        const QString n = QString::number(r.number), kind = TextCheck::kindName(r.slip);
        const int wide = std::max(22, int(std::ceil(textWidth(n, inter()))));
        theme::text(p, QRectF(12, b.top(), wide + 1, kRow), Qt::AlignLeft | Qt::AlignVCenter, n, inter(), gray);
        const double k = std::min<double>(textWidth(kind, inter(12.5)) + 1, w / 2.);
        theme::text(p, QRectF(w - 12 - k, b.top(), k, kRow), Qt::AlignRight | Qt::AlignVCenter, kind, inter(12.5), gray, true);
        theme::text(p, QRectF(12 + wide + 10, b.top(), w - 12 - k - 10 - 22 - wide, kRow), Qt::AlignLeft | Qt::AlignVCenter, seen(pieceOf(r)), inter(), QColor(kText), true);
    }
}
void SpellRows::mousePressEvent(QMouseEvent *e) { if (const int i = rowAt(e->position().toPoint()); i >= 0 && e->button() == Qt::LeftButton && onPick) onPick(i); }
void SpellRows::mouseMoveEvent(QMouseEvent *e) { if (const int i = rowAt(e->position().toPoint()); i != m_hover) { m_hover = i; viewport()->update(); } }
bool SpellRows::viewportEvent(QEvent *e) {
    if (e->type() == QEvent::Leave && m_hover >= 0) { m_hover = -1; viewport()->update(); }
    return QAbstractScrollArea::viewportEvent(e);
}

// ---------------------------------------------------------------- окно

SpellWindow::SpellWindow(QWidget *owner, TextCheck &check) : Dialog(owner, tx("spell.title"), 520), m_check(check) {
    m_list = new SpellRows(this);
    m_list->onPick = [this](int i) { pick(i, true); };
    m_why = new Label({}, 13, 400, kGray, this);
    m_why->setWrap(1.45);
    m_left = new Label({}, 13, 400, kGray, this);
    m_big = new Label({}, 15, 600, kText, this);
    m_small = new Label({}, 13, 400, kGray, this);
    m_note = new Label(tx("spell.offline"), 13, 400, kGray, this);
    for (Label *l : {m_big, m_small, m_note}) l->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
    const auto button = [this](const char *text) { auto *b = new Button(Button::Normal, tx(text), {}, this); b->setFill(QColor(kButtonFill)); b->setPadding(11, 11); return b; };
    m_skip = button("spell.skip");
    m_again = button("spell.again");
    m_ready = new Button(Button::Primary, tx("spell.ready"), {}, this);
    m_ready->setFontSize(13, 600);
    m_remember = new Button(Button::Link, tx("spell.remember"), {}, this);
    m_remember->setPadding(0, 0);
    connect(m_skip, &QAbstractButton::clicked, this, [this] { skip(); });
    connect(m_again, &QAbstractButton::clicked, this, [this] { m_worked = m_stopped = false; m_mine = true; m_check.clearSkipped(); if (onAgain) onAgain(); });
    connect(m_ready, &QAbstractButton::clicked, this, &QWidget::close);
    connect(m_remember, &QAbstractButton::clicked, this, [this] { if (m_now >= 0) { const QString w = pieceOf(m_rows[std::size_t(m_now)]); m_worked = m_mine = true; if (onRemember) onRemember(w); m_mine = false; } });
    connect(&check, &TextCheck::changed, this, [this] { refresh(); });
}

void SpellWindow::open() {
    refresh();
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({qBound(0, qRound(o.width() * 318 / 1366.), qMax(0, o.width() - b.width())), qBound(0, qRound(o.height() * 110 / 768.), qMax(0, o.height() - b.height()))}, false, false);
    m_opened = true;
    m_mine = m_now < 0;                                    // ошибки ещё ищутся
    if (m_now >= 0) pick(m_now, true);
}

void SpellWindow::setDoing(const QString &s) { if (s.isEmpty()) m_mine = false; if (m_doing != s) { m_doing = s; lay(); } }

void SpellWindow::refresh() {
    const SpellRow was = m_now >= 0 ? m_rows[std::size_t(m_now)] : SpellRow();
    const int place = m_now;
    // Текст реплики поменялся и ещё не проверен — прежние ошибки остаются там, где стоят те же слова
    std::map<core::Id, std::vector<SpellRow>> old;
    for (SpellRow &r : m_rows) old[r.cue].push_back(std::move(r));
    m_rows.clear();
    const auto numbers = number ? number() : std::map<core::Id, int>();
    for (const TextCheck::Line &l : m_check.lines()) {
        const auto n = numbers.find(l.id);
        if (n == numbers.end()) continue;
        SpellRow r{l.id, n->second, l.text, {}, locked && locked(l.id)};
        if (m_check.known(l.text)) {
            for (core::Slip &s : m_check.slips(l.id, l.text)) { r.slip = std::move(s); m_rows.push_back(r); }
        } else if (const auto i = old.find(l.id); i != old.end()) {
            const std::string &before = i->second.front().text;
            // Общее начало и общий конец: между ними правили
            std::size_t head = 0, tail = 0;
            while (head < before.size() && head < l.text.size() && before[head] == l.text[head]) ++head;
            while (tail < before.size() - head && tail < l.text.size() - head && before[before.size() - 1 - tail] == l.text[l.text.size() - 1 - tail]) ++tail;
            for (SpellRow &o : i->second) {
                if (o.slip.to > head) {
                    if (o.slip.from >= before.size() - tail) {
                        o.slip.from += l.text.size() - before.size();
                        o.slip.to += l.text.size() - before.size();
                    } else {                               // правили рядом: то же слово, если оно одно
                        const std::string piece = before.substr(o.slip.from, o.slip.to - o.slip.from);
                        const std::size_t at = piece.empty() ? std::string::npos : l.text.find(piece);
                        if (at == std::string::npos || l.text.find(piece, at + 1) != std::string::npos) continue;
                        o.slip.from = at;
                        o.slip.to = at + piece.size();
                    }
                }
                r.slip = std::move(o.slip);
                m_rows.push_back(r);
            }
        }
    }
    // Та же ошибка, иначе — на том же месте списка
    m_now = -1;
    for (int i = 0; i < int(m_rows.size()) && place >= 0; ++i) if (const SpellRow &r = m_rows[std::size_t(i)]; r.cue == was.cue && r.slip.kind == was.slip.kind && pieceOf(r) == pieceOf(was) && (r.text != was.text || r.slip.from == was.slip.from)) { m_now = i; break; }
    const bool same = m_now >= 0;
    if (!same && !m_rows.empty()) m_now = std::clamp(place, 0, int(m_rows.size()) - 1);
    m_list->set(&m_rows, m_now);
    lay();
    // Нашлось само, пока человек занят другим, — просмотр не трогается
    if (!same && m_opened && m_mine && m_now >= 0 && !(m_rows[std::size_t(m_now)].cue == was.cue)) { m_mine = false; pick(m_now, true); }
}

void SpellWindow::pick(int i, bool go) {
    if (i < 0 || i >= int(m_rows.size())) return;
    m_now = i;
    m_list->set(&m_rows, i);
    lay();
    if (go && onPick) onPick(core::Id(m_rows[std::size_t(i)].cue));
}
void SpellWindow::fix(const std::string &with) {
    if (m_now < 0) return;
    const SpellRow r = m_rows[std::size_t(m_now)];
    m_worked = m_mine = true;
    if (onFix && !onFix(r, with)) refresh();               // реплику правили — список по тому, что есть
    m_mine = false;
}
void SpellWindow::skip() {
    if (m_now < 0) return;
    const SpellRow r = m_rows[std::size_t(m_now)];
    m_mine = true;
    m_check.skip(r.cue, r.text.substr(r.slip.from, r.slip.to - r.slip.from), r.slip.kind);
    m_mine = false;
}

namespace {
struct Phrase { QString text; int from = 0, length = 0; };
Phrase phraseOf(const SpellRow &r) {
    Phrase f;
    QString a = QString::fromStdString(r.text.substr(0, r.slip.from)), b = seen(pieceOf(r)), c = QString::fromStdString(r.text.substr(r.slip.to));
    constexpr int kAround = 160;                           // длинная реплика — кусок вокруг ошибки
    if (a.size() > kAround) a = QStringLiteral("…") + a.right(kAround);
    if (c.size() > kAround) c = c.left(kAround) + QStringLiteral("…");
    if (b.size() > kAround) b = b.left(kAround) + QStringLiteral("…");
    f.text = (a + b + c).replace(u'\n', QChar::LineSeparator);
    f.from = int(a.size());
    f.length = int(b.size());
    return f;
}
int layPhrase(QTextLayout &l, const Phrase &f, int wide) {
    l.setText(f.text);
    l.setFont(inter(16));
    QTextOption o;
    o.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    l.setTextOption(o);
    QTextLayout::FormatRange x;
    x.start = f.from;
    x.length = f.length;
    x.format.setForeground(QColor(0xff, 0x7b, 0x7b));
    l.setFormats({x});
    l.beginLayout();
    int n = 0;
    for (;; ++n) {
        QTextLine line = l.createLine();
        if (!line.isValid()) break;
        line.setLineWidth(wide);
        line.setPosition(QPointF(0, n * kPhraseLine + (kPhraseLine - line.height()) / 2));
    }
    l.endLayout();
    return std::max(1, n) * kPhraseLine;
}
}  // namespace
QString SpellWindow::phrase() const { return m_now < 0 ? QString() : phraseOf(m_rows[std::size_t(m_now)]).text; }

void SpellWindow::lay() {
    const QRect b = body();
    const int x = b.left() + kSidePad;
    int y = b.top() + kHeader + 4;
    qDeleteAll(m_options);
    m_options.clear();
    const bool some = m_now >= 0;
    for (QWidget *w : std::initializer_list<QWidget *>{m_list, m_why, m_skip, m_left}) w->setVisible(some);
    m_remember->setVisible(some && TextCheck::spelling(m_rows[std::size_t(some ? m_now : 0)].slip));
    for (QWidget *w : std::initializer_list<QWidget *>{m_big, m_small}) w->setVisible(!some);
    m_ready->setVisible(!some && m_doing.isEmpty());
    m_note->hide();
    if (some) {
        const SpellRow &r = m_rows[std::size_t(m_now)];
        m_listHigh = std::max(m_listHigh, std::min(int(m_rows.size()), SpellRows::kMost) * SpellRows::kRow + 2 * SpellRows::kPad);
        m_list->setGeometry(x, y, kInner, m_listHigh);
        m_list->set(&m_rows, m_now);
        y += m_listHigh + 18;
        const int top = y;
        QTextLayout l;
        const int high = layPhrase(l, phraseOf(r), kInner);
        m_phraseAt = {x, y, kInner, high};
        y += high + 6;
        QString why = TextCheck::why(r.slip);
        if (r.locked) why += u' ' + tx("spell.locked"); else if (r.slip.options.empty()) why += u' ' + tx("spell.none");
        m_why->setText(why);
        const int text = m_why->heightForWidth(kInner);
        m_why->setGeometry(x, y, kInner, text);
        y += text + 14;
        // Варианты в ряд, лишние — на следующий; «Пропустить» справа в первом
        const int skip = m_skip->sizeHint().width();
        m_skip->setGeometry(x + kInner - skip, y, skip, kHigh);
        int at = x, row = 0;
        if (!r.locked) for (const std::string &o : r.slip.options) {
            const QString s = QString::fromStdString(o);
            const bool first = m_options.isEmpty();
            auto *k = new Button(first ? Button::Primary : Button::Normal, QFontMetricsF(inter(13, 600)).elidedText(shown(s), Qt::ElideRight, 300), {}, this);
            if (first) k->setFontSize(13, 600); else { k->setFill(QColor(kButtonFill)); k->setPadding(11, 11); }
            k->setToolTip(s.isEmpty() ? tx("spell.erase.tip") : tx("spell.replace.tip").arg(s));
            connect(k, &QAbstractButton::clicked, this, [this, o] { QTimer::singleShot(0, this, [this, o] { fix(o); }); });      // кнопка исчезнет вместе с ошибкой
            const int w = k->sizeHint().width();
            if (at > x && at + w > x + kInner - (row ? 0 : skip + 8)) { ++row; at = x; }
            k->setGeometry(at, y + row * (kHigh + 8), w, kHigh);
            k->show();
            at += w + 8;
            m_options << k;
        }
        y += row * (kHigh + 8) + kHigh;
        // Места бывает больше, чем нужно: кнопки прижаты к низу, поэтому стоят на месте от ошибки к ошибке
        m_midHigh = std::max(m_midHigh, y - top);
        const int down = top + m_midHigh - y;
        for (Button *k : m_options) k->move(k->x(), k->y() + down);
        m_skip->move(m_skip->x(), m_skip->y() + down);
        y = top + m_midHigh + 18;
        m_left->setText(tx("spell.left").arg(m_rows.size()));
    } else {
        const int n = int(m_check.lines().size()), d = n % 10, h = n % 100;
        const bool one = d == 1 && h != 11, few = d >= 2 && d <= 4 && (h < 12 || h > 14);
        const bool offline = m_doing.isEmpty() && !m_stopped && n && !m_check.allOnline();
        m_big->setText(tx(!m_doing.isEmpty() ? "spell.doing" : m_stopped ? "spell.stopped" : !n ? "spell.empty" : m_worked ? "spell.fixed" : "spell.clean"));
        m_small->setText(!m_doing.isEmpty() ? m_doing : m_stopped || !n ? QString() : tx(one ? "spell.all.one" : few ? "spell.all.few" : "spell.all.many").arg(n));
        const bool mark = m_doing.isEmpty() && !m_stopped && n;
        const int area = 210, tall = (mark ? 34 + 8 + 4 : 0) + 20 + 8 + 17 + (offline ? 8 + 17 : 0);
        int at = y + (area - tall) / 2 + (mark ? 34 + 8 + 4 : 0);
        m_phraseAt = mark ? QRect(b.center().x() + 1 - 17, y + (area - tall) / 2, 34, 34) : QRect();
        m_big->setGeometry(x, at, kInner, 20);
        m_small->setGeometry(x, at + 28, kInner, 17);
        m_note->setGeometry(x, at + 53, kInner, 17);
        m_note->setVisible(offline);
        y += area + 18;
    }
    int right = x + kInner;
    if (!m_ready->isHidden()) { const int w = m_ready->sizeHint().width(); m_ready->setGeometry(right - w, y, w, kHigh); right -= w + 8; }
    const int w = m_again->sizeHint().width();
    m_again->setGeometry(right - w, y, w, kHigh);
    m_again->setEnabled(m_doing.isEmpty());
    if (some) { const int k = m_left->sizeHint().width(); m_left->setGeometry(right - w - 8 - k, y, k, kHigh); }
    m_remember->setGeometry(x, y, m_remember->sizeHint().width(), kHigh);
    setBodyHeight(y + kHigh + 18 - b.top());
    update();
}

void SpellWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_now >= 0) {
        const Phrase f = phraseOf(m_rows[std::size_t(m_now)]);
        QTextLayout l;
        layPhrase(l, f, m_phraseAt.width());
        p.setPen(QColor(kText));
        l.draw(&p, m_phraseAt.topLeft());
        // Черта на 4 точки ниже букв, как в макете: своя у шрифта прижата к словам
        for (int i = 0; i < l.lineCount(); ++i) {
            const QTextLine t = l.lineAt(i);
            const int a = std::max(f.from, t.textStart()), z = std::min(f.from + f.length, t.textStart() + t.textLength());
            if (a < z) { const double left = t.cursorToX(a), y = m_phraseAt.top() + t.y() + t.ascent() + 4; p.fillRect(QRectF(m_phraseAt.left() + left, y, t.cursorToX(z) - left, 1), QColor(0xff, 0x7b, 0x7b)); }
        }
    } else if (!m_phraseAt.isEmpty()) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x2c, 0x6b, 0x4c));
        p.drawEllipse(m_phraseAt);
        const QPointF c = QRectF(m_phraseAt).center();
        p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(QPolygonF{c + QPointF(-5.5, .5), c + QPointF(-1.5, 4.5), c + QPointF(6, -4.5)});
    }
}

void SpellWindow::keyPressEvent(QKeyEvent *e) {
    switch (e->key()) {
    case Qt::Key_Return: case Qt::Key_Enter:
        if (auto *b = dynamic_cast<Button *>(focusWidget())) b->click();
        else if (m_now >= 0) skip();
        else if (!m_ready->isHidden()) close();
        return;
    case Qt::Key_Down: return pick(m_now + 1, true);
    case Qt::Key_Up: return pick(m_now - 1, true);
    default: Dialog::keyPressEvent(e);
    }
}
