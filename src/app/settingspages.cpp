#include "settingspages.h"
#include "dialog.h"
#include <QAbstractTextDocumentLayout>
#include <QJsonArray>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainterPath>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <algorithm>

using namespace theme;

namespace {
const QColor kField(0x3d, 0x3d, 0x3d);
constexpr const char *kAutosave[]{"now", "1", "5", "off"};
template <class T> T *sized(T *w, int width) { w->setMaximumWidth(width); return w; }
ComboBox *combo(const QString &name, const QStringList &items, int width, QWidget *parent) {
    auto *c = new ComboBox(name, items, 0, parent);
    c->setFill(kField);
    return sized(c, width);
}
Switch *toggle(const QString &name, bool on, QWidget *parent) { auto *s = new Switch(name, parent); s->setChecked(on); return s; }
CardPage::Row row(const char *text, const char *sub, QList<QWidget *> right) {
    CardPage::Row r;
    r.text = tx(text);
    if (sub) r.sub = tx(sub);
    r.right = std::move(right);
    return r;
}
}  // namespace

// ---------------------------------------------------------------- «Общее»

GeneralPage::GeneralPage(const SettingsLinks &l, QWidget *parent) : ScrollPage(parent), m_l(l) {
    Settings &s = l.settings;
    QWidget *p = m_page;
    m_silent = toggle(tx("set.silent"), false, p);
    connect(m_silent, &QAbstractButton::toggled, this, [this, &s](bool on) { if (m_silent->isEnabled()) s.set(QStringLiteral("saveSilently"), on); });
    m_auto = combo(tx("set.auto"), {tx("set.auto.now"), tx("set.auto.1"), tx("set.auto.5"), tx("set.auto.off")}, 150, p);
    m_auto->onChange = [&s](int i) { s.set(QStringLiteral("autosave"), QLatin1String(kAutosave[i])); };
    const auto flag = [&](Switch *&to, const char *name, const char *key) {
        to = toggle(tx(name), true, p);
        connect(to, &QAbstractButton::toggled, this, [&s, key](bool on) { s.set(QLatin1String(key), on); });
    };
    flag(m_gaps, "set.gaps", "closeGaps");
    flag(m_start, "set.start", "toStart");
    flag(m_motion, "set.motion", "motion");
    m_touchpad = toggle(tx("set.touchpad"), false, p);
    connect(m_touchpad, &QAbstractButton::toggled, this, [&s](bool on) { s.set(QStringLiteral("touchpad"), on); });
    QStringList n;
    for (const int k : kUndoSteps) n << QString::number(k);
    m_steps = combo(tx("set.steps"), n, 90, p);
    m_steps->onChange = [this, &s](int i) { if (i < int(std::size(kUndoSteps))) s.set(QStringLiteral("undoSteps"), kUndoSteps[i]); };
    m_time = sized(new Segmented(tx("set.time"), {tx("set.time.clock"), tx("set.time.frames")}, 0, p), 236);
    m_time->onChange = [&s](int i) { s.set(QStringLiteral("timeInFrames"), i == 1); };
    m_spot = combo(tx("set.spot"), {tx("spot.br"), tx("spot.bl"), tx("spot.tr"), tx("spot.tl"), tx("spot.c")}, 150, p);
    m_spot->onChange = [&s](int i) { s.set(QStringLiteral("messageSpot"), QLatin1String(kMessageSpots[i])); };
    m_notify = toggle(tx("set.notify"), true, p);
    connect(m_notify, &QAbstractButton::toggled, this, [this, &s](bool on) { s.set(QStringLiteral("windowsNotify"), on); m_try->setEnabled(on); });
    m_try = new Button(Button::Link, tx("set.notify.try"), {}, p);
    connect(m_try, &QAbstractButton::clicked, this, [this] { if (m_l.tryNotify) m_l.tryNotify(); });
    m_save = cardButton(tx("set.file.save"), p);
    m_load = cardButton(tx("set.file.load"), p);
    connect(m_save, &QAbstractButton::clicked, this, [this] { if (onSave) onSave(); });
    connect(m_load, &QAbstractButton::clicked, this, [this] { if (onLoad) onLoad(); });
    m_old = cardButton(tx("set.old.take"), p);
    connect(m_old, &QAbstractButton::clicked, this, [this] { if (onOld) onOld(); });
    m_reset = new Button(Button::Link, tx("set.reset"), {}, p);
    connect(m_reset, &QAbstractButton::clicked, this, [this] {
        if (m_question) return;
        m_question = new Question(window(), tx("set.reset.ask"), tx("set.reset.text"), {{tx("cancel"), {}}, {tx("set.reset.yes"), [this](bool) {
            for (const Option &o : options()) if (o.resets) m_l.settings.remove(QLatin1String(o.key));
        }}});
        m_question->ask();
    });
    m_play = sized(new Segmented(tx("set.space"), {tx("set.space.back"), tx("set.space.stay")}, 0, p), 236);
    m_play->onChange = [&s](int i) { s.set(QStringLiteral("playStay"), i == 1); };
    m_page->setFooter({m_reset}, {});
    m_page->setFooterHeight(28 + 14);
    m_page->set({{tx("set.work"), {}, {row("set.auto", "set.auto.text", {m_auto}),
                                       row("set.silent", "set.silent.text", {m_silent}),
                                       row("set.gaps", "set.gaps.text", {m_gaps}),
                                       row("set.start", "set.start.text", {m_start}),
                                       row("set.touchpad", "set.touchpad.text", {m_touchpad}),
                                       row("set.space", "set.space.text", {m_play}),
                                       row("set.steps", nullptr, {m_steps})}},
                 {tx("set.look"), {}, {row("set.time", nullptr, {m_time}),
                                       row("set.motion", "set.motion.text", {m_motion}),
                                       row("set.spot", nullptr, {m_spot}),
                                       row("set.notify", "set.notify.text", {m_try, m_notify})}},
                 {tx("set.move"), {}, {row("set.file", "set.file.text", {m_save, m_load}),
                                       row("set.old", nullptr, {m_old})}}});
    connect(&s, &Settings::changed, this, [this] { refresh(); });
    refresh();
}

void GeneralPage::refresh() {
    const Settings &s = m_l.settings;
    int saves = 0;
    for (int i = 0; i < int(std::size(kAutosave)); ++i) if (option(s, "autosave").toString() == QLatin1String(kAutosave[i])) saves = i;
    m_auto->setCurrentQuiet(saves);
    const bool itself = saves + 1 < int(std::size(kAutosave));        // сохраняется сам — и при закрытии спрашивать нечего
    m_silent->setEnabled(!itself);
    m_silent->setToolTip(itself ? tx("set.silent.itself") : QString());
    m_silent->setChecked(itself || optionOn(s, "saveSilently"));
    m_gaps->setChecked(optionOn(s, "closeGaps"));
    m_start->setChecked(optionOn(s, "toStart"));
    m_motion->setChecked(optionOn(s, "motion"));
    m_touchpad->setChecked(optionOn(s, "touchpad"));
    m_notify->setChecked(optionOn(s, "windowsNotify"));
    m_try->setEnabled(m_notify->isChecked());
    m_time->setCurrentQuiet(optionOn(s, "timeInFrames"));
    m_play->setCurrentQuiet(optionOn(s, "playStay"));
    // Своё число из файла показывается как есть, лишним пунктом
    const int n = option(s, "undoSteps").toInt();
    QStringList l;
    int at = -1;
    for (const int k : kUndoSteps) { if (k == n) at = int(l.size()); l << QString::number(k); }
    if (at < 0) { at = int(l.size()); l << QString::number(n); }
    m_steps->setItems(l, at);
    const QString spot = option(s, "messageSpot").toString();
    int k = 0;
    for (int i = 0; i < int(std::size(kMessageSpots)); ++i) if (spot == QLatin1String(kMessageSpots[i])) k = i;
    m_spot->setCurrentQuiet(k);
}

// ---------------------------------------------------------------- «Звук»

SoundPage::SoundPage(const SettingsLinks &l, QWidget *parent) : ScrollPage(parent), m_l(l) {
    static const char *const names[] = {"set.out", "set.in"}, *const fields[] = {"audioOut", "audioIn"};
    for (const auto k : {AudioDevices::Out, AudioDevices::In}) {
        m_box[k] = combo(tx(names[k]), {tx("set.sound.windows")}, 230, m_page);
        m_box[k]->onChange = [this, k](int i) {
            const auto &all = m_devices.list(k);
            const QString field = QLatin1String(fields[k]);
            if (i == 0) m_l.settings.remove(field);
            else if (i <= all.size()) m_l.settings.set(field, QJsonObject{{"id", all[i - 1].id}, {"name", all[i - 1].name}});
        };
    }
    m_loud = toggle(tx("set.loud"), option(l.settings, "fitLoud").toBool(), m_page);
    connect(m_loud, &QAbstractButton::toggled, this, [&s = l.settings](bool on) { s.set(QStringLiteral("fitLoud"), on); });
    m_page->set({{{}, {}, {row(names[0], nullptr, {m_box[0]}), row(names[1], nullptr, {m_box[1]})}}, {{}, {}, {row("set.loud", "set.loud.text", {m_loud})}}});
    connect(&m_devices, &AudioDevices::changed, this, [this] { refresh(); });
    connect(&l.settings, &Settings::changed, this, [this](const QString &key) { if (key.startsWith(QLatin1String("audio"))) refresh(); if (key == QStringLiteral("fitLoud") || key.isEmpty()) { const QSignalBlocker quiet(m_loud); m_loud->setChecked(option(m_l.settings, "fitLoud").toBool()); m_loud->update(); } });
    refresh();
    m_devices.refresh();
}

void SoundPage::refresh() {
    static const char *const fields[] = {"audioOut", "audioIn"};
    for (const auto k : {AudioDevices::Out, AudioDevices::In}) {
        const QJsonObject own = m_l.settings.value(QLatin1String(fields[k])).toObject();
        const QString id = own["id"].toString(), name = own["name"].toString();
        QStringList l{tx("set.sound.windows")};
        int at = 0;
        for (const AudioDevice &d : m_devices.list(k)) { l << d.name; if (d.id == id) at = int(l.size()) - 1; }
        // Выбранное отключили: остаётся в списке, вернётся — заработает снова
        if (!id.isEmpty() && !at) { at = int(l.size()); l << (m_devices.ready() ? tx("set.sound.gone").arg(name) : name); }
        m_box[k]->setItems(l, at);
        m_box[k]->setToolTip(at ? l[at] : QString());
    }
}

// ---------------------------------------------------------------- «Перевод и автосубтитры»

KeyField::KeyField(const QString &name, const QString &service, const SettingsLinks &l, QWidget *parent) : TextField(name, parent), m_l(l), m_service(service) {
    setMaximumWidth(236);
    setMaxLength(300);
    connect(this, &QLineEdit::textEdited, this, [this] { m_edited = true; setError({}); setEchoMode(QLineEdit::Normal); });
    refresh();
}

void KeyField::refresh() {
    if (m_edited) return;
    setEchoMode(QLineEdit::Password);
    const QString now = m_l.settings.secret(m_service);
    if (text() != now) setText(now);
}

void KeyField::commit() {
    if (!m_edited) return;
    // Вместе с ключом часто копируются пробелы и перенос строки
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    const QString key = text().remove(spaces);
    if (!m_l.settings.setSecret(m_service, key)) { setError(tx("set.key.failed")); return; }
    m_edited = false;
    m_l.settings.saveSoon();
    refresh();
    setCursorPosition(0);
}

void KeyField::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) commit();
    else if (e->key() == Qt::Key_Escape && m_edited) { m_edited = false; setError({}); refresh(); }  // передумал
    else TextField::keyPressEvent(e);
}

void KeyField::focusOutEvent(QFocusEvent *e) { TextField::focusOutEvent(e); if (e->reason() != Qt::PopupFocusReason) commit(); }

static constexpr const char *kAsr[] = {"here", "groq", "assemblyai"};

TranslatePage::TranslatePage(const SettingsLinks &l, QWidget *parent) : ScrollPage(parent), m_l(l) {
    static const struct { const char *service, *name, *sub, *hint, *url; } keys[] = {
        {"groq", "set.key.groq", "set.key.groq.text", "set.key.groq.hint", "https://console.groq.com/keys"},
        {"assemblyai", "set.key.assembly", "set.key.assembly.text", "set.key.hint", "https://www.assemblyai.com/dashboard/get-started?product=tts"},
        {"deepl", "set.key.deepl", "set.key.deepl.text", "set.key.hint", "https://www.deepl.com/pro-api"}};
    CardPage::Row rows[3];
    for (int i = 0; i < 3; ++i) {
        m_field[i] = new KeyField(tx(keys[i].name), QLatin1String(keys[i].service), l, m_page);
        m_field[i]->setPlaceholderText(tx(keys[i].hint));
        m_where[i] = new Button(Button::Link, tx("set.key.where"), {}, m_page);
        m_where[i]->setAccessibleName(tx("set.key.where") + QStringLiteral(": ") + tx(keys[i].name));
        connect(m_where[i], &QAbstractButton::clicked, this, [this, url = QString::fromLatin1(keys[i].url)] { if (m_l.openUrl) m_l.openUrl(url); });
        rows[i] = row(keys[i].name, keys[i].sub, {m_where[i], m_field[i]});
    }
    m_asr = combo(tx("set.asr"), {tx("set.asr.here"), tx("set.asr.groq"), tx("set.asr.assembly")}, 236, m_page);
    m_words = sized(new Segmented(tx("set.words"), {tx("set.words.service"), tx("set.words.here")}, 0, m_page), 236);
    QStringList sizes{QStringLiteral("Hy-MT3 1.8B"), QStringLiteral("Hy-MT3 7B"), QStringLiteral("Hy-MT3 30B-A3B")};
    sizes[offlineBest()] += QStringLiteral(" ★");
    m_offline = combo(tx("set.offline"), sizes, 236, m_page);
    m_asr->onChange = [this](int i) {
        // Без ключа сервис не выбрать: список возвращается, а курсор встаёт в поле ключа
        if (i > 0 && m_l.settings.secret(QLatin1String(kAsr[i])).isEmpty()) {
            refresh();
            m_l.tell(core::MessageKind::Info, tx(i == 1 ? "set.asr.key.groq" : "set.asr.key.assembly"), {});
            m_field[i - 1]->setFocus();
            return;
        }
        m_l.settings.set(QStringLiteral("asrWhere"), QLatin1String(kAsr[i]));
    };
    m_words->onChange = [this](int i) { m_l.settings.set(QStringLiteral("asrWords"), i == 1); };
    m_offline->onChange = [this](int i) { m_l.settings.set(QStringLiteral("offlineModel"), QLatin1String(kOffline[i])); };
    m_page->set({{tx("set.subs"), {}, {row("set.asr", "set.asr.text", {m_asr}), row("set.words", "set.words.text", {m_words}), rows[0], rows[1]}},
                 {tx("set.translation"), {}, {rows[2], row("set.offline", "set.offline.text", {m_offline})}},
                 {{}, tx("set.key.note"), {}}});
    connect(&l.settings, &Settings::changed, this, [this](const QString &key) { if (key.isEmpty() || key == QLatin1String("serviceKeys") || key == QLatin1String("offlineModel") || key.startsWith(QLatin1String("asrW"))) refresh(); });
    refresh();
}

TranslatePage::~TranslatePage() { for (KeyField *f : m_field) f->commit(); }
void TranslatePage::refresh() {
    for (KeyField *f : m_field) f->refresh();
    const QString where = option(m_l.settings, "asrWhere").toString();
    int at = 0;
    for (int i = 0; i < 3; ++i) if (where == QLatin1String(kAsr[i])) at = i;
    m_asr->setCurrentQuiet(at);
    m_words->setCurrentQuiet(optionOn(m_l.settings, "asrWords"));
    m_offline->setCurrentQuiet(offlineModel(m_l.settings));
}

// ---------------------------------------------------------------- «Промты для чатов»

PromptField::PromptField(const QString &name, QWidget *parent) : QTextEdit(parent) {
    setViewport(new GrayViewport);
    document()->documentLayout()->setPaintDevice(viewport());  // иначе остаётся прежний, уже удалённый
    setAccessibleName(name);
    setAcceptRichText(false);
    setFrameShape(QFrame::NoFrame);
    setTabChangesFocus(true);
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint &p) { editMenu(this, viewport()->mapToGlobal(p)); });
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFont(inter());
    document()->setDocumentMargin(0);
    setViewportMargins(13, 10, 13, 10);
    QPalette p = palette();
    p.setColor(QPalette::Base, Qt::transparent);
    p.setColor(QPalette::Text, QColor(kText));
    setPalette(p);
    viewport()->setAutoFillBackground(false);
    viewport()->setCursor(Qt::IBeamCursor);
}

void PromptField::setText(const QString &t) {
    setPlainText(t);
    QTextCursor c(document());
    c.select(QTextCursor::Document);
    QTextBlockFormat f;
    f.setLineHeight(m_line, QTextBlockFormat::FixedHeight);
    c.mergeBlockFormat(f);
    document()->clearUndoRedoStacks();
}

void PromptField::insertFromMimeData(const QMimeData *m) {
    if (m->hasText()) insertPlainText(m->text().left(qMax(0, kMax - document()->characterCount() + 1 + int(textCursor().selectedText().size()))));
}

QString PromptsPage::usual(int i) { return tx(i ? "prompt.cover" : "prompt.translate"); }
QString PromptsPage::prompt(const Settings &s, int i) {
    const QString own = s.value(QStringLiteral("prompts")).toObject()[QLatin1String(i ? "cover" : "translate")].toString();
    return own.trimmed().isEmpty() ? usual(i) : own;
}

PromptsPage::PromptsPage(const SettingsLinks &l, QWidget *parent) : QWidget(parent), m_l(l) {
    m_top = new Label(tx("set.prompts.text"), 12.5, 400, kGray, this);
    static const char *const titles[] = {"set.prompt.translate", "set.prompt.cover"}, *const notes[] = {"set.prompt.translate.text", "set.prompt.cover.text"};
    for (int i = 0; i < 2; ++i) {
        m_title[i] = new Label(tx(titles[i]), 13, 600, kText, this);
        m_note[i] = new Label(tx(notes[i]), 12.5, 400, kGray, this);
        m_back[i] = new Button(Button::Link, tx("set.back"), {}, this);
        m_back[i]->setAccessibleName(tx("set.back") + QStringLiteral(": ") + tx(titles[i]));
        m_field[i] = new PromptField(tx(titles[i]), this);
        connect(m_field[i], &QTextEdit::textChanged, this, [this, i] {
            if (m_quiet) return;
            m_back[i]->setEnabled(m_field[i]->toPlainText() != usual(i));
            m_timer.start();
        });
        connect(m_back[i], &QAbstractButton::clicked, this, [this, i] { m_field[i]->setText(usual(i)); commit(); });
    }
    m_timer.setSingleShot(true);
    m_timer.setInterval(400);
    connect(&m_timer, &QTimer::timeout, this, [this] { commit(); });
    connect(&l.settings, &Settings::changed, this, [this](const QString &key) { if (key == QLatin1String("prompts")) refresh(); });
    refresh();
}

void PromptsPage::refresh() {
    m_quiet = true;
    for (int i = 0; i < 2; ++i) {
        const QString t = prompt(m_l.settings, i);
        // Пустое поле — «обычный промт», но стирать под руками нельзя
        if (!m_field[i]->hasFocus() && m_field[i]->toPlainText() != t) m_field[i]->setText(t);
        m_back[i]->setEnabled(m_field[i]->toPlainText() != usual(i));
    }
    m_quiet = false;
}

void PromptsPage::commit() {
    m_timer.stop();
    QJsonObject o;
    for (int i = 0; i < 2; ++i)
        if (const QString t = m_field[i]->toPlainText().left(PromptField::kMax); !t.trimmed().isEmpty() && t.trimmed() != usual(i).trimmed()) o.insert(QLatin1String(i ? "cover" : "translate"), t);
    if (o.isEmpty()) m_l.settings.remove(QStringLiteral("prompts"));
    else m_l.settings.set(QStringLiteral("prompts"), o);
}

void PromptsPage::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    for (const PromptField *f : m_field) {
        round(p, f->geometry(), 6, QColor(kTop));
        if (f->hasFocus()) innerLine(p, f->geometry(), 6, 1.5, QColor(kAccent));
    }
}

void PromptsPage::resizeEvent(QResizeEvent *) {
    m_top->setGeometry(0, 0, width(), 18);
    int y = 30;
    for (int i = 0; i < 2; ++i) {
        const int b = m_back[i]->sizeHint().width();
        m_title[i]->setGeometry(0, y, width() - b - 8, 28);
        m_back[i]->setGeometry(width() - b, y, b, 28);
        m_note[i]->setGeometry(0, y + 28, width(), 18);
        m_field[i]->setGeometry(0, y + 54, width(), 156);
        y += 54 + 156 + 18;
    }
}

// ---------------------------------------------------------------- «Словарь проверки»

WordList::WordList(QWidget *parent) : QAbstractScrollArea(parent) {
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tx("settings.dictionary"));
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport()->setAutoFillBackground(false);
    viewport()->setMouseTracking(true);
    verticalScrollBar()->setSingleStep(kRow);
}

void WordList::set(const QStringList &w) {
    m_words = w;
    const QSet<QString> all(w.begin(), w.end());
    m_picked.intersect(all);
    m_current = m_anchor = -1;
    for (int i = 0; i < w.size() && m_current < 0; ++i) if (m_picked.contains(w[i])) m_current = m_anchor = i;
    range();
    viewport()->update();
    if (onPick) onPick();
}

QStringList WordList::picked() const { QStringList r; for (const QString &w : m_words) if (m_picked.contains(w)) r << w; return r; }
int WordList::rowAt(int y) const { const int d = y + verticalScrollBar()->value() - kPad; const int i = d < 0 ? -1 : d / kRow; return i < m_words.size() ? i : -1; }
void WordList::range() {
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, qMax(0, int(m_words.size()) * kRow + 2 * kPad - viewport()->height()));
}

void WordList::show(int i) {
    const int top = kPad + i * kRow, v = verticalScrollBar()->value(), h = viewport()->height();
    if (top < v + kPad) verticalScrollBar()->setValue(top - kPad);
    else if (top + kRow > v + h - kPad) verticalScrollBar()->setValue(top + kRow + kPad - h);
}

void WordList::pick(const QString &w) {
    const int i = int(m_words.indexOf(w));
    if (i < 0) return;
    select(i, {});
}

void WordList::select(int i, Qt::KeyboardModifiers m, bool drag) {
    if (i < 0 || i >= m_words.size()) return;
    if (((m & Qt::ShiftModifier) || drag) && m_anchor >= 0) {
        m_picked.clear();
        for (int k = qMin(m_anchor, i); k <= qMax(m_anchor, i); ++k) m_picked << m_words[k];
    } else if (m & Qt::ControlModifier) {
        if (!m_picked.remove(m_words[i])) m_picked << m_words[i];
        m_anchor = i;
    } else {
        m_picked = {m_words[i]};
        m_anchor = i;
    }
    m_current = i;
    show(i);
    viewport()->update();
    if (onPick) onPick();
}

void WordList::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    const int i = rowAt(int(e->position().y()));
    if (i >= 0) return select(i, e->modifiers());
    m_picked.clear();                         // щелчок мимо слов снимает выбор
    viewport()->update();
    if (onPick) onPick();
}

void WordList::mouseMoveEvent(QMouseEvent *e) {
    const int y = int(e->position().y());
    if (e->buttons() & Qt::LeftButton && m_anchor >= 0) {
        const int last = int(m_words.size()) - 1, i = qBound(0, (y + verticalScrollBar()->value() - kPad) / kRow, last);
        if (i != m_current) select(i, {}, true);
    }
    if (const int i = rowAt(y); i != m_hot) { m_hot = i; viewport()->update(); }
}

bool WordList::viewportEvent(QEvent *e) {
    if (e->type() == QEvent::Leave) { m_hot = -1; viewport()->update(); }
    return QAbstractScrollArea::viewportEvent(e);
}

void WordList::keyPressEvent(QKeyEvent *e) {
    const int last = int(m_words.size()) - 1, page = qMax(1, viewport()->height() / kRow - 1);
    const Qt::KeyboardModifiers m = e->modifiers() & Qt::ShiftModifier;
    switch (e->key()) {
    case Qt::Key_Up: select(qMax(0, m_current - 1), m); return;
    case Qt::Key_Down: select(qMin(last, m_current + 1), m); return;
    case Qt::Key_PageUp: select(qMax(0, m_current - page), m); return;
    case Qt::Key_PageDown: select(qMin(last, m_current + page), m); return;
    case Qt::Key_Home: select(0, m); return;
    case Qt::Key_End: select(last, m); return;
    case Qt::Key_Delete: case Qt::Key_Backspace: if (onDelete) onDelete(); return;
    default: break;
    }
    if (e->modifiers() & Qt::ControlModifier && e->nativeVirtualKey() == 'A') {
        m_picked = QSet<QString>(m_words.begin(), m_words.end());
        viewport()->update();
        if (onPick) onPick();
        return;
    }
    QAbstractScrollArea::keyPressEvent(e);
}

void WordList::paintEvent(QPaintEvent *) {
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF all = viewport()->rect();
    QPainterPath shape;
    shape.addRoundedRect(all, 8, 8);
    p.fillPath(shape, QColor(0x30, 0x30, 0x30));
    p.setClipPath(shape);
    const int v = verticalScrollBar()->value();
    for (int i = qMax(0, (v - kPad) / kRow); i < m_words.size(); ++i) {
        const QRectF r(0, kPad + i * kRow - v, all.width(), kRow);
        if (r.top() > all.bottom()) break;
        if (m_picked.contains(m_words[i])) p.fillRect(r, QColor(kPicked));
        else if (i == m_hot) p.fillRect(r, QColor(0x38, 0x38, 0x38));
        theme::text(p, r.adjusted(14, 0, -14, 0), Qt::AlignLeft | Qt::AlignVCenter, m_words[i], inter(), QColor(kText), true);
    }
}

QStringList WordsPage::clean(const QStringList &words) {
    static const QRegularExpression spaces(QStringLiteral("[\\s,;]+"));
    QSet<QString> all;
    for (const QString &w : words) for (const QString &one : w.toLower().split(spaces, Qt::SkipEmptyParts)) if (one.size() <= 60) all << one;
    QStringList r(all.begin(), all.end());
    // По алфавиту, «ё» рядом с «е»
    std::sort(r.begin(), r.end(), [](const QString &a, const QString &b) { const int c = QString::localeAwareCompare(a, b); return c ? c < 0 : a < b; });
    return r;
}

QStringList WordsPage::words(const Settings &s) {
    QStringList r;
    for (const QJsonValue &v : s.value(QStringLiteral("dictionary")).toArray()) if (r.size() < kMax && !v.toString().isEmpty()) r << v.toString();
    return r;
}

WordsPage::WordsPage(const SettingsLinks &l, QWidget *parent) : QWidget(parent), m_l(l) {
    m_top = new Label(tx("set.dict.text"), 12.5, 400, kGray, this);
    m_new = new TextField(tx("set.dict.new"), this);
    m_new->setPlaceholderText(tx("set.dict.new"));
    m_new->installEventFilter(this);
    m_add = cardButton(tx("set.dict.add"), this);
    m_list = new WordList(this);
    m_count = new Label({}, 13, 400, kGray, this);
    m_remove = cardButton(tx("set.dict.remove"), this);
    connect(m_new, &QLineEdit::textChanged, this, [this](const QString &t) { m_add->setEnabled(!t.trimmed().isEmpty()); });
    connect(m_add, &QAbstractButton::clicked, this, [this] { add(); });
    connect(m_remove, &QAbstractButton::clicked, this, [this] { remove(); });
    m_list->onPick = [this] { m_remove->setEnabled(!m_list->picked().isEmpty()); };
    m_list->onDelete = [this] { remove(); };
    m_add->setEnabled(false);
    connect(&l.settings, &Settings::changed, this, [this](const QString &key) { if (key == QLatin1String("dictionary")) refresh(); });
    refresh();
}

void WordsPage::refresh() {
    const QStringList w = words(m_l.settings);
    m_list->set(w);
    m_count->setText(tx("set.dict.count").arg(w.size()));
}

void WordsPage::add() {
    const QStringList fresh = clean({m_new->text()});
    if (fresh.isEmpty()) return;
    QStringList now = words(m_l.settings);
    const QSet<QString> have(now.begin(), now.end());
    int room = kMax - int(now.size());
    bool full = false;
    for (const QString &w : fresh) {
        if (have.contains(w)) continue;
        if (room <= 0) { full = true; break; }
        now << w;
        --room;
    }
    if (full && m_l.tell) m_l.tell(core::MessageKind::Info, tx("set.dict.full"), tx("set.dict.full.text").arg(kMax));
    if (now.size() > have.size()) m_l.settings.set(QStringLiteral("dictionary"), QJsonArray::fromStringList(clean(now)));
    if (!full) { m_new->clear(); m_list->pick(fresh.last()); }  // повтор не добавляется, но видно, что слово уже есть
}

void WordsPage::remove() {
    const QStringList gone = m_list->picked();
    if (gone.isEmpty()) return;
    const QSet<QString> out(gone.begin(), gone.end());
    QStringList left;
    for (const QString &w : m_list->words()) if (!out.contains(w)) left << w;
    m_l.settings.set(QStringLiteral("dictionary"), QJsonArray::fromStringList(left));
}

bool WordsPage::eventFilter(QObject *o, QEvent *e) {
    if (o == m_new && e->type() == QEvent::KeyPress)
        if (const int k = static_cast<QKeyEvent *>(e)->key(); k == Qt::Key_Return || k == Qt::Key_Enter) { add(); return true; }
    return QWidget::eventFilter(o, e);
}

void WordsPage::resizeEvent(QResizeEvent *) {
    m_top->setGeometry(0, 0, width(), 18);
    const int a = m_add->sizeHint().width(), r = m_remove->sizeHint().width();
    m_new->setGeometry(0, 30, width() - a - 8, 28);
    m_add->setGeometry(width() - a, 30, a, 28);
    m_list->setGeometry(0, 68, width(), 392);
    m_count->setGeometry(0, 460, width() - r - 8, 44);
    m_remove->setGeometry(width() - r, 468, r, 28);
}
