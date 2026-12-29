#include "settingswindow.h"
#include "reframe.h"

using namespace theme;

namespace {
constexpr int kW = 920, kH = 640, kNav = 226, kLeft = kNav + 18, kRight = 20;
struct Size { int w, h; };
constexpr Size kSizes[] = {{1920, 1080}, {1280, 720}, {1080, 1920}, {1080, 1080}, {3840, 2160}};
struct Rate { const char *text; int num, den; };
constexpr Rate kRates[] = {{"15", 15, 1}, {"23,976", 24000, 1001}, {"24", 24, 1}, {"25", 25, 1}, {"29,97", 30000, 1001}, {"30", 30, 1},
                           {"48", 48, 1}, {"50", 50, 1}, {"59,94", 60000, 1001}, {"60", 60, 1}, {"100", 100, 1}, {"120", 120, 1}};

QStringList sizes() {
    QStringList l;
    for (const Size s : kSizes) l << QStringLiteral("%1×%2").arg(s.w).arg(s.h);
    return l << tx("size.own");
}
QStringList rates() { QStringList l; for (const Rate &r : kRates) l << QString::fromLatin1(r.text); return l; }

class NavRow : public Control {
public:
    NavRow(const QString &icon, const QString &text, QWidget *parent) : Control(parent), m_icon(icon) { setText(text); setCheckable(true); setAutoExclusive(true); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (dim()) p.setOpacity(kDisabled);
        if (isChecked()) round(p, rect(), 5, QColor(0x1f, 0x33, 0x54));
        else if (hot()) round(p, rect(), 5, QColor(0x33, 0x33, 0x33));
        drawIcon(p, m_icon, QRectF(10, 8, 16, 16), QColor(isChecked() ? kWhite : kGray));
        theme::text(p, QRectF(36, 0, width() - 40, height()), Qt::AlignLeft | Qt::AlignVCenter, text(), inter(13, isChecked() ? 600 : 400), QColor(isChecked() ? kWhite : kText), true);
        if (ring()) focusRing(p, QRectF(rect()).adjusted(3, 3, -3, -3), 4);
    }

private:
    QString m_icon;
};
}  // namespace

// Выбрано рукой: первое видео этого уже не поменяет
core::Project SettingsWindow::chosen(core::Project p, bool size) {
    core::ProjectSettings s = *p.settings();
    (size ? s.sized : s.rated) = true;
    p.put(s);
    return p;
}
int SettingsWindow::evenSide(double v) { const int n = qBound(16, int(v), 8192); return n - n % 2; }

SettingsWindow::SettingsWindow(QWidget *owner, Workspace &w, Library &library, Tasks &tasks, const QString &adapter, const SettingsLinks &links) : Dialog(owner, tx("settings.title"), kW), m_workspace(w) {
    const QPoint o = body().topLeft();
    const int high = qBound(545, owner->screen()->availableGeometry().height(), kH);       // при крупном масштабе экран ниже окна
    int y = kHeader;
    auto group = [&](const QString &t, int top) {
        auto *l = new Label(t, 12, 400, kGray, this);
        l->setGeometry(o.x() + 12 + 10, o.y() + y + top, kNav - 22, 16);
        y += top + 16 + 5 + 2;
    };
    auto row = [&](Section s, const char *icon, const QString &t) {
        auto *r = new NavRow(QString::fromLatin1(icon), t, this);
        r->setGeometry(o.x() + 12, o.y() + y, kNav - 12, 32);
        y += 34;
        m_row[s] = r;
    };
    group(tx("settings.program"), 2);
    row(General, "sliders", tx("settings.general"));
    row(Sound, "sound", tx("settings.sound"));
    row(Keys, "keyb", tx("settings.keys"));
    group(tx("settings.subs"), 16);
    row(Translate, "lang", tx("settings.translate"));
    row(Prompts, "chat", tx("settings.prompts"));
    row(Words, "dict", tx("settings.dictionary"));
    group(tx("settings.computer"), 16);
    row(Models, "chip", tx("settings.models"));
    row(Disk, "disk", tx("settings.disk"));
    group(tx("settings.project"), 16);
    row(Frame, "frame", tx("settings.frame"));
    m_row[Frame]->setChecked(true);
    y = high - 14 - 32;
    row(Help, "help", tx("settings.help"));
    m_help = new HelpPage(this);
    m_page[Help] = m_help;

    // Прокрутка идёт до правого и нижнего края окна
    const QRect wide(o.x() + kLeft, o.y() + kHeader, kW - kLeft - 1, high - kHeader - 1), plain(wide.topLeft(), QSize(kW - kLeft - kRight, high - kHeader));
    m_help->setGeometry(plain);
    m_help->hide();
    const auto make = [this, &library, &tasks, adapter, links](Section s) -> QWidget * {
        switch (s) {
        case Models: return new ModelsPage(library, tasks, adapter, this);
        case Disk: return new DiskPage(library, this);
        case General: return new GeneralPage(links, this);
        case Sound: return new SoundPage(links, this);
        case Keys: return new KeysPage(links, this);
        case Translate: return new TranslatePage(links, this);
        case Prompts: return new PromptsPage(links, this);
        case Words: return new WordsPage(links, this);
        default: return nullptr;
        }
    };
    for (int i = 0; i < kSections; ++i)
        connect(m_row[i], &QAbstractButton::toggled, this, [this, make, wide, plain, s = Section(i)](bool on) {
            if (on) m_section = s;
            if (on && !m_page[s] && (m_page[s] = make(s))) m_page[s]->setGeometry(s == Prompts || s == Words ? plain : wide);
            if (on && s == General && onGeneral) onGeneral(general());
            if (m_page[s]) m_page[s]->setVisible(on);
            arrange();
        });

    m_file = new Label({}, 12.5, 400, kGray, this);
    m_file->setElide(true);
    m_note = new Label(tx("settings.frame.note"), 12.5, 400, kGray, this);
    m_size = new ComboBox(tx("frame.size"), sizes(), 0, this);
    m_fps = new ComboBox(tx("frame.rate"), rates(), 5, this);
    for (ComboBox *b : {m_size, m_fps}) b->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_w = new NumberField(tx("frame.width"), 1920, 16, 8192, 0, this);
    m_h = new NumberField(tx("frame.height"), 1080, 16, 8192, 0, this);
    m_size->onChange = [this](int i) {
        m_custom = i == int(std::size(kSizes));
        if (m_custom) { refresh(); m_w->setFocus(Qt::OtherFocusReason); }
        else setFrame(kSizes[i].w, kSizes[i].h);
    };
    m_fps->onChange = [this](int i) { m_workspace.editWhole(chosen(core::withFps(m_workspace.whole(), kRates[i].num, kRates[i].den), false), tx("step.fps")); };
    m_w->onChange = [this](double v) { setFrame(evenSide(v), m_workspace.whole().settings()->height); };
    m_h->onChange = [this](double v) { setFrame(m_workspace.whole().settings()->width, evenSide(v)); };
    connect(&w, &Workspace::changed, this, [this] { refresh(); });
    setBodyHeight(high);
    refresh();
}

void SettingsWindow::setFrame(int w, int h) {
    if (onFrame) return onFrame(w, h);
    m_workspace.editWhole(chosen(core::withFrame(m_workspace.whole(), w, h), true), tx("step.size"));
}

void SettingsWindow::refresh() {
    const auto s = m_workspace.whole().settings();
    int at = int(std::size(kSizes));
    for (int i = 0; i < int(std::size(kSizes)); ++i) if (kSizes[i].w == s->width && kSizes[i].h == s->height) at = i;
    if (at == int(std::size(kSizes))) m_custom = true;
    m_size->setCurrentQuiet(m_custom ? int(std::size(kSizes)) : at);
    for (int i = 0; i < int(std::size(kRates)); ++i) if (kRates[i].num * s->fpsDen == s->fpsNum * kRates[i].den) m_fps->setCurrentQuiet(i);
    // Поля показывают то, что в проекте; сами при этом правку не делают
    const auto w = std::exchange(m_w->onChange, {}), h = std::exchange(m_h->onChange, {});
    m_w->setValue(s->width);
    m_h->setValue(s->height);
    m_w->onChange = w;
    m_h->onChange = h;
    m_file->setText(m_workspace.name() + (m_workspace.session().file().empty() ? QString() : QStringLiteral(".lsub")));
    arrange();
}

void SettingsWindow::show(Section s) { m_row[s]->setChecked(true); }

void SettingsWindow::arrange() {
    const QPoint o = body().topLeft() + QPoint(kLeft, kHeader);
    const int w = kW - kLeft - kRight, own = m_custom ? 36 : 0;
    m_file->setGeometry(o.x(), o.y(), w, 18);
    m_size->setGeometry(o.x() + w - 14 - 170, o.y() + 30 + 8, 170, 28);
    m_w->setGeometry(o.x() + w - 14 - 170, o.y() + 30 + 44, 75, 28);
    m_h->setGeometry(o.x() + w - 14 - 75, o.y() + 30 + 44, 75, 28);
    const bool frame = m_row[Frame]->isChecked();
    for (QWidget *x : std::initializer_list<QWidget *>{m_file, m_size, m_fps, m_note}) x->setVisible(frame);
    m_w->setVisible(frame && m_custom);
    m_h->setVisible(frame && m_custom);
    m_fps->setGeometry(o.x() + w - 14 - 170, o.y() + 30 + 45 + own + 8, 170, 28);
    m_note->setGeometry(o.x(), o.y() + 30 + 89 + own + 16, w, 18);
    update();
}

void SettingsWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    if (!m_row[Frame]->isChecked()) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPoint o = body().topLeft() + QPoint(kLeft, kHeader);
    const int w = kW - kLeft - kRight, own = m_custom ? 36 : 0;
    round(p, QRectF(o.x(), o.y() + 30, w, 89 + own), 8, QColor(0x30, 0x30, 0x30));
    p.fillRect(QRectF(o.x(), o.y() + 30 + 44 + own, w, 1), QColor(0x3a, 0x3a, 0x3a));
    theme::text(p, QRectF(o.x() + 14, o.y() + 30, 300, 44), Qt::AlignLeft | Qt::AlignVCenter, tx("frame.size"), inter(), QColor(kText));
    theme::text(p, QRectF(o.x() + 14, o.y() + 30 + 45 + own, 300, 44), Qt::AlignLeft | Qt::AlignVCenter, tx("frame.rate"), inter(), QColor(kText));
    if (m_custom) theme::text(p, QRectF(m_w->geometry().right(), m_w->y(), 21, 28), Qt::AlignCenter, QStringLiteral("×"), inter(), QColor(kGray));
}
