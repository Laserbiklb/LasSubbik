#include "diskpages.h"
#include <QDateTime>
#include <QDir>
#include <QLocale>
#include <QScrollBar>

using namespace theme;

namespace {
constexpr int kLimits[] = {10, 20, 50, 100, 200};
QString day(qint64 ms) {
    const QDate d = QDateTime::fromMSecsSinceEpoch(ms).date(), now = QDate::currentDate();
    if (d == now) return tx("disk.today");
    if (d == now.addDays(-1)) return tx("disk.yesterday");
    return QLocale(QLocale::Russian).toString(d, d.year() == now.year() ? QStringLiteral("d MMMM") : QStringLiteral("d MMMM yyyy"));
}
const char *placeName(Library::Place p) { return p == Library::All ? "disk.home" : p == Library::Service ? "disk.service" : "disk.models"; }
void wait(QWidget *w, bool on) { w->setEnabled(!on); w->setToolTip(on ? tx("task.wait.end") : QString()); }
}  // namespace

ScrollPage::ScrollPage(QWidget *parent) : QScrollArea(parent), m_page(new CardPage(this)) {
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, QColor(0x27, 0x27, 0x27));
    setPalette(pal);
    setWidget(m_page);
    viewport()->setAutoFillBackground(false);  // скруглённый угол окна не закрашиваем
    m_page->setAutoFillBackground(false);
    setAutoFillBackground(false);
}

void ScrollPage::fit() {
    // Полоса прокрутки — в правом поле окна, карточки она не сужает
    const int w = width() - 19;
    m_page->resize(w, m_page->arrange(w));
}

// ---------------------------------------------------------------- модели

ModelsPage::ModelsPage(Library &library, Tasks &tasks, const QString &adapter, QWidget *parent) : ScrollPage(parent), m_lib(library), m_tasks(tasks), m_adapter(adapter) {
    connect(&library, &Library::changed, this, [this] { refresh(); });
    connect(&tasks, &Tasks::ticked, this, [this] { values(); });
    refresh();
    library.refresh();
}

QString ModelsPage::shape() const {
    QString s;
    for (int i = 0; i < int(m_lib.models().size()); ++i) s += QString::number(int(m_lib.item(i).state)) + (m_lib.taskOf(i) ? (m_tasks.stopping(m_lib.taskOf(i)) ? 's' : 'd') : '-');
    return s + (m_lib.nvidia ? 'n' : '-') + (m_tasks.busy() ? 'b' : '-') + (m_lib.moving() ? 'm' : '-') + QString::number(m_lib.modelsSize());
}

void ModelsPage::refresh() {
    const QString now = shape();
    if (now == m_shape) return values();
    m_shape = now;
    m_buttons.clear();
    m_at.clear();
    QList<CardPage::Card> cards;
    auto combo = [this](const QString &name, const QString &value) {
        auto *c = new ComboBox(name, {value}, 0, m_page);
        c->setFill(QColor(0x3d, 0x3d, 0x3d));
        c->setMaximumWidth(236);
        c->setNotReady();
        return c;
    };
    CardPage::Row on, power;
    on.text = tx("gpu.which");
    on.sub = tx("gpu.which.text");
    on.right = {combo(on.text, tx("gpu.auto").arg(m_adapter))};
    power.text = tx("gpu.power");
    power.sub = tx("gpu.power.text");
    power.right = {combo(power.text, tx("gpu.power.auto"))};
    cards << CardPage::Card{tx("gpu.title"), {}, {on, power}};
    cards << CardPage::Card{{}, tx("models.size").arg(m_lib.counted() ? sizeText(m_lib.modelsSize(), 2) : QStringLiteral("…")), {}};
    for (int i = 0; i < int(m_lib.models().size()); ++i) {
        const ModelInfo &m = m_lib.models()[size_t(i)];
        if (m.nvidia && !m_lib.nvidia && m_lib.item(i).state <= Library::State::Absent) continue;
        if (cards.last().title != tx(m.section)) cards << CardPage::Card{tx(m.section), {}, {}};
        CardPage::Row r;
        r.compact = true;
        r.text = m_lib.name(i);
        r.tech = m.tech;
        if (m.warn) r.warn = tx(m.warn);
        if (m.about) r.sub = tx(m.about);
        r.valueWidth = 64;
        const auto state = m_lib.item(i).state;
        const int task = m_lib.taskOf(i);
        const bool ready = state == Library::State::Ready;
        Button *b = cardButton(tx(task ? "task.stop" : ready ? "model.delete" : state == Library::State::Part ? "model.resume" : "model.download"), m_page);
        b->setFontSize(12.5, 400);
        b->setPadding(4, 4);
        b->setMaximumSize(88, 26);
        b->setAccessibleName(b->text() + QStringLiteral(": ") + r.text);
        if (ready && !task) { b->setFill(QColor(0x30, 0x30, 0x30)); b->setColor(QColor(kGray)); }
        if (m.files.empty()) b->setNotReady();
        else if (m_lib.moving() || (m.nvidia && ready && !task && m_tasks.busy())) wait(b, true);      // библиотеки могут быть заняты счётом
        else if (task) b->setEnabled(!m_tasks.stopping(task));
        else b->setEnabled(m_lib.counted());
        connect(b, &QAbstractButton::clicked, this, [this, i] {
            if (const int t = m_lib.taskOf(i)) m_tasks.askStop(t);
            else if (m_lib.item(i).state == Library::State::Ready) m_lib.askRemove(i);
            else m_lib.download({i});
        });
        r.right = {b};
        m_buttons.insert(i, b);
        m_at.insert(i, {int(cards.size()) - 1, int(cards.last().rows.size())});
        cards.last().rows << r;
    }
    m_page->set(std::move(cards));
    values();
    fit();
}

void ModelsPage::values() {
    for (auto i = m_at.begin(); i != m_at.end(); ++i) {
        const ModelInfo &m = m_lib.models()[size_t(i.key())];
        const int t = m_lib.taskOf(i.key());
        const double p = t && !m_tasks.waiting(t) ? m_tasks.part(t) : -1;
        const QString v = p >= 0 ? tx("task.percent").arg(core::percent(p)) : m.shown ? sizeText(m.shown) : QStringLiteral("…");
        if (m_page->cards()[i->first].rows[i->second].value != v) m_page->setValue(i->first, i->second, v);
    }
}

// ---------------------------------------------------------------- место на диске

DiskPage::DiskPage(Library &library, QWidget *parent) : ScrollPage(parent), m_lib(library) {
    for (const Library::Place p : {Library::All, Library::Service, Library::Models}) {
        m_choose[p] = cardButton(tx("disk.choose"), m_page);
        m_choose[p]->setAccessibleName(tx("disk.choose") + QStringLiteral(" ") + tx(placeName(p)));
        connect(m_choose[p], &QAbstractButton::clicked, this, [this, p] { m_lib.choose(p); });
        m_page->pin(m_choose[p]);
        if (p == Library::All) continue;
        m_back[p] = new Button(Button::Tool, {}, QStringLiteral("undo"), m_page);
        m_back[p]->setMaximumSize(28, 28);
        m_back[p]->setFill(QColor(0x3d, 0x3d, 0x3d));
        m_back[p]->setAccessibleName(tx("disk.back") + QStringLiteral(": ") + tx(placeName(p)));
        connect(m_back[p], &QAbstractButton::clicked, this, [this, p] { m_lib.unite(p); });
        m_page->pin(m_back[p]);
    }
    QStringList l;
    for (const int n : kLimits) l << tx("size.gb").arg(n);
    m_limit = new ComboBox(tx("disk.limit"), l << tx("size.own"), 0, m_page);
    m_limit->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_limit->setMaximumWidth(110);
    m_custom = std::find(std::begin(kLimits), std::end(kLimits), library.limitGb()) == std::end(kLimits);
    m_own = new NumberField(tx("disk.limit.own"), library.limitGb(), Library::kLimitMin, 100000, 0, m_page);
    m_own->setMaximumWidth(110);
    m_limit->onChange = [this](int i) {
        m_custom = i == int(std::size(kLimits));
        if (!m_custom) m_lib.setLimitGb(kLimits[i]);
        refresh();
        if (m_custom) m_own->setFocus(Qt::OtherFocusReason);
    };
    m_own->onChange = [this](double v) { m_lib.setLimitGb(int(v)); };
    m_all = cardButton(tx("disk.clear.all"), m_page);
    m_fonts = cardButton(tx("disk.fonts"), m_page);
    m_everything = cardButton(tx("disk.everything"), m_page);
    connect(m_all, &QAbstractButton::clicked, this, [this] { m_lib.clearProjects(); });
    connect(m_fonts, &QAbstractButton::clicked, this, [this] { m_lib.askFonts(); });
    connect(m_everything, &QAbstractButton::clicked, this, [this] { m_lib.askEverything(); });
    m_page->setFooter({m_all}, {m_fonts, m_everything});
    for (QWidget *w : std::initializer_list<QWidget *>{m_limit, m_own}) m_page->pin(w);
    connect(&library, &Library::changed, this, [this] { refresh(); });
    refresh();
    library.refresh();
}

void DiskPage::refresh() {
    const bool busy = m_lib.locked();
    m_clear.clear();
    CardPage::Card folders{tx("disk.folders"), {}, {}}, used{};
    for (const Library::Place p : {Library::All, Library::Service, Library::Models}) {
        CardPage::Row r;
        r.text = tx(placeName(p));
        r.sub = p == Library::All || m_lib.apart(p) ? QDir::toNativeSeparators(m_lib.folder(p)) : tx("disk.together");
        r.error = m_lib.problem(p);
        if (p == Library::Models && m_lib.gone() && r.error.isEmpty()) r.error = tx("place.gone");
        r.right = {m_choose[p]};
        wait(m_choose[p], busy);
        if (p == Library::All) { if (!m_lib.moveAll) m_choose[p]->setEnabled(false); }
        else {
            m_back[p]->setVisible(m_lib.apart(p));
            wait(m_back[p], busy);
            if (!busy) m_back[p]->setToolTip(tx("disk.back"));
            if (m_lib.apart(p)) r.right.prepend(m_back[p]);
        }
        folders.rows << r;
    }
    CardPage::Row limit;
    limit.text = tx("disk.limit");
    limit.sub = tx("disk.limit.text");
    limit.right = {m_limit};
    int at = int(std::size(kLimits));
    if (!m_custom) for (int i = 0; i < int(std::size(kLimits)); ++i) if (kLimits[i] == m_lib.limitGb()) at = i;
    m_limit->setCurrentQuiet(at);
    if (m_lib.counted() && m_lib.freeOnService() < 10000000000ull) limit.error = tx("disk.low").arg(m_lib.folder(Library::Service).left(2));
    folders.rows << limit;
    m_own->setVisible(m_custom);
    if (m_custom) {
        CardPage::Row own;
        own.text = tx("disk.limit.own");
        own.right = {m_own};
        folders.rows << own;
    }
    quint64 total = 0;
    for (const core::CacheItem &i : m_lib.projects()) {
        CardPage::Row r;
        r.text = i.name.empty() ? tx("project.new") : QString::fromStdString(i.name);
        r.sub = day(i.opened);
        r.value = sizeText(i.size, 2);
        r.valueWidth = 70;
        Button *b = cardButton(tx("disk.clear"), m_page);
        b->setAccessibleName(tx("disk.clear") + QStringLiteral(": ") + r.text);
        connect(b, &QAbstractButton::clicked, this, [this, key = i.key] { m_lib.clearProject(key); });
        wait(b, busy);
        m_clear << b;
        r.right = {b};
        used.rows << r;
        total += i.size;
    }
    used.title = tx("disk.used").arg(m_lib.counted() ? sizeText(total, 2) : QStringLiteral("…"));
    m_page->set({folders, used});
    wait(m_all, busy);
    wait(m_fonts, busy);
    wait(m_everything, busy);
    if (!busy) {
        m_all->setEnabled(!m_lib.projects().empty());
        m_fonts->setEnabled(!m_lib.fonts().isEmpty());
        m_everything->setEnabled(m_lib.counted() && (total || m_lib.modelsSize()));
    }
    fit();
}
