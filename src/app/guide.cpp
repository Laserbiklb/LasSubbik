#include "guide.h"
#include <QApplication>
#include <QFile>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>

using namespace theme;

namespace {
constexpr int kLeft = 236, kPicture = 262, kFoot = 40, kPad = 22;
constexpr QRgb kChosen = 0xff1f3354, kFill = 0xff3d3d3d;

class GuideRow : public Control {
public:
    GuideRow(int number, const QString &name, QWidget *parent) : Control(parent), m_number(number) {
        setText(name);
        setAccessibleName(name);
        setCheckable(true);
        setAttribute(Qt::WA_Hover);
    }

protected:
    void nextCheckState() override {}          // выбирает окно
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool on = isChecked();
        if (on || hot()) round(p, rect(), 5, on ? QColor(kChosen) : QColor(0x30, 0x30, 0x30));
        theme::text(p, QRectF(10, 0, 18, height()), Qt::AlignLeft | Qt::AlignVCenter, QString::number(m_number), inter(), on ? QColor(0xb3, 0xc6, 0xe8) : QColor(0x8b, 0x8b, 0x8b));
        const QFont f = inter(13, on ? 600 : 400);
        theme::text(p, QRectF(36, 0, width() - 42, height()), Qt::AlignLeft | Qt::AlignVCenter, QFontMetricsF(f).elidedText(text(), Qt::ElideRight, width() - 42), f, on ? QColor(Qt::white) : QColor(kText));
    }

private:
    const int m_number;
};

class FindField : public TextField {
public:
    using TextField::TextField;

protected:
    void paintEvent(QPaintEvent *e) override {
        TextField::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        drawIcon(p, QStringLiteral("zoom"), QRectF(10, 6, 16, 16), QColor(kGray));
    }
};

// Правая сторона: картинка, номера шагов и плашка «Важно»
class GuidePage : public QWidget {
public:
    using QWidget::QWidget;
    QPixmap picture;
    QRect frame, note;
    QList<QRect> marks;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QPainterPath shape;
        shape.addRoundedRect(frame, 8, 8);
        p.save();
        p.setClipPath(shape);
        p.fillRect(frame, QColor(0x1b, 0x1b, 0x1b));
        if (!picture.isNull()) p.drawPixmap(QRectF(frame), picture, QRectF(picture.rect()));
        p.restore();
        p.setPen(QPen(QColor(0x3f, 0x3f, 0x3f), 1));
        p.setBrush(Qt::NoBrush);
        p.drawPath(shape);
        for (int i = 0; i < marks.size(); ++i) {
            round(p, marks[i], marks[i].height() / 2., QColor(kFill));
            theme::text(p, marks[i], Qt::AlignCenter, QString::number(i + 1), inter(12, 600), QColor(kText));
        }
        if (!note.isEmpty()) round(p, note, 5, QColor(0x30, 0x30, 0x30));
    }
};
}  // namespace

QList<GuideChapter> guideChapters(const std::function<QString(const QString &)> &key) {
    QFile f(QStringLiteral(":/guide/guide.txt"));
    if (!f.open(QIODevice::ReadOnly)) return {};
    static const QRegularExpression place(QStringLiteral(" ?\\(\\{([a-z.]+)\\}\\)"));
    const auto filled = [&](QString s) {
        for (auto m = place.match(s); m.hasMatch(); m = place.match(s)) {
            const QString k = key(m.captured(1));
            s.replace(m.capturedStart(), m.capturedLength(), k.isEmpty() ? QString() : QStringLiteral(" (") + k + u')');
        }
        return s;
    };
    QList<GuideChapter> r;
    for (const QString &line : QString::fromUtf8(f.readAll()).split(u'\n')) {
        const QString s = line.mid(2).trimmed();
        if (line.startsWith(u'#')) { r << GuideChapter(); r.last().title = s; }
        if (r.isEmpty()) continue;
        GuideChapter &c = r.last();
        if (line.startsWith(u'>')) c.about = s;
        else if (line.startsWith(u'-')) c.steps << filled(s);
        else if (line.startsWith(u'!')) c.note = filled(s);
        else if (line.startsWith(u'?')) {
            QStringList p = s.split(u'|');
            for (QString &x : p) x = x.trimmed();
            if (p.size() < 4) continue;
            c.tab = p[0]; c.targets = p[1].split(u'/'); c.head = p[2]; c.text = p[3]; c.film = p.value(4) == u"film";
        }
    }
    return r;
}

// ---------------------------------------------------------------- окно

GuideWindow::GuideWindow(QWidget *owner, QList<GuideChapter> chapters, bool first) : Dialog(owner, tx("help.guide"), kWide), m_chapters(std::move(chapters)) {
    const QSize most = owner ? owner->screen()->availableGeometry().size() : QSize(kWide, kTall);
    const int wide = qMin(kWide, most.width() - 16), tall = qMin(kTall, most.height() - 16);
    setBodyWidth(wide);
    setBodyHeight(tall);
    const QPoint o = body().topLeft();
    m_find = new FindField({}, this);
    m_find->setPlaceholderText(tx("guide.find"));
    m_find->setAccessibleName(tx("guide.find"));
    m_find->setTextMargins(32, 0, 8, 0);
    m_find->setGeometry(o.x() + 12, o.y() + kHeader, kLeft - 12, 28);
    connect(m_find, &QLineEdit::textChanged, this, [this](const QString &s) { filter(s); });
    for (int i = 0; i < m_chapters.size(); ++i) {
        auto *r = new GuideRow(i + 1, m_chapters[i].title, this);
        connect(r, &QAbstractButton::clicked, this, [this, i] { choose(i); });
        m_rows << r;
    }
    m_none = new Label(tx("keys.nothing"), 13, 400, kGray, this);
    m_none->setGeometry(o.x() + 22, o.y() + kHeader + 38, kLeft - 24, 30);
    m_scroll = new QScrollArea(this);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setFocusPolicy(Qt::NoFocus);
    QPalette pal = m_scroll->palette();
    pal.setColor(QPalette::Window, QColor(0x27, 0x27, 0x27));
    m_scroll->setPalette(pal);
    const int foot = tall - kFoot, buttons = foot - 16 - 28;
    m_scroll->setGeometry(o.x() + kLeft + kPad - 1, o.y() + kHeader, wide - kLeft - kPad - 6, buttons - 12 - kHeader);
    const auto plain = [this](const QString &t) { auto *b = new Button(Button::Normal, t, {}, this); b->setFill(QColor(kFill)); b->setPadding(11, 11); return b; };
    m_try = new Button(Button::Primary, tx("guide.try"), {}, this);
    m_try->setFontSize(13, 600);
    m_back = plain(tx("guide.back"));
    m_next = plain(tx("guide.next"));
    int x = o.x() + wide - kPad;
    for (Button *b : {m_next, m_back}) { const int w = b->sizeHint().width(); x -= w; b->setGeometry(x, o.y() + buttons, w, 28); x -= 8; }
    m_try->setGeometry(o.x() + kLeft + kPad, o.y() + buttons, m_try->sizeHint().width(), 28);
    m_first = new CheckBox(tx("guide.first"), this);
    m_first->setChecked(first);
    m_first->setGeometry(o.x() + 20, o.y() + foot + (kFoot - 24) / 2, m_first->sizeHint().width(), 24);
    connect(m_try, &QAbstractButton::clicked, this, [this] { if (onTry) onTry(m_at); });
    connect(m_back, &QAbstractButton::clicked, this, [this] { step(-1); });
    connect(m_next, &QAbstractButton::clicked, this, [this] { step(1); });
    connect(m_first, &QAbstractButton::clicked, this, [this](bool on) { if (onFirst) onFirst(on); });
    filter({});
    m_page = nullptr;
    choose(0);
}

void GuideWindow::filter(const QString &s) {
    const QStringList words = s.split(u' ', Qt::SkipEmptyParts);
    int y = body().top() + kHeader + 38, seen = 0;
    for (int i = 0; i < m_rows.size(); ++i) {
        const GuideChapter &c = m_chapters[i];
        const QString all = c.title + u' ' + c.about + u' ' + c.steps.join(u' ') + u' ' + c.note;
        const bool on = std::all_of(words.begin(), words.end(), [&](const QString &w) { return all.contains(w, Qt::CaseInsensitive); });
        m_rows[i]->setVisible(on);
        if (!on) continue;
        m_rows[i]->setGeometry(body().left() + 12, y, kLeft - 12, 30);
        y += 30;
        ++seen;
    }
    m_none->setVisible(!seen);
}

void GuideWindow::choose(int i) {
    if (i < 0 || i >= m_chapters.size()) return;
    m_at = i;
    for (int k = 0; k < m_rows.size(); ++k) m_rows[k]->setChecked(k == i);
    m_back->setEnabled(i > 0);
    m_next->setEnabled(i + 1 < m_chapters.size());
    const GuideChapter &c = m_chapters[i];
    m_try->setVisible(!c.targets.isEmpty());
    auto *p = new GuidePage;
    const int wide = m_scroll->width() - 17;                    // справа место полосы прокрутки
    int y = 0;
    const auto put = [&](const QString &t, qreal px, int weight, QRgb color, double lines, int x, int w) {
        auto *l = new Label(t, px, weight, color, p);
        l->setWrap(lines);
        const int h = l->heightForWidth(w);
        l->setGeometry(x, y, w, h);
        return h;
    };
    y += put(c.title, 20, 600, kText, 1.25, 1, wide - 2) + 5;
    y += put(c.about, 13, 400, kGray, 1.45, 1, wide - 2) + 14;
    p->frame = QRect(1, y, wide - 2, kPicture);
    p->picture = QPixmap(QStringLiteral(":/guide/%1.png").arg(i + 1, 2, 10, QChar(u'0')));
    y += kPicture + 16;
    for (const QString &s : c.steps) {
        p->marks << QRect(1, y, 22, 22);
        y += 1;
        y += qMax(22, put(s, 13, 400, kText, 1.45, 35, wide - 36)) + 10;
    }
    if (!c.note.isEmpty()) {
        const int top = y + 4;
        y = top + 10;
        // «Важно.» жирным и дальше обычным: место под слово оставляет первая строка
        auto *l = new Label(tx("guide.note") + u' ' + c.note, 13, 400, kText, p);
        l->setBold(int(tx("guide.note").size()));
        l->setWrap(1.45);
        const int h = l->heightForWidth(wide - 30);
        l->setGeometry(15, y, wide - 30, h);
        y += h + 10;
        p->note = QRect(1, top, wide - 2, y - top);
    }
    p->resize(wide, y + 2);
    m_scroll->setWidget(p);                                     // прежнюю страницу убирает сам
    p->setAutoFillBackground(false);
    m_page = p;
    m_scroll->verticalScrollBar()->setValue(0);
    if (onChapter) onChapter(i);
}

// «Назад» и «Дальше» — по найденным главам
void GuideWindow::step(int by) {
    for (int i = m_at + by; i >= 0 && i < m_rows.size(); i += by) if (!m_rows[i]->isHidden()) return choose(i);
}

void GuideWindow::keyPressEvent(QKeyEvent *e) {
    if (!e->modifiers() || e->modifiers() == Qt::KeypadModifier) {
        if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Up) return step(-1);
        if (e->key() == Qt::Key_Right || e->key() == Qt::Key_Down) return step(1);
    }
    Dialog::keyPressEvent(e);
}

void GuideWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.fillRect(QRect(body().left(), body().bottom() + 1 - kFoot, body().width(), 1), QColor(0x3a, 0x3a, 0x3a));
}

// ---------------------------------------------------------------- «Попробовать»

QWidget *guideTarget(QWidget *window, const QStringList &names) {
    QList<QWidget *> roots{window};
    for (QWidget *w : QApplication::topLevelWidgets()) if (w != window && w->isVisible() && w->parentWidget() && w->parentWidget()->window() == window && !dynamic_cast<Dialog *>(w)) roots << w;
    for (const QString &name : names) {
        Control *away = nullptr;                               // есть, но панель прокручена
        for (QWidget *root : roots)
            for (QWidget *x : root->findChildren<QWidget *>())
                if (auto *c = dynamic_cast<Control *>(x); c && c->isVisible() && (c->text() == name || c->accessibleName() == name)) {
                    if (c->visibleRegion().boundingRect().size() == c->size()) return c;
                    if (!away) away = c;
                }
        if (!away) continue;
        for (QWidget *p = away->parentWidget(); p; p = p->parentWidget()) if (auto *s = qobject_cast<QScrollArea *>(p)) s->ensureWidgetVisible(away, 12, 40);
        if (!away->visibleRegion().isEmpty()) return away;
    }
    return nullptr;
}

GuideLight::GuideLight(QWidget *owner, QWidget *target, const QString &head, const QString &text)
    : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint), m_owner(owner), m_target(target) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("light"));
    setAccessibleName(head);
    m_head = new Label(head, 13, 600, kText, this);
    m_head->setWrap(1.45);
    m_text = new Label(text, 13, 400, kGray, this);
    m_text->setWrap(1.45);
    m_back = new Button(Button::Normal, tx("guide.return"), {}, this);
    m_back->setFill(QColor(kFill));
    m_back->setPadding(11, 11);
    connect(m_back, &QAbstractButton::clicked, this, [this] { const auto run = onBack; close(); if (run) run(); });
    qApp->installEventFilter(this);
}
GuideLight::~GuideLight() { qApp->removeEventFilter(this); }

void GuideLight::place() {
    if (!m_target) return;
    const QPoint o = m_owner->mapToGlobal(QPoint());
    // Панель могла быть отдельным окном: темнеют и она, и окно программы
    const QRect own(o, m_owner->size()), other(m_target->window()->mapToGlobal(QPoint()), m_target->window()->size());
    const QRect all = own.united(other);
    if (geometry() != all) setGeometry(all);
    QRect hole(m_target->mapToGlobal(QPoint()) - all.topLeft(), m_target->size());
    // «Автосубтитры ▾» — одна кнопка из двух половин
    for (QWidget *w : m_target->parentWidget()->findChildren<QWidget *>(Qt::FindDirectChildrenOnly)) {
        const auto *b = dynamic_cast<Button *>(w);
        if (!b || !b->text().isEmpty()) continue;              // вторая половина — одна стрелка, без слов
        const QRect r(w->mapToGlobal(QPoint()) - all.topLeft(), w->size());
        if (w != m_target && w->isVisible() && r.top() == hole.top() && r.height() == hole.height() && qAbs(r.left() - hole.right() - 1) <= 1) hole = hole.united(r);
    }
    m_hole = hole.adjusted(-4, -4, 4, 4);
    const int wide = 300, in = wide - 30;
    const int a = m_head->heightForWidth(in), b = m_text->heightForWidth(in), tall = 13 + a + 4 + b + 10 + 28 + 13;
    const QRect room = own.translated(-all.topLeft()).adjusted(8, 8, -8, -8);
    int x = qBound(room.left(), m_hole.left() + 4, qMax(room.left(), room.right() - wide)), y = m_hole.bottom() + 1 + 14;
    if (y + tall > room.bottom()) y = m_hole.top() - 14 - tall;                 // снизу не помещается — сверху
    if (y < room.top()) { y = qBound(room.top(), m_hole.top(), qMax(room.top(), room.bottom() - tall)); x = m_hole.right() + 14 + wide < room.right() ? m_hole.right() + 14 : m_hole.left() - 14 - wide; }
    m_card = {x, y, wide, tall};
    m_head->setGeometry(x + 15, y + 13, in, a);
    m_text->setGeometry(x + 15, y + 13 + a + 4, in, b);
    const int w = m_back->sizeHint().width();
    m_back->setGeometry(x + wide - 15 - w, y + tall - 13 - 28, w, 28);
    update();
}

void GuideLight::open() {
    place();
    show();
    raise();
    activateWindow();
    setFocus();
}

void GuideLight::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath dark, hole;
    const QPoint o = m_owner->mapToGlobal(QPoint()) - pos();
    dark.addRect(QRect(o, m_owner->size()));
    if (m_target && m_target->window() != m_owner) { QPainterPath other; other.addRect(QRect(m_target->window()->mapToGlobal(QPoint()) - pos(), m_target->window()->size())); dark = dark.united(other); }
    hole.addRoundedRect(m_hole, 8, 8);
    p.fillPath(dark.subtracted(hole), QColor(0, 0, 0, 158));
    p.setPen(QPen(QColor(kAccent), 2));                        // внутри прозрачно: щелчок достаётся самой кнопке
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(m_hole).adjusted(-1, -1, 1, 1), 9, 9);
    round(p, QRectF(m_card).adjusted(-1, -1, 1, 1), 9, QColor(0x4a, 0x4a, 0x4a));
    round(p, m_card, 8, QColor(0x2d, 0x2d, 0x2d));
}

void GuideLight::mousePressEvent(QMouseEvent *e) { if (!m_card.contains(e->position().toPoint())) close(); }
void GuideLight::keyPressEvent(QKeyEvent *e) { if (e->key() == Qt::Key_Escape) close(); else QWidget::keyPressEvent(e); }

bool GuideLight::eventFilter(QObject *o, QEvent *e) {
    // Нажали саму кнопку: её дело делается, а темнота уходит
    if (e->type() == QEvent::MouseButtonPress && o->isWidgetType()) {
        auto *w = static_cast<QWidget *>(o);
        if (w != this && w->window() != this) close();
    } else if (o == m_owner || (m_target && o == m_target)) {
        if (e->type() == QEvent::Hide || e->type() == QEvent::Close) close();
        else if (e->type() == QEvent::Resize || e->type() == QEvent::Move) place();
    }
    return QWidget::eventFilter(o, e);
}
