#include "tasks.h"
#include "log.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>

using namespace theme;

namespace {
QString percentOf(double part) { return tx("task.percent").arg(core::percent(part)); }
QString timeWords(qint64 ms) {
    const core::TimeLeft t = core::roundLeft(ms);
    if (t.hours) return t.minutes ? tx("time.hm").arg(t.hours).arg(t.minutes) : tx("time.h").arg(t.hours);
    return t.minutes ? tx("time.m").arg(t.minutes) : tx("time.s").arg(t.seconds);
}
}  // namespace

qint64 Tasks::now() {
    static const QElapsedTimer t = [] { QElapsedTimer e; e.start(); return e; }();
    return t.elapsed();
}

Tasks::Tasks(QWidget *window, Settings &settings) : QObject(window), m_window(window), m_settings(settings) {
    m_timer.setInterval(100);
    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
}

Tasks::~Tasks() { finish(); }

void Tasks::finish() {
    stopAll();
    for (auto &[id, r] : m_runs) if (r.thread.joinable()) r.thread.join();
}

int Tasks::start(TaskSpec spec) {
    const int id = m_list.add(spec.group, spec.lane, spec.kind, now());
    Run &r = m_runs[id];
    r.spec = std::move(spec);
    r.since = now();
    if (!m_list.find(id)->waiting) launch(id);
    m_timer.start();
    emit changed();
    return id;
}

void Tasks::launch(int id) {
    Run &r = m_runs.at(id);
    core::note("task.start", {{"kind", core::Word::known(r.spec.kind)}, {"id", id}});
    r.thread = std::thread([this, id, work = r.spec.work, c = r.control] {
        if (!c->stopped()) work(*c);
        QMetaObject::invokeMethod(this, [this, id] { over(id); }, Qt::QueuedConnection);
    });
}

void Tasks::over(int id) {
    const auto at = m_runs.find(id);
    if (at == m_runs.end()) return;
    Run r = std::move(at->second);
    m_runs.erase(at);
    if (r.thread.joinable()) r.thread.join();
    const int next = m_list.finish(id, now());
    core::note("task.end", {{"kind", core::Word::known(r.spec.kind)}, {"id", id}, {"ms", now() - r.since}, {"stopped", int(r.control->stopped())}});
    if (r.window) r.window->finish();
    if (m_asked == id && m_question) m_question->close();
    if (next) { m_runs.at(next).since = now(); launch(next); }
    if (m_runs.empty()) m_timer.stop();
    const std::weak_ptr<bool> alive = m_alive;
    if (r.spec.done) r.spec.done(r.control->stopped());
    if (alive.expired()) return;
    emit changed();
    // Ждали конца этой задачи, чтобы закрыть проект
    for (auto i = m_after.begin(); i != m_after.end();) {
        i->first.removeAll(id);
        if (!i->first.isEmpty()) { ++i; continue; }
        const auto go = std::move(i->second);
        i = m_after.erase(i);
        QTimer::singleShot(0, this, go);
    }
}

void Tasks::tick() {
    const qint64 t = now();
    bool appeared = false;
    for (auto &[id, r] : m_runs) {
        double part;
        { std::lock_guard l(r.control->m_mutex); part = r.control->m_part; r.doing = r.control->m_doing; }
        if (!m_list.find(id)->waiting) m_list.progress(id, part, t);
        const bool strip = !hasStrip || hasStrip();                      // на стартовом экране полоски нет: ход виден только в окне
        if ((r.shown && (strip || r.window)) || t - r.since < kShowAfter) continue;
        appeared = appeared || !r.shown;
        r.shown = true;
        const bool small = strip && m_settings.value(QStringLiteral("tasksCollapsed")).toObject().value(QLatin1String(r.spec.kind)).toBool();
        // Поверх вопроса окно не лезет; ждущая очереди — тоже только в полоске
        if (r.spec.window && !small && !r.stopping && !m_list.find(id)->waiting && !QApplication::activeModalWidget()) {
            r.window = new TaskWindow(m_window, *this, id);
            r.window->setAttribute(Qt::WA_ShowWithoutActivating);     // открылось само: печатать не мешает
            r.window->openAt({(m_window->width() - r.window->body().width()) / 2, qMax(0, qRound(m_window->height() * 230 / 768.))}, false, false);
            r.window->setAttribute(Qt::WA_ShowWithoutActivating, false);
        }
    }
    for (auto &[id, r] : m_runs) if (r.window) r.window->refresh();
    if (appeared) emit changed();
    emit ticked();
}

void Tasks::stop(int id) {
    const auto at = m_runs.find(id);
    if (at == m_runs.end() || at->second.stopping) return;
    at->second.stopping = true;
    at->second.control->m_stop.request_stop();
    if (at->second.window) at->second.window->finish();  // окно уходит сразу, задача дописывает начатое сама
    if (!at->second.thread.joinable()) return QTimer::singleShot(0, this, [this, id] { over(id); });
    emit changed();
}

void Tasks::stopAll() {
    for (auto &[id, r] : m_runs) { r.stopping = true; r.control->m_stop.request_stop(); }
}

void Tasks::askStop(int id) {
    const auto at = m_runs.find(id);
    if (at == m_runs.end() || at->second.stopping) return;
    if (m_list.find(id)->waiting || now() - at->second.since < at->second.spec.askAfter) return stop(id);
    if (m_question) m_question->close();
    const TaskText &t = at->second.spec.text;
    const QString p = percentOf(part(id));
    m_question = new Question(m_window, t.stopTitle, t.stopText.contains(QLatin1String("%1")) ? t.stopText.arg(p) : t.stopText,
                              {{tx("task.stop"), [this, id](bool) { stop(id); }}, {tx("task.continue"), {}}});
    m_asked = id;
    m_question->ask();
}

bool Tasks::blocks(Leaving l) const { return std::any_of(m_runs.begin(), m_runs.end(), [&](const auto &r) { return stops(r.second, l); }); }

void Tasks::askBusy(Leaving l, std::function<void()> go) {
    QList<int> all;
    int first = 0;
    for (const core::Task *t : m_list.ordered()) {
        if (!stops(m_runs.at(t->id), l)) continue;
        all << t->id;
        if (!first) first = t->id;
    }
    if (all.isEmpty()) return go();
    if (m_question) m_question->close();
    const TaskText &t = m_runs.at(first).spec.text;
    const QString what = tx(l == Leaving::Close ? "busy.close" : l == Leaving::Quit ? "busy.quit" : "busy.other");
    m_question = new Question(m_window, t.busyTitle.arg(percentOf(part(first))), t.busyText.arg(what),
        {{tx(l == Leaving::Other ? "busy.break.open" : "busy.break"), [this, all, go](bool) {
            QList<int> left;
            for (const int id : all) if (m_runs.contains(id)) left << id;
            if (left.isEmpty()) return go();
            m_after.push_back({left, go});
            for (const int id : left) stop(id);
        }}, {tx("busy.continue"), {}}});
    m_asked = first;
    m_question->ask();
}

bool Tasks::busy() const {
    return m_list.any(core::TaskGroup::Render) || m_list.any(core::TaskGroup::Hand) || m_list.any(core::TaskGroup::Download);
}

void Tasks::openWindow(int id) {
    const auto at = m_runs.find(id);
    if (at == m_runs.end() || !at->second.spec.window || at->second.stopping) return;
    Run &r = at->second;
    QJsonObject o = m_settings.value(QStringLiteral("tasksCollapsed")).toObject();
    o.remove(QLatin1String(r.spec.kind));
    m_settings.set(QStringLiteral("tasksCollapsed"), o);
    r.shown = true;
    if (!r.window) {
        r.window = new TaskWindow(m_window, *this, id);
        r.window->openAt({(m_window->width() - r.window->body().width()) / 2, qMax(0, qRound(m_window->height() * 230 / 768.))}, false, false);
    } else r.window->raise(), r.window->activateWindow();
    emit changed();
}

void Tasks::collapse(int id) {
    const auto at = m_runs.find(id);
    if (at == m_runs.end() || !at->second.window || (hasStrip && !hasStrip())) return;
    QJsonObject o = m_settings.value(QStringLiteral("tasksCollapsed")).toObject();
    o.insert(QLatin1String(at->second.spec.kind), true);
    m_settings.set(QStringLiteral("tasksCollapsed"), o);
    at->second.window->finish();
    emit changed();
}

void Tasks::openList() {
    if (m_popup) { m_popup->close(); return; }
    if (m_runs.empty()) return;
    m_popup = new TaskPopup(m_window, *this);
    m_popup->place();
    m_popup->show();
}

QList<int> Tasks::inStrip() const {
    QList<int> r;
    for (const core::Task *t : m_list.ordered()) {
        const Run &x = m_runs.at(t->id);
        // Первую секунду ещё неизвестно, будет ли окно
        if (x.shown && !(x.window && x.window->isVisible())) r << t->id;
    }
    return r;
}

QString Tasks::name(int id) const { const auto r = m_runs.find(id); return r == m_runs.end() ? QString() : r->second.spec.text.name; }
QString Tasks::windowTitle(int id) const { const auto r = m_runs.find(id); return r == m_runs.end() || r->second.spec.text.window.isEmpty() ? name(id) : r->second.spec.text.window; }
QString Tasks::doing(int id) const { const auto r = m_runs.find(id); return r == m_runs.end() ? QString() : r->second.doing; }
QString Tasks::note(int id) const { const auto r = m_runs.find(id); return r == m_runs.end() ? QString() : r->second.spec.text.note; }
const TaskSpec *Tasks::spec(int id) const { const auto r = m_runs.find(id); return r == m_runs.end() ? nullptr : &r->second.spec; }
double Tasks::part(int id) const { const auto *t = m_list.find(id); return t ? t->part : -1; }
bool Tasks::waiting(int id) const { const auto *t = m_list.find(id); return t && t->waiting; }
bool Tasks::stopping(int id) const { const auto r = m_runs.find(id); return r != m_runs.end() && r->second.stopping; }
TaskWindow *Tasks::windowOf(int id) const { const auto r = m_runs.find(id); return r == m_runs.end() ? nullptr : r->second.window.data(); }

QString Tasks::state(int id) const {
    const core::Task *t = m_list.find(id);
    if (!t) return {};
    if (stopping(id)) return tx("task.stopping");
    if (t->waiting) return tx(t->lane == core::TaskLane::Gpu ? "task.wait.gpu" : "task.wait");
    if (t->part < 0) return doing(id);
    const qint64 left = t->left(now());
    return left < 0 ? percentOf(t->part) : tx("task.state").arg(percentOf(t->part), timeWords(left));
}
QString Tasks::line(int id) const {
    const QString s = state(id);
    return s.isEmpty() ? name(id) : tx("task.line").arg(name(id), waiting(id) || stopping(id) ? s.left(1).toLower() + s.mid(1) : s);
}
QString Tasks::leftText(int id) const {
    const core::Task *t = m_list.find(id);
    if (!t) return {};
    if (t->waiting) return tx(t->lane == core::TaskLane::Gpu ? "task.wait.gpu" : "task.wait");
    const qint64 left = t->left(now());
    return left < 0 ? QString() : tx("task.left").arg(timeWords(left));
}

// ---------------------------------------------------------------- окно хода

TaskWindow::TaskWindow(QWidget *owner, Tasks &tasks, int id) : Dialog(owner, tasks.windowTitle(id), 420), m_tasks(tasks), m_id(id) {
    m_min = addHeaderButton(QStringLiteral("min"), tx("window.min"));
    closeButton()->setAccessibleName(tx("task.stop"));
    closeButton()->setToolTip(tx("task.stop"));
    connect(m_min, &QAbstractButton::clicked, this, [this] { m_tasks.collapse(m_id); });
    m_percent = new Label({}, 26, 600, kText, this);
    m_left = new Label({}, 13, 400, kText, this);
    m_left->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_bar = new ProgressBar(-1, this);
    m_doing = new Label({}, 12.5, 400, kGray, this);
    m_doing->setElide(true);
    m_note = new Label(tasks.note(id), 13, 400, kGray, this);
    m_note->setWrap(1.45);
    m_stop = new Button(Button::Normal, tx("task.stop"), {}, this);
    m_stop->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_stop->setPadding(11, 11);
    connect(m_stop, &QAbstractButton::clicked, this, [this] { m_tasks.askStop(m_id); });
    if (const TaskSpec *s = tasks.spec(id); s && !s->check.isEmpty()) {
        m_check = new CheckBox(s->check, this);
        m_check->setChecked(*s->checked);
        connect(m_check, &QAbstractButton::clicked, this, [on = s->checked](bool v) { *on = v; });
    }
    refresh();
    arrange();
}

void TaskWindow::arrange() {
    // Лист WinTaskDl: 34 — проценты, 10, полоска 6, 9, строка 16, 12, пояснение, 18, кнопка, 18
    const QRect b = body();
    const int x = b.left() + 20, w = b.width() - 40;
    int y = b.top() + kHeader + 4;
    m_percent->setGeometry(x, y, 150, 34);
    m_left->setGeometry(x + 150, y + 13, w - 150, 17);  // по нижнему краю букв
    m_bar->setGeometry(x, y + 44, w, 6);
    m_doing->setGeometry(x, y + 59, w, 16);
    y += 75;
    if (!m_note->text().isEmpty()) {
        const int h = m_note->heightForWidth(w);
        m_note->setGeometry(x, y + 12, w, h);
        y += 12 + h;
    }
    if (m_check) {
        m_check->setGeometry(x, y + 10, m_check->sizeHint().width(), 26);
        y += 36;
    }
    y += 18;
    const int s = m_stop->sizeHint().width();
    m_stop->setGeometry(x + w - s, y, s, 28);
    setBodyHeight(y + 28 + 18 - b.top());
}

void TaskWindow::refresh() {
    m_min->setVisible(!m_tasks.hasStrip || m_tasks.hasStrip());
    const double p = m_tasks.part(m_id);
    m_percent->setText(p < 0 ? QStringLiteral("…") : percentOf(p));
    m_left->setText(m_tasks.leftText(m_id));
    m_bar->setValue(p);
    m_doing->setText(m_tasks.doing(m_id));
}

void TaskWindow::finish() { m_over = true; close(); }

void TaskWindow::closeEvent(QCloseEvent *e) {
    // Крестик и Alt+F4 — это «Остановить», а не «спрятать»
    if (!m_over && m_tasks.running(m_id)) { e->ignore(); m_tasks.askStop(m_id); return; }
    Dialog::closeEvent(e);
}

void TaskWindow::keyPressEvent(QKeyEvent *e) {
    const bool ctrl = e->modifiers() == Qt::ControlModifier;
    const char *c = e->key() == Qt::Key_Space && !e->modifiers() ? "play" : ctrl && e->key() == Qt::Key_Z ? "undo" : ctrl && e->key() == Qt::Key_Y ? "redo" : ctrl && e->key() == Qt::Key_S ? "save" : nullptr;
    if (e->key() == Qt::Key_Escape) m_tasks.collapse(m_id);
    else if (c && m_tasks.command) m_tasks.command(QString::fromLatin1(c));
    else Dialog::keyPressEvent(e);
}

// ---------------------------------------------------------------- список

namespace {
class RowBox : public QWidget {
public:
    using QWidget::QWidget;
    std::function<void()> run;

protected:
    void mousePressEvent(QMouseEvent *e) override { if (e->button() == Qt::LeftButton && run) run(); }
    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(0, 0, width(), 1, QColor(0x3a, 0x3a, 0x3a)); }
};
constexpr int kListWidth = 360;
}  // namespace

TaskPopup::TaskPopup(QWidget *window, Tasks &tasks) : Popup(window), m_window(window), m_tasks(tasks) {
    m_radius = 9;
    m_back = QColor(0x2a, 0x2a, 0x2a);
    setAttribute(Qt::WA_DeleteOnClose);
    auto *head = new Label(tx("tasks.title"), 13, 600, kText, this);
    head->setGeometry(kShadow + 14, kShadow, kListWidth - 28, 40);
    connect(&tasks, &Tasks::changed, this, [this] { rebuild(); });
    connect(&tasks, &Tasks::ticked, this, [this] { refresh(); });
    rebuild();
}

void TaskPopup::rebuild() {
    // Кнопка, по которой сейчас щёлкнули, удаляется чуть позже
    for (const Row &r : m_rows) { r.box->hide(); r.box->deleteLater(); }
    m_rows.clear();
    if (!m_tasks.list().size()) { close(); return; }
    int y = 40;
    for (const core::Task *t : m_tasks.list().ordered()) {
        const int id = t->id;
        auto *box = new RowBox(this);
        if (m_tasks.hasWindow(id)) box->setCursor(Qt::PointingHandCursor);
        if (m_tasks.hasWindow(id)) box->run = [this, id] { Tasks &a = m_tasks; close(); a.openWindow(id); };
        Row r{id, box, new Label(m_tasks.name(id), 13, 400, kText, box), new Label({}, 12.5, 400, kGray, box), nullptr, new Button(Button::Link, tx("task.stop"), {}, box)};
        r.name->setElide(true);
        r.state->setElide(true);
        r.stop->setPadding(0, 0);
        r.stop->setAccessibleName(tx("task.stop.named").arg(m_tasks.name(id)));
        const int s = r.stop->sizeHint().width();
        r.stop->setGeometry(kListWidth - 14 - s, 11, s, 28);
        r.name->setGeometry(14, 11, kListWidth - 28 - 10 - s, 28);
        connect(r.stop, &QAbstractButton::clicked, this, [this, id] { Tasks &a = m_tasks; if (!a.waiting(id)) close(); a.askStop(id); });
        int h = 39;
        if (!t->waiting) {
            r.bar = new ProgressBar(-1, box);
            r.bar->setGeometry(14, h, kListWidth - 28, 4);
            h += 10;
        }
        r.state->setGeometry(14, h, kListWidth - 28, 16);
        h += 16 + 12;
        box->setGeometry(kShadow, kShadow + y, kListWidth, h);
        box->setAttribute(Qt::WA_TransparentForMouseEvents, false);
        for (Label *l : {r.name, r.state}) l->setAttribute(Qt::WA_TransparentForMouseEvents);
        if (r.bar) r.bar->setAttribute(Qt::WA_TransparentForMouseEvents);
        box->show();
        y += h;
        m_rows << r;
    }
    setBodySize({kListWidth, y});
    refresh();
    place();
    update();
}

void TaskPopup::refresh() {
    for (const Row &r : m_rows) {
        r.state->setText(m_tasks.state(r.id));
        if (r.bar) r.bar->setValue(m_tasks.part(r.id));
        r.stop->setEnabled(!m_tasks.stopping(r.id));
    }
}

void TaskPopup::place() {
    const QPoint corner = m_window->mapToGlobal(QPoint(m_window->width() - 8, m_window->height() - 28));
    placeBody({corner.x() - body().width(), corner.y() - body().height()});
}

QList<Button *> TaskPopup::stopButtons() const { QList<Button *> l; for (const Row &r : m_rows) l << r.stop; return l; }
QList<QWidget *> TaskPopup::rows() const { QList<QWidget *> l; for (const Row &r : m_rows) l << r.box; return l; }

// ---------------------------------------------------------------- полоска

TaskStrip::TaskStrip(Tasks &tasks, QWidget *parent) : QWidget(parent), m_tasks(tasks) {
    m_text = new Label({}, 12, 400, kText, this);
    m_text->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_bar = new ProgressBar(-1, this);
    m_bar->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_side = new Button(Button::Link, {}, {}, this);
    m_side->setPadding(0, 0);
    m_side->setFontSize(12, 400);
    connect(m_side, &QAbstractButton::clicked, this, [this] {
        const QList<int> all = m_tasks.inStrip();
        if (m_many) m_tasks.openList();
        else if (!all.isEmpty()) m_tasks.askStop(all.first());
    });
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    hide();
}

void TaskStrip::refresh() {
    const QList<int> all = m_tasks.inStrip();
    if (all.isEmpty()) { m_need = 0; hide(); return; }
    m_many = all.size() > 1;
    m_barWidth = m_many ? 110 : 120;
    const QString t = m_tasks.line(all.first());
    m_text->setText(t);
    setAccessibleName(t);
    m_bar->setVisible(!m_tasks.waiting(all.first()));
    m_bar->setValue(m_tasks.part(all.first()));
    m_side->setText(m_many ? tx("task.more").arg(all.size() - 1) : tx("task.stop"));
    m_side->setEnabled(m_many || !m_tasks.stopping(all.first()));
    // Цифры разной ширины: чтобы полоска не дрожала, место только растёт
    const int text = m_text->sizeHint().width();
    m_need = qMax(text + 12 + m_barWidth + 12 + m_side->sizeHint().width(), qMin(m_need, text + 16 + 12 + m_barWidth + 12 + m_side->sizeHint().width()));
    show();
    resizeEvent(nullptr);
}

void TaskStrip::resizeEvent(QResizeEvent *) {
    const int s = m_side->sizeHint().width();
    m_side->setGeometry(width() - s, 0, s, height());
    m_bar->setGeometry(width() - s - 12 - m_barWidth, (height() - 4) / 2, m_barWidth, 4);
    const int right = m_bar->isHidden() ? width() - s - 12 : m_bar->x() - 12, w = qMin(m_text->sizeHint().width(), right);
    m_text->setGeometry(right - w, 0, w, height());
}

void TaskStrip::open() {
    const QList<int> all = m_tasks.inStrip();
    if (all.isEmpty()) return;
    m_tasks.openWindow(all.first());
    if (m_many || !m_tasks.windowOf(all.first())) m_tasks.openList();
}
void TaskStrip::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    if (m_many) m_tasks.openList();
    else open();
}
void TaskStrip::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space) { if (m_many) m_tasks.openList(); else open(); }
    else QWidget::keyPressEvent(e);
}
