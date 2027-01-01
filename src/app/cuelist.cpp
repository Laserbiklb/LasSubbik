#include "cuelist.h"
#include <QTimer>
#include "personwindow.h"
#include "richtext.h"
#include "sequence.h"
#include "theme.h"
#include "timecode.h"
#include <QApplication>
#include <QContextMenuEvent>
#include <QPainter>
#include <QPropertyAnimation>
#include <QScrollBar>
#include <algorithm>
#include <cmath>
#include <optional>

using namespace theme;

namespace {
constexpr int kRowLine = 17, kRowSmall = 16;             // высота строки: 13 и 12 точек × 1,3
constexpr double kFadeMs = 1200;
QString oneLine(const std::string &s) { QString r = QString::fromStdString(s).trimmed(); r.replace(u'\n', u' '); return r; }
}  // namespace

QTextLayout::FormatRange wavy(const std::string &text, const core::Slip &s) {
    QTextLayout::FormatRange f;
    f.start = utf16(text, s.from);
    f.length = utf16(text, s.to) - f.start;
    if (!f.length) { if (f.start) --f.start; f.length = 1; }                   // чего-то не хватает — видно у соседней буквы
    f.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
    f.format.setUnderlineColor(TextCheck::spelling(s) ? QColor(0xff, 0x7b, 0x7b) : QColor(0xff, 0xb3, 0x47));
    return f;
}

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
    // Щёлкнули мимо строки — напечатанное записано. Меню и другие окна программы её не закрывают
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        // Щелчок по самому списку: сначала находится строка под мышью, потом правка сворачивается и строки съезжают
        if (now == this && m_byMouse) return;
        if (!m_editor || m_closing || (now && (now == m_editor || m_editor->isAncestorOf(now)))) return;
        if (!now && (QApplication::activePopupWidget() || QApplication::activeWindow() != window())) return;
        if (now && now->window() != window()) return;
        if (now && keeps && keeps(now)) return;                // панель справа правит выделенные буквы
        finish(true);
    });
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
    const auto same_ = [&](core::Kind k) { return m_of.table(k).shared(p.table(k)); };
    const bool others = other || m_rows.empty() || !same_(core::Kind::Track) || !same_(core::Kind::Person) || !same_(core::Kind::Settings);
    const bool had = !m_rows.empty() && !other, relook = look.original != m_look.original || look.frames != m_look.frames;
    m_look = look;
    m_grid = core::Grid(p);
    std::map<core::Id, std::pair<double, bool>> tracks;
    p.each<core::Track>([&](const core::Track &t) { if (t.type == int(core::TrackType::Subs)) tracks[t.id] = {t.order, t.locked}; });
    m_people.clear();
    p.each<core::Person>([&](const core::Person &x) { m_people[x.id] = {QString::fromStdString(x.name), x.color}; });
    std::set<core::Id> fresh;
    const auto rowFor = [&](const core::ObjectPtr &o, const Row *old) {
        Row r{std::static_pointer_cast<const core::Cue>(o), false, 0};
        if (const auto t = tracks.find(r.cue->track); t != tracks.end()) { r.order = t->second.first; r.locked = t->second.second; }
        if (r.cue->speaker) if (const auto w = m_people.find(r.cue->speaker); w != m_people.end()) r.tint = w->second.second;
        const bool whole = old && old->cue == r.cue, same = whole || (old && old->cue->text == r.cue->text);
        r.foreign = whole ? old->foreign : !r.cue->original.empty() && oneLine(r.cue->original) != oneLine(r.cue->text);
        if (same && !relook && old->locked == r.locked && (whole || (old->cue->original == r.cue->original && old->cue->words.dump() == r.cue->words.dump()))) r.height = old->height;
        if (had && !same) fresh.insert(r.cue->id);
        return r;
    };
    // По началу, при равном — выше та, что на верхней дорожке
    const auto earlier = [](const Row &a, const Row &b) {
        if (a.cue->start != b.cue->start) return a.cue->start < b.cue->start;
        return a.order != b.order ? a.order < b.order : a.cue->id < b.cue->id;
    };
    // Изменилось немного — меняются только эти строки, остальные стоят как стояли
    std::vector<std::pair<core::ObjectPtr, core::ObjectPtr>> few;
    if (!others && !relook) core::Table::diff(m_of.table(core::Kind::Cue), p.table(core::Kind::Cue), [&](const core::ObjectPtr &a, const core::ObjectPtr &b) { few.push_back({a, b}); });
    if (!others && !relook && few.size() <= kFew) {
        for (const auto &[a, b] : few) {
            std::optional<Row> old;
            if (a) if (const auto i = std::find_if(m_rows.begin(), m_rows.end(), [&](const Row &r) { return r.cue->id == a->id; }); i != m_rows.end()) { old = std::move(*i); m_rows.erase(i); }
            if (!b) continue;
            Row r = rowFor(b, old ? &*old : nullptr);
            m_rows.insert(std::lower_bound(m_rows.begin(), m_rows.end(), r, earlier), std::move(r));
        }
    } else {
        // Прежние строки по номеру: проект отдаёт реплики в том же порядке, поэтому сверка идёт в один проход
        std::vector<const Row *> was;
        was.reserve(m_rows.size());
        for (const Row &r : m_rows) was.push_back(&r);
        std::sort(was.begin(), was.end(), [](const Row *a, const Row *b) { return a->cue->id < b->cue->id; });
        std::size_t at = 0;
        std::vector<Row> rows;
        rows.reserve(p.table(core::Kind::Cue).size());
        p.table(core::Kind::Cue).each([&](const core::ObjectPtr &o) {
            while (at < was.size() && was[at]->cue->id < o->id) ++at;
            rows.push_back(rowFor(o, at < was.size() && was[at]->cue->id == o->id ? was[at] : nullptr));
        });
        std::sort(rows.begin(), rows.end(), earlier);
        m_rows = std::move(rows);
    }
    m_of = p;
    if (!fresh.empty() && look.motion) { m_fresh = std::move(fresh); m_freshAt.start(); m_fade.start(); }
    if (other) { m_fresh.clear(); verticalScrollBar()->setValue(0); }
    m_hover = -1;
    if (m_editor) {                                // реплику удалили — строка закрывается без записи
        const int row = other ? -1 : rowOf(m_editor->id());
        if (row < 0 || m_rows[std::size_t(row)].locked) finish(false); else { m_editor->setTimes(*m_rows[std::size_t(row)].cue); showWho(); }
    }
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
    QList<QTextLayout::FormatRange> all;
    if (!r.cue->words.isNull()) {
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
    }
    if (draw && m_spelling) for (const core::Slip &x : m_spelling->slips(r.cue->id, s)) all << wavy(s, x);
    if (!all.isEmpty()) l.setFormats(all);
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
    if (m_editor && m_editor->id() == r.cue->id) return r.height = m_editor->wantedHeight() + 4;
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
    if (m_editor) if (const int row = rowOf(m_editor->id()); row >= 0) measure(m_rows[std::size_t(row)]);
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
    placeEditor();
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
        if (m_editor && m_editor->id() == r.cue->id) continue;
        const bool on = m_picked.contains(r.cue->id), now = r.cue->id == m_current;
        if (on) round(p, b, 5, now || m_picked.size() == 1 ? QColor(kPicked) : QColor(kPickedMany));
        else if (i == m_hover) round(p, b, 5, QColor(0x2a, 0x2a, 0x2a));
        if (glow > 0 && m_fresh.contains(r.cue->id)) { QColor c(120, 170, 255); c.setAlphaF(float(glow)); round(p, b, 5, c); }
        round(p, QRectF(kSide, b.top() + kPad, kBar, b.height() - 2 * kPad), 1.5, r.tint < 0 ? QColor(0x8e, 0xa6, 0xc4) : people::edge(r.tint));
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
    if (m_editor && !(m_editor->id() == now)) finish(true);
    m_picked = std::move(mine);
    m_current = now;
    if (moved && now) { m_from = now; if (const int i = rowOf(now); i >= 0) bring(i); }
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
    if (m_editor && !(m_editor->id() == id)) { finish(true); row = rowOf(id); if (row < 0) return; }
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

QRect CueList::timeRect(int row) {
    const QRect b = rectAt(row);
    const Row &r = m_rows[std::size_t(row)];
    const int right = kSide + kBar + kGap + width(), h = under(r) ? kRowSmall : kRowLine;
    return QRect(right - timeWide(r) - 4, under(r) ? b.bottom() + 1 - kPad - h : b.top() + kPad, timeWide(r) + 8, h).adjusted(0, -3, 0, 3);
}

void CueList::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    const int row = rowAt(e->position().toPoint().y() + verticalScrollBar()->value());
    m_pressed = row >= 0 ? idAt(row) : core::Id{};
    m_pressedUnder = onUnder(row, e->position().toPoint().y());
    // Время уже выбранной строки — начало и конец числом
    if (row >= 0 && !e->modifiers() && m_pressed == m_current && m_picked.size() == 1 && !m_rows[std::size_t(row)].locked && timeRect(row).contains(e->position().toPoint())) return edit(m_pressed, true);
    if (row >= 0) return pick(row, e->modifiers());
    finish(true);
    m_picked.clear();
    m_current = {};
    viewport()->update();
    if (onPick) onPick({}, {});
}

void CueList::mouseDoubleClickEvent(QMouseEvent *e) {
    // Первый щелчок мог свернуть правку выше — под мышью уже другая строка
    if (e->button() == Qt::LeftButton && rowOf(m_pressed) >= 0) { if (m_pressedUnder) editOriginal(m_pressed); else edit(m_pressed); }
}

// ---------------------------------------------------------------- правка

int CueList::rowOf(const core::Id &id) const { for (int i = 0; i < count(); ++i) if (idAt(i) == id) return i; return -1; }

void CueList::placeEditor() {
    if (!m_editor) return;
    const int row = rowOf(m_editor->id());
    if (row < 0) return;
    m_editor->setGeometry(0, tops(row) - verticalScrollBar()->value() + 2, viewport()->width(), m_editor->wantedHeight());
}

void CueList::edit(const core::Id &id, bool time) {
    if (onBegin) onBegin();
    if (m_editor && m_editor->id() == id) return time ? m_editor->beginTime() : m_editor->begin();
    finish(true);
    const int row = rowOf(id);
    if (row < 0 || m_rows[std::size_t(row)].locked) return;
    if (!(m_current == id)) pick(row, {});
    const Row &r = m_rows[std::size_t(row)];
    m_editor = new CueEditor(*r.cue, m_grid, m_look.frames, m_look.original, viewport());
    m_editor->resize(viewport()->width(), 100);                // высота зависит от ширины
    m_editor->onResize = [this] { place(); viewport()->update(); };
    m_editor->onCancel = [this] { finish(false); setFocus(); };
    m_editor->onText = [this] { writeText(); };
    m_editor->onLive = [this] { if (onLive && m_editor && !m_closing) onLive(m_editor->id(), m_editor->text()); };
    m_editor->onBad = [this](const QString &s) { if (onBad) onBad(s); };
    m_editor->onTime = [this](std::int64_t a, std::int64_t b) { return onTime && m_editor ? onTime(m_editor->id(), a, b) : QString(); };
    m_editor->onDone = [this](int step) {
        const int now = m_editor ? rowOf(m_editor->id()) : -1;
        const bool only = m_editor && m_editor->only();
        finish(true);
        setFocus();
        if (step && now >= 0 && count()) pick(now + 1 < count() ? now + 1 : 0, {});      // за последней — первая
        if (step && only && now + 1 < count()) editOriginal(idAt(now + 1));              // английский вписывают подряд
    };
    m_editor->onLetters = [this] { if (onLetters) onLetters(); };
    m_editor->field()->onRemember = [this](const QString &w) { if (onRemember) onRemember(w); };
    m_editor->field()->onSplit = [this](std::size_t byte) { const core::Id id = m_editor->id(); QTimer::singleShot(0, this, [this, id, byte] { finish(true); if (onSplit) onSplit(id, byte); }); };
    m_editor->field()->setSpelling(m_spelling);
    m_editor->who = [this] { return who ? who() : QList<MenuItem>(); };
    showWho();
    if (m_look.original) m_editor->showOriginal();              // и пустое: видно, что английского нет, и его можно вписать
    place();
    m_editor->show();
    bring(row);
    if (time) m_editor->beginTime(); else m_editor->begin();
    viewport()->update();
    if (onEditing) onEditing();
}

bool CueList::onUnder(int row, int y) {
    if (row < 0 || !under(m_rows[std::size_t(row)])) return false;
    return y + verticalScrollBar()->value() >= tops(row) + measure(m_rows[std::size_t(row)]) - kPad - kRowSmall;
}
void CueList::editOriginal(const core::Id &id) {
    if (m_editor && m_editor->id() == id && m_editor->only()) return m_editor->beginOriginal();
    finish(true);
    edit(id);
    if (m_editor && m_editor->id() == id) m_editor->beginOriginal();
}

void CueList::showWho() {
    if (!m_editor) return;
    const int row = rowOf(m_editor->id());
    if (m_people.empty() || row < 0) return m_editor->setWho({}, -1);      // персонажей в проекте нет — и имени нет
    const auto w = m_people.find(m_rows[std::size_t(row)].cue->speaker);
    if (w == m_people.end()) m_editor->setWho(tx("cue.nobody"), -1); else m_editor->setWho(w->second.first, w->second.second);
}

void CueList::writeText() {
    if (!m_editor || !onText) return;
    const core::RichText t = m_editor->text();
    if (!t.text.empty()) onText(m_editor->id(), t);            // пустой не сохраняется: остаётся прежний
    if (const auto original = m_editor ? m_editor->newOriginal() : std::nullopt; original && onOriginal) { m_editor->originalWritten(); onOriginal(m_editor->id(), *original); }
}

void CueList::finish(bool write) {
    if (!m_editor || m_closing) return;
    if (write && m_editor->timesTouched()) m_editor->writeTimes();
    if (!m_editor || m_closing) return;            // список успел собраться заново
    m_closing = true;
    if (write) writeText();
    CueEditor *old = m_editor;
    const int row = rowOf(old->id());
    m_editor = nullptr;
    if (onLive) onLive({}, {});
    old->hide();
    old->deleteLater();
    if (row >= 0) m_rows[std::size_t(row)].height = 0;
    m_closing = false;
    place();
    viewport()->update();
    if (onEditing) onEditing();
}

void CueList::mouseMoveEvent(QMouseEvent *e) {
    const int row = rowAt(e->position().toPoint().y() + verticalScrollBar()->value());
    const bool hand = row >= 0 && m_picked.size() == 1 && idAt(row) == m_current && !m_rows[std::size_t(row)].locked && timeRect(row).contains(e->position().toPoint());
    viewport()->setCursor(hand ? Qt::PointingHandCursor : Qt::ArrowCursor);
    if (row == m_hover) return;
    m_hover = row;
    // Подсказка — полное время и номер реплики
    const auto speaks = row < 0 ? m_people.end() : m_people.find(m_rows[std::size_t(row)].cue->speaker);
    QString tip;
    if (row >= 0) tip = (speaks == m_people.end() ? QString() : speaks->second.first + QLatin1Char('\n')) + tx("cue.tip").arg(row + 1).arg(QString::fromStdString(core::formatTime(double(m_rows[std::size_t(row)].cue->start) / double(core::kFlicks))), QString::fromStdString(core::formatTime(double(m_rows[std::size_t(row)].cue->end) / double(core::kFlicks))));
    // Ошибки словами: до шести, у каждой до трёх вариантов
    if (row >= 0 && m_spelling) {
        const core::Cue &c = *m_rows[std::size_t(row)].cue;
        int n = 0;
        for (const core::Slip &x : m_spelling->slips(c.id, c.text)) {
            if (++n > 6) break;
            QStringList o;
            for (const std::string &v : x.options) if (o.size() < 3 && !v.empty()) o << QString::fromStdString(v);
            tip += u'\n' + tx("spell.tip").arg(QString::fromStdString(c.text.substr(x.from, x.to - x.from)), TextCheck::why(x));
            if (!o.isEmpty()) tip += QStringLiteral(" → ") + o.join(QStringLiteral(", "));
        }
    }
    viewport()->setToolTip(tip);
    viewport()->update();
}

bool CueList::viewportEvent(QEvent *e) {
    if (e->type() == QEvent::Leave && m_hover >= 0) { m_hover = -1; viewport()->update(); }
    return QAbstractScrollArea::viewportEvent(e);
}

void CueList::contextMenuEvent(QContextMenuEvent *e) {
    const bool key = e->reason() == QContextMenuEvent::Keyboard;       // меню — у выбранной строки
    const int row = key ? rowOf(m_current) : rowAt(viewport()->mapFromGlobal(e->globalPos()).y() + verticalScrollBar()->value());
    if (row < 0 || !menu) return finish(true);
    const core::Id id = idAt(row);
    pick(row, {}, true);                           // внутри выделения оно остаётся
    auto *m = new Menu(window());
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->set(!key && menuUnder && onUnder(row, viewport()->mapFromGlobal(e->globalPos()).y()) ? menuUnder(id) : menu(id));
    m->popupAt(key ? viewport()->mapToGlobal(rectAt(row).bottomLeft() + QPoint(8, 2)) : e->globalPos());
}

void CueList::toEdge(bool last, bool shift) { if (count()) pick(last ? count() - 1 : 0, shift ? Qt::ShiftModifier : Qt::NoModifier); }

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
    case Qt::Key_F2: if (now >= 0) edit(m_current); break;
    case Qt::Key_Home: go(0); break;
    case Qt::Key_End: go(count() - 1); break;
    default: QAbstractScrollArea::keyPressEvent(e);
    }
}

// Tab без открытой правки — к следующей и предыдущей строке, по кругу
bool CueList::event(QEvent *e) {
    if (e->type() == QEvent::KeyPress) if (const int k = static_cast<QKeyEvent *>(e)->key(); (k == Qt::Key_Tab || k == Qt::Key_Backtab) && count()) {
        const int now = rowOf(m_current), to = k == Qt::Key_Tab && !(static_cast<QKeyEvent *>(e)->modifiers() & Qt::ShiftModifier) ? now + 1 : now - 1;
        pick(to >= count() ? 0 : to < 0 ? count() - 1 : to, {});
        return true;
    }
    return QAbstractScrollArea::event(e);
}
