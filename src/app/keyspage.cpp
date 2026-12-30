#include "keyspage.h"
#include "dialog.h"
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScrollBar>

using namespace theme;

namespace {
struct Row { const char *command, *title; };  // title — если в таблице зовётся иначе, чем в меню
struct Section { const char *title; std::vector<Row> rows; };
const std::vector<Section> &sections() {
    static const std::vector<Section> all = {
        {"keys.view", {{"play", "keys.play"}, {"play.here", "keys.play.here"}, {"frame.prev", nullptr}, {"frame.next", nullptr}, {"go.start", nullptr}, {"go.end", nullptr},
                       {"full", nullptr}, {"record", "keys.record"}, {"second.screen", nullptr}}},
        {"keys.timeline", {{"cursor", nullptr}, {"cut.tool", nullptr}, {"pencil", nullptr}, {"split", nullptr}, {"delete", nullptr}, {"marker", nullptr}, {"range.in", nullptr}, {"range.out", nullptr},
                           {"range.clear", nullptr}, {"magnet", nullptr}, {"autokey", nullptr}, {"key.add", nullptr}, {"timeline.fit", nullptr}, {"compound", nullptr}, {"unpack", nullptr}, {"clip.mute", nullptr}}},
        {"menu.edit", {{"copy", nullptr}, {"cut", nullptr}, {"paste", nullptr}, {"duplicate", nullptr}, {"select.all", nullptr}, {"undo", nullptr}, {"redo", nullptr}, {"history", nullptr}}},
        {"menu.file", {{"import", nullptr}, {"subs.load", nullptr}, {"subs.save", "keys.subs.save"}, {"open", nullptr}, {"new", nullptr}, {"save", nullptr}, {"save.as", nullptr}, {"collect", nullptr}, {"render", nullptr},
                       {"save.frame", nullptr}, {"project.settings", nullptr}, {"settings", nullptr}, {"keys", "keys.list"}, {"quit", nullptr}}},
        {"keys.panels", {{"panel.left", nullptr}, {"panel.right", nullptr}, {"panel.timeline", nullptr}, {"panel.preview", nullptr}, {"panels.back", nullptr}}},
        {"menu.help", {{"guide", nullptr}, {"news", nullptr}, {"update", nullptr}, {"gpu.check", nullptr}, {"computer", nullptr}, {"report", nullptr}, {"about", nullptr}}}};
    return all;
}
constexpr Row kMouse[] = {{"mouse.f2", "mouse.f2.what"}, {"mouse.esc", "mouse.esc.what"}, {"mouse.range", "mouse.range.what"}, {"mouse.zoom", "mouse.zoom.what"}, {"mouse.scroll", "mouse.scroll.what"},
                          {"mouse.height", "mouse.height.what"}, {"mouse.copy", "mouse.copy.what"}, {"mouse.move", "mouse.move.what"}, {"mouse.lean", "mouse.lean.what"}, {"mouse.even", "mouse.even.what"}, {"mouse.stretch", "mouse.stretch.what"}, {"mouse.straight", "mouse.straight.what"}, {"mouse.erase", "mouse.erase.what"}, {"mouse.line", "mouse.line.what"}};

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
}  // namespace

// ---------------------------------------------------------------- ячейка

KeyCell::KeyCell(const QString &c, int n, QWidget *parent) : Control(parent), command(c), slot(n) {
    setMaximumSize(128, 26);
    setMouseTracking(true);
}

void KeyCell::setKey(const QString &label) { if (text() != label) { setText(label); update(); } }

void KeyCell::mousePressEvent(QMouseEvent *e) {
    m_onCross = e->button() == Qt::LeftButton && !text().isEmpty() && !m_listening && cross().contains(e->position().toPoint());
    if (m_onCross) e->accept();
    else Control::mousePressEvent(e);
}

void KeyCell::mouseReleaseEvent(QMouseEvent *e) {
    if (!std::exchange(m_onCross, false)) return Control::mouseReleaseEvent(e);
    if (cross().contains(e->position().toPoint()) && onClear) onClear();
}

void KeyCell::keyPressEvent(QKeyEvent *e) {
    // С клавиатуры: Enter или пробел — назначить, Delete — убрать
    if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && !text().isEmpty() && !m_listening) { if (onClear) onClear(); }
    else Control::keyPressEvent(e);
}

void KeyCell::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = rect();
    if (m_listening) {
        round(p, r, 5, QColor(0x1f, 0x33, 0x54));
        innerLine(p, r, 5, 1.5, QColor(kAccent));
        theme::text(p, r, Qt::AlignCenter, tx("keys.press"), inter(12.5), QColor(kText));
        return;
    }
    if (text().isEmpty()) {
        if (hot() || down()) round(p, r, 5, QColor(0x38, 0x38, 0x38));
        innerLine(p, r, 5, 1, QColor(0x43, 0x43, 0x43));
    } else {
        const QColor c(0x3d, 0x3d, 0x3d);
        const bool h = hot() || down();
        round(p, r, 5, h ? brighter(c, 1.15) : c);
        // Крестик не должен закрыть длинное сочетание
        const qreal w = textWidth(text(), inter(12.5));
        const bool aside = h && (width() + w) / 2 > width() - 24;
        theme::text(p, aside ? r.adjusted(8, 0, -24, 0) : r, aside ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignCenter, text(), inter(12.5), QColor(kText), aside);
        if (h) {
            const bool on = cross().contains(mapFromGlobal(QCursor::pos()));
            drawIcon(p, QStringLiteral("x"), QRectF(width() - 19, (height() - 12) / 2., 12, 12), QColor(on ? kWhite : kGray));
        }
    }
    if (ring()) innerLine(p, r, 5, 1.5, QColor(kAccent));
}

// ---------------------------------------------------------------- таблица

QStringList KeysPage::listed() { QStringList r; for (const Section &s : sections()) for (const Row &i : s.rows) r << QLatin1String(i.command); return r; }

KeysPage::KeysPage(const SettingsLinks &l, QWidget *parent) : QWidget(parent), m_l(l), m_scroll(new ScrollPage(this)) {
    for (const QString &id : listed()) {
        const Command *c = l.commands.get(id);
        if (!c) { qWarning("Нет команды %s", qPrintable(id)); continue; }
        QList<KeyCell *> two;
        for (int i = 0; i < int(core::KeyMap::kSlots); ++i) {
            auto *k = new KeyCell(id, i, m_scroll->page());
            connect(k, &QAbstractButton::clicked, this, [this, k] { if (m_listening != k) listen(k); });      // второй щелчок двойного ожидание не снимает
            k->onClear = [this, id, i] { stop(); m_l.commands.map().clear(id.toStdString(), size_t(i)); tellNote({}); m_l.commands.apply(); };
            m_scroll->page()->pin(k);
            two << k;
        }
        m_cells.insert(id, two);
        auto *b = new Button(Button::Tool, {}, QStringLiteral("undo"), m_scroll->page());
        b->setMaximumSize(26, 28);
        b->setColor(QColor(kGray));
        b->setToolTip(tx("keys.back"));
        b->setAccessibleName(tx("keys.back") + QStringLiteral(": ") + title(id));
        b->hide();
        connect(b, &QAbstractButton::clicked, this, [this, id] {
            stop();
            QStringList t;
            for (const auto &[key, from] : m_l.commands.map().reset(id.toStdString())) t << tx("keys.moved").arg(keyLabel(key), title(QString::fromStdString(from)));
            tellNote(t.join(u' '));
            m_l.commands.apply();
        });
        m_scroll->page()->pin(b);
        m_back.insert(id, b);
    }
    m_find = new FindField(tx("keys.find"), this);
    m_find->setPlaceholderText(tx("keys.find"));
    m_find->setTextMargins(32, 0, 8, 0);
    connect(m_find, &QLineEdit::textChanged, this, [this] { stop(); tellNote({}); refresh(); m_scroll->verticalScrollBar()->setValue(0); });
    m_all = cardButton(tx("keys.all"), this);
    connect(m_all, &QAbstractButton::clicked, this, [this] {
        stop();
        if (m_question) return;
        m_question = new Question(window(), tx("keys.all.ask"), tx("keys.all.text"), {{tx("cancel"), {}}, {tx("set.reset.yes"), [this](bool) { m_l.commands.map().resetAll(); tellNote({}); m_l.commands.apply(); }}});
        m_question->ask();
    });
    m_note = new Label({}, 12.5, 400, kGray, this);
    m_note->setElide(true);
    m_note->hide();
    refresh();
}

QString KeysPage::title(const QString &id) const {
    for (const Section &s : sections()) for (const Row &r : s.rows) if (id == QLatin1String(r.command) && r.title) return tx(r.title);
    const Command *c = m_l.commands.get(id);
    QString t = c ? c->text : id;
    while (t.endsWith(QChar(0x2026))) t.chop(1);
    return t;
}

void KeysPage::refresh() {
    const QString q = m_find->text().trimmed().toLower();
    core::KeyMap &map = m_l.commands.map();
    // Ищем по части названия и по самой клавише; одна буква — именно эта клавиша, а не каждое «Ctrl»
    const auto fits = [&](const QString &name, const QStringList &keys) {
        if (q.isEmpty() || name.toLower().contains(q)) return true;
        for (const QString &k : keys) if (q.size() == 1 ? k.toLower().section(u'+', -1) == q : k.toLower().contains(q)) return true;
        return false;
    };
    QList<CardPage::Card> cards;
    m_shown.clear();
    if (q.isEmpty()) cards << CardPage::Card{{}, tx("keys.text"), {}};
    for (const Section &s : sections()) {
        CardPage::Card c;
        c.title = tx(s.title);
        for (const Row &i : s.rows) {
            const QString id = QLatin1String(i.command);
            const auto cells = m_cells.value(id);
            if (cells.isEmpty()) continue;
            QStringList labels;
            for (const core::Key &k : map.keys(id.toStdString())) labels << keyLabel(k);
            CardPage::Row r;
            r.fixed = 34;
            r.text = title(id);
            for (KeyCell *k : cells) {
                k->setKey(labels.value(k->slot));
                k->setAccessibleName(r.text + QStringLiteral(": ") + (k->text().isEmpty() ? tx("keys.none") : k->text()));
            }
            if (!fits(r.text, labels)) continue;
            m_shown << id;
            if (map.changed(id.toStdString())) r.right << m_back.value(id);
            for (KeyCell *k : cells) r.right << k;
            c.rows << r;
        }
        if (!c.rows.isEmpty()) cards << c;
    }
    CardPage::Card mouse;
    mouse.title = tx("keys.mouse");
    for (const Row &i : kMouse) {
        CardPage::Row r;
        r.fixed = 34;
        r.text = tx(i.title);
        r.value = tx(i.command);
        r.valueWidth = 264;
        if (fits(r.text, {r.value})) mouse.rows << r;
    }
    if (!mouse.rows.isEmpty()) cards << mouse;
    if (cards.isEmpty()) cards << CardPage::Card{{}, tx("keys.nothing"), {}};
    m_scroll->page()->set(std::move(cards));
    m_all->setEnabled(map.anyChanged());
    arrange();
}

void KeysPage::arrange() {
    const int w = width() - 19, note = m_note->isHidden() ? 0 : 26, bar = height() - 13 - 28;
    m_scroll->setGeometry(0, 0, width(), bar - 10 - note);
    m_scroll->page()->resize(w, m_scroll->page()->arrange(w));
    m_note->setGeometry(0, bar - 26, w, 18);
    m_find->setGeometry(0, bar, 230, 28);
    const int a = m_all->sizeHint().width();
    m_all->setGeometry(w - a, bar, a, 28);
}

void KeysPage::tellNote(const QString &t) {
    m_note->setText(t);
    m_note->setToolTip(t);
    m_note->setVisible(!t.isEmpty());
    arrange();
}

void KeysPage::listen(KeyCell *c) {
    stop();
    tellNote({});
    m_listening = c;
    c->setListening(true);
    m_scroll->ensureWidgetVisible(c, 0, 6);
    m_l.keys.capture = [this](const core::Key &k, bool win) { got(k, win); };
    qApp->installEventFilter(this);           // щелчок в другом месте — передумал
}

void KeysPage::stop() {
    if (!m_l.keys.capture) return;
    m_l.keys.capture = {};
    qApp->removeEventFilter(this);
    if (m_listening) m_listening->setListening(false);
    m_listening = nullptr;
}

void KeysPage::got(const core::Key &k, bool win) {
    KeyCell *c = m_listening;
    if (!c) return stop();
    if (k.vk == 0x1B && !k.ctrl && !k.shift && !k.alt) return stop();
    if (win || !core::keyAllowed(k)) return tellNote(tx("keys.denied"));  // ждём другую
    const QString from = QString::fromStdString(m_l.commands.map().assign(c->command.toStdString(), size_t(c->slot), k));
    QStringList t;
    if (!from.isEmpty()) t << tx("keys.moved").arg(keyLabel(k), title(from));
    if (k.ctrl && core::keyBelongsToField(k, core::Focus::Text)) t << tx("keys.field");
    stop();
    tellNote(t.join(u' '));
    m_l.commands.apply();
}

bool KeysPage::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::MouseButtonPress && o->isWidgetType() && o != m_listening) stop();
    if (e->type() == QEvent::WindowDeactivate && o == window()) stop();
    return false;
}
