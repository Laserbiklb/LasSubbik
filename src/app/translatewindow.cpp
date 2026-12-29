#include "translatewindow.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMimeData>
#include <QRegularExpression>
#include <QSyntaxHighlighter>

using namespace theme;

// ---------------------------------------------------------------- выбор способа

WayCard::WayCard(const QString &title, const QString &text, QWidget *parent) : Control(parent) {
    setCheckable(true);
    setAutoExclusive(true);                        // стрелки ходят между карточками
    setAccessibleName(title);
    setAccessibleDescription(text);
    m_title = new Label(title, 13, 600, kText, this);
    m_text = new Label(text, 12.5, 400, kGray, this);
    m_text->setWrap(1.4);
    for (Label *l : {m_title, m_text}) l->setAttribute(Qt::WA_TransparentForMouseEvents);
    connect(this, &QAbstractButton::toggled, this, [this](bool on) { m_text->setColor(on ? 0xffc3d2ee : kGray); });
}

int WayCard::place(int x, int y, int w, int extra) {
    const int wide = w - 41 - 13, h = m_text->heightForWidth(wide);
    m_title->setGeometry(41, 11, wide, 16);
    m_text->setGeometry(41, 11 + 16 + 3, wide, h);
    const int all = 11 + 16 + 3 + h + extra + 11;
    setGeometry(x, y, w, all);
    return all;
}

void WayCard::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (dim()) p.setOpacity(kDisabled);
    round(p, rect(), 8, isChecked() ? QColor(0x1f, 0x33, 0x54) : hot() ? QColor(0x39, 0x39, 0x39) : QColor(0x32, 0x32, 0x32));
    if (ring()) innerLine(p, rect(), 8, 1.5, QColor(kAccent));
    const QRectF dot(13, 12, 16, 16);
    if (isChecked()) { round(p, dot, 8, QColor(kAccent)); round(p, dot.adjusted(5, 5, -5, -5), 3, QColor(kWhite)); }
    else innerLine(p, dot, 8, 1.5, QColor(0x80, 0x80, 0x80));
}

TranslateWindow::TranslateWindow(QWidget *owner, const QString &title, Way now, const QString &key, const QString &here) : Dialog(owner, title, 500) {
    const QString names[] = {tx("trans.gpt"), tx("trans.gemini"), tx("trans.deepl"), tx("trans.here")}, texts[] = {tx("trans.gpt.text"), tx("trans.gemini.text"), tx("trans.deepl.text"), here};
    for (int i = 0; i < 4; ++i) {
        m_cards[i] = new WayCard(names[i], texts[i], this);
        connect(m_cards[i], &QAbstractButton::toggled, this, [this](bool on) { if (on) { place(); check(); } });
    }
    m_field = new TextField(tx("set.key.deepl"), this);
    m_field->setFill(QColor(kTop));
    m_field->setPlaceholderText(tx("set.key.hint"));
    m_field->setMaxLength(300);
    m_field->setText(key);
    m_field->setEchoMode(QLineEdit::Password);
    m_where = new Button(Button::Link, tx("set.key.where"), {}, this);
    m_note = new Label(tx("trans.deepl.note"), 12.5, 400, 0xffc3d2ee, this);
    m_note->setWrap(1.4);
    m_ok = new Button(Button::Primary, tx("subs.translate"), {}, this);
    m_ok->setFontSize(13, 600);
    m_cancel = new Button(Button::Normal, tx("cancel"), {}, this);
    m_cancel->setFill(QColor(0x3d, 0x3d, 0x3d));
    connect(m_field, &QLineEdit::textEdited, this, [this] { m_field->setEchoMode(QLineEdit::Normal); m_field->setError({}); });
    connect(m_field, &QLineEdit::textChanged, this, [this] { check(); });
    connect(m_where, &QAbstractButton::clicked, this, [this] { if (onWhere) onWhere(); });
    connect(m_cancel, &QAbstractButton::clicked, this, [this] { close(); });
    connect(m_ok, &QAbstractButton::clicked, this, [this] {
        // Вместе с ключом часто копируются пробелы и перенос строки
        static const QRegularExpression spaces(QStringLiteral("\\s+"));
        const auto run = onRun;
        const Way w = way();
        if (run && !run(w, m_field->text().remove(spaces))) return m_field->setError(tx("set.key.failed"));
        close();
    });
    m_cards[m_cards[now]->isEnabled() ? now : ChatGpt]->setChecked(true);
}

TranslateWindow::Way TranslateWindow::way() const { for (int i = 0; i < 4; ++i) if (m_cards[i]->isChecked()) return Way(i); return ChatGpt; }
void TranslateWindow::check() { m_ok->setEnabled(way() != DeepL || !m_field->text().trimmed().isEmpty()); }

void TranslateWindow::place() {
    const QRect b = body();
    const int x = b.left() + 20, w = 460, in = w - 41 - 13;
    int y = b.top() + kHeader + 4;
    const bool key = way() == DeepL;
    const int note = m_note->heightForWidth(in);
    for (int i = 0; i < 4; ++i) {
        const int extra = i == DeepL && key ? 9 + 28 + 7 + note : 0, h = m_cards[i]->place(x, y, w, extra);
        if (extra) {
            const int where = m_where->sizeHint().width(), top = y + h - 11 - extra + 9;
            m_field->setGeometry(x + 41, top, in - where - 10, 28);
            m_where->setGeometry(x + 41 + in - where, top + 2, where, 24);
            m_note->setGeometry(x + 41, top + 28 + 7, in, note);
        }
        y += h + 7;
    }
    for (QWidget *k : std::initializer_list<QWidget *>{m_field, m_where, m_note}) { k->setVisible(key); k->raise(); }
    y += 18 - 7;
    const int ok = m_ok->sizeHint().width(), no = m_cancel->sizeHint().width();
    m_ok->setGeometry(x + w - ok, y, ok, 28);
    m_cancel->setGeometry(x + w - ok - 8 - no, y, no, 28);
    setBodyHeight(y + 28 + 18 - b.top());
    update();
}

void TranslateWindow::ask() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * 152 / 768.), qMax(0, o.height() - b.height()))}, true, true);
}

void TranslateWindow::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) { if (focusWidget() == m_cancel) m_cancel->click(); else m_ok->click(); return; }
    Dialog::keyPressEvent(e);
}

// ---------------------------------------------------------------- чат

namespace {
class Numbers : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;

protected:
    void highlightBlock(const QString &s) override {
        static const QRegularExpression number(QStringLiteral("^\\s*\\[\\s*\\d+\\s*\\]"));
        if (const auto m = number.match(s); m.hasMatch()) setFormat(0, int(m.capturedLength()), QColor(kGray));
    }
};
class AnswerField : public PromptField {
public:
    using PromptField::PromptField;

protected:
    // Ответ бывает длиннее промта
    void insertFromMimeData(const QMimeData *m) override { if (m->hasText()) insertPlainText(m->text().left(200000)); }
};
QString ending(int n, const char *one, const char *few, const char *many) { const int a = n % 10, b = n % 100; return tx(a == 1 && b != 11 ? one : a >= 2 && a <= 4 && (b < 12 || b > 14) ? few : many).arg(n); }
}  // namespace

ChatWindow::ChatWindow(QWidget *owner, const QString &service, const core::ToTranslate &what, const core::ChatRules &rules) : Dialog(owner, tx("trans.chat").arg(service), 560), m_service(service), m_rules(rules) {
    putText = [](const QString &t) { QGuiApplication::clipboard()->setText(t); };
    takeText = [] { return QGuiApplication::clipboard()->text(); };
    for (const auto &p : core::chatParts(what.cues)) {
        Part one;
        for (const std::size_t i : p) one.cues.push_back(what.cues[i]);
        m_parts.push_back(std::move(one));
    }
    m_head = new Label({}, 13, 400, kGray, this);
    static constexpr const char *steps[] = {"trans.step.copy", "trans.step.send", "trans.step.paste"};
    for (int i = 0; i < 3; ++i) m_steps[i] = new Label(tx(steps[i]), 13, 400, kText, this);
    const QString names[] = {tx("trans.copy"), tx("trans.open").arg(service), tx("trans.paste"), tx("chat.close"), tx("trans.apply")};
    for (int i = 0; i < 5; ++i) {
        m_buttons[i] = new Button(i == 4 ? Button::Primary : Button::Normal, names[i], {}, this);
        if (i == 4) m_buttons[i]->setFontSize(13, 600); else m_buttons[i]->setFill(QColor(0x3d, 0x3d, 0x3d));
    }
    for (int i = 5; i < 7; ++i) {
        m_buttons[i] = new Button(Button::Normal, QString(i == 5 ? QChar(0x2039) : QChar(0x203a)), {}, this);
        m_buttons[i]->setAccessibleName(tx(i == 5 ? "trans.part.back" : "trans.part.next"));
        m_buttons[i]->setToolTip(m_buttons[i]->accessibleName());
        connect(m_buttons[i], &QAbstractButton::clicked, this, [this, i] { go(m_at + (i == 5 ? -1 : 1)); });
    }
    m_field = new AnswerField(tx("trans.answer"), this);
    m_field->setLine(21.84);
    m_field->setText({});
    m_field->setPlaceholderText(tx("trans.answer.hint"));
    new Numbers(m_field->document());
    m_status = new Label({}, 13, 400, kGray, this);
    m_status->setWrap(1.3);
    connect(m_field, &QTextEdit::textChanged, this, [this] { check(); });
    connect(m_buttons[0], &QAbstractButton::clicked, this, [this] { copy(); });
    connect(m_buttons[1], &QAbstractButton::clicked, this, [this] { m_opened = true; update(); if (onSite) onSite(); });
    connect(m_buttons[2], &QAbstractButton::clicked, this, [this] { m_field->setText(takeText()); check(); });
    connect(m_buttons[3], &QAbstractButton::clicked, this, [this] { close(); });
    connect(m_buttons[4], &QAbstractButton::clicked, this, [this] { apply(); });
    go(0);
}

void ChatWindow::go(int part) {
    if (part < 0 || part >= parts()) return;
    m_at = part;
    m_copied = m_opened = false;
    m_field->setText({});
    check();
}

std::string ChatWindow::printNow(const core::Project &p, const core::Id &id) const { const auto c = p.get<core::Cue>(id); return c ? core::printOf(*c) : std::string(); }

void ChatWindow::copy() {
    // Что отправлено — то потом и сравнивается: берётся то, что в проекте сейчас
    Part &t = m_parts[std::size_t(m_at)];
    if (view) {
        const core::Project p = view();
        const core::ToTranslate now = core::toTranslate(p);
        std::erase_if(t.cues, [&](const core::CueToTranslate &c) { return !p.get<core::Cue>(c.id); });
        for (core::CueToTranslate &c : t.cues) for (const auto &n : now.cues) if (n.id == c.id) { c.from = n.from; c.was = n.was; break; }
    }
    putText(QString::fromStdString(core::chatText(t.cues, m_at + 1, parts(), m_rules)));
    m_copied = true;
    check();
}

void ChatWindow::check() {
    const Part &t = m_parts[std::size_t(m_at)];
    const QString answer = m_field->toPlainText();
    m_answer = core::readChat(answer.toStdString(), t.cues);
    const int n = int(m_answer.found.size()), all = int(t.cues.size());
    QString s;
    QRgb color = 0xffe0b04a;
    if (answer.trimmed().isEmpty()) {}
    else if (!n) s = tx("trans.none");
    else if (n < all) {
        QStringList lost;
        for (const int k : m_answer.missing) { if (lost.size() == 15) { lost.last() += QStringLiteral("…"); break; } lost << QString::number(k); }
        s = tx("trans.some").arg(n).arg(all).arg(lost.join(QStringLiteral(", ")));
    } else { s = ending(n, "trans.all.one", "trans.all.few", "trans.all.many"); color = 0xff58c08a; }
    m_status->setText(s);
    m_status->setColor(color);
    m_buttons[0]->setText(tx(m_copied ? "trans.copy.again" : "trans.copy"));
    m_buttons[4]->setEnabled(n > 0);
    const bool row = !t.cues.empty() && t.cues.back().number - t.cues.front().number + 1 == int(t.cues.size());        // выделенные бывают вразброс
    if (!t.cues.empty()) m_head->setText((row ? tx("trans.part").arg(m_at + 1).arg(parts()).arg(t.cues.front().number).arg(t.cues.back().number) : tx("trans.part.some").arg(m_at + 1).arg(parts()).arg(t.cues.size())) + (t.done ? tx("trans.part.done") : QString()));
    m_buttons[5]->setEnabled(m_at > 0);
    m_buttons[6]->setEnabled(m_at + 1 < parts());
    place();
}

void ChatWindow::apply() {
    if (m_answer.found.empty() || !onApply) return;
    const std::size_t at = std::size_t(m_at);
    std::vector<core::Translated> all;
    for (const auto &[i, text] : m_answer.found) all.push_back({m_parts[at].cues[i].id, m_parts[at].cues[i].was, text});
    const int n = onApply(all);
    if (n <= 0) return;
    Part &t = m_parts[at];
    t.last.clear();
    const core::Project now = view ? view() : core::Project();
    for (const core::Translated &x : all) {
        const std::string print = printNow(now, x.id);
        const auto c = now.get<core::Cue>(x.id);
        if (!c || c->text != x.text.text) continue;            // пропущена
        t.last.push_back({x.id, x.was, print});
        for (auto &k : t.cues) if (k.id == x.id) k.was = print;
    }
    t.done = true;
    // Дальше — следующая непереведённая, по кругу
    for (int i = 1; i < parts(); ++i) if (const int next = (m_at + i) % parts(); !m_parts[std::size_t(next)].done) return go(next);
    m_field->setText({});
    close();
}

void ChatWindow::look() {
    if (!view) return;
    bool other = false;
    const core::Project now = view();
    for (Part &t : m_parts) {
        if (t.last.empty()) continue;
        const bool was = t.done;
        // Отменили — часть снова не переведена, вернули — снова переведена
        if (std::all_of(t.last.begin(), t.last.end(), [&](const Print &x) { return printNow(now, x.id) == (was ? x.before : x.after); }) && std::any_of(t.last.begin(), t.last.end(), [](const Print &x) { return x.before != x.after; })) {
            t.done = !was;
            for (const Print &x : t.last) for (auto &c : t.cues) if (c.id == x.id) c.was = was ? x.before : x.after;
            other = true;
        }
    }
    if (other) check();
}

void ChatWindow::place() {
    const QRect b = body();
    const int x = b.left() + 20, w = b.width() - 40, right = x + w;
    int y = b.top() + kHeader + 4;
    const bool many = parts() > 1;
    for (QWidget *k : std::initializer_list<QWidget *>{m_head, m_buttons[5], m_buttons[6]}) k->setVisible(many);
    if (many) {
        m_buttons[5]->setGeometry(right - 60, y, 28, 28);
        m_buttons[6]->setGeometry(right - 28, y, 28, 28);
        m_head->setGeometry(x, y, w - 70, 28);
        y += 28 + 9;
    }
    for (int i = 0; i < 3; ++i) {
        const int bw = m_buttons[i]->sizeHint().width();
        m_rows[i] = y;
        m_steps[i]->setGeometry(x + 33, y, w - 33 - bw - 11, 30);
        m_buttons[i]->setGeometry(right - bw, y + 1, bw, 28);
        y += 30 + 9;
    }
    y += 3;
    m_field->setGeometry(x, y, w, 196);
    y += 196 + 9;
    const int h = qMax(17, m_status->text().isEmpty() ? 0 : m_status->heightForWidth(w));
    m_status->setGeometry(x, y, w, h);
    y += h + 18;
    const int ok = m_buttons[4]->sizeHint().width(), no = m_buttons[3]->sizeHint().width();
    m_buttons[4]->setGeometry(right - ok, y, ok, 28);
    m_buttons[3]->setGeometry(right - ok - 8 - no, y, no, 28);
    if (const int all = y + 28 + 18 - b.top(); all != b.height()) setBodyHeight(all);
    update();
}

void ChatWindow::ask() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * 118 / 768.), qMax(0, o.height() - b.height()))}, false, false);
}

void ChatWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool did[] = {m_copied, m_opened, false};
    for (int i = 0; i < 3; ++i) {
        const QRectF r(body().left() + 20, m_rows[i] + 4, 22, 22);
        round(p, r, 11, did[i] ? QColor(0x2c, 0x6b, 0x4c) : QColor(0x44, 0x44, 0x44));
        if (did[i]) {
            p.setPen(QPen(QColor(kWhite), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(QPolygonF{r.center() + QPointF(-4, .3), r.center() + QPointF(-1.2, 3.1), r.center() + QPointF(4.2, -2.9)});
        }
        else theme::text(p, r, Qt::AlignCenter, QString::number(i + 1), inter(12, 600), QColor(kText));
    }
    round(p, m_field->geometry(), 7, QColor(kTop));
    if (m_field->hasFocus()) innerLine(p, m_field->geometry(), 7, 1.5, QColor(kAccent));
}
