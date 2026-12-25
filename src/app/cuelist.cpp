#include "cuelist.h"
#include "richtext.h"
#include "sequence.h"
#include "theme.h"
#include "timecode.h"
#include <QContextMenuEvent>
#include <QPainter>
#include <QPropertyAnimation>
#include <QScrollBar>
#include <algorithm>
#include <cmath>

using namespace theme;

namespace {
constexpr int kRowLine = 17, kRowSmall = 16;             // высота строки: 13 и 12 точек × 1,3
constexpr double kFadeMs = 1200;
QString oneLine(const std::string &s) { QString r = QString::fromStdString(s).trimmed(); r.replace(u'\n', u' '); return r; }
}  // namespace

CueList::CueList(QWidget *parent) : QAbstractScrollArea(parent) {
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFocusPolicy(Qt::ClickFocus);
    viewport()->setMouseTracking(true);
    viewport()->setAutoFillBackground(false);
    verticalScrollBar()->setSingleStep(24);
    m_fade.setInterval(30);
    connect(&m_fade, &QTimer::timeout, this, [this] { if (m_freshAt.elapsed() > kFadeMs) { m_fresh.clear(); m_fade.stop(); } viewport()->update(); });
    m_rest.setInterval(0);
    connect(&m_rest, &QTimer::timeout, this, [this] {
        // По две миллисекунды: окно не замечает
        QElapsedTimer t;
        t.start();
        while (m_next < m_rows.size() && t.elapsed() < 2) measure(m_rows[m_next++]);
        const bool left = m_next < m_rows.size();
        if (!left) m_rest.stop();
        if (left && m_laid.isValid() && m_laid.elapsed() < 250) return;        // раскладка всех строк — редко
        const int y = verticalScrollBar()->value(), first = rowAt(y), into = first < 0 ? 0 : y - tops(first);
        place();
        if (first >= 0) verticalScrollBar()->setValue(tops(first) + into);     // то, на что смотрят, стоит на месте
    });
}

QString CueList::time(const Row &r) const {
    if (m_look.frames) return QString::number(m_grid.frame(r.cue->start));
    const QString t = QString::fromStdString(core::formatTime(double(r.cue->start) / double(core::kFlicks)));
    return t.left(t.lastIndexOf(u'.'));
}

void CueList::show(const core::Project &p, const Look &look, bool other) {
    // Прежние строки по номеру: проект отдаёт реплики в том же порядке, поэтому сверка идёт в один проход
    std::vector<const Row *> was;
    was.reserve(m_rows.size());
    for (const Row &r : m_rows) was.push_back(&r);
    std::sort(was.begin(), was.end(), [](const Row *a, const Row *b) { return a->cue->id < b->cue->id; });
    std::size_t at = 0;
    const bool had = !m_rows.empty() && !other, relook = look.original != m_look.original || look.frames != m_look.frames;
    m_look = look;
    m_grid = core::Grid(p);
    std::map<core::Id, std::pair<double, bool>> tracks;
    p.each<core::Track>([&](const core::Track &t) { if (t.type == int(core::TrackType::Subs)) tracks[t.id] = {t.order, t.locked}; });
    std::vector<Row> rows;
    rows.reserve(p.table(core::Kind::Cue).size());
    std::set<core::Id> fresh;
    p.table(core::Kind::Cue).each([&](const core::ObjectPtr &o) {
        Row r{std::static_pointer_cast<const core::Cue>(o), false, 0};
        if (const auto t = tracks.find(r.cue->track); t != tracks.end()) { r.order = t->second.first; r.locked = t->second.second; }
        while (at < was.size() && was[at]->cue->id < r.cue->id) ++at;
        const Row *old = at < was.size() && was[at]->cue->id == r.cue->id ? was[at] : nullptr;
        const bool whole = old && old->cue == r.cue, same = whole || (old && old->cue->text == r.cue->text);
        r.foreign = whole ? old->foreign : !r.cue->original.empty() && oneLine(r.cue->original) != oneLine(r.cue->text);
        if (same && !relook && old->locked == r.locked && (whole || (old->cue->original == r.cue->original && old->cue->words.dump() == r.cue->words.dump()))) r.height = old->height;
        if (had && !same) fresh.insert(r.cue->id);
        rows.push_back(std::move(r));
    });
    // По началу, при равном — выше та, что на верхней дорожке
    std::sort(rows.begin(), rows.end(), [&](const Row &a, const Row &b) {
        if (a.cue->start != b.cue->start) return a.cue->start < b.cue->start;
        return a.order != b.order ? a.order < b.order : a.cue->id < b.cue->id;
    });
    m_rows = std::move(rows);
    if (!fresh.empty() && look.motion) { m_fresh = std::move(fresh); m_freshAt.start(); m_fade.start(); }
    if (other) { m_fresh.clear(); verticalScrollBar()->setValue(0); }
    m_hover = -1;
    place();
    if (std::any_of(m_rows.begin(), m_rows.end(), [](const Row &r) { return !r.height; })) { m_next = 0; m_rest.start(); }
    viewport()->update();
}

int CueList::timeWide(const Row &r) const { return int(std::ceil(textWidth(time(r), inter(12)))) + (r.locked ? 17 : 0); }

void CueList::lay(QTextLayout &l, const Row &r, int wide, bool draw) const {
    const std::string &s = r.cue->text;
    QString text = QString::fromStdString(s);
    text.replace(u'\n', QChar::LineSeparator);
    l.setText(text);
    l.setFont(inter());
    QTextOption o;
    o.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    l.setTextOption(o);
    if (!r.cue->words.isNull()) {
        QList<QTextLayout::FormatRange> all;
        for (const core::WordSpan &w : core::wordsFrom(r.cue->words, s.size())) {
            QTextLayout::FormatRange f;
            f.start = int(QString::fromUtf8(s.data(), qsizetype(w.from)).size());
            f.length = int(QString::fromUtf8(s.data() + w.from, qsizetype(w.to - w.from)).size());
            if (w.look.bold) f.format.setFontWeight(QFont::Bold);
            if (w.look.italic) f.format.setFontItalic(true);
            if (draw) {
                f.format.setFontUnderline(w.look.under);
                f.format.setFontStrikeOut(w.look.strike);
                if (!w.look.color.empty()) f.format.setForeground(QColor(QString::fromStdString(w.look.color.substr(0, 7))));
                if (!w.look.back.empty()) f.format.setBackground(QColor(QString::fromStdString(w.look.back.substr(0, 7))));
            }
            all << f;
        }
        l.setFormats(all);
    }
    // Без английского время стоит справа в первой строке
    const int first = under(r) ? wide : wide - timeWide(r) - 8;
    l.beginLayout();
    for (int i = 0;; ++i) {
        QTextLine line = l.createLine();
        if (!line.isValid()) break;
        line.setLineWidth(std::max(20, i ? wide : first));
        line.setPosition(QPointF(0, i * kRowLine + (kRowLine - line.height()) / 2));
    }
    l.endLayout();
}

int CueList::measure(Row &r) const {
    if (!r.height) {
        QTextLayout l;
        lay(l, r, width(), false);
        r.height = 2 * kPad + std::max(1, l.lineCount()) * kRowLine + (under(r) ? kRowSmall : 0);
    }
    return r.height;
}

int CueList::guess(const Row &r) const {
    // Русская буква — два байта и около 7,4 точки, латинская — один и около 7
    int wide = 0, lines = 1;
    for (const char c : r.cue->text) { const auto k = static_cast<unsigned char>(c); if (c == '\n') { lines += 1 + wide / 10 / std::max(20, width()); wide = 0; } else if ((k & 0xC0) != 0x80) wide += 72; }
    return 2 * kPad + (lines + wide / 10 / std::max(20, width())) * kRowLine + (under(r) ? kRowSmall : 0);
}

void CueList::place() {
    m_laid.start();
    m_top.resize(m_rows.size() + 1);
    int y = 0;
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        m_top[i] = y;
        const Row &r = m_rows[i];
        y += (r.height ? r.height : guess(r)) + 1;
    }
    m_top[m_rows.size()] = y;
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, std::max(0, y - viewport()->height()));
}

int CueList::rowAt(int y) const {
    if (m_rows.empty() || y < 0 || y >= m_top.back()) return -1;
    return int(std::upper_bound(m_top.begin(), m_top.end(), y) - m_top.begin()) - 1;
}

QRect CueList::rectAt(int row) { return {0, tops(row) - verticalScrollBar()->value(), viewport()->width(), tops(row + 1) - tops(row) - 1}; }

void CueList::resizeEvent(QResizeEvent *) {
    if (viewport()->width() != m_wide) {
        m_wide = viewport()->width();
        const int first = rowAt(verticalScrollBar()->value());
        for (Row &r : m_rows) r.height = 0;
        place();
        if (first >= 0) verticalScrollBar()->setValue(tops(first));
        if (!m_rows.empty()) { m_next = 0; m_rest.start(); }
    } else place();
}

void CueList::paintEvent(QPaintEvent *) {
    // Видимые строки измеряются до рисования; высоты поменялись — раскладка сдвигается вокруг верхней
    const int high = viewport()->height();
    for (int again = 0; again < 3; ++again) {
        const int y = verticalScrollBar()->value(), first = rowAt(y);
        if (first < 0) break;
        const int into = y - tops(first);
        bool moved = false;
        for (int i = first, at = -into; i < count() && at < high; ++i) { Row &r = m_rows[std::size_t(i)]; const int before = tops(i + 1) - tops(i) - 1; moved = moved || measure(r) != before; at += r.height + 1; }
        if (!moved) break;
        place();
        const QSignalBlocker quiet(verticalScrollBar());
        verticalScrollBar()->setValue(tops(first) + into);
    }
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing);
    const double glow = m_fresh.empty() ? 0 : std::pow(std::max(0., 1 - double(m_freshAt.elapsed()) / kFadeMs), 2) * 90 / 255;
    for (int i = std::max(0, rowAt(verticalScrollBar()->value())); i < count(); ++i) {
        const QRect b = rectAt(i);
        if (b.top() >= high) break;
        const Row &r = m_rows[std::size_t(i)];
        const bool on = m_picked.contains(r.cue->id), now = r.cue->id == m_current;
        if (on) round(p, b, 5, now || m_picked.size() == 1 ? QColor(0x1f, 0x33, 0x54) : QColor(0x21, 0x2b, 0x3c));
        else if (i == m_hover) round(p, b, 5, QColor(0x2a, 0x2a, 0x2a));
        if (glow > 0 && m_fresh.contains(r.cue->id)) { QColor c(120, 170, 255); c.setAlphaF(float(glow)); round(p, b, 5, c); }
        round(p, QRectF(kSide, b.top() + kPad, kBar, b.height() - 2 * kPad), 1.5, QColor(0x8e, 0xa6, 0xc4));
        const int x = kSide + kBar + kGap, wide = width();
        const QColor gray = on ? QColor(0xb3, 0xc6, 0xe8) : QColor(kGray);
        QTextLayout l;
        lay(l, r, wide, true);
        p.setPen(QColor(kText));
        l.draw(&p, QPointF(x, b.top() + kPad));
        const int t = timeWide(r);
        const double y = under(r) ? b.bottom() + 1 - kPad - kRowSmall : b.top() + kPad, h = under(r) ? kRowSmall : kRowLine;
        theme::text(p, QRectF(x + wide - t - 1, y, t + 2, h), Qt::AlignRight | Qt::AlignVCenter, time(r), inter(12), gray);
        if (r.locked) drawIcon(p, QStringLiteral("lock"), QRectF(x + wide - t, y + (h - 13) / 2, 13, 13), gray);
        if (under(r)) theme::text(p, QRectF(x, y, wide - t - 8, h), Qt::AlignLeft | Qt::AlignVCenter, oneLine(r.cue->original), inter(12), gray, true);
    }
}

// ---------------------------------------------------------------- выбор

void CueList::setPicked(const core::Picked &picked, const core::Id &current) {
    core::Picked mine;
    core::Id now = current;
    for (const Row &r : m_rows) if (picked.contains(r.cue->id)) { mine.insert(r.cue->id); if (!now || !picked.contains(now)) now = r.cue->id; }
    if (mine.empty() || !mine.contains(now)) now = mine.empty() ? core::Id{} : *mine.begin();
    if (mine == m_picked && now == m_current) return;
    const bool moved = !(now == m_current);
    m_picked = std::move(mine);
    m_current = now;
    if (moved && now) { m_from = now; for (int i = 0; i < count(); ++i) if (idAt(i) == now) bring(i); }
    viewport()->update();
}

void CueList::bring(int row) {
    measure(m_rows[std::size_t(row)]);
    place();
    auto *s = verticalScrollBar();
    const int top = tops(row), bottom = tops(row + 1), y = s->value(), to = top < y ? top : bottom > y + viewport()->height() ? bottom - viewport()->height() : y;
    if (to == y) return;
    if (!m_look.motion || !isVisible() || std::abs(to - y) > 4 * viewport()->height()) return s->setValue(to);
    auto *a = new QPropertyAnimation(s, "value", s);
    a->setDuration(150);
    a->setEndValue(to);
    a->setEasingCurve(QEasingCurve::OutCubic);
    a->start(QAbstractAnimation::DeleteWhenStopped);
}

void CueList::pick(int row, Qt::KeyboardModifiers m, bool keep) {
    const core::Id id = idAt(row);
    core::Picked s;
    core::Id now = id;
    if (m & Qt::ControlModifier) {
        s = m_picked;
        if (s.contains(id)) { s.erase(id); now = s.empty() ? core::Id{} : s.contains(m_current) ? m_current : *s.begin(); } else s.insert(id);
        m_from = id;
    } else if (m & Qt::ShiftModifier) {
        int from = row;
        for (int i = 0; i < count(); ++i) if (idAt(i) == m_from) from = i;
        for (int i = std::min(from, row); i <= std::max(from, row); ++i) s.insert(idAt(i));
    } else {
        s = keep && m_picked.contains(id) ? m_picked : core::Picked{id};
        m_from = id;
    }
    m_picked = s;
    m_current = now;
    bring(row);
    viewport()->update();
    if (onPick) onPick(s, now);
}

void CueList::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    const int row = rowAt(e->position().toPoint().y() + verticalScrollBar()->value());
    if (row >= 0) return pick(row, e->modifiers());
    m_picked.clear();
    m_current = {};
    viewport()->update();
    if (onPick) onPick({}, {});
}

void CueList::mouseDoubleClickEvent(QMouseEvent *e) {
    const int row = e->button() == Qt::LeftButton ? rowAt(e->position().toPoint().y() + verticalScrollBar()->value()) : -1;
    if (row >= 0 && !m_rows[std::size_t(row)].locked && onEdit) onEdit(idAt(row));
}

void CueList::mouseMoveEvent(QMouseEvent *e) {
    const int row = rowAt(e->position().toPoint().y() + verticalScrollBar()->value());
    if (row == m_hover) return;
    m_hover = row;
    // Подсказка — полное время и номер реплики
    viewport()->setToolTip(row < 0 ? QString() : tx("cue.tip").arg(row + 1).arg(QString::fromStdString(core::formatTime(double(m_rows[std::size_t(row)].cue->start) / double(core::kFlicks))), QString::fromStdString(core::formatTime(double(m_rows[std::size_t(row)].cue->end) / double(core::kFlicks)))));
    viewport()->update();
}

bool CueList::viewportEvent(QEvent *e) {
    if (e->type() == QEvent::Leave && m_hover >= 0) { m_hover = -1; viewport()->update(); }
    return QAbstractScrollArea::viewportEvent(e);
}

void CueList::contextMenuEvent(QContextMenuEvent *e) {
    const int row = rowAt(viewport()->mapFromGlobal(e->globalPos()).y() + verticalScrollBar()->value());
    if (row < 0 || !menu) return;
    pick(row, {}, true);                           // внутри выделения оно остаётся
    auto *m = new Menu(window());
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->set(menu(idAt(row)));
    m->popupAt(e->globalPos());
}

void CueList::keyPressEvent(QKeyEvent *e) {
    int now = -1;
    for (int i = 0; i < count(); ++i) if (idAt(i) == m_current) now = i;
    const auto go = [&](int row) { if (count()) pick(std::clamp(row, 0, count() - 1), e->modifiers() & Qt::ShiftModifier); };
    // На страницу: последняя целиком видимая строка этой высоты
    const auto page = [&](int side) { const int y = now < 0 ? 0 : tops(now) + side * viewport()->height(); const int r = rowAt(std::clamp(y, 0, std::max(0, m_top.back() - 1))); return r < 0 ? 0 : r; };
    switch (e->key()) {
    case Qt::Key_Up: go(now < 0 ? 0 : now - 1); break;
    case Qt::Key_Down: go(now + 1); break;
    case Qt::Key_PageUp: go(page(-1)); break;
    case Qt::Key_PageDown: go(page(1)); break;
    case Qt::Key_F2: if (now >= 0 && !m_rows[std::size_t(now)].locked && onEdit) onEdit(m_current); break;
    default: QAbstractScrollArea::keyPressEvent(e);
    }
}
