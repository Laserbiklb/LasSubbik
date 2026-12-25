#include "cueeditor.h"
#include "personwindow.h"
#include "timecode.h"
#include <QAbstractTextDocumentLayout>
#include <QKeyEvent>
#include <QMimeData>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <windows.h>

using namespace theme;

namespace {
constexpr int kSide = 8, kRow = 26, kGap = 6, kTextLine = 20, kSmallLine = 16;
enum Prop { Color = QTextFormat::UserProperty + 1, Back, Face, Size };

QTextCharFormat formatOf(const core::WordLook &k) {
    QTextCharFormat f;
    QFont font = inter(15);
    if (!k.face.empty()) font.setFamilies({QString::fromStdString(k.face)});
    if (k.size) font.setPixelSize(std::max(5, 15 * k.size / 100));
    font.setBold(k.bold);
    font.setItalic(k.italic);
    font.setUnderline(k.under);
    font.setStrikeOut(k.strike);
    f.setFont(font);
    f.setForeground(k.color.empty() ? QColor(kText) : QColor(QString::fromStdString(k.color.substr(0, 7))));
    if (!k.back.empty()) f.setBackground(QColor(QString::fromStdString(k.back.substr(0, 7))));
    f.setProperty(Color, QString::fromStdString(k.color));
    f.setProperty(Back, QString::fromStdString(k.back));
    f.setProperty(Face, QString::fromStdString(k.face));
    f.setProperty(Size, k.size);
    return f;
}
core::WordLook lookOf(const QTextCharFormat &f) {
    core::WordLook k;
    k.bold = f.fontWeight() >= QFont::DemiBold;
    k.italic = f.fontItalic();
    k.under = f.fontUnderline();
    k.strike = f.fontStrikeOut();
    k.color = f.property(Color).toString().toStdString();
    k.back = f.property(Back).toString().toStdString();
    k.face = f.property(Face).toString().toStdString();
    k.size = f.property(Size).toInt();
    return k;
}
constexpr int kSizes[] = {50, 75, 100, 125, 150, 200, 250};
struct Paint { const char *name, *color; };
constexpr Paint kBacks[] = {{"mark.yellow", "#ffe14d"}, {"mark.green", "#7dff8a"}, {"mark.pink", "#ff8fd1"}, {"mark.blue", "#7fc8ff"}, {"mark.orange", "#ffb347"}, {"mark.white", "#ffffff"}, {"mark.black", "#000000"}};
}  // namespace

// ---------------------------------------------------------------- поле

CueField::CueField(QWidget *parent) : QTextEdit(parent) {
    setViewport(new GrayViewport);
    document()->documentLayout()->setPaintDevice(viewport());
    setAccessibleName(tx("cue.text"));
    setToolTip(tx("cue.text.tip"));
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFont(inter(15));
    document()->setDocumentMargin(0);
    setViewportMargins(10, 8, 6, 8);
    QPalette p = palette();
    p.setColor(QPalette::Base, Qt::transparent);
    p.setColor(QPalette::Text, QColor(kText));
    p.setColor(QPalette::Highlight, QColor(0x2f, 0x5f, 0xb0));
    setPalette(p);
    viewport()->setAutoFillBackground(false);
    viewport()->setCursor(Qt::IBeamCursor);
}

void CueField::setRich(const core::RichText &t) {
    clear();
    QTextCursor c(document());
    QTextBlockFormat line;
    line.setLineHeight(kTextLine, QTextBlockFormat::MinimumHeight);
    c.setBlockFormat(line);
    for (std::size_t i = 0; i < t.text.size();) {
        const core::WordLook k = t.at(i);
        std::size_t e = i;
        while (e < t.text.size() && t.at(e) == k) ++e;
        QString s = QString::fromUtf8(t.text.data() + i, qsizetype(e - i));
        s.replace(u'\n', QChar::LineSeparator);
        c.insertText(s, formatOf(k));
        i = e;
    }
    if (t.text.empty()) setCurrentCharFormat(formatOf({}));
    document()->clearUndoRedoStacks();
}

core::RichText CueField::rich() const {
    core::RichText all;
    for (QTextBlock b = document()->begin(); b.isValid(); b = b.next()) {
        if (b != document()->begin()) all.add("\n", {});
        for (auto i = b.begin(); !i.atEnd(); ++i) {
            QString s = i.fragment().text();
            s.replace(QChar::LineSeparator, u'\n');
            s.remove(QChar::ObjectReplacementCharacter);
            all.add(s.toStdString(), lookOf(i.fragment().charFormat()));
        }
    }
    // Края без пробелов и пустых строк
    const std::u32string u = core::decode(all.text);
    std::size_t from = 0, to = all.text.size();
    const auto bytes = [](char32_t c) { std::string s; core::append(s, c); return s.size(); };
    for (std::size_t i = 0; i < u.size() && core::isSpace(u[i]); ++i) from += bytes(u[i]);
    for (std::size_t i = u.size(); i > 0 && core::isSpace(u[i - 1]) && to > from; --i) to -= bytes(u[i - 1]);
    core::RichText r;
    r.text = all.text.substr(from, to - from);
    for (core::WordSpan w : all.words) {
        w.from = std::max(w.from, from);
        w.to = std::min(w.to, to);
        if (w.from < w.to) r.words.push_back({w.from - from, w.to - from, w.look});
    }
    return r;
}

core::WordLook CueField::look() const { return lookOf(currentCharFormat()); }

bool CueField::marked(Mark m) const {
    const auto has = [m](const core::WordLook &k) { return m == Bold ? k.bold : m == Italic ? k.italic : m == Under ? k.under : k.strike; };
    const QTextCursor c = textCursor();
    if (!c.hasSelection()) return has(look());
    QTextCursor x(document());
    for (int i = c.selectionStart(); i < c.selectionEnd(); ++i) { x.setPosition(i + 1); if (!has(lookOf(x.charFormat()))) return false; }
    return true;
}

// Меняет только то, что просят: у слов с разным оформлением остальное остаётся своим
void CueField::apply(const std::function<void(core::WordLook &)> &f, bool all) {
    QTextCursor c = textCursor();
    core::WordLook typing = look();
    if (all) c.select(QTextCursor::Document);
    else if (!c.hasSelection()) c.select(QTextCursor::WordUnderCursor);        // как в Word: слово под курсором и дальше
    const int a = c.selectionStart(), b = c.selectionEnd();
    QTextCursor w(document());
    w.beginEditBlock();
    for (int i = a; i < b;) {
        w.setPosition(i + 1);
        const core::WordLook k = lookOf(w.charFormat());
        int e = i + 1;
        for (; e < b; ++e) { w.setPosition(e + 1); if (!(lookOf(w.charFormat()) == k)) break; }
        core::WordLook to = k;
        f(to);
        w.setPosition(i);
        w.setPosition(e, QTextCursor::KeepAnchor);
        w.setCharFormat(formatOf(to));
        i = e;
    }
    w.endEditBlock();
    if (!textCursor().hasSelection()) { f(typing); setCurrentCharFormat(formatOf(typing)); }
    emit currentCharFormatChanged(currentCharFormat());
}

void CueField::toggle(Mark m) {
    const bool on = !marked(m);
    apply([m, on](core::WordLook &k) { (m == Bold ? k.bold : m == Italic ? k.italic : m == Under ? k.under : k.strike) = on; });
}
void CueField::setSize(int percent) { apply([percent](core::WordLook &k) { k.size = percent == 100 ? 0 : percent; }); }
void CueField::setColor(const QString &color) { apply([s = color.toStdString()](core::WordLook &k) { k.color = s; }); }
void CueField::setBack(const QString &color) { apply([s = color.toStdString()](core::WordLook &k) { k.back = s; }); }
void CueField::setFace(const QString &face) { apply([s = face.toStdString()](core::WordLook &k) { k.face = s; }); }
void CueField::plain() { apply([](core::WordLook &k) { k = {}; }, !textCursor().hasSelection()); }

int CueField::wantedHeight() const {
    const int text = int(std::ceil(document()->size().height()));
    return std::clamp(text, kTextLine, 5 * kTextLine) + 16;
}

void CueField::keyPressEvent(QKeyEvent *e) {
    const bool ctrl = e->modifiers() & Qt::ControlModifier, shift = e->modifiers() & Qt::ShiftModifier, alt = e->modifiers() & Qt::AltModifier;
    // Клавиша — по коду Windows: раскладка не важна
    const int vk = e->nativeVirtualKey() ? int(e->nativeVirtualKey()) : e->key();
    if (ctrl && !alt && !shift && vk == 'B') return toggle(Bold);
    if (ctrl && !alt && !shift && vk == 'I') return toggle(Italic);
    if (ctrl && !alt && !shift && vk == 'U') return toggle(Under);
    if (ctrl && !alt && shift && vk == 'X') return toggle(Strike);
    switch (e->key()) {
    case Qt::Key_Return: case Qt::Key_Enter:
        if (shift) { textCursor().insertText(QString(QChar::LineSeparator)); ensureCursorVisible(); }
        else if (onEnter) onEnter();
        return;
    case Qt::Key_Escape: if (onEscape) onEscape(); return;
    case Qt::Key_Tab: if (onTab) onTab(shift); return;
    case Qt::Key_Backtab: if (onTab) onTab(true); return;
    default: QTextEdit::keyPressEvent(e);
    }
}

// Только текст: чужое оформление не переносится
void CueField::insertFromMimeData(const QMimeData *m) {
    QString s = m->text();
    s.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    s.replace(u'\r', u'\n');
    s.replace(u'\n', QChar::LineSeparator);
    textCursor().insertText(s, currentCharFormat());
    ensureCursorVisible();
}

// ---- ошибки в словах

void CueField::setSpelling(TextCheck *t) {
    m_spelling = t;
    if (!t) return;
    m_pause.setSingleShot(true);
    m_pause.setInterval(TextCheck::kQuiet);
    connect(&m_pause, &QTimer::timeout, this, [this] { m_typing = false; showSlips(); });
    connect(t, &TextCheck::changed, this, [this] { askSlips(); });
    connect(document(), &QTextDocument::contentsChange, this, [this](int, int gone, int added) { if (gone != added || gone) { m_typing = true; m_pause.start(); } });
    connect(this, &QTextEdit::textChanged, this, [this] { askSlips(); });
    connect(this, &QTextEdit::cursorPositionChanged, this, [this] { if (m_typing) showSlips(); });
    askSlips();
}
void CueField::askSlips() {
    if (!m_spelling) return;
    const std::string now = toPlainText().toStdString();
    if (now != m_text) { m_text = now; m_slips.clear(); }      // черты прежнего текста встали бы не туда
    m_spelling->ask(this, now, [this, now](std::vector<core::Slip> s) { if (now == m_text) { m_slips = std::move(s); showSlips(); } });
}
void CueField::showSlips() {
    QList<QTextEdit::ExtraSelection> all;
    const int at = textCursor().position();
    for (const core::Slip &s : m_slips) {
        const auto f = wavy(m_text, s);
        if (m_typing && f.start + f.length == at) continue;
        QTextEdit::ExtraSelection x;
        x.cursor = QTextCursor(document());
        x.cursor.setPosition(f.start);
        x.cursor.setPosition(f.start + f.length, QTextCursor::KeepAnchor);
        x.format = f.format;
        all << x;
    }
    setExtraSelections(all);
}
QList<MenuItem> CueField::mending(int at) {
    QList<MenuItem> l;
    for (const core::Slip &s : m_slips) {
        const auto f = wavy(m_text, s);
        if (at < f.start || at > f.start + f.length) continue;
        const int from = utf16(m_text, s.from), to = utf16(m_text, s.to);
        const QString piece = toPlainText().mid(from, to - from);
        MenuItem why;
        why.text = TextCheck::why(s);
        if (why.text.size() > 90) why.text = why.text.left(89).trimmed() + QStringLiteral("…");
        why.enabled = false;
        l << why;
        for (const std::string &o : s.options) {
            MenuItem m;
            const QString with = QString::fromStdString(o);
            m.text = QStringLiteral("→ ") + (with.isEmpty() ? tx("spell.erase") : with.trimmed().isEmpty() ? QString(with).replace(u' ', u'␣') : with);
            m.run = [this, from, to, piece, with] {
                if (toPlainText().mid(from, to - from) != piece) return;
                QTextCursor c(document());
                c.setPosition(from + (to > from));             // оформление — как у первой буквы слова
                const QTextCharFormat k = c.charFormat();
                c.setPosition(from);
                c.setPosition(to, QTextCursor::KeepAnchor);
                c.insertText(QString(with).replace(u'\n', QChar::LineSeparator), k);
                m_typing = false;
                setTextCursor(c);
                askSlips();
            };
            l << m;
        }
        if (TextCheck::spelling(s)) { MenuItem m; m.text = tx("spell.remember.menu"); m.run = [this, piece] { if (onRemember) onRemember(piece); }; l << m; }
        l << MenuItem::separator();
        break;
    }
    return l;
}

void CueField::contextMenuEvent(QContextMenuEvent *e) {
    auto *m = new Menu(window());
    m->setAttribute(Qt::WA_DeleteOnClose);
    QList<MenuItem> l;
    const auto item = [&](const char *text, bool on, std::function<void()> run, const char *right = "", bool checked = false) { MenuItem x; x.text = tx(text); x.enabled = on; x.run = std::move(run); x.right = QString::fromLatin1(right); x.checked = checked; l << x; };
    l << mending(e->reason() == QContextMenuEvent::Keyboard ? textCursor().position() : cursorForPosition(e->pos()).position());
    const bool some = textCursor().hasSelection();
    item("menu.cut", some, [this] { cut(); }, "Ctrl+X");
    item("menu.copy", some, [this] { copy(); }, "Ctrl+C");
    item("menu.paste", canPaste(), [this] { paste(); }, "Ctrl+V");
    item("menu.select.all", true, [this] { selectAll(); }, "Ctrl+A");
    l << MenuItem::separator();
    static const char *const names[] = {"mark.bold", "mark.italic", "mark.under", "mark.strike"}, *const keys[] = {"Ctrl+B", "Ctrl+I", "Ctrl+U", "Ctrl+Shift+X"};
    for (int i = 0; i < 4; ++i) item(names[i], true, [this, i] { toggle(Mark(i)); }, keys[i], marked(Mark(i)));
    item("mark.clear", true, [this] { plain(); });
    m->set(l);
    m->popupAt(e->globalPos());
}

// ---------------------------------------------------------------- строка

CueEditor::CueEditor(const core::Cue &c, const core::Grid &grid, bool frames, bool original, QWidget *parent, bool video)
    : QWidget(parent), m_id(c.id), m_grid(grid), m_frames(frames), m_video(video), m_start(c.start), m_end(c.end) {
    if (original) m_original = QString::fromStdString(c.original).trimmed().replace(u'\n', u' ');
    if (m_original == QString::fromStdString(c.text).trimmed().replace(u'\n', u' ')) m_original.clear();
    static const char *const letters[] = {"mark.b", "mark.i", "mark.u", "mark.s"}, *const tips[] = {"mark.bold.tip", "mark.italic.tip", "mark.under.tip", "mark.strike.tip"}, *const names[] = {"mark.bold", "mark.italic", "mark.under", "mark.strike"};
    // Кнопки фокус не забирают: выделение и правка остаются
    class MarkButton : public Button {
    public:
        MarkButton(const QString &letter, int kind, QWidget *p) : Button(Tool, {}, {}, p), m_letter(letter), m_kind(kind) {}

    protected:
        void paintEvent(QPaintEvent *) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            if (isChecked()) round(p, rect(), 4, QColor(0x3b, 0x56, 0x86)); else if (hot() || down()) round(p, rect(), 4, QColor(0x2c, 0x43, 0x6a));
            QFont f = inter(12.5, m_kind == 0 ? 700 : 400);
            f.setItalic(m_kind == 1);
            f.setUnderline(m_kind == 2);
            f.setStrikeOut(m_kind == 3);
            theme::text(p, rect(), Qt::AlignCenter, m_letter, f, QColor(kText));
        }

    private:
        const QString m_letter;
        const int m_kind;
    };
    for (int i = 0; i < 4; ++i) {
        auto *b = new MarkButton(tx(letters[i]), i, this);
        b->setCheckable(true);
        b->setAccessibleName(tx(names[i]));
        b->setToolTip(tx(tips[i]));
        connect(b, &QAbstractButton::clicked, this, [this, i] { m_field->toggle(CueField::Mark(i)); refresh(); });
        m_marks << b;
    }
    m_color = new ColorButton(tx("mark.color"), Qt::white, this);
    m_color->setToolTip(tx("mark.color.tip"));
    connect(m_color, &QAbstractButton::clicked, this, [this] {
        const std::string now = m_field->look().color;
        if (pickColor) pickColor(m_color, now.empty() ? QStringLiteral("#ffffff") : QString::fromStdString(now), [f = QPointer<CueField>(m_field)](const QString &c) { if (f) f->setColor(c); });
    });
    m_back = new Button(Button::Tool, tx("mark.letter"), {}, this);
    m_back->setAccessibleName(tx("mark.back"));
    m_back->setToolTip(tx("mark.back.tip"));
    m_font = new Button(Button::Tool, tx("mark.font"), {}, this);
    m_font->setAccessibleName(tx("mark.font"));
    m_font->setToolTip(tx("mark.font.tip"));
    connect(m_font, &QAbstractButton::clicked, this, [this] { if (pickFont) pickFont(m_field); });
    m_size = new Button(Button::Tool, QStringLiteral("100 %"), {}, this);
    m_size->setAccessibleName(tx("mark.size"));
    m_size->setToolTip(tx("mark.size.tip"));
    m_clear = new Button(Button::Tool, {}, QStringLiteral("x"), this);
    m_clear->setIconSize(13);
    m_clear->setAccessibleName(tx("mark.clear"));
    m_clear->setToolTip(tx("mark.clear.tip"));
    for (Button *b : {m_font, m_size}) { b->setFontSize(12.5, 400); b->setPadding(2, 2); }
    m_back->setFontSize(11.5, 700);
    m_back->setPadding(0, 0);
    m_field = new CueField(this);
    m_field->setRich({c.text, core::wordsFrom(c.words, c.text.size())});
    for (int i = 0; i < 2; ++i) {
        m_time[i] = new TextField(tx(i ? "cue.end" : "cue.start"), this);
        m_time[i]->setToolTip(tx(frames ? "cue.time.tip.frames" : "cue.time.tip"));
        m_time[i]->installEventFilter(this);
        connect(m_time[i], &QLineEdit::returnPressed, this, [this] { writeTimes(); });
        connect(m_time[i], &QLineEdit::textEdited, this, [this, i] { m_time[i]->setError({}); });
    }
    // Имя персонажа: точка, имя, стрелка
    class WhoButton : public Button {
    public:
        explicit WhoButton(CueEditor *e) : Button(Tool, {}, {}, e), m_e(e) {}

    protected:
        void paintEvent(QPaintEvent *) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            if (hot() || down()) round(p, rect(), 4, QColor(0x2c, 0x43, 0x6a));
            const double name = std::min(textWidth(m_e->m_name, inter(12.5)), width() - 6. - 13 - 4 - 13 - 2);
            const double x = width() - 2 - 13 - 4 - name;
            const QRectF dot(x - 13, height() / 2. - 3.5, 7, 7);
            if (m_e->m_tint >= 0) { p.setPen(Qt::NoPen); p.setBrush(people::edge(m_e->m_tint)); p.drawEllipse(dot); }
            else { p.setPen(QPen(QColor(0xb3, 0xc6, 0xe8), 1.2)); p.setBrush(Qt::NoBrush); p.drawEllipse(dot.adjusted(.6, .6, -.6, -.6)); }
            theme::text(p, QRectF(x, 0, name + 1, height()), Qt::AlignLeft | Qt::AlignVCenter, m_e->m_name, inter(12.5), QColor(kText), true);
            drawIcon(p, QStringLiteral("dn"), QRectF(width() - 2 - 13, (height() - 13) / 2., 13, 13), QColor(kText));
        }

    private:
        CueEditor *m_e;
    };
    m_who = new WhoButton(this);
    m_who->setAccessibleName(tx("cue.who"));
    m_who->hide();
    setTimes(c);
    for (QWidget *w : findChildren<QAbstractButton *>()) w->setFocusPolicy(Qt::NoFocus);
    // Щелчок по кнопке или мимо неё — фокус в поле текста, а не в список под строкой
    setFocusPolicy(Qt::ClickFocus);
    setFocusProxy(m_field);
    const auto menu = [this](Button *b, const std::function<QList<MenuItem>()> &items) {
        connect(b, &QAbstractButton::pressed, this, [this, b, items] {
            auto *m = new Menu(window());
            m->setAttribute(Qt::WA_DeleteOnClose);
            m->set(items());
            m->setChecks(true);
            connect(m, &Menu::closed, b, [b] { b->setDown(false); });
            m->popupAt(b->mapToGlobal(QPoint(0, b->height() + 4)), b->mapToGlobal(QPoint(0, -4)).y());
        });
    };
    menu(m_size, [this] {
        QList<MenuItem> l;
        const int now = m_field->look().size ? m_field->look().size : 100;
        for (const int k : kSizes) { MenuItem m; m.text = k == 100 ? tx("mark.size.usual") : QStringLiteral("%1 %").arg(k); m.checked = k == now; m.run = [this, k] { m_field->setSize(k); refresh(); }; l << m; }
        return l;
    });
    menu(m_back, [this] {
        QList<MenuItem> l;
        const std::string now = m_field->look().back;
        for (const Paint &x : kBacks) {
            MenuItem m;
            m.text = tx(x.name);
            m.checked = now == x.color;
            m.picture = [c = QColor(QLatin1String(x.color))](QPainter &p, const QRectF &r, const QColor &) { const QRectF b(r.center().x() - 7, r.center().y() - 7, 14, 14); round(p, b, 3, c); innerLine(p, b, 3, 1, QColor(255, 255, 255, 90)); };
            m.run = [this, s = QString::fromLatin1(x.color)] { m_field->setBack(s); refresh(); };
            l << m;
        }
        l << MenuItem::separator();
        MenuItem own, none;
        own.text = tx("mark.own");
        own.run = [this, now] { if (pickColor) pickColor(m_back, now.empty() ? QStringLiteral("#ffe14d") : QString::fromStdString(now), [f = QPointer<CueField>(m_field)](const QString &c) { if (f) f->setBack(c); }); };
        none.text = tx("mark.none");
        none.enabled = !now.empty();
        none.run = [this] { m_field->setBack({}); refresh(); };
        l << own << none;
        return l;
    });
    menu(m_who, [this] { return who ? who() : QList<MenuItem>(); });
    connect(m_clear, &QAbstractButton::clicked, this, [this] { m_field->plain(); refresh(); });
    connect(m_field, &QTextEdit::currentCharFormatChanged, this, [this] { refresh(); });
    connect(m_field, &QTextEdit::selectionChanged, this, [this] { refresh(); });
    connect(m_field, &QTextEdit::textChanged, this, [this, last = 0]() mutable { if (onLive) onLive(); if (const int h = wantedHeight(); h != last) { last = h; if (onResize) onResize(); } });
    m_field->onEnter = [this] { if (onDone) onDone(0); };
    m_field->onEscape = [this] { if (onCancel) onCancel(); };
    m_field->onTab = [this](bool back) { if (onDone) onDone(back ? 0 : 1); };
    if (m_video) for (TextField *f : m_time) f->hide();
    refresh();
}

void CueEditor::begin() { m_field->setFocus(); m_field->selectAll(); }

QString CueEditor::shown(std::int64_t t) const { return m_frames ? QString::number(m_grid.frame(t)) : QString::fromStdString(core::formatTime(double(t) / double(core::kFlicks))); }

void CueEditor::setTimes(const core::Cue &c) {
    m_start = c.start;
    m_end = c.end;
    for (int i = 0; i < 2; ++i) if (!m_time[i]->hasFocus() || !m_time[i]->isModified()) { m_time[i]->setText(shown(i ? m_end : m_start)); m_time[i]->setError({}); }
}

void CueEditor::setWho(const QString &name, int color) {
    m_name = name;
    m_tint = color;
    m_who->setVisible(!name.isEmpty() && !m_video);
    m_who->setToolTip(name.isEmpty() ? QString() : tx("cue.who") + QStringLiteral(": ") + name);
    resizeEvent(nullptr);
    m_who->update();
}

void CueEditor::refresh() {
    for (int i = 0; i < 4; ++i) m_marks[i]->setChecked(m_field->marked(CueField::Mark(i)));
    const core::WordLook k = m_field->look();
    m_color->setColor(k.color.empty() ? QColor(Qt::white) : QColor(QString::fromStdString(k.color.substr(0, 7))));
    const QColor back = k.back.empty() ? QColor() : QColor(QString::fromStdString(k.back.substr(0, 7)));
    m_back->setFill(back);
    m_back->setColor(!back.isValid() ? QColor(kText) : qGray(back.rgb()) > 128 ? QColor(0x11, 0x11, 0x11) : QColor(Qt::white));
    m_size->setText(QStringLiteral("%1 %").arg(k.size ? k.size : 100));
    update();
}

// Enter в поле времени: оба значения сразу. «+» и «−» — от нынешнего
void CueEditor::writeTimes() {
    std::int64_t to[2] = {m_start, m_end};
    for (int i = 0; i < 2; ++i) {
        QString s = m_time[i]->text().trimmed();
        if (s == shown(to[i])) continue;            // не трогали: точное время не теряется на округлении
        static const QRegularExpression number(QStringLiteral("^[+\\-−]?\\d+$"));
        if (m_frames && number.match(s).hasMatch()) s += QLatin1Char('k');
        const auto t = core::parseTime(s.toStdString());
        if (!t) { m_time[i]->setError(tx("cue.time.bad")); m_time[i]->setFocus(); if (onBad) onBad(tx("cue.time.bad")); return; }
        const std::int64_t v = t->frame >= 0 ? m_grid.time(t->frame) : std::int64_t(std::llround(t->seconds * double(core::kFlicks)));
        to[i] = t->relative ? to[i] + t->relative * v : v;
    }
    const QString why = onTime ? onTime(to[0], to[1]) : QString();
    if (!why.isEmpty()) { m_time[1]->setError(why); if (onBad) onBad(why); return; }
    for (TextField *f : m_time) { f->setModified(false); f->setError({}); f->setText(shown(f == m_time[1] ? m_end : m_start)); }
}

bool CueEditor::eventFilter(QObject *o, QEvent *e) {
    if (o == m_time[0] || o == m_time[1]) {
        auto *f = static_cast<TextField *>(o);
        if (e->type() == QEvent::FocusIn && onText) onText();
        if (e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
            f->setText(shown(f == m_time[1] ? m_end : m_start));
            f->setModified(false);
            f->setError({});
            m_field->setFocus();
            return true;
        }
    }
    return QWidget::eventFilter(o, e);
}

int CueEditor::wantedHeight() const { return kSide + kRow + kGap + m_field->wantedHeight() + (m_original.isEmpty() ? 0 : kGap + kSmallLine) + (m_video ? 0 : kGap + kRow) + kSide; }

void CueEditor::resizeEvent(QResizeEvent *) {
    int x = kSide;
    const int y = kSide, right = width() - kSide;
    const bool tight = width() < 270;              // панель 240: промежутки меньше
    for (Button *b : m_marks) { b->setGeometry(x, y, tight ? 21 : 25, kRow); x += b->width() + 1; }
    x += tight ? 2 : 6;
    m_color->setGeometry(x, y + 3, 20, 20);
    x += 20 + (tight ? 3 : 6);
    m_back->setGeometry(x, y + 3, 20, 20);
    x += 20 + (tight ? 1 : 4);
    m_font->setGeometry(x, y, tight ? 42 : 46, kRow);
    x += m_font->width() + 1;
    m_size->setGeometry(x, y, tight ? 40 : 44, kRow);
    m_clear->setGeometry(right - 22, y, 22, kRow);
    const int top = kSide + kRow + kGap, bottom = height() - kSide;
    m_time[0]->setGeometry(kSide, bottom - kRow, 88, kRow);
    m_time[1]->setGeometry(kSide + 88 + 17, bottom - kRow, 88, kRow);
    const int left = m_time[1]->geometry().right() + 1 + 4;
    const int need = std::min(right - left, int(std::ceil(textWidth(m_name, inter(12.5)))) + 6 + 13 + 4 + 13 + 2);
    m_who->setGeometry(right - need, bottom - kRow, need, kRow);
    m_field->setGeometry(kSide, top, width() - 2 * kSide, bottom - (m_video ? 0 : kRow + kGap) - (m_original.isEmpty() ? 0 : kGap + kSmallLine) - top);
}

void CueEditor::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    round(p, rect(), 6, QColor(0x1f, 0x33, 0x54));
    round(p, m_field->geometry(), 5, QColor(kTop));
    innerLine(p, m_field->geometry(), 5, 1.5, QColor(kAccent));
    if (m_field->look().back.empty()) innerLine(p, QRectF(m_back->geometry()), 4, 1, QColor(0x6f, 0x88, 0xb3));
    const QColor gray(0xb3, 0xc6, 0xe8);
    if (!m_original.isEmpty()) theme::text(p, QRectF(kSide + 2, m_field->geometry().bottom() + 1 + kGap, width() - 2 * kSide - 4, kSmallLine), Qt::AlignLeft | Qt::AlignVCenter, m_original, inter(12), gray, true);
    if (m_video) { innerLine(p, rect(), 6, 1, QColor(0x2f, 0x4d, 0x7d)); return; }
    theme::text(p, QRectF(kSide + 88, height() - kSide - kRow, 17, kRow), Qt::AlignCenter, QStringLiteral("–"), inter(12.5), gray);
}
