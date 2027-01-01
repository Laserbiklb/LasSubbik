#include "mainwindow.h"
#include "montage.h"
#include "guide.h"
#include "timecode.h"
#include "computer.h"
#include "bench.h"
#include "burnwindow.h"
#include "reframe.h"
#include "cutout.h"
#include "options.h"
#include "app.h"
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QProcess>
#include <QStandardPaths>
#include <QFileDialog>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QMimeData>
#include <QSessionManager>
#include <QJsonArray>
#include <QJsonObject>
#include <QMouseEvent>
#include <QScreen>
#include <QWindow>
#include <cmath>
#include <dwmapi.h>
#include <shellapi.h>
#include <future>
#include <QLineEdit>

using namespace theme;

namespace {
QRect q(const core::Rect &r) { return {r.x, r.y, r.w, r.h}; }
const char *const kPanelKeys[] = {"left", "right", "preview", "timeline"};

// Место между панелями, когда и просмотр, и таймлайн в отдельных окнах
class EmptyPlace : public QWidget {
public:
    EmptyPlace(QWidget *parent, std::function<void()> back) : QWidget(parent) {
        m_text = new Label(tx("panels.away"), 13, 400, kGray, this);
        m_text->setAlignment(Qt::AlignCenter);
        m_button = new Button(Button::Normal, tx("view.panels.back"), {}, this);
        connect(m_button, &QAbstractButton::clicked, this, back);
    }

protected:
    void resizeEvent(QResizeEvent *) override {
        const int y = height() / 2 - 28;
        m_text->setGeometry(0, y, width(), 20);
        const QSize s = m_button->sizeHint();
        m_button->setGeometry((width() - s.width()) / 2, y + 30, s.width(), 28);
    }
    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(rect(), QColor(theme::kTop)); }

private:
    Label *m_text;
    Button *m_button;
};

class Splitter : public QWidget {
public:
    explicit Splitter(QWidget *p) : QWidget(p) { setCursor(Qt::SizeVerCursor); }

protected:
    void mousePressEvent(QMouseEvent *e) override { e->accept(); }      // меняют высоту: выделение ни при чём
};

// Жёлтая точка перед именем проекта: есть несохранённые правки
class Dot : public QWidget {
public:
    explicit Dot(QWidget *p) : QWidget(p) { setAttribute(Qt::WA_TransparentForMouseEvents); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xf0, 0xb4, 0x29));
        p.drawEllipse(QRectF(0, (height() - 10) / 2., 10, 10));
    }
};

// Проект среди брошенных файлов; остальное появится вместе с импортом
QString droppedProject(const QMimeData *m) {
    for (const QUrl &u : m->urls()) if (fileimport::kindOf(u.toLocalFile()) == fileimport::Kind::Project) return u.toLocalFile();
    return {};
}

// Полоска 48×6 у верхнего края панели. Отдельное окошко: просмотр рисует движок, поверх него
// обычный виджет не виден.
class Grip : public QWidget {
public:
    explicit Grip(QWidget *owner) : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::OpenHandCursor);
        setFixedSize(48, 6);
        setAccessibleName(tx("grip.hint"));
        setToolTip(tx("grip.hint"));
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), QColor(0, 0, 0, 1));  // прозрачные углы тоже ловят мышь
        round(p, QRectF(0, -4, 48, 10), 4, QColor(0x6b, 0x6b, 0x6b));
    }
};

// Полупрозрачная рамка: едет за мышью или показывает, куда вернётся панель
class Ghost : public QWidget {
public:
    explicit Ghost(QWidget *owner) : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::WindowTransparentForInput) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    void setTitle(const QString &t) { m_title = t; update(); }
    void setFree(bool on) { m_free = on; update(); }           // ни к чему не прицепится: станет отдельным окном

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        round(p, rect(), 6, m_free ? QColor(140, 140, 140, 41) : QColor(43, 111, 232, 41));
        innerLine(p, rect(), 6, 2, m_free ? QColor(0x8a, 0x8a, 0x8a) : QColor(kAccent));
        theme::text(p, QRectF(16, 11, width() - 32, 17), Qt::AlignLeft | Qt::AlignVCenter, m_title, inter(13, 600), QColor(kText), true);
    }

private:
    QString m_title;
    bool m_free = false;
};

// Затемнение прежнего места панели
class Shade : public QWidget {
public:
    explicit Shade(QWidget *owner) : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::WindowTransparentForInput) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
    }

protected:
    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(rect(), QColor(0, 0, 0, 115)); }
};

class FullHint : public QWidget {
public:
    FullHint(QWidget *owner, const QString &text)
        : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::WindowTransparentForInput), m_text(text) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        resize(int(std::ceil(textWidth(text, inter(14)))) + 36, 38);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        round(p, rect(), 8, QColor(27, 27, 27, 235));
        theme::text(p, rect(), Qt::AlignCenter, m_text, inter(14), QColor(kText));
    }

private:
    QString m_text;
};

// Внизу полного экрана: пуск, место в ролике, время. Видна, пока двигают мышь, и ещё 2 секунды; вместе с ней прячется и указатель
class FullBar : public QWidget {
public:
    FullBar(QWidget *owner, QWidget *video, Player &player, Commands &commands)
        : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::WindowDoesNotAcceptFocus), m_player(player), m_video(video) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        const QRect r = owner->screen()->geometry();
        resize(qMin(860, r.width() - 80), 44);
        move(r.center().x() - width() / 2, r.bottom() - height() - 24);
        m_play = new Button(Button::Tool, {}, QStringLiteral("play"), this);
        m_play->setAccessibleName(tx("play.play"));
        m_play->setFocusPolicy(Qt::NoFocus);
        m_play->setGeometry(10, 8, 28, 28);
        connect(m_play, &QAbstractButton::clicked, this, [&commands] { commands.trigger(QStringLiteral("play")); });
        m_seek = new Slider(tx("full.seek"), 0, 100000, this);
        m_seek->setFocusPolicy(Qt::NoFocus);
        m_time = new Label({}, 13, 500, kText, this);
        m_time->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_time->setGeometry(width() - 14 - 150, 8, 150, 28);
        m_seek->setGeometry(50, 8, width() - 50 - 14 - 150 - 8, 28);
        const auto place = [this](int v) { return std::int64_t(double(m_player.end()) * v / m_seek->maximum()); };
        connect(m_seek, &QSlider::sliderPressed, this, [this] { m_player.grabCursor(); });
        connect(m_seek, &QSlider::sliderMoved, this, [this, place](int v) { m_player.dragCursor(place(v), false); });
        connect(m_seek, &QSlider::sliderReleased, this, [this] { m_player.dropCursor(); });
        connect(&player, &Player::moved, this, [this] { if (isVisible()) refresh(); });
        connect(&player, &Player::stateChanged, this, [this] { refresh(); });
        // Мышь слушаем по месту указателя: над видео её забирает само видео
        m_at = QCursor::pos();
        m_still.start();
        m_watch.setInterval(80);
        connect(&m_watch, &QTimer::timeout, this, [this] {
            const QPoint now = QCursor::pos();
            if (now != std::exchange(m_at, now) || m_seek->isSliderDown() || geometry().contains(now)) wake();
            else if (m_still.elapsed() > 2000 && isVisible()) { hide(); m_video->setCursor(Qt::BlankCursor); }
        });
        m_watch.start();
        wake();
    }
    ~FullBar() override { if (m_video) m_video->unsetCursor(); }
    void tell(const QString &s) { m_say = s; m_said.start(); wake(); QTimer::singleShot(1100, this, [this] { refresh(); }); }
    Slider *seek() const { return m_seek; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        round(p, rect(), 10, QColor(20, 20, 20, 205));
    }

private:
    void wake() {
        m_still.start();
        if (isVisible()) return;
        m_video->unsetCursor();
        refresh();
        show();
    }
    void refresh() {
        m_play->setIconName(m_player.playing() ? QStringLiteral("pause") : QStringLiteral("play"));
        if (!m_seek->isSliderDown() && m_player.end() > 0) { const QSignalBlocker quiet(m_seek); m_seek->setValue(int(double(m_player.place()) / double(m_player.end()) * m_seek->maximum())); }
        const auto say = [](std::int64_t t) { return QString::fromStdString(core::formatTime(double(t) / double(core::kFlicks))); };
        const bool said = !m_say.isEmpty() && m_said.elapsed() < 1000;
        m_time->setText(said ? m_say : say(m_player.place()) + QStringLiteral(" / ") + say(m_player.end()));
    }
    Player &m_player;
    QPointer<QWidget> m_video;
    Button *m_play;
    Slider *m_seek;
    Label *m_time;
    QTimer m_watch;
    QElapsedTimer m_still, m_said;
    QPoint m_at;
    QString m_say;
};

QSize panelMinimum(Panel p) {
    switch (p) {
    case Panel::Left: case Panel::Right: return {240, 200};
    case Panel::Preview: return {320, core::kPreviewMin + PanelWindow::kCaption};
    default: return {600, core::kTimelineMin + PanelWindow::kCaption};
    }
}
}  // namespace

// ---------------------------------------------------------------- PanelWindow

PanelWindow::PanelWindow(QWidget *owner, QSize minimum) : FrameWindow(owner, kCaption), m_minimum(minimum) {
    setAcceptDrops(true);
    m_title = new Label({}, 12.5, 400, kText, this);
    m_title->setElide(true);
}

void PanelWindow::setTitle(const QString &t) { setWindowTitle(t); m_title->setText(t); }

void PanelWindow::setContent(QWidget *w) {
    m_content = w;
    w->setParent(this);
    w->setGeometry(0, captionHeight(), width(), height() - captionHeight());
    w->show();
}

void PanelWindow::takeContent() { m_content = nullptr; }
void PanelWindow::closeEvent(QCloseEvent *e) { e->ignore(); emit backRequested(); }

bool PanelWindow::event(QEvent *e) {
    switch (e->type()) {
    case QEvent::DragEnter: case QEvent::DragMove: case QEvent::DragLeave: case QEvent::Drop: {
        auto *w = static_cast<MainWindow *>(parentWidget());
        w->dropFrom = this;                    // точка в событии — от этого окна
        const bool r = QCoreApplication::sendEvent(w, e);
        w->dropFrom = nullptr;
        return r;
    }
    default: return FrameWindow::event(e);
    }
}

void PanelWindow::resizeEvent(QResizeEvent *e) {
    FrameWindow::resizeEvent(e);
    m_title->setGeometry(12, 0, qMax(0, width() - 12 - 132 - 8), captionHeight());
    if (m_content) m_content->setGeometry(0, captionHeight(), width(), height() - captionHeight());
}

void PanelWindow::paintEvent(QPaintEvent *) { QPainter(this).fillRect(rect(), QColor(theme::kTop)); }

// ---------------------------------------------------------------- MainWindow: устройство

MainWindow::MainWindow(engine::Engine &engine, Settings &settings, const QString &folder) : FrameWindow(nullptr, core::kTop), m_engine(engine), m_settings(settings), m_reports(folder), m_data(folder) {
    setWindowTitle(tx("app.name"));
    m_messages = new Messages(this);
    makeCommands();
    makeTop();
    m_left = new SidePanel(true, this);
    m_right = new SidePanel(false, this);
    m_preview = new EngineView(engine, engine::PreviewScene{}, this);
    m_timeline = new TimelinePanel(engine, m_commands, this);
    makePlayer();
    m_panel[0].widget = m_left;
    m_panel[1].widget = m_right;
    m_panel[2].widget = m_preview;
    m_panel[3].widget = m_timeline;
    m_empty = new EmptyPlace(this, [this] { resetPanels(); });
    m_hint = new HintBar(*m_messages, this);
    m_tasks = new Tasks(this, m_settings);
    m_tasks->hasStrip = [this] { return m_editing; };
    m_tasks->command = [this](const QString &c) { return m_commands.trigger(c); };
    m_strip = new TaskStrip(*m_tasks, m_hint);
    m_hint->setSide(m_strip, [this] { return m_strip->need(); });
    const auto strip = [this] { m_strip->refresh(); m_hint->arrange(); };
    connect(m_tasks, &Tasks::changed, this, strip);
    connect(m_tasks, &Tasks::ticked, this, strip);
    m_notifier = new Notifier(this);
    m_notifier->onClick = [this] { raiseFromOther(); };
    m_splitter = new Splitter(this);
    m_splitter->installEventFilter(this);
    for (QWidget *&w : m_sideSplit) { w = new Splitter(this); w->setCursor(Qt::SizeHorCursor); w->installEventFilter(this); w->hide(); }
    m_stackSplit = new Splitter(this);
    m_stackSplit->installEventFilter(this);
    m_stackSplit->hide();
    m_grip = new Grip(this);
    m_grip->installEventFilter(this);
    m_ghost = new Ghost(this);
    m_shade = new Shade(this);
    m_hint->setHint(tabHint(m_tab));

    m_watch.setInterval(50);
    connect(&m_watch, &QTimer::timeout, this, [this] { watchGrip(); });
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        if (s == Qt::ApplicationActive) m_watch.start();
        else { m_watch.stop(); if (!m_dragging) hideGrip(); }
    });
    connect(this, &FrameWindow::placeChanged, this, [this] { m_messages->place(); hideGrip(); savePlaces(); });

    m_keys.ours = [this](quintptr h) {
        using R = KeyFilter::Reach;
        if (h == quintptr(hwnd())) return R::All;
        for (const Slot &s : m_panel) if (s.window && h == quintptr(s.window->hwnd())) return R::All;
        if (m_history && h == quintptr(m_history->internalWinId())) return R::All;
        if (m_second && h == quintptr(m_second->internalWinId())) return R::All;
        if (m_people && h == quintptr(m_people->internalWinId())) return R::All;
        if (videoText() && h == quintptr(videoText()->window()->internalWinId())) return R::All;
        // Другие свои окна, что не мешают работать: отмена, повтор, сохранение и список клавиш
        for (QWidget *w : QApplication::topLevelWidgets()) if (auto *d = qobject_cast<Dialog *>(w); d && h == quintptr(d->internalWinId())) return d->isModal() || d->windowModality() != Qt::NonModal ? R::None : R::Few;
        return R::None;
    };
    m_keys.first = [this](const core::Key &k, bool repeat) {
        if (m_pencil && k.vk == VK_RETURN) return true;
        if (m_clean && cleanKey(k)) return true;
        if ((k.vk == VK_HOME || k.vk == VK_END) && !k.ctrl && !k.alt && m_cues && m_cues->hasFocus()) { m_cues->toEdge(k.vk == VK_END, k.shift); return true; }
        // В «Персонажах» выделены реплики, но удаляют здесь персонажа
        if (m_people && m_people->isActiveWindow() && !qobject_cast<QLineEdit *>(QApplication::focusWidget())) {
            if (!k.ctrl && !k.alt && (k.vk == VK_DELETE || k.vk == VK_BACK)) { if (!repeat) m_people->dropNow(); return true; }
            if (k.ctrl && !k.alt && k.vk == 'X') return true;
        }
        // Кнопка мыши ещё зажата: отмена, удаление и пробел подождут
        const bool pulling = m_ink || (m_shift && m_shift->on) || (m_markPress && m_markPress->on) || (m_mask && m_mask->on) || (m_press && m_press->drag) || (m_caption && (m_caption->drag || m_caption->shape));
        if (pulling && (k.vk == VK_SPACE || k.vk == VK_DELETE || k.vk == VK_BACK || (k.vk >= VK_LEFT && k.vk <= VK_DOWN) || (k.ctrl && (k.vk == 'Z' || k.vk == 'Y' || k.vk == 'X' || k.vk == 'V')))) return true;
        if (k.vk == VK_RETURN && !k.alt && !k.ctrl && !k.shift && forming() != Forming::None) { setForming({}, Forming::None); return true; }
        const QWidget *active = QApplication::activeWindow();
        const bool here = active == this || (m_second && active == m_second) || std::any_of(std::begin(m_panel), std::end(m_panel), [&](const Slot &s) { return s.window && active == s.window; });
        const bool held = here && m_heldOn && (!m_heldOn->first.empty() || (m_decor && m_tab == Tab::Decor && m_decor->what() == DecorTab::What::Mark)) && m_heldOn->first == m_timeline->picked() && m_heldOn->second == m_player->cursor() && !previewFull() && !(m_cues && m_cues->hasFocus());
        if ((!k.alt && !held) || k.ctrl || k.vk < VK_LEFT || k.vk > VK_DOWN) return false;
        const int by = k.shift ? 10 : 1;
        const int dx = k.vk == VK_LEFT ? -by : k.vk == VK_RIGHT ? by : 0, dy = k.vk == VK_UP ? -by : k.vk == VK_DOWN ? by : 0;
        return nudgeInk(dx, dy, repeat) || nudgeMask(dx, dy, repeat) || nudgeCaption(dx, dy, repeat) || nudgeClip(dx, dy, repeat) || nudgeMark(dx, dy, repeat);
    };
    m_keys.onModifier = [this] { if (m_tab != Tab::Sound) m_player->keysChanged(); };
    m_keys.onMenuKey = [this] { toggleMenu(); };
    m_keys.onEscape = [this] {
        if (m_second && m_second->isActiveWindow()) { setSecond(nullptr); return true; }
        if (m_dragging || m_pressed) { endDrag(true); return true; }
        if (cancelMouse()) return true;
        if (m_burn) { if (!dropBurnBox()) m_burn->close(); return true; }
        if (m_pencil) { setPencil(false); return true; }
        if (forming() != Forming::None) { setForming({}, Forming::None); return true; }
        if (m_voice && m_voice->active()) { m_voice->stop(); return true; }
        if (previewFull()) { setPreviewFull(false); return true; }
        return false;
    };
    qApp->installNativeEventFilter(&m_keys);
    loadPlaces();
    m_built = true;
    makeWorkspace(folder);
}

MainWindow::~MainWindow() {
    clearBuffer();
    qApp->removeNativeEventFilter(&m_keys);
    m_loading = true;
    m_originalStop.request_stop();
    m_tasks->finish();                        // рендер читает файлы через просмотр
    if (m_paints) m_paints->stop();
    while (*m_originalBusy) QThread::msleep(2);     // и эта проверка тоже
    m_frames.reset();
    m_smalls.reset();
    m_colorShot.reset();
    m_savers.clear();                         // недописанный кадр дописывается
    m_shots.reset();                          // читает файлы через просмотр
    delete m_player;                          // раньше просмотра и движка
}

void MainWindow::makePlayer() {
    m_player = new Player(m_preview, m_settings, this);
    ToolStrip *strip = m_timeline->strip();
    m_timeline->setPlayer(*m_player, m_settings);
    strip->onBadTime = [this] { m_messages->show(core::MessageKind::Info, tx("time.bad"), tx("time.bad.text")); };
    connect(m_player, &Player::pressed, this, [this] { m_timeline->setPicked({}); });
    m_timeline->onFind = [this] { lookForLost(false); };
    m_timeline->refuse = [this] { return m_workspace->refuse && m_workspace->refuse(); };
    Board::whose = [w = QPointer<MainWindow>(this)] { QString s; if (w && w->m_timeline) for (const core::Id &id : w->m_timeline->picked()) s += QString::fromStdString(id.text()); return s; };
    m_timeline->onEdit = [this](core::Project p, const QString &title, const QString &merge) {
        const bool past = core::stretchedPast(m_workspace->project(), p);
        if (m_workspace->edit(std::move(p), title, merge) && past) m_messages->show(core::MessageKind::Info, tx("split.stretched"));
    };
    m_timeline->onCopy = [this] {               // где записи лежат сейчас: проект могут закрыть раньше вставки
        clearBuffer();
        const core::fs::path buffer = core::fs::path(QDir::toNativeSeparators(m_data).toStdWString()) / L"buffer";
        const auto keep = [&](const std::string &path) {
            if (path.rfind(core::dataName(""), 0) != 0) return;
            // Проект могут закрыть без сохранения, и его папка исчезнет: держим вторую ссылку на файл
            core::fs::path file = core::realPath(path), kept = buffer / file.filename();
            std::error_code ec;
            core::fs::create_directories(buffer, ec);
            core::fs::create_hard_link(file, kept, ec);
            m_away[path] = {ec ? file : kept, m_workspace->session().dataFolder()};
        };
        const core::Project all = core::everythingOf(m_timeline->clipboard().part);
        m_timeline->clipboard().part.each<core::Media>([&](const core::Media &m) { keep(m.path); });
        all.each<core::Clip>([&](const core::Clip &c) { for (const core::EditStep &e : c.edits) if (!e.file.empty()) keep(e.file); });     // отделённые голос и фон
    };
    m_timeline->say = [this](const QString &title, const QString &text) { m_timelineSaid = m_messages->show(core::MessageKind::Info, title, text); };
    m_timeline->keyOf = [this](const char *id) { return m_commands.key(QString::fromLatin1(id)); };
    m_timeline->beforePaste = [this](core::Project part) { return ownRecordings(std::move(part)); };
    m_timeline->onMarkLane = [this] { setTab(Tab::Decor); if (m_decor) m_decor->choose(DecorTab::What::Mark); };
    m_timeline->onOpen = [this](core::Look l) {
        // Щелчок по клипу открывает его вкладку; «Профи» остаётся, кроме масок и звука
        if (l == core::Look::Mask) setTab(Tab::Clean);
        else if (l == core::Look::Voice || l == core::Look::Music || l == core::Look::Record) setTab(Tab::Sound);
        else if (l != core::Look::Video && l != core::Look::Compound ) setTab(l == core::Look::Subs ? Tab::Subs : Tab::Decor);
    };
    connect(m_player, &Player::storedChanged, this, [this] {
        std::vector<engine::TimelineScene::Stripe> s;
        for (const player::Span &x : m_player->stored()) s.push_back({double(x.from) / double(core::kFlicks), double(x.to) / double(core::kFlicks), x.ready});
        m_timeline->setStripes(std::move(s));
    });
    connect(m_player, &Player::badFile, this, [this](const QString &path, bool missing) {
        const QString name = QFileInfo(path).fileName();
        core::warn("media.bad", {{"missing", int(missing)}});
        if (missing) m_timeline->setLost(m_player->missing());
        m_messages->show(core::MessageKind::Error, tx(missing ? "recent.gone" : "media.bad").arg(name), tx("media.bad.text"),
                         missing ? QList<MessageAction>{{tx("missing.find"), [this] { lookForLost(false); }, {}}} : QList<MessageAction>{});
    });
    connect(m_player, &Player::memoryTight, this, [this] {
        core::warn("memory.less");
        m_messages->show(core::MessageKind::Info, tx("memory.less"), tx("memory.less.text"));
    });
    m_plugins = new PluginCatalog(core::fs::path(QDir::toNativeSeparators(m_data).toStdWString()), {}, this);
    connect(m_plugins, &PluginCatalog::finished, m_player, [this] { m_player->transport().mixer().plugs().retryLost(); });
    connect(m_player, &Player::plugTurned, this, [this](const core::Id &owner, int id, const std::shared_ptr<const core::PluginUse> &use) {
        // Правки с промежутком меньше секунды — один шаг
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - std::exchange(m_plugTurned, now) >= 1000) ++m_plugStep;
        m_voice->later([this, owner, id, use, step = m_plugStep] { m_workspace->edit(core::withPlugin(m_workspace->project(), owner, id, use), tx("step.sound"), QStringLiteral("plugin %1 %2 %3").arg(QString::fromStdString(owner.text())).arg(id).arg(step)); });
    });
    connect(m_player, &Player::plugState, this, [](const core::Id &, int, sound::PlugState s, const QString &why) {
        if (s != sound::PlugState::Loading && s != sound::PlugState::Ready) core::warn("plugin.off", {{"state", int(s)}, {"late", int(why == QLatin1String("time") || why == QLatin1String("slow"))}});
    });
    m_drop = new DropCover(this);
    pickFiles = [this] {
        // Первый раз — «Видео», дальше — папка, откуда брали в прошлый раз
        QString folder = m_settings.value(QStringLiteral("importFolder")).toString();
        if (folder.isEmpty() || !QFileInfo(folder).isDir()) folder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
        const QStringList r = QFileDialog::getOpenFileNames(this, tx("import.title"), folder, fileimport::filter());
        if (!r.isEmpty()) m_settings.set(QStringLiteral("importFolder"), QFileInfo(r[0]).path());
        return r;
    };
}

void MainWindow::clearBuffer() {
    m_away.clear();
    std::error_code ec;
    core::fs::remove_all(core::fs::path(QDir::toNativeSeparators(m_data).toStdWString()) / L"buffer", ec);
}

// Запись с микрофона лежит в папке данных своего проекта: вставляют в другой — нужна своя копия
core::Project MainWindow::ownRecordings(core::Project part) {
    std::vector<core::Media> away;
    part.each<core::Media>([&](const core::Media &m) { if (m_away.contains(m.path)) away.push_back(m); });
    const core::fs::path place = m_workspace->session().dataFolder();
    for (core::Media &m : away) {
        const auto &[from, home] = m_away[m.path];
        if (home == place || place.empty()) continue;
        std::error_code ec;
        const bool picture = m.type == int(core::MediaType::Image);      // слой Photoshop
        const core::fs::path folder = picture ? place / "images" : core::recordingsFolder(place);
        core::fs::create_directories(folder, ec);
        core::fs::path to = folder / from.filename();
        for (int i = 2; core::fs::exists(to, ec) && !core::fs::equivalent(to, from, ec); ++i) to = folder / (from.stem().wstring() + L" " + std::to_wstring(i) + from.extension().wstring());
        // На том же диске — вторая ссылка на тот же файл, мгновенно; на другом — копия
        if (!core::fs::exists(to, ec)) { core::fs::create_hard_link(from, to, ec); if (ec) core::fs::copy_file(from, to, ec); }
        if (ec) continue;
        m.path = core::dataName((picture ? "images/" : "audio/recordings/") + core::toUtf8(to.filename()));
        part.put(m);
    }
    // Имена у голоса и фона неповторимые: менять их не нужно
    if (!place.empty()) for (const auto &[path, where] : m_away) {
        if (!path.starts_with(core::splitFolder()) || where.second == place) continue;
        std::error_code ec;
        const core::fs::path to = place / "audio" / "separated" / core::fromUtf8(path.substr(core::splitFolder().size()));
        core::fs::create_directories(to.parent_path(), ec);
        if (core::fs::exists(to, ec)) continue;
        core::fs::create_hard_link(where.first, to, ec);
        if (ec) core::fs::copy_file(where.first, to, ec);
    }
    return part;
}

void MainWindow::makeCommands() {
    Commands &c = m_commands;
    // Без действия — функция ещё не готова: пункт серый
    const auto editing = [this] { return m_editing; };
    const auto filmed = [this] { return m_editing && !m_player->empty(); };
    const auto pointed = [this] {                              // есть чему двигаться: звук и запертое — нет
        if (!m_editing) return false;
        const core::Project &p = m_workspace->project();
        const auto open = [&](const core::Id &track) { const auto t = p.get<core::Track>(track); return t && !t->locked && t->type != int(core::TrackType::Audio); };
        for (const core::Id &id : m_timeline->picked()) {
            if (const auto c = p.get<core::Cue>(id); c && open(c->track)) return true;
            if (const auto m = p.get<core::Mask>(id); m && open(m->track)) return true;
            if (const auto c = p.get<core::Clip>(id); c && open(c->track)) return true;
        }
        return false;
    };
    c.add("new", tx("menu.new"), {}, [this] { m_workspace->leave([this] { showStart(); }); }).enabled = editing;
    c.add("open", tx("menu.open"), {"Ctrl+O"}, [this] { m_workspace->open(); });
    Command &recent = c.add("recent", tx("menu.recent"));
    recent.sub = [this] { return recentMenu(); };
    recent.enabled = [this] { return !m_workspace->recent().isEmpty(); };
    recent.subWidth = 260;
    c.add("import", tx("menu.import"), {"Ctrl+I"}, [this] { importFiles(pickFiles()); });
    c.add("subs.load", tx("menu.subs.load"), {}, [this] { loadSubs(pickSubs()); });
    c.add("subs.save", tx("subs.file.save"), {}, [this] { saveSubs(); }).enabled = [this] { return m_editing && m_workspace->project().table(core::Kind::Cue).size() > 0; };
    c.add("save", tx("menu.save"), {"Ctrl+S"}, [this] { m_workspace->save(); }).enabled = editing;
    c.add("save.as", tx("menu.save.as"), {"Ctrl+Shift+S"}, [this] { m_workspace->saveAs(); }).enabled = editing;
    c.add("collect", tx("menu.collect"), {}, [this] { collect(); }).enabled = [this] { return m_editing && m_workspace->whole().table(core::Kind::Media).size() > 0; };
    c.add("render", tx("menu.render"), {"Ctrl+M"}, [this] { openRender(); }).enabled = [this] { return m_editing && core::projectEnd(m_workspace->project()) > 0; };
    c.add("save.frame", tx("menu.save.frame"), {"Ctrl+Shift+E"}, [this] { saveFrame(); }).enabled = filmed;
    c.add("project.settings", tx("menu.project.settings"), {}, [this] { openSettings(SettingsWindow::Frame); });
    c.add("settings", tx("menu.settings"), {}, [this] { openSettings(); });
    c.add("quit", tx("menu.quit"), {}, [this] { quit(); });
    Command &undo = c.add("undo", tx("menu.undo"), {"Ctrl+Z"}, [this] { m_workspace->undo(); });
    undo.enabled = [this] { return m_workspace->session().doc.canUndo(); };
    undo.repeat = true;
    Command &redo = c.add("redo", tx("menu.redo"), {"Ctrl+Shift+Z", "Ctrl+Y"}, [this] { m_workspace->redo(); });
    redo.enabled = [this] { return m_workspace->session().doc.canRedo(); };
    redo.repeat = true;
    c.add("history", tx("menu.history"), {}, [this] { toggleHistory(); }).enabled = editing;
    const auto marked = [this] { return m_editing && !m_timeline->picked().empty(); };
    c.add("cut", tx("menu.cut"), {"Ctrl+X"}, [this] { m_timeline->cutMarked(); }).enabled = marked;
    c.add("copy", tx("menu.copy"), {"Ctrl+C"}, [this] { m_timeline->copyMarked(); }).enabled = marked;
    c.add("paste", tx("menu.paste"), {"Ctrl+V"}, [this] { m_timeline->paste(m_player->playing() ? m_player->place() : m_player->cursor()); }).enabled = [this] { return m_editing && m_timeline->canPaste(); };
    c.add("duplicate", tx("menu.duplicate"), {}, [this] { m_timeline->duplicateMarked(); }).enabled = marked;
    c.add("delete", tx("menu.delete"), {"Delete", "Backspace"}, [this] { m_timeline->eraseMarked(); }).enabled = [this, marked] { return marked() || (m_editing && (m_timeline->marker() || m_timeline->key().clip || m_timeline->join())); };
    c.add("select.all", tx("menu.select.all"), {"Ctrl+A"}, [this] { m_timeline->pickAll(); }).enabled = [this] { return m_editing && !m_player->empty(); };
    c.add("split", tx("menu.split"), {"Ctrl+B"}, [this] { m_timeline->cutAtCursor(); }).enabled = [this, filmed] {
        if (!filmed()) return false;
        core::Project q = m_workspace->project();
        return core::cutAt(q, m_timeline->picked(), m_player->playing() ? m_player->place() : m_player->cursor()) != core::Cut::Nothing;
    };
    c.add("compound", tx("menu.compound"), {"Alt+G"}, [this] { foldPicked(); }).enabled = marked;
    c.add("unpack", tx("menu.unpack"), {}, [this] { unpackCompounds({m_timeline->picked().begin(), m_timeline->picked().end()}); }).enabled = [this, marked] {
        if (!marked()) return false;
        const core::Project &p = m_workspace->project();
        for (const core::Id &id : m_timeline->picked()) if (const auto c = p.get<core::Clip>(id); c && core::isCompound(p, *c)) return true;
        return false;
    };
    c.add("full", tx("view.full"), {"F", "F11"}, [this] { setPreviewFull(!previewFull()); }).enabled = editing;
    Command &second = c.add("second.screen", tx("view.second"), {}, [this] { const auto all = otherScreens(); setSecond(m_second || all.isEmpty() ? nullptr : all.first()); });
    second.enabled = [this] { return m_editing && (m_second || !otherScreens().isEmpty()); };
    second.checked = [this] { return !m_second.isNull(); };
    c.add("panels", tx("view.panels")).sub = [this] { return m_commands.menu("panel.left panel.right panel.timeline panel.preview panel.history"); };
    c.add("arrange", tx("view.arrange")).sub = [this] { return arrangeMenu(); };
    c.get("arrange")->subWidth = 220;
    c.get("arrange")->enabled = editing;
    c.get("panels")->subWidth = 200;
    c.get("panels")->enabled = editing;
    c.add("panels.back", tx("view.panels.back"), {}, [this] { resetPanels(); }).enabled = editing;
    c.add("timeline.fit", tx("timeline.fit"), {"Shift+Z"}, [this] { m_timeline->fitAll(); }).enabled = [this] { return m_editing && !m_player->empty(); };
    Command &magnet = c.add("magnet", tx("tool.magnet"), {"S"}, [this] { m_settings.set(QStringLiteral("magnet"), !optionOn(m_settings, "magnet")); });
    magnet.enabled = editing;
    magnet.checked = [this] { return optionOn(m_settings, "magnet"); };
    auto panel = [&](const char *id, const QString &text, Panel p) {
        Command &a = c.add(QString::fromLatin1(id), text, {}, [this, p] { setPanelVisible(p, m_panel[int(p)].hidden); });
        a.checked = [this, p] { return !m_panel[int(p)].hidden; };
        a.enabled = [this] { return m_editing; };
    };
    panel("panel.left", tx("panel.left"), Panel::Left);
    panel("panel.right", tx("panel.right"), Panel::Right);
    panel("panel.timeline", tx("panel.timeline"), Panel::Timeline);
    panel("panel.preview", tx("panel.preview"), Panel::Preview);
    Command &steps = c.add("panel.history", tx("menu.history"), {}, [this] { toggleHistory(); });
    steps.checked = [this] { return !m_history.isNull(); };
    steps.enabled = editing;
    c.add("guide", tx("help.guide"), {}, [this] { openGuide(); });
    c.add("keys", tx("help.keys"), {"F1"}, [this] { openSettings(SettingsWindow::Keys); });
    c.add("news", tx("help.news"), {}, [this] { openNews(); });
    c.add("update", tx("help.update"), {}, [this] { m_updates->check(true); }).enabled = [this] { return m_updates->state() != Updates::State::Checking; };
    c.add("gpu.check", tx("help.gpu"), {}, [this] { tryCard(); }).enabled = [this] { return !m_tasks->busy() && !(m_voice && m_voice->active()); };
    c.add("computer", tx("help.computer"), {}, [this] { openComputer(); });
    c.add("report", tx("help.report"), {}, [this] { openReport(); });
    c.add("about", tx("help.about"), {}, [this] { openAbout(); });
    // Без пунктов в меню
    const auto watch = [this] { return m_editing && !m_player->empty(); };
    c.add("play", tx("play.play"), {"Space"}, [this] { m_player->toggle(false); }).enabled = watch;
    c.add("play.here", tx("play.here"), {"Enter"}, [this] { m_player->toggle(true); }).enabled = watch;
    c.add("frame.prev", tx("play.prev"), {"←"}, [this] { m_player->step(-1, m_commands.pressed); }).enabled = watch;
    c.add("frame.next", tx("play.next"), {"→"}, [this] { m_player->step(1, m_commands.pressed); }).enabled = watch;
    c.add("go.start", tx("play.start"), {"Home"}, [this] { m_player->go(0, false); }).enabled = watch;
    c.add("go.end", tx("play.end"), {"End"}, [this] { m_player->go(m_player->end(), true); }).enabled = watch;
    c.add("record", tx("sound.record"), {"Ctrl+R"}, [this] { m_voice->toggle(); }).enabled = [this] { return m_editing && m_voice && (m_voice->active() || m_voice->canStart()); };
    c.add("cursor", tx("tool.cursor"), {"V"}, [this] { setPencil(false); m_timeline->setTool(TimelinePanel::Tool::Cursor); }).enabled = editing;
    c.add("cut.tool", tx("tool.cut"), {"C"}, [this] { setPencil(false); m_timeline->setTool(TimelinePanel::Tool::Cut); }).enabled = filmed;
    c.add("pencil", tx("tool.pen"), {"P"}, [this] { setPencil(!m_pencil); }).enabled = [this, filmed] { return m_pencil || filmed(); };
    c.add("marker", tx("tool.marker"), {"M"}, [this] { m_timeline->markHere(); }).enabled = watch;
    c.add("range.in", tx("range.in"), {"I"}, [this] { m_timeline->setRange(true); }).enabled = [this, watch] { return watch() && !m_workspace->at(); };
    c.add("range.out", tx("range.out"), {"O"}, [this] { m_timeline->setRange(false); }).enabled = [this, watch] { return watch() && !m_workspace->at(); };
    c.add("range.clear", tx("range.clear"), {"Ctrl+Shift+X"}, [this] { m_timeline->clearRange(); }).enabled = [this] { return m_editing && core::hasRange(m_workspace->project()); };
    c.add("autokey", tx("tool.autokey"), {"R"}, [this] { setEach(!m_autokey); }).enabled = [this, pointed] { return m_autokey || pointed(); };
    c.add("key.add", tx("points.here"), {}, [this] { keyHere(); }).enabled = pointed;
    c.add("clip.mute", tx("clip.mute"), {}, [this] { m_timeline->muteMarked(); }).enabled = [this, marked] { return marked() && !m_timeline->soundsMarked().empty(); };
    c.map().load(settingsfile::keysFrom(m_settings.value("shortcuts").toObject()));
    c.apply();
    c.onKeys = [this] {
        const QJsonObject o = settingsfile::keysTo(m_commands.map());
        if (o.isEmpty()) m_settings.remove("shortcuts");
        else m_settings.set("shortcuts", o);
        Tooltips::setKey(m_undo, m_commands.key("undo"));
        Tooltips::setKey(m_redo, m_commands.key("redo"));
        m_timeline->strip()->updateKeys(m_commands);
        if (m_settingsWindow && m_settingsWindow->keys()) m_settingsWindow->keys()->refresh();
    };
}

void MainWindow::makeTop() {
    m_top = new QWidget(this);
    const QString names[] = {tx("menu.file"), tx("menu.edit"), tx("menu.view"), tx("menu.help")};
    for (int i = 0; i < 4; ++i) {
        m_menuButtons[i] = new Button(Button::Menu, names[i], {}, m_top);
        connect(m_menuButtons[i], &QAbstractButton::pressed, this, [this, i] { m_menuButtons[i]->setDown(false); openMenu(i); });
    }
    for (int i = 0; i < kTabs; ++i) {
        m_tabs[i] = new Button(Button::Tab, tabName(Tab(i)), {}, m_top);
        m_tabs[i]->setChecked(i == 0);
        m_tabs[i]->setCorners(i == 0, i == kTabs - 1);
        // Вкладка переключается на нажатии, а не на отпускании: так быстрее
        connect(m_tabs[i], &QAbstractButton::pressed, this, [this, i] { setTab(Tab(i)); });
        connect(m_tabs[i], &QAbstractButton::clicked, this, [this, i] { setTab(Tab(i)); });
    }
    m_project = new Label(tx("project.new"), 12.5, 400, kGray, m_top);
    m_project->setElide(true);
    auto tool = [&](const char *icon, const QString &name) {
        auto *b = new Button(Button::Tool, {}, QString::fromLatin1(icon), m_top);
        b->setAccessibleName(name);
        b->setToolTip(name);
        const QString id = QString::fromLatin1(icon);
        Tooltips::setKey(b, m_commands.key(id));
        connect(b, &QAbstractButton::clicked, this, [this, id] { m_commands.trigger(id); });
        return b;
    };
    m_undo = tool("undo", tx("menu.undo"));
    m_redo = tool("redo", tx("menu.redo"));
    m_dot = new Dot(m_top);
    m_plate = new TabPlate({m_tabs.begin(), m_tabs.end()}, m_top);
    m_render = new Button(Button::Primary, tx("top.render"), {}, m_top);
    m_render->setBright();
    m_top->lower();
}

void MainWindow::open() {
    showPlaced();
    m_loading = false;
    refreshPanels();
    for (int i = 0; i < kPanels; ++i)
        if (m_editing && m_panel[i].floating && !m_panel[i].hidden) m_panel[i].window->showPlaced(false);
    if (QGuiApplication::applicationState() == Qt::ApplicationActive) m_watch.start();
}

core::LayoutIn MainWindow::layoutIn() const {
    auto here = [&](int i) { return !m_panel[i].floating && !m_panel[i].hidden; };
    return {width(), height(), here(0), here(1), here(2), here(3), m_timelineHeight, m_arrangement};
}

std::optional<core::Docked> MainWindow::dockSpot(Panel p) const {
    if (p == Panel::Preview || isMinimized() || !m_editing) return {};
    const QPoint at = mapFromGlobal(QCursor::pos());
    return core::dockAt(layoutIn(), p == Panel::Left ? core::DockPart::List : p == Panel::Right ? core::DockPart::Look : core::DockPart::Timeline, at.x(), at.y());
}

void MainWindow::setArrangement(const core::Arrangement &a) {
    m_arrangement = a;
    refreshPanels();
    savePlaces();
}

QList<MenuItem> MainWindow::arrangeMenu() {
    QList<MenuItem> l;
    const auto item = [&](const char *text, bool on, std::function<void(core::Arrangement &)> f) {
        MenuItem m;
        m.text = tx(text);
        m.checked = on;
        m.run = [this, f] {
            // Готовое расположение ставит блоки в главное окно, даже если они были отдельно
            for (const Panel p : {Panel::Left, Panel::Right}) { m_panel[int(p)].hidden = false; dock(p); }
            core::Arrangement a = m_arrangement;
            f(a);
            setArrangement(a);
        };
        l << m;
    };
    const core::Arrangement &a = m_arrangement;
    item("arrange.usual", a.left == 0 && a.right == 1, [](core::Arrangement &x) { x.left = 0; x.right = 1; });
    item("arrange.right", a.left == 1 && a.right == 1, [](core::Arrangement &x) { x.left = x.right = 1; });
    item("arrange.left", a.left == 0 && a.right == 0, [](core::Arrangement &x) { x.left = x.right = 0; });
    l << MenuItem::separator();
    MenuItem top;
    top.text = tx("arrange.timeline");
    top.checked = a.timelineTop;
    top.run = [this] { core::Arrangement x = m_arrangement; x.timelineTop = !x.timelineTop; setArrangement(x); };
    l << top;
    return l;
}

void MainWindow::arrange() {
    if (!m_built) return;
    if (m_fullWindow == this) {
        m_preview->setGeometry(rect());
        return;
    }
    if (m_start) m_start->setVisible(!m_editing);
    for (QWidget *w : std::initializer_list<QWidget *>{m_project, m_undo, m_redo, m_render, m_plate, m_tabs[0], m_tabs[1], m_tabs[2], m_tabs[3]}) w->setVisible(m_editing);
    if (!m_editing) {
        for (const Slot &s : m_panel) if (!s.floating) s.widget->hide();
        for (QWidget *w : {m_empty, static_cast<QWidget *>(m_hint), m_splitter, m_sideSplit[0], m_sideSplit[1], m_stackSplit, m_dot}) w->hide();
        m_start->setGeometry(0, core::kTop, width(), height() - core::kTop);
        m_top->setGeometry(0, 0, width() - 132, core::kTop);
        m_top->show();
        int x = 6;
        for (Button *b : m_menuButtons) { b->setGeometry(x, 6, b->sizeHint().width(), 28); x += b->width(); }
        return;
    }
    const core::LayoutOut o = core::layout(layoutIn());
    const core::Rect r[] = {o.left, o.right, o.preview, o.timeline};
    for (int i = 0; i < kPanels; ++i) {
        if (m_panel[i].floating) continue;
        const bool on = !m_panel[i].hidden;
        // Просмотр — с полем вокруг: фон поля тот же, что вокруг кадра
        const QRect at = q(r[i]);
        const bool room = Panel(i) == Panel::Preview && at.width() > 60 && at.height() > 60;
        if (on) m_panel[i].widget->setGeometry(room ? at.adjusted(10, m_arrangement.timelineTop ? 8 : 0, -10, -8) : at);
        m_panel[i].widget->setVisible(on);
    }
    const bool empty = !layoutIn().preview && !layoutIn().timeline;
    m_empty->setGeometry(q(o.empty));
    m_empty->setVisible(empty);
    m_hint->setGeometry(q(o.hint));
    m_hint->show();
    // Границу держим на стороне таймлайна: там её не закроет окно просмотра
    m_splitter->setGeometry(o.splitter.x, m_arrangement.timelineTop ? o.timeline.y + o.timeline.h - 4 : o.timeline.y, o.splitter.w, 4);
    m_splitter->setVisible(layoutIn().preview && layoutIn().timeline);
    m_splitter->raise();
    for (int c = 0; c < 2; ++c) { m_sideSplit[c]->setGeometry(q(o.side[c])); m_sideSplit[c]->setVisible(o.side[c].w > 0); m_sideSplit[c]->raise(); }
    m_stackSplit->setGeometry(q(o.stack));
    m_stackSplit->setVisible(o.stack.w > 0);
    m_stackSplit->raise();

    m_top->setGeometry(0, 0, width() - 132, core::kTop);
    m_top->show();
    int x = 6;
    for (Button *b : m_menuButtons) { b->setGeometry(x, 6, b->sizeHint().width(), 28); x += b->width(); }
    const int menuEnd = x;
    x = m_top->width() - 6;
    auto left = [&](QWidget *w, int size, int gap) { x -= size; w->setGeometry(x, 6, size, 28); x -= gap; };
    left(m_render, m_render->sizeHint().width(), 8);
    left(m_redo, 28, 0);
    left(m_undo, 28, 8);
    int tabs = 0;
    const int count = kTabs;
    // Окно узкое — у вкладок остаются одни слова
    static constexpr const char *kIcons[] = {"sub", "mask", "frm", "sound"};
    const int want = qMin(m_project->sizeHint().width(), 160);  // имени проекта — тоже место
    for (const bool icons : {true, false}) {
        tabs = 0;
        for (int i = 0; i < count; ++i) { m_tabs[i]->setIconName(icons ? QString::fromLatin1(kIcons[i]) : QString()); tabs += m_tabs[i]->sizeHint().width(); }
        if (menuEnd + 8 + tabs + 10 + 14 + want <= x) break;
    }
    int t = (width() - tabs) / 2;
    // Имени проекта может не хватить места, а точке «не сохранено» — всегда: вкладки чуть сжимаются
    const int tight = qMax(0, (menuEnd + 8 + tabs + 10 + 14 - x + count - 1) / count);
    tabs -= tight * count;
    t = qMax(menuEnd + 8, qMin(t, x - 14 - tabs - 10 - want));
    const int room = x - 14 - 10 - (t + tabs);
    for (int i = 0; i < count; ++i) { Button *b = m_tabs[i]; b->setGeometry(t, 0, b->sizeHint().width() - tight, core::kTop); t += b->width(); }
    m_plate->setGeometry(m_tabs[0]->x(), 0, t - m_tabs[0]->x(), core::kTop);
    m_plate->update();
    const bool dirty = m_workspace && m_workspace->session().dirty();
    const int name = qMin(m_project->sizeHint().width(), qMax(0, room));
    m_project->setGeometry(x - name, 6, name, 28);
    m_dot->setGeometry(x - name - 14, 6, 10, 28);
    m_dot->setVisible(dirty);
}

void MainWindow::resizeEvent(QResizeEvent *e) {
    FrameWindow::resizeEvent(e);
    arrange();
}

void MainWindow::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), QColor(theme::kTop));
}

void MainWindow::setTab(Tab t) {
    for (int i = 0; i < kTabs; ++i) m_tabs[i]->setChecked(i == int(t));
    if (t == m_tab) return;
    if (m_cues) { m_cues->finish(true); finishText(true); }
    m_tab = t;
    m_left->setTab(t);
    m_right->setTab(t);
    m_timeline->strip()->setTab(t);
    m_timeline->heads()->setPlain(t == Tab::Sound);
    showVoice();
    if (m_take) stopTake();
    showClean();
    showPro();
    if (t == Tab::Sound && m_sound) m_sound->wake();
    if (t == Tab::Subs && m_look) m_look->timeMoved();          // пока смотрели другое, время ушло
    for (int i = 0; i < 2; ++i) if (m_panel[i].window) m_panel[i].window->setTitle(panelTitle(Panel(i)));
    arrange();
    if (!m_loading) m_settings.set("tab", int(t));
    motion::arrive(m_left);
    motion::arrive(m_right);
    offerGuide();
}

// ---------------------------------------------------------------- меню

Menu *MainWindow::buildMenu(int i) {
    static const char *const lists[] = {
        "new open recent | import subs.load | save save.as collect | render save.frame | project.settings settings | quit",
        "undo redo history | cut copy paste duplicate delete select.all | split compound unpack",
        "full second.screen | panels arrange panels.back | timeline.fit magnet",
        "guide keys | news update | gpu.check computer report | about"};
    static constexpr int widths[] = {270, 300, 290, 250};
    auto *m = new Menu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    QList<MenuItem> items = m_commands.menu(lists[i]);
    // Мониторов больше двух — подменю с их названиями
    if (otherScreens().size() > 1) for (MenuItem &x : items) if (x.text == tx("view.second")) x.sub = [this] { return secondMenu(); };
    for (MenuItem &x : items) if (x.text == tx("help.gpu") && !x.enabled) x.hint = tx("task.wait.end");
    m->set(items);
    m->setMinWidth(widths[i]);
    m->setChecks(i == 2);
    return m;
}

void MainWindow::openMenu(int i, bool select) {
    if (m_menu) {
        const bool same = m_menuIndex == i;
        m_menu->close();
        if (same) return;
    }
    Menu *m = buildMenu(i);
    m_menu = m;
    m_menuIndex = i;
    m_menuButtons[i]->setOpen(true);
    connect(m, &Menu::closed, this, [this, i, m] { m_menuButtons[i]->setOpen(false); if (m_menu == m) m_menu = nullptr; });
    m->onOutsideMove = [this](const QPoint &g) {
        for (int k = 0; k < 4; ++k)
            if (k != m_menuIndex && m_menuButtons[k]->rect().contains(m_menuButtons[k]->mapFromGlobal(g))) { openMenu(k); return; }
    };
    m->onSideKey = [this](int d) { openMenu((m_menuIndex + d + 4) % 4, true); };
    // Левый край меню — на 1 точку правее кнопки, как на листе; сверху 38
    m->popupAt(m_top->mapToGlobal(QPoint(m_menuButtons[i]->x() + (i ? 1 : 2), 38)));
    if (select) QApplication::sendEvent(m, std::make_unique<QKeyEvent>(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier).get());
}

void MainWindow::toggleMenu() {
    if (previewFull()) return;  // в полном экране строки меню нет
    if (m_menu) { m_menu->close(); return; }
    openMenu(0, true);
}

// ---------------------------------------------------------------- панели

QString MainWindow::panelTitle(Panel p) const {
    switch (p) {
    case Panel::Left: return tx("panel.title.left").arg(tabName(m_tab));
    case Panel::Right: return tx("panel.title.right").arg(tabName(m_tab));
    case Panel::Preview: return tx("panel.preview");
    default: return tx("panel.timeline");
    }
}

QRect MainWindow::home(Panel p) const {
    core::LayoutIn in = layoutIn();
    (p == Panel::Left ? in.left : p == Panel::Right ? in.right : p == Panel::Preview ? in.preview : in.timeline) = true;
    const core::LayoutOut o = core::layout(in);
    return q(p == Panel::Left ? o.left : p == Panel::Right ? o.right : p == Panel::Preview ? o.preview : o.timeline);
}

void MainWindow::detach(Panel p, const QRect &where) {
    Slot &s = m_panel[int(p)];
    if (s.floating) return;
    if (previewFull()) setPreviewFull(false);
    const QRect now(s.widget->mapToGlobal(QPoint()), s.widget->size());
    if (!s.window) {
        s.window = new PanelWindow(this, panelMinimum(p));
        connect(s.window, &PanelWindow::backRequested, this, [this, p] { QTimer::singleShot(0, this, [this, p] { dock(p); }); });
        connect(s.window, &FrameWindow::placeChanged, this, [this] { savePlaces(); });
        connect(s.window, &FrameWindow::moving, this, [this, p] { windowMoving(p); });
        connect(s.window, &FrameWindow::moveFinished, this, [this, p] { windowDropped(p); });
    }
    s.window->setTitle(panelTitle(p));
    s.floating = true;
    s.hidden = false;
    if (!m_loading) {
        // Точки → пиксели того экрана, где появится окно
        const QRect at = where.isValid() ? where : now;
        const QScreen *scr = QGuiApplication::screenAt(at.center());
        if (!scr) scr = screen();
        const double k = devicePixelRatioF();
        const QPoint o = scr->geometry().topLeft();
        MONITORINFO mi{sizeof mi};
        const HMONITOR mon = MonitorFromPoint({o.x() + 10, o.y() + 10}, MONITOR_DEFAULTTONEAREST);
        GetMonitorInfoW(mon, &mi);
        const double kk = scr == screen() ? k : scr->devicePixelRatio();
        RECT r{LONG(mi.rcMonitor.left + (at.x() - o.x()) * kk), LONG(mi.rcMonitor.top + (at.y() - o.y() - PanelWindow::kCaption) * kk), 0, 0};
        r.right = r.left + LONG(at.width() * kk);
        r.bottom = r.top + LONG((at.height() + PanelWindow::kCaption) * kk);
        // Рамка Windows невидима, но входит в размер окна
        s.window->winId();
        const UINT dpi = GetDpiForWindow(reinterpret_cast<HWND>(s.window->winId()));
        const int f = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        r.left -= f;
        r.right += f;
        r.bottom += f;
        r.top = std::max(r.top, mi.rcWork.top);
        s.place = {r, false, true};
    }
    s.window->setPlace(s.place);
    if (!m_loading) {
        s.window->setContent(s.widget);
        s.window->showPlaced();
        refreshPanels();
        savePlaces();
    } else
        s.window->setContent(s.widget);
}

void MainWindow::dock(Panel p) {
    Slot &s = m_panel[int(p)];
    if (!s.floating) return;
    if (previewFull()) setPreviewFull(false);
    s.place = s.window->place();
    s.floating = false;
    s.window->takeContent();
    s.widget->setParent(this);
    refreshPanels();
    s.window->hide();
    s.window->deleteLater();
    s.window = nullptr;
    savePlaces();
}

void MainWindow::setPanelVisible(Panel p, bool on) {
    Slot &s = m_panel[int(p)];
    if (s.hidden != on) return;
    if (previewFull()) setPreviewFull(false);
    s.hidden = !on;
    if (s.floating) {
        if (on) { s.window->setPlace(s.place); s.window->showPlaced(); }
        else { s.place = s.window->place(); s.window->hide(); }
    }
    refreshPanels();
    savePlaces();
}

void MainWindow::resetPanels() {
    m_timelineHeight = 0;
    m_arrangement = {};
    for (int i = 0; i < kPanels; ++i) { m_panel[i].hidden = false; dock(Panel(i)); }
    refreshPanels();
    savePlaces();
}

void MainWindow::refreshPanels() { arrange(); update(); }

// ---------------------------------------------------------------- полоска отрыва

int MainWindow::panelTopAt(const QPoint &g) const {
    const QWidget *under = QApplication::widgetAt(g);
    if (!under || (under->window() != this && under != m_grip)) return -1;
    for (int i = 0; i < kPanels; ++i) {
        const Slot &s = m_panel[i];
        if (s.floating || s.hidden) continue;
        const QPoint l = s.widget->mapFromGlobal(g);
        if (l.x() >= 0 && l.x() < s.widget->width() && l.y() >= 0 && l.y() < 6) return i;
    }
    return -1;
}

void MainWindow::watchGrip() {
    if (!m_editing) return hideGrip();
    if (m_pressed || m_dragging) return;
    // Не появляется, пока что-то тянут, в полном экране, при открытом меню и окне с вопросом
    if (previewFull() || QApplication::mouseButtons() != Qt::NoButton || QApplication::activePopupWidget() ||
        QApplication::activeModalWidget() || isMinimized())
        return hideGrip();
    const QPoint g = QCursor::pos();
    if (m_grip->isVisible() && QRect(m_grip->pos(), m_grip->size()).adjusted(-2, -2, 2, 2).contains(g)) return;
    const int over = panelTopAt(g);
    if (over < 0) return hideGrip();
    if (over != m_candidate) { hideGrip(); m_candidate = over; m_still.start(); return; }
    if (m_grip->isVisible() || m_still.elapsed() < 300) return;
    QWidget *w = m_panel[over].widget;
    const QPoint at = over == int(Panel::Timeline) ? m_timeline->strip()->gripPlace().topLeft() : QPoint((w->width() - 48) / 2, 0);
    m_gripPanel = over;
    m_grip->move(w->mapToGlobal(at));
    m_grip->show();
}

void MainWindow::hideGrip() {
    m_candidate = -1;
    if (m_grip && m_grip->isVisible()) { m_grip->hide(); Tooltips::hideNow(); }
}

void MainWindow::showGhost(const QRect &global, const QString &title, bool target) {
    static_cast<Ghost *>(m_ghost)->setTitle(title);
    m_ghost->setGeometry(global);
    if (!m_ghost->isVisible()) m_ghost->show();
    if (target) return;
    const QRect h = home(Panel(m_gripPanel));
    m_shade->setGeometry(QRect(mapToGlobal(h.topLeft()), h.size()));
    if (!m_shade->isVisible()) { m_shade->show(); m_ghost->raise(); }
}

void MainWindow::dragPanel(const QPoint &g) {
    if (!m_dragging) {
        if ((g - m_pressAt).manhattanLength() < 8) return;
        m_dragging = true;
        m_grip->setCursor(Qt::ClosedHandCursor);
        Tooltips::hideNow();
    }
    // Рамка держится за мышь тем же местом, за которое взяли панель
    const QRect h = home(Panel(m_gripPanel));
    m_docking = dockSpot(Panel(m_gripPanel));
    static_cast<Ghost *>(m_ghost)->setFree(!m_docking);
    if (m_docking) {                               // синим — куда встанет
        const QRect to = q(m_docking->place);
        return showGhost(QRect(mapToGlobal(to.topLeft()), to.size()), panelTitle(Panel(m_gripPanel)), false);
    }
    showGhost(QRect(mapToGlobal(h.topLeft()) + g - m_pressAt, h.size()), panelTitle(Panel(m_gripPanel)), false);
}

void MainWindow::endDrag(bool cancel) {
    const bool was = m_dragging;
    m_dragging = m_pressed = false;
    m_grip->releaseMouse();
    m_grip->setCursor(Qt::OpenHandCursor);
    const QRect at(m_ghost->pos(), m_ghost->size());
    m_ghost->hide();
    m_shade->hide();
    if (was || cancel) hideGrip();                 // просто щёлкнули — полоска ждёт второго щелчка
    const auto spot = std::exchange(m_docking, {});
    if (!was || cancel) return;
    const Panel p = Panel(m_gripPanel);
    if (spot) { if (!(spot->at == m_arrangement)) setArrangement(spot->at); return; }
    const QRect h = home(p);
    if (QRect(mapToGlobal(h.topLeft()), h.size()).contains(QCursor::pos())) return;  // отпустили над прежним местом
    detach(p, at);
}

void MainWindow::windowMoving(Panel p) {
    // Окно панели ведут за заголовок: над прежним местом оно подсвечивается синим
    const auto spot = dockSpot(p);
    const QRect h = spot ? q(spot->place) : home(p), global(mapToGlobal(h.topLeft()), h.size());
    const bool over = !isMinimized() && (spot || (p == Panel::Preview && global.contains(QCursor::pos())));
    const bool same = spot.has_value() == m_docking.has_value() && (!spot || spot->at == m_docking->at);
    m_docking = spot;
    static_cast<Ghost *>(m_ghost)->setFree(false);
    if (over == (m_target == int(p)) && same) return;
    m_target = over ? int(p) : -1;
    if (over) showGhost(global, panelTitle(p), true);
    else m_ghost->hide();
}

void MainWindow::windowDropped(Panel p) {
    if (m_target != int(p)) return;
    m_target = -1;
    m_ghost->hide();
    const auto spot = std::exchange(m_docking, {});
    QTimer::singleShot(0, this, [this, p, spot] { if (spot) m_arrangement = spot->at; dock(p); });
}

void MainWindow::timerEvent(QTimerEvent *e) { if (e->timerId() == m_textPlace.timerId()) { placeText(); placeFormBar(); } else FrameWindow::timerEvent(e); }

bool MainWindow::eventFilter(QObject *o, QEvent *e) {
    if (o == m_grip) {
        auto *m = static_cast<QMouseEvent *>(e);
        switch (e->type()) {
        case QEvent::MouseButtonPress:
            if (m->button() != Qt::LeftButton) break;
            m_pressed = true;
            m_pressAt = m->globalPosition().toPoint();
            m_grip->grabMouse();
            return true;
        case QEvent::MouseMove: if (m_pressed) dragPanel(m->globalPosition().toPoint()); return true;
        case QEvent::MouseButtonRelease: if (m_pressed) endDrag(false); return true;
        case QEvent::MouseButtonDblClick: {
            const Panel p = Panel(m_gripPanel);
            endDrag(true);
            // На второй монитор, если он есть, иначе рядом с мышью
            const QSize s = home(p).size();
            QPoint at = QCursor::pos() + QPoint(-24, 24);
            for (const QScreen *scr : QGuiApplication::screens())
                if (scr != screen()) { const QRect a = scr->availableGeometry(); at = a.center() - QPoint(s.width() / 2, s.height() / 2); break; }
            detach(p, QRect(at, s));
            return true;
        }
        default: break;
        }
    }
    if (o == m_splitter && (e->type() == QEvent::MouseMove || e->type() == QEvent::MouseButtonDblClick)) {
        auto *m = static_cast<QMouseEvent *>(e);
        // Двойной щелчок возвращает обычную высоту
        const int at = mapFromGlobal(m->globalPosition().toPoint()).y();
        m_timelineHeight = e->type() == QEvent::MouseButtonDblClick ? 0 : m_arrangement.timelineTop ? at - core::kTop : height() - core::kHint - at;
        if (m_timelineHeight) m_timelineHeight = qBound(core::kTimelineMin, m_timelineHeight, height());
        arrange();
        savePlaces();
        return true;
    }
    if ((o == m_sideSplit[0] || o == m_sideSplit[1] || o == m_stackSplit) && (e->type() == QEvent::MouseMove || e->type() == QEvent::MouseButtonDblClick)) {
        auto *m = static_cast<QMouseEvent *>(e);
        const bool usual = e->type() == QEvent::MouseButtonDblClick;           // двойной щелчок — обычный размер
        if (!usual && !(m->buttons() & Qt::LeftButton)) return true;
        const QPoint at = mapFromGlobal(m->globalPosition().toPoint());
        if (o == m_stackSplit) {
            const core::LayoutOut now = core::layout(layoutIn());
            const int from = std::min(now.left.y, now.right.y), all = now.left.h + now.right.h;
            m_arrangement.share = usual || all <= 0 ? .5 : qBound(.05, double(at.y() - from) / all, .95);
        } else {
            const int c = o == m_sideSplit[1];
            const int most = qMax(core::kSideMin, qMin(core::kSideMost, width() - core::kMiddleMin - m_sideSplit[1 - c]->isVisible() * core::sideWidth(width())));
            m_arrangement.wide[c] = usual ? 0 : qBound(core::kSideMin, c ? width() - at.x() : at.x(), most);
        }
        arrange();
        savePlaces();
        return true;
    }
    return FrameWindow::eventFilter(o, e);
}

// ---------------------------------------------------------------- полный экран

void MainWindow::fullWheel(double turn) {
    Slider *v = m_timeline->strip()->volume();
    v->setValue(qBound(0, v->value() + qRound(turn * 5), 100));
    if (m_fullBar) static_cast<FullBar *>(m_fullBar.data())->tell(tx("full.volume").arg(v->value()));
}

void MainWindow::setPreviewFull(bool on) {
    if (on == previewFull()) return;
    Slot &s = m_panel[int(Panel::Preview)];
    if (on) {
        if (s.hidden) { m_fullTemp = true; s.hidden = false; if (s.floating) s.window->showPlaced(); }
        hideGrip();
        m_fullWindow = s.floating ? static_cast<FrameWindow *>(s.window) : this;
        m_player->setRounded(false);
        if (m_fullWindow == this) {
            for (QWidget *w : {static_cast<QWidget *>(m_left), static_cast<QWidget *>(m_right), static_cast<QWidget *>(m_timeline), m_empty, m_splitter, m_sideSplit[0], m_sideSplit[1], m_stackSplit, static_cast<QWidget *>(m_hint), m_top})
                if (w->parentWidget() == this) w->hide();
            m_preview->show();
            m_preview->raise();
        }
        m_fullWindow->setFullScreen(true);
        showGrips(m_workspace->project());                 // рамки и ручки — долой
        // «Esc или F — выйти, пробел — пуск» сверху по центру на 2,5 с, с нынешними клавишами
        delete m_fullHint;
        if (m_player->empty()) return;
        m_fullHint = new FullHint(m_fullWindow, tx("full.hint").arg(m_commands.key("full"), m_commands.key("play").toLower()));
        // Qt узнаёт новый размер окна чуть позже, поэтому считаем от экрана
        const QRect r = m_fullWindow->screen()->geometry();
        m_fullHint->move(r.center().x() - m_fullHint->width() / 2, r.y() + 34);
        m_fullHint->show();
        QTimer::singleShot(2500, m_fullHint, [this] { m_fullHint->hide(); });
        m_fullBar = new FullBar(m_fullWindow, m_preview, *m_player, m_commands);
        return;
    }
    delete m_fullHint;
    delete m_fullBar;
    FrameWindow *w = m_fullWindow;
    m_fullWindow = nullptr;
    m_player->setRounded(true);
    m_captionOver = {};                        // мышь сама не двигалась: рамка надписи под ней не нужна
    setUpdatesEnabled(false);
    w->setFullScreen(false);
    if (m_fullTemp) { m_fullTemp = false; s.hidden = true; if (s.floating) s.window->hide(); }
    arrange();
    setUpdatesEnabled(true);
    m_preview->refresh();
    showPro();                                 // на весь экран панели времени не видели
    if (m_look) m_look->timeMoved();
}

// ---------------------------------------------------------------- память и закрытие

namespace {
QJsonObject toJson(const FrameWindow::Place &p) {
    return {{"x", int(p.normal.left)}, {"y", int(p.normal.top)}, {"w", int(p.normal.right - p.normal.left)}, {"h", int(p.normal.bottom - p.normal.top)}, {"max", p.maximized}};
}
FrameWindow::Place fromJson(const QJsonObject &o) {
    FrameWindow::Place p;
    const int w = o["w"].toInt(), h = o["h"].toInt();
    if (w < 50 || h < 50) return p;
    p.normal = {o["x"].toInt(), o["y"].toInt(), o["x"].toInt() + w, o["y"].toInt() + h};
    p.maximized = o["max"].toBool();
    p.valid = true;
    return p;
}
}  // namespace

void MainWindow::savePlaces() {
    if (m_loading || previewFull() || !isVisible() || m_quit) return;
    m_settings.set("window", toJson(place()));
    m_settings.set("timelineHeight", m_timelineHeight);
    QJsonObject all;
    for (int i = 0; i < kPanels; ++i) {
        Slot &s = m_panel[i];
        if (s.floating && !s.hidden && s.window) s.place = s.window->place();
        QJsonObject o = s.place.valid ? toJson(s.place) : QJsonObject();
        o["floating"] = s.floating;
        o["hidden"] = s.hidden;
        all[QLatin1String(kPanelKeys[i])] = o;
    }
    const core::Arrangement &a = m_arrangement;
    all[QStringLiteral("arrange")] = QJsonObject{{"left", a.left}, {"right", a.right}, {"below", a.leftBelow}, {"top", a.timelineTop}, {"wide0", a.wide[0]}, {"wide1", a.wide[1]}, {"share", a.share}};
    m_settings.set("panels", all);
}

void MainWindow::loadPlaces() {
    Place p = fromJson(m_settings.value("window").toObject());
    if (!p.valid) p.maximized = true;  // в первый раз — на весь экран
    setPlace(p);
    m_timelineHeight = m_settings.value("timelineHeight").toInt();
    loadPanels(m_settings.value("panels").toObject());
    setTab(Tab(qBound(0, m_settings.value("tab").toInt(), kTabs - 1)));
}

void MainWindow::loadPanels(const QJsonObject &all) {
    const QJsonObject x = all[QStringLiteral("arrange")].toObject();
    core::Arrangement a;
    a.left = qBound(0, x["left"].toInt(0), 1);
    a.right = qBound(0, x["right"].toInt(1), 1);
    a.leftBelow = x["below"].toBool();
    a.timelineTop = x["top"].toBool();
    a.wide[0] = qBound(0, x["wide0"].toInt(), core::kSideMost);
    a.wide[1] = qBound(0, x["wide1"].toInt(), core::kSideMost);
    a.share = qBound(.05, x["share"].toDouble(.5), .95);
    m_arrangement = a;
    for (int i = 0; i < kPanels; ++i) {
        const QJsonObject o = all[QLatin1String(kPanelKeys[i])].toObject();
        Slot &s = m_panel[i];
        s.place = fromJson(o);
        // Монитора, где стояла панель, нет — она в главном окне
        if (o["floating"].toBool() && s.place.valid && MonitorFromRect(&s.place.normal, MONITOR_DEFAULTTONULL)) detach(Panel(i));
        s.hidden = o["hidden"].toBool();
    }
}

// Настройку поменяли в окне или взяли из файла — действует сразу
void MainWindow::settingChanged(const QString &key) {
    if (key.isEmpty() || key == u"motion") motion::set(optionOn(m_settings, "motion"));
    if (key.isEmpty() || key == u"magnet") m_timeline->strip()->setMagnet(optionOn(m_settings, "magnet"));
    if (key.isEmpty() || key == u"timeInFrames") m_timeline->strip()->setFrames(optionOn(m_settings, "timeInFrames"));
    if (key == u"timeInFrames" || key == u"paceTogether") showPro();
    if (key.isEmpty() || key == u"timeInFrames" || key == u"showOriginal" || key == u"motion") { m_cuesAgain = true; showSubs(); }
    if (key.isEmpty() || key == u"messageSpot") {
        const QString s = option(m_settings, "messageSpot").toString();
        for (int i = 0; i < int(std::size(kMessageSpots)); ++i) if (s == QLatin1String(kMessageSpots[i])) m_messages->setSpot(Messages::Spot(i));
    }
    if (key.isEmpty() || key == u"audioOut") m_player->transport().setDevice(m_settings.value("audioOut").toObject()["id"].toString().toStdWString());
    if (key.isEmpty() || key == u"quality") m_player->setQuality(option(m_settings, "quality").toString());
    if (key.isEmpty() || key == u"volume") m_timeline->strip()->setVolume(option(m_settings, "volume").toInt());
    if ((key.isEmpty() || key == u"guideFirst") && m_settingsWindow) m_settingsWindow->help()->setGuideFirst(optionOn(m_settings, "guideFirst"));
    if (key == u"undoSteps") m_workspace->undoLimitChanged();
    if (key.isEmpty() || key == u"autosave") m_workspace->autosaveChanged();
    if (key == u"serviceLimit") { m_library->refresh(); m_player->setStoreLimit(storeLimit()); }
    if (key.isEmpty() || key == u"updateAuto") {
        const bool on = optionOn(m_settings, "updateAuto");
        if (!key.isEmpty()) m_updates->setAutomatic(on);
        if (m_settingsWindow) m_settingsWindow->help()->setAuto(on);
    }
}

// ---------------------------------------------------------------- проект

void MainWindow::askDrop(QWidget *owner, const core::Pending &p, std::function<void()> yes) {
    const QString name = p.name.empty() ? tx("project.new") : QString::fromStdString(p.name);
    auto *q = new Question(owner, tx("work.drop.ask"), tx("work.drop.text").arg(name), {{tx("cancel"), {}}, {tx("work.drop.yes"), [yes](bool) { yes(); }}});
    q->setAttribute(Qt::WA_DeleteOnClose);
    q->ask();
}

void MainWindow::makeWorkspace(const QString &folder) {
    m_workspace = new Workspace(this, m_settings, *m_messages, folder);
    m_workspace->placeNow = [this] { core::TimeView v = m_timeline->shown(); std::int64_t at = m_player->cursor(); if (m_workspace->at()) if (const auto i = m_compPlaces.find({}); i != m_compPlaces.end()) { at = i->second.first; v = i->second.second; } const bool mine = m_renderPlace["id"].toString() == QString::fromStdString(m_workspace->session().id().text()); return QJsonObject{{"render", mine ? m_renderPlace : QJsonObject()}, {"tab", int(m_tab)}, {"cursor", double(at)}, {"start", v.start}, {"scale", v.scale}}; };
    m_workspace->placeBack = [this](const QJsonObject &o) {
        m_renderPlace = o["render"].toObject();
        setTab(Tab(qBound(0, o["tab"].toInt(), kTabs - 1)));
        m_placeBack = std::int64_t(qBound(0., o["cursor"].toDouble(), 9e15));
        if (o["scale"].toDouble() > 0) m_viewBack = core::TimeView{qMax(0., o["start"].toDouble()), o["scale"].toDouble()};
    };
    m_workspace->onUndo = [this] { m_player->pause(); m_timeline->undone(); if (m_timelineSaid) m_messages->close(std::exchange(m_timelineSaid, 0)); };
    m_start = new StartScreen(this);
    m_start->onOpen = [this] { m_workspace->open(); };
    m_start->onFiles = [this] { importFiles(pickFiles()); };
    m_start->onGuide = [this] { openGuide(0); };
    m_start->onRecent = [this](int i) {
        const RecentProject r = m_workspace->recent().value(i);
        if (QFileInfo::exists(r.path)) return m_workspace->open(r.path);
        m_messages->show(core::MessageKind::Error, tx("recent.gone").arg(r.name()), tx("recent.gone.text"));
        m_workspace->refreshStart();
    };
    m_start->onRemove = [this](int i) { m_workspace->removeRecent(i); };
    m_start->onRestore = [this](int i) { m_workspace->restore(i); };
    m_start->onDiscard = [this](int i) {
        const auto &all = m_workspace->pending();
        if (i < 0 || i >= int(all.size())) return;
        const core::Pending what = all[std::size_t(i)];
        askDrop(this, what, [this, what] {                     // пока спрашивали, список мог измениться
            const auto &now = m_workspace->pending();
            for (std::size_t k = 0; k < now.size(); ++k) if (now[k].journal == what.journal && now[k].id == what.id) return m_workspace->discard(int(k));
        });
    };
    connect(m_workspace, &Workspace::changed, this, [this] { projectChanged(); });
    makeVoice();
    makeSound();
    makePro();
    makeSubs();
    makeCues();
    makeDecor();
    makeClean();
    makeCompounds();
    makeSplit();
    connect(m_workspace, &Workspace::saved, this, [this] {      // чего нет ни в проекте, ни в истории — больше не нужно
        if (m_workspace->session().dataHeld()) return;             // рендер ещё читает снимок
        sweepPaints();
        report::background(this, [store = m_player->edits(), state = m_workspace->session().doc.state(), folder = m_workspace->session().dataFolder(), now = core::nowMs()] {
            store->sweep(core::editsIn(state));
            core::sweepRecordings(folder, core::recordingsIn(state), now);
            core::sweepCovers(folder, core::coversIn(state), now);
            core::sweepCuts(folder, core::cutsIn(state), now);
            core::sweepSplits(folder, core::splitsIn(state), now);
        }, [] {});
    });
    connect(m_workspace, &Workspace::saved, this, [this] { cardFrame(); });
    connect(m_workspace, &Workspace::startChanged, this, [this] {
        if (m_workspace->hasProject()) return;
        setEditing(false);
        m_start->show(m_workspace->recent(), m_workspace->work(), m_workspace->firstTime());
    });
    // Windows выключают: не спрашиваем, работа остаётся в файле восстановления
    connect(qApp, &QGuiApplication::commitDataRequest, this, [this](QSessionManager &s) {
        if (renderTask()) {                        // Windows покажет «Идёт рендер» и спросит, выключать ли всё равно
            m_workspace->session().drain(1500);
            return s.cancel();
        }
        closeText();
        settleField(false);
        m_tasks->stopAll();
        m_workspace->session().drain(1500);
        savePlaces();
        m_settings.save();
        m_quit = true;
        if (auto *a = dynamic_cast<App *>(qApp)) a->windowsEnds();
        QTimer::singleShot(30000, this, [this] { m_quit = false; });  // выключение отменили
    }, Qt::DirectConnection);
    m_workspace->onLeave = [this](Leaving how, std::function<void()> again) {
        if (m_voice->active()) { m_voice->stop(std::move(again)); return true; }    // запись сначала дописывается
        closeText();                               // проект меняют и мимо команд: «Последние», Проводник, обновление
        settleField(false);
        m_player->pause();
        if (keepChat(again)) return true;
        if (!m_tasks->blocks(how)) return false;
        m_tasks->askBusy(how, std::move(again));
        return true;
    };
    m_library = new Library(this, m_settings, *m_tasks, folder);
    m_library->tell = [this](auto &&...a) { tell(a...); };
    if (!Updates::installed().isEmpty() && QDir(QFileInfo(m_settings.path()).path()) == QDir(Settings::defaultFolder())) m_library->moveAll = [this](const core::fs::path &to) { moveHome(to); };
    m_library->nvidia = videoMemory(true);
    m_library->leaving = [] { neuro::Bench::setCuda({}); };
    connect(m_library, &Library::changed, this, [this] {
        const int i = m_library->find("cuda");
        if (i >= 0 && !m_library->moving() && m_library->item(i).state != Library::State::Unknown) neuro::Bench::setCuda(m_library->item(i).state == Library::State::Ready ? m_library->file(i, "") : core::fs::path());
    });
    // Само начинается, только если проект тот же и ничего другого не идёт
    m_library->mayStart = [this] {
        return [this, id = m_workspace->session().opened(), state = m_workspace->session().doc.state().id()] {
            return m_workspace->session().opened() == id && m_workspace->session().doc.state().id() == state && !QApplication::activeModalWidget()
                && !m_tasks->list().any(core::TaskGroup::Hand) && !m_tasks->list().any(core::TaskGroup::Render);
        };
    };
    makeAutosubs();
    makeBurned();
    makeErase();
    m_lights = new LightCopies(this, *m_tasks, m_player->stage());
    m_lights->tell = [this](core::MessageKind k, const QString &t, const QString &x, const QList<MessageAction> &a, bool sticky, qint64 ms) { tell(k, t, x, a, sticky, false, ms); };
    m_lights->playing = [this] { return m_player->playing(); };
    m_lights->limit = [this] { return storeLimit(); };
    connect(m_player, &Player::heavyFile, m_lights, [this](const core::Id &m) { m_lights->offer(m); });
    connect(m_player, &Player::memoryHeavy, m_lights, [this](const core::Id &m) { core::warn("memory.copy"); m_lights->offer(m, true); });
    // Папку сменили или кэш очистили
    connect(m_library, &Library::changed, this, [this] { if (m_library->serviceFolder() != m_storeAt) placeStore(); else m_lights->look(); });
    m_fit = new LoudFit(this);
    m_fit->free = [this] { return m_editing && QApplication::mouseButtons() == Qt::NoButton && !m_voice->active() && !m_timeline->busy() && !m_workspace->session().doc.canRedo() && !m_workspace->busy(); };
    m_fit->apply = [this](core::Project p, const core::Project &back) { m_workspace->editWhole(std::move(p), tx("step.loud"), {}, &back); };
    m_fit->told = [this](const QList<LoudFit::File> &files) {
        QStringList quiet, helped;
        for (const LoudFit::File &f : files) {
            if (f.lufs <= sound::kGoal - 1) quiet << tx("loud.quiet.one").arg(f.name).arg(qRound(f.lufs)).replace(u'-', u'−');
            else if (f.effects) helped << u'«' + f.name + u'»';
        }
        if (!quiet.isEmpty()) m_messages->show(core::MessageKind::Info, tx("loud.quiet"), quiet.join(QStringLiteral(", ")) + u'.');
        if (!helped.isEmpty()) m_messages->show(core::MessageKind::Info, tx("loud.done"), tx("loud.effects").arg(helped.join(QStringLiteral(", "))));
        if (quiet.isEmpty() && helped.isEmpty()) m_hint->flash(tx("loud.done"));
    };
    m_fit->failed = [this](const QString &name) { m_messages->show(core::MessageKind::Error, tx("loud.failed").arg(name)); };
    connect(m_workspace, &Workspace::changed, m_fit, [this] { m_fit->look(m_workspace->whole(), m_workspace->session().opened()); });
    makeFonts();
    makeRender();
    m_library->begin();
    makeUpdates();
    m_workspace->onReport = [this](Dialog *) { openReport(); };
    m_workspace->onArchive = [this](const QString &f) { openArchive(f); };
    connect(m_workspace, &Workspace::openedProject, this, [this] { lookForLost(true); });
    pickCollect = [this](const QString &now) { return QFileDialog::getSaveFileName(m_collect ? static_cast<QWidget *>(m_collect) : this, tx("collect.title"), now, tx("collect.filter")); };
    // Искать начинают оттуда, где файл лежал: чаще всего он рядом. Папки нет — с ближайшей, что осталась
    const auto beside = [](const QString &was) {
        QString at = QFileInfo(was).path();
        while (!at.isEmpty() && !QFileInfo(at).isDir()) { const QString up = QFileInfo(at).path(); if (up == at) return QString(); at = up; }
        return QDir(at).isRoot() ? QString() : at;
    };
    pickLostFolder = [this, beside] {
        QString from;
        if (m_missing) for (const auto &r : m_missing->rows()) if (r.found.isEmpty()) { from = beside(r.path); break; }
        return QFileDialog::getExistingDirectory(m_missing ? static_cast<QWidget *>(m_missing) : this, tx("missing.pick"), from);
    };
    pickLost = [this, beside](const QString &was) {
        QWidget *over = m_missing ? static_cast<QWidget *>(m_missing) : this;
        // Папку кадров от файла отличает имя без расширения
        if (QFileInfo(was).suffix().isEmpty()) return QFileDialog::getExistingDirectory(over, tx("missing.point.title").arg(QFileInfo(was).fileName()), beside(was));
        return QFileDialog::getOpenFileName(over, tx("missing.point.title").arg(QFileInfo(was).fileName()), beside(was), tx("import.filter.any") + QStringLiteral(" (*)"));
    };
    showFolder = [](const QString &f) { QDir().mkpath(f); ShellExecuteW(nullptr, L"open", QDir::toNativeSeparators(f).toStdWString().c_str(), nullptr, nullptr, SW_SHOWNORMAL); };
    // Отчёты, которые ждут интернета
    m_resend.setInterval(60000);
    const auto resend = [this] { m_reports.flush([this](int sent) { if (sent) m_messages->show(core::MessageKind::Done, tx("report.sent")); }); };
    connect(&m_resend, &QTimer::timeout, this, resend);
    m_resend.start();
    QTimer::singleShot(3000, this, resend);
    report::background(this, [data = m_data] { report::sweep(data); }, [] {});
    setAcceptDrops(true);
    connect(&m_settings, &Settings::changed, this, [this](const QString &key) { settingChanged(key); });
    settingChanged({});
    m_timeline->strip()->onCounter = [this] { m_settings.set("timeInFrames", !optionOn(m_settings, "timeInFrames")); };
    pickSettingsSave = [this](const QString &to) { return QFileDialog::getSaveFileName(m_settingsWindow ? static_cast<QWidget *>(m_settingsWindow) : this, tx("port.save.title"), to, tx("port.filter")); };
    pickSettingsLoad = [this] { return QFileDialog::getOpenFileName(m_settingsWindow ? static_cast<QWidget *>(m_settingsWindow) : this, tx("port.load.title"), QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation), tx("port.filter")); };
    openUrl = [](const QString &u) { ShellExecuteW(nullptr, L"open", u.toStdWString().c_str(), nullptr, nullptr, SW_SHOWNORMAL); };
    if (m_settings.start() == Settings::FromCopy) m_messages->show(core::MessageKind::Info, tx("set.damaged"), tx("set.damaged.text"));
    else if (m_settings.start() == Settings::Broken) m_messages->show(core::MessageKind::Info, tx("set.broken"), tx("set.broken.text"));
    showStart();
    projectChanged();
}

void MainWindow::showStart() {
    setEditing(false);
    m_start->show(m_workspace->recent(), m_workspace->work(), m_workspace->firstTime());
    m_workspace->refreshStart();
}

void MainWindow::setEditing(bool on) {
    if (on == m_editing) return;
    if (!on) {
        if (previewFull()) setPreviewFull(false);
        if (m_history) m_history->close();
        if (m_people) m_people->close();
        if (m_spell) m_spell->close();
        hideGrip();
        savePlaces();
    }
    setFocus();  // иначе Qt сам перейдёт к соседней кнопке, как по Tab, и обведёт её
    m_editing = on;
    for (Slot &s : m_panel) {
        if (!s.floating || s.hidden || !s.window) continue;
        if (!on) s.window->hide();
        else if (isVisible()) s.window->showPlaced(false);
    }
    if (on) m_start->hide();
    arrange();
    if (on) refreshPanels();
    if (on) offerGuide();
    else { setSecond(nullptr); if (m_light) m_light->close(); if (m_guideWait) m_guideWait->stop(); }
}

void MainWindow::tell(core::MessageKind kind, const QString &title, const QString &text, const QList<MessageAction> &actions, bool sticky, bool download, qint64 ms) {
    m_messages->show(kind, title, text, actions, sticky);
    notify(title, text, kind == core::MessageKind::Error, download, ms);
}

void MainWindow::notify(const QString &title, const QString &text, bool error, bool download, qint64 ms) {
    const bool seen = !isMinimized() && QApplication::activeWindow();
    if (m_settings.value(QStringLiteral("windowsNotify")).toBool(true) && Notifier::worth(seen, error, download, ms)) m_notifier->show(title, text, error);
}

// Кадрам открытого проекта — половина предела: остальное нужно миниатюрам, волнам звука и другим проектам
std::uint64_t MainWindow::storeLimit() const { return std::uint64_t(m_library->limitGb()) * 500000000; }

// Папка кэша бывает неизвестна при первом запуске и меняется в настройках: тогда — ещё раз
void MainWindow::placeStore() {
    Workspace &w = *m_workspace;
    const core::fs::path service = m_library->serviceFolder();
    const std::string id = m_shownProject, name = w.session().name();
    const core::fs::path mine = id.empty() || service.empty() ? core::fs::path() : service / id;
    m_storeAt = service;
    const auto make = [cache = core::Cache(service), id, name] { cache.project(id, name, core::nowMs()); };
    m_player->stage().indexes().setCache(mine, make);
    m_player->setStore(mine, make, storeLimit());
    m_player->speech()->setFolder(mine, make);
    m_player->strips()->setFolder(mine, make);
    m_lights->setPlace(mine, make);
    placePaints();
    m_fills->bank().setFolder(mine.empty() ? mine : mine / "fill", [make, mine] { make(); std::error_code ec; core::fs::create_directories(mine / "fill", ec); }, storeLimit());
}

void MainWindow::makeVoice() {
    m_voice = new VoiceOver(this, *m_player, *m_workspace, *m_messages, m_settings);
    m_voice->openUrl = [this](const QString &u) { if (openUrl) openUrl(u); };
    m_voice->blocked = [this] { return m_tasks && m_tasks->doing("render"); };
    m_voice->onPut = [this](const core::Id &clip, const core::Id &track) { m_soundTrack = track; m_timeline->setPicked({clip}); };
    connect(m_voice, &VoiceOver::changed, this, [this] { showVoice(); if (!m_voice->rolling()) m_timeline->setTake({}, {}, 0, {}, 1); });
    connect(m_voice, &VoiceOver::heard, this, [this] { m_timeline->setTake(m_voice->place().track, m_voice->place().name, m_player->recordFrom(), m_voice->peaks(), VoiceOver::kPeak); });
    m_voice->current = [this] { return m_soundTrack; };
    connect(m_workspace, &Workspace::openedProject, m_voice, &VoiceOver::rescue);
    m_workspace->onDrop = [](const core::fs::path &of) { if (!of.empty()) VoiceOver::forget(of); };
    m_workspace->refuse = [this] { return m_voice->refuse(); };
    m_workspace->later = [this] { return m_voice->active(); };
    // Остальное, что меняет проект, останавливает сама правка; перемотку — просмотр
    m_commands.refuse = [this](const QString &id) {
        // Напечатанное не теряется и не спорит с отменой: сначала записывается своим шагом
        static const QSet<QString> keep{"save", "save.as", "save.frame"}, close{"undo", "redo", "new", "open", "quit", "collect", "render", "import", "subs.load", "subs.save", "compound", "unpack", "split", "duplicate", "copy", "cut", "record"};
        if (keep.contains(id) || close.contains(id)) settleField(true);
        if (m_cues && m_cues->editor()) { if (keep.contains(id)) m_cues->writeText(); else if (close.contains(id)) m_cues->finish(true); }
        if (m_videoText && (keep.contains(id) || close.contains(id))) finishText(true);
        static const QSet<QString> no{"import", "subs.load", "save", "save.as", "collect", "render", "save.frame", "undo", "redo"};
        return no.contains(id) && m_voice->refuse();
    };
}

void MainWindow::showHint() {
    if (m_take || !m_voice) return;
    const auto comp = m_workspace->at() ? m_workspace->whole().get<core::Media>(m_workspace->at()) : nullptr;
    const bool on = m_voice->active();
    m_hint->setHint(m_burn && m_burn->setup().where == BurnSetup::Box && !m_burnBox ? tx("burn.hint") : m_frameBox ? tx(m_frameBox->cut ? "cut.hint" : "read.hint") : m_pencil ? penHint() : m_erasing && !on ? tx("erase.busy") : on ? tx("record.hint").arg(m_commands.key("play"), m_commands.key("record")) : comp ? tx("comp.hint").arg(QString::fromStdString(comp->name)) : m_videoText ? tx("caption.hint") : m_forming != Forming::None ? tx(m_forming == Forming::Mesh ? "form.mesh.hint" : m_workspace->project().get<core::Clip>(m_formed) ? "form.corners.hint.picture" : "form.corners.hint") : m_cues && m_cues->editor() ? tx("cue.hint") : m_tab == Tab::Sound && m_betterWindow && m_bettering ? m_betterWindow->hint() : m_tab == Tab::Sound && m_sound ? m_sound->hint() : m_tab == Tab::Decor && m_decor && m_decor->what() == DecorTab::What::Mark ? tx("mark.hint") : m_tab == Tab::Decor && m_decor && m_decor->what() == DecorTab::What::Cover ? tx("cover.hint") : m_tab == Tab::Clean ? cleanHint() : tabHint(m_tab));
}

void MainWindow::showVoice() {
    const bool on = m_voice && m_voice->active();
    showHint();
    RecordButton *b = m_timeline->strip()->mic();
    if (!b || !m_voice) return;
    if (std::exchange(m_recordButton, b) != b) connect(b, &QAbstractButton::clicked, this, [this] { m_commands.trigger("record"); });
    const int wide = b->sizeHint().width();
    b->setRecording(on, m_voice->seconds());
    if (b->sizeHint().width() != wide) m_timeline->strip()->setTab(m_tab);        // время стало шире — остальные чуть сдвигаются
    const bool can = on || m_voice->canStart();
    b->setEnabled(can);
    b->setToolTip(can ? b->accessibleName() : tx(m_tasks && m_tasks->doing("render") ? "record.rendering" : "record.nowhere"));
    Tooltips::setKey(b, can ? m_commands.key("record") : QString());
}

// Тяжёлое, что едет вместе с проектом. Проект сохранили в другое место — папка другая
void MainWindow::placeData() {
    core::Session &s = m_workspace->session();
    const std::pair now{m_workspace->hasProject() ? s.id() : core::Id{}, s.file()};
    if (now == m_dataOf) return;
    m_dataOf = now;
    const core::fs::path folder = now.first ? s.dataFolder() : core::fs::path();
    core::setDataFolder(folder);
    placePaints();
    m_player->setEdits(folder.empty() ? folder : folder / "audio" / "edits", [folder, now] { if (!now.second.empty()) core::markDataFolder(folder, now.first); });
}

// Кнопки, которые сейчас ничего не сделают, — серые: по проекту и по тому, что выбрано
void MainWindow::showWorks() {
    if (!m_timeline || !m_player || !m_workspace) return;
    const bool film = m_editing && !m_player->empty();
    m_timeline->strip()->showWorks(m_commands, film);
    if (m_tasks && m_voice) showRender();
    for (const auto &[tab, names] : {std::pair(Tab::Subs, QStringList{"auto"}), {Tab::Clean, {"burned", "rect", "oval", "poly", "obj"}}, {Tab::Decor, {"draw"}}})
        for (const QString &n : names) if (auto *b = m_left->page(tab)->findChild<QAbstractButton *>(n)) b->setEnabled(film);
}

void MainWindow::projectChanged() {
    Workspace &w = *m_workspace;
    keepFonts();
    if (m_translateChat) { if (w.hasProject() && w.session().opened() == m_chatProject) m_translateChat->look(); else m_translateChat->close(); }
    checkBurned();
    placeData();
    if (const std::string id = w.hasProject() ? w.session().id().text() : std::string(); m_library && id != m_shownProject) {
        m_shownProject = id;
        m_library->projectOpened(id, w.session().file().empty() ? std::string() : w.session().name());
        placeStore();
    }
    if (GuardBlock *b = guardBlock()) {
        putText(b->project, w.session().file().wstring());
        putText(b->id, w.hasProject() ? w.session().id().text() : std::string());
    }
    if (w.hasProject()) setEditing(true);
    m_project->setText(w.name());
    setWindowTitle(w.hasProject() ? w.name() + QStringLiteral(" — ") + tx("app.name") : tx("app.name"));
    m_undo->setEnabled(w.session().doc.canUndo());
    m_redo->setEnabled(w.session().doc.canRedo());
    // Папку кэша ещё не выбирали, а класть в неё уже есть что
    if (m_library && m_library->serviceFolder().empty() && w.hasProject() && w.project().table(core::Kind::Media).size()) m_library->refresh();
    // Открыт составной клип — для таймлайна и просмотра это другой проект
    const core::Id shown = w.at() ? w.at() : w.hasProject() ? w.session().opened() : core::Id{};
    // Отменили само сворачивание, пока смотрели внутрь: снова весь ролик, и на том же месте
    const bool out = m_viewed.second && !w.at() && w.hasProject() && m_viewed.first == w.session().opened();
    const auto was = m_compPlaces.find({});
    const auto back = out && was != m_compPlaces.end() ? std::optional(was->second) : std::nullopt;
    m_viewed = {w.hasProject() ? w.session().opened() : core::Id{}, w.at()};
    showCompounds();
    m_timeline->setProject(w.project(), shown);      // раньше просмотра: курсору нужен новый конец
    if (m_viewBack && w.hasProject()) m_timeline->setView(*std::exchange(m_viewBack, {}));
    m_player->setProject(w.project(), shown);
    if (back) { m_timeline->setView(back->second); m_player->go(back->first, false); }
    if (m_second) m_second->setFrame(*w.project().settings());
    if (m_lights) m_lights->setProject(w.hasProject() ? w.whole() : core::Project());
    if (m_paints) m_paints->setCursor(w.at(), m_player->place());
    if (m_paints) m_paints->setProject(w.hasProject() ? w.film() : core::Project());
    if (m_placeBack >= 0 && w.hasProject()) m_player->go(std::exchange(m_placeBack, -1), false);  // где остановились
    if (m_history) m_history->refresh(w.session().doc.state());
    if (m_editing) arrange();
    m_caption.reset();
    m_ink.reset();
    m_press.reset();                           // правка пришла со стороны: начатое мышью больше не к месту
    showSound();
    showSubs();
    if (m_people) m_people->refresh(m_workspace->project());
    m_shift.reset();
    m_markPress.reset();
    m_mask.reset();
    m_stroke.reset();
    showClean();
    showPro();
    showWorks();
    if (m_maskPen != CleanTab::Pen::None) showMasks(w.project());      // просмотр взял новый проект, а маску рисуют дальше
}

QList<MenuItem> MainWindow::recentMenu() {
    QList<MenuItem> r;
    const auto &all = m_workspace->recent();
    for (const RecentProject &p : all) {
        MenuItem m;
        m.text = p.name();
        m.right = p.missing ? tx("start.missing") : cardTime(p.time, QDateTime::currentDateTime());
        m.enabled = !p.missing;
        m.run = [this, path = p.path] { m_workspace->open(path); };
        r << m;
    }
    return r;
}

void MainWindow::toggleHistory() {
    if (m_history) { m_history->close(); return; }
    if (previewFull()) setPreviewFull(false);
    m_history = new HistoryWindow(this);
    m_history->onGo = [this](int n) {
        // Набранное в открытом поле ложится своим шагом раньше перехода: номера могли сдвинуться, шаг ищется по себе
        const auto serial = [this](std::size_t i) { const auto &s = m_workspace->session().doc.state(); return i && i <= s.steps.size() ? s.steps[i - 1]->serial : s.base; };
        const auto want = serial(std::size_t(n));
        closeText();
        settleField(false);
        const auto &s = m_workspace->session().doc.state();
        for (std::size_t i = 0; i <= s.steps.size(); ++i) if (serial(i) == want) { m_workspace->goTo(int(i)); return; }
    };
    m_history->refresh(m_workspace->session().doc.state());
    m_history->openAt({qMax(8, width() - 632), 48}, false, false);
}

void MainWindow::openSettings(int section) {
    constexpr int kFirst = SettingsWindow::General;
    if (previewFull()) setPreviewFull(false);
    if (section < 0 && !m_settingsWindow) section = m_settings.value("settingsSection").toInt(kFirst);
    const bool known = section >= 0 && section < SettingsWindow::kSections;
    if (m_settingsWindow) {                   // уже открыто — поднимаем
        if (known) m_settingsWindow->show(SettingsWindow::Section(section));
        m_settingsWindow->raise();
        m_settingsWindow->activateWindow();
        return;
    }
    const SettingsLinks links{m_settings, m_commands, m_keys, [this] { m_notifier->show(tx("set.notify.sample"), tx("set.notify.sample.text"), false); },
                              [this](core::MessageKind k, const QString &t, const QString &x) { m_messages->show(k, t, x); }, [this](const QString &u) { openUrl(u); }};
    m_settingsWindow = new SettingsWindow(this, *m_workspace, *m_library, *m_tasks, QString::fromStdWString(m_engine.adapterName()), links);
    m_settingsWindow->onFrame = [this](int w, int h) { resizeFrame(w, h); };
    m_settingsWindow->help()->onReport = [this] { openReport(); };
    m_settingsWindow->help()->onComputer = [this] { openComputer(); };
    m_settingsWindow->help()->onFolder = [this] { showFolder(m_data + QStringLiteral("/log")); };
    HelpPage *help = m_settingsWindow->help();
    help->onNews = [this] { openNews(); };
    help->onGpu = [this] { m_commands.trigger(QStringLiteral("gpu.check")); };
    help->onGuide = [this] { openGuide(); };
    help->onGuideAgain = [this] { m_settings.remove(QStringLiteral("guideSeen")); guideFirst(true); m_messages->show(core::MessageKind::Info, tx("guide.again.done"), tx("guide.again.text")); offerGuide(); };
    help->onGuideFirst = [this](bool on) { guideFirst(on); };
    help->setGuideFirst(optionOn(m_settings, "guideFirst"));
    help->onCheck = [this] { m_updates->check(true); };
    help->onAuto = [this](bool on) { m_settings.set("updateAuto", on); };
    help->setAuto(optionOn(m_settings, "updateAuto"));
    help->setChecking(m_updates->state() == Updates::State::Checking);
    m_settingsWindow->onGeneral = [this](GeneralPage *g) {
        g->onSave = [this] { saveSettingsFile(); };
        g->onLoad = [this] { loadSettingsFile(); };
        g->onOld = [this] { takeOldAsked(); };
    };
    m_settingsWindow->show(SettingsWindow::Section(known ? section : kFirst));
    // Помнит, куда его отодвинули; за край экрана не прячется
    const QSize b = m_settingsWindow->body().size();
    const QPoint middle((width() - b.width()) / 2, qMax(0, (height() - b.height()) / 2));
    const QJsonObject was = m_settings.value("settingsPlace").toObject();
    QPoint at = was.isEmpty() ? middle : middle + QPoint(was["x"].toInt(), was["y"].toInt());
    if (const QScreen *scr = QGuiApplication::screenAt(mapToGlobal(at + QPoint(b.width() / 2, 20)))) {
        const QRect a = scr->availableGeometry();
        const QPoint g = mapToGlobal(at);
        at = mapFromGlobal(QPoint(qMax(a.left(), qMin(g.x(), a.right() + 1 - b.width())), qMax(a.top(), qMin(g.y(), a.bottom() + 1 - b.height()))));
    } else at = middle;
    connect(m_settingsWindow, &Dialog::closed, this, [this, w = m_settingsWindow.data(), at] {
        m_settings.set("settingsSection", int(w->section()));
        const QSize b = w->body().size();
        const QPoint now = mapFromGlobal(w->mapToGlobal(w->body().topLeft())), d = now - QPoint((width() - b.width()) / 2, qMax(0, (height() - b.height()) / 2));
        if (now != at && !isMinimized()) m_settings.set("settingsPlace", QJsonObject{{"x", d.x()}, {"y", d.y()}});
    });
    m_settingsWindow->openAt(at, false, false);
}

void MainWindow::saveSettingsFile() {
    QString to = pickSettingsSave(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/") + tx("port.name") + QStringLiteral(".lsubsettings"));
    if (to.isEmpty()) return;
    if (!to.endsWith(QStringLiteral(".lsubsettings"), Qt::CaseInsensitive)) to += QStringLiteral(".lsubsettings");
    if (m_settingsWindow && m_settingsWindow->prompts()) m_settingsWindow->prompts()->commit();
    savePlaces();
    const QByteArray bytes = settingsfile::pack(m_settings, m_commands.map());
    const core::Error e = core::writeFile(core::fs::path(QDir::toNativeSeparators(to).toStdWString()), {bytes.constData(), size_t(bytes.size())});
    if (e == core::Error::None) m_messages->show(core::MessageKind::Done, tx("port.saved"), QFileInfo(to).fileName());
    else m_messages->show(core::MessageKind::Error, tx("port.save.failed"), reasonText(e, to));
}

void MainWindow::loadSettingsFile() {
    if (m_transfer) return;
    const QString from = pickSettingsLoad();
    if (from.isEmpty()) return;
    std::string text;
    const core::fs::path file(QDir::toNativeSeparators(from).toStdWString());
    std::error_code ec;
    const auto size = core::fs::file_size(file, ec);
    QJsonObject pack;
    settingsfile::Read r = settingsfile::Read::Broken;
    // Настоящий файл настроек — килобайты; чужой огромный не читаем
    if (!ec && size < 20'000'000 && core::readFile(file, text) == core::Error::None) r = settingsfile::unpack(QByteArray::fromStdString(text), pack);
    if (r == settingsfile::Read::Newer) return void(m_messages->show(core::MessageKind::Error, tx("port.newer"), tx("port.newer.text")));
    const auto groups = settingsfile::groups(pack);
    if (r != settingsfile::Read::Ok || groups.isEmpty()) return void(m_messages->show(core::MessageKind::Error, tx("port.broken"), tx("port.broken.text")));
    QList<QPair<QString, bool>> items;
    for (const auto g : groups) items << qMakePair(settingsfile::title(pack, g), g != settingsfile::Panels);
    QWidget *owner = m_settingsWindow ? static_cast<QWidget *>(m_settingsWindow) : this;
    m_transfer = new TransferWindow(owner, tx("port.load.title"), tx("port.lead"), items, tx("port.note"), tx("port.yes"), [this, pack, groups](const QList<int> &which) {
        QList<settingsfile::Group> what;
        for (const int i : which) what << groups[i];
        const bool panels = what.contains(settingsfile::Panels);
        const settingsfile::Took t = settingsfile::apply(pack, what, m_settings, m_commands);
        if (panels) {
            const QJsonObject all = m_settings.value("panels").toObject();
            const int height = m_settings.value("timelineHeight").toInt();
            resetPanels();
            m_loading = true;                      // место — из файла, а не то, где панель сейчас
            loadPanels(all);
            m_loading = false;
            if (m_editing) for (Slot &s : m_panel) if (s.floating && !s.hidden) s.window->showPlaced();
            m_timelineHeight = height;
            refreshPanels();
            savePlaces();
        }
        m_settings.saveSoon();
        QStringList l;
        if (what.contains(settingsfile::Words)) l << tx("port.took.words").arg(t.words);
        if (what.contains(settingsfile::Keys)) l << tx("port.took.keys").arg(t.keys);
        m_messages->show(core::MessageKind::Done, tx("port.done"), l.isEmpty() ? QString() : l.join(QStringLiteral(", ")) + u'.');
        if (t.full) m_messages->show(core::MessageKind::Info, tx("set.dict.full"), tx("set.dict.full.text").arg(WordsPage::kMax));
    });
    m_transfer->ask();
}

// ---------------------------------------------------------------- обновления

void MainWindow::makeUpdates() {
    using core::MessageKind;
    m_updates = new Updates(m_data, this);
    m_updates->mayLoad = [this] { return !m_tasks->list().any(core::TaskGroup::Download); };
    const auto news = [this] { return MessageAction{tx("help.news"), [this] { openNews(); }, {}}; };
    const auto version = [this] { return QString::fromStdString(m_updates->found().text()); };
    connect(m_updates, &Updates::latest, this, [this] { m_messages->show(MessageKind::Done, tx("update.latest").arg(QStringLiteral(LAS_VERSION))); });
    connect(m_updates, &Updates::failed, this, [this](Updates::Bad b, int code) { m_messages->show(MessageKind::Error, tx("update.bad").arg(Updates::why(b, code))); });
    connect(m_updates, &Updates::arrived, this, [this, news, version](bool, bool asks) {
        if (asks) m_messages->show(MessageKind::Info, tx("update.arrived.size").arg(version(), sizeText(m_updates->size(), 2)), {}, {news(), {tx("update.load"), [this] { m_updates->download(); updateLoading(); }, [this] { return m_updates->state() == Updates::State::Asking; }}}, true);
        else if (m_updates->canInstall()) updateLoading();
        else m_messages->show(MessageKind::Info, tx("update.arrived.only").arg(version()), {}, {news()});
    });
    connect(m_updates, &Updates::ready, this, [this] { updateReady(); });
    connect(m_updates, &Updates::updated, this, [this, news] { m_messages->show(MessageKind::Done, tx("update.done").arg(QStringLiteral(LAS_VERSION)), {}, {news()}); });
    connect(m_updates, &Updates::notInstalled, this, [this](const QString &why) { m_messages->show(MessageKind::Error, tx("update.notset").arg(why), tx("update.notset.text"), {}, true); });
    connect(m_updates, &Updates::changed, this, [this] { if (m_settingsWindow) m_settingsWindow->help()->setChecking(m_updates->state() == Updates::State::Checking);
        const auto s = m_updates->state();
        if (m_loadToast && (s == Updates::State::Idle || s == Updates::State::Asking || s == Updates::State::Ready)) {
            m_messages->retext(m_loadToast, {});       // под колокольчиком проценты уже ни о чём не говорят
            m_messages->close(std::exchange(m_loadToast, 0));
        }
    });
    connect(m_updates, &Updates::moved, this, [this] { if (m_messages->open(m_loadToast)) updateLoading(); });
    connect(m_tasks, &Tasks::changed, this, [this] { if (m_updateWaits) updateReady(); });
}

// Плашка висит, пока качается: закрыли — «Проверить обновления» покажет её снова
void MainWindow::updateLoading() {
    const auto s = m_updates->state();
    if (s == Updates::State::Idle || s == Updates::State::Asking || s == Updates::State::Ready) return;       // «Скачать» нажали в старой плашке
    const int p = m_updates->percent();
    const QString text = p < 100 ? tx("update.part").arg(p) : tx("update.glue");
    if (m_messages->open(m_loadToast)) return m_messages->retext(m_loadToast, text);
    m_loadToast = m_messages->show(core::MessageKind::Info, tx("update.arrived").arg(QString::fromStdString(m_updates->found().text())), text, {{tx("help.news"), [this] { openNews(); }, {}}}, true);
}

void MainWindow::updateReady() {
    // Во время рендера и задач, запущенных рукой, не отвлекаем
    m_updateWaits = m_tasks->list().any(core::TaskGroup::Render) || m_tasks->list().any(core::TaskGroup::Hand);
    if (m_updateWaits) return;
    if (m_updateToast) m_messages->close(m_updateToast);
    m_updateToast = m_messages->show(core::MessageKind::Info, tx("update.ready").arg(QString::fromStdString(m_updates->found().text())), {},
                                     {{tx("help.news"), [this] { openNews(); }, {}}, {tx("restart"), [this] { restartToUpdate(); }, [this] { return m_updates->state() == Updates::State::Ready; }}}, true);
}

void MainWindow::restartToUpdate() {
    if (m_pendingWindow || m_workspace->question()) return;
    auto work = std::make_shared<std::vector<core::Pending>>();
    const core::Id own = m_workspace->session().id();
    const bool open = m_workspace->hasProject();
    report::background(this, [work, own, open, data = core::fs::path(QDir::toNativeSeparators(m_data).toStdWString())] {
        *work = core::findPending(data);
        // Открытый проект спросит о себе сам; работу другой версии восстановит только она
        std::erase_if(*work, [&](const core::Pending &p) { return p.otherVersion || (open && p.id == own); });
    }, [this, work] {
        if (m_pendingWindow || m_workspace->question()) return;
        if (work->empty()) return restartNow();
        m_beforeUpdate = std::move(*work);
        const auto list = [this] {
            QList<PendingWork> l;
            for (const core::Pending &p : m_beforeUpdate) l << PendingWork{p.name.empty() ? tx("project.new") : QString::fromStdString(p.name), QDateTime::fromMSecsSinceEpoch(p.time), {}};
            return l;
        };
        m_pendingWindow = new PendingWindow(this, list());
        // Кнопка, которую нажали, исчезает вместе со строкой, — поэтому не сразу
        m_pendingWindow->onDiscard = [this, list](int i) {
            if (i < 0 || i >= int(m_beforeUpdate.size())) return;
            const core::Id which = m_beforeUpdate[std::size_t(i)].id;
            askDrop(m_pendingWindow, m_beforeUpdate[std::size_t(i)], [this, list, which] {
                int i = 0;
                while (i < int(m_beforeUpdate.size()) && !(m_beforeUpdate[std::size_t(i)].id == which)) ++i;
                if (!m_pendingWindow || i >= int(m_beforeUpdate.size())) return;
                core::discard(core::fs::path(QDir::toNativeSeparators(m_data).toStdWString()), m_beforeUpdate[std::size_t(i)]);
                m_beforeUpdate.erase(m_beforeUpdate.begin() + i);
                if (!m_editing) m_workspace->refreshStart();
                if (!m_beforeUpdate.empty()) return m_pendingWindow->setWork(list());
                m_pendingWindow->close();
                restartNow();
            });
        };
        m_pendingWindow->onRestore = [this](int i) {
            const core::Pending p = m_beforeUpdate[std::size_t(i)];
            m_pendingWindow->close();
            QTimer::singleShot(0, this, [this, p] { m_workspace->restore(p); });
        };
        m_pendingWindow->open();
    });
}

void MainWindow::restartNow() {
    const bool open = m_editing && m_workspace->hasProject();
    m_workspace->leave([this, open] {
        QStringList args;
        if (const QString own = QFileInfo(m_settings.path()).path(); QDir(own) != QDir(Settings::defaultFolder())) args << QStringLiteral("--data") << own;
        if (open && !m_workspace->lastFile().empty()) args << QString::fromStdWString(m_workspace->lastFile().wstring());
        if (!m_updates->restart(args)) { m_messages->show(core::MessageKind::Error, tx("update.norestart")); return showStart(); }
        m_quit = true;
        close();
    }, Leaving::Quit);
}

// «Данные» заняты, пока программа открыта: переносит их отдельный запуск, он же откроет программу снова
void MainWindow::moveHome(const core::fs::path &to) {
    if (m_settingsWindow) m_settingsWindow->close();
    const bool open = m_editing && m_workspace->hasProject();
    m_workspace->leave([this, open, to] {
        QStringList args{QStringLiteral("--move"), QString::fromStdWString(to.wstring()), QStringLiteral("--wait"), QString::number(GetCurrentProcessId())};
        if (open && !m_workspace->lastFile().empty()) args << QStringLiteral("--open") << QString::fromStdWString(m_workspace->lastFile().wstring());
        if (!QProcess::startDetached(QApplication::applicationFilePath(), args, QDir::homePath())) { m_messages->show(core::MessageKind::Error, tx("home.failed")); return showStart(); }
        m_quit = true;
        close();
    }, Leaving::Quit);
}

void MainWindow::openNews() {
    if (m_news) return m_news->raise();
    m_news = new NewsWindow(this, m_updates->notes(), m_updates->now, m_updates->previous());
    m_news->open(92, false, false);
}

void MainWindow::openAbout() {
    if (m_about) return;
    m_about = new AboutWindow(this, QStringLiteral(LAS_VERSION));
    m_about->onNews = [this] { m_about->close(); openNews(); };
    m_about->onLicenses = [this] {
        m_about->close();
        m_licenses = new LicensesWindow(this);
        m_licenses->onTexts = [this] { if (showFolder) showFolder(QApplication::applicationDirPath() + QStringLiteral("/licenses")); };
        m_licenses->onText = [this](const QString &f) {
            const QString file = QApplication::applicationDirPath() + QStringLiteral("/licenses/") + f;
            if (QFile::exists(file) && openUrl) openUrl(QDir::toNativeSeparators(file));
            else if (m_licenses && m_licenses->onTexts) m_licenses->onTexts();
        };
        m_licenses->open(92, true, true);
    };
    m_about->onTelegram = [this] { if (openUrl) openUrl(QStringLiteral("https://t.me/laserbik")); };
    m_about->open();
}

void MainWindow::openFromOther(const QString &file) {
    if (file.isEmpty()) return;
    if (QApplication::activeModalWidget() || m_workspace->question() || m_workspace->busy()) return QTimer::singleShot(300, this, [this, file] { openFromOther(file); });
    m_workspace->open(file);
}

void MainWindow::openComputer() {
    if (m_computerWindow) return;
    m_computerWindow = new ComputerWindow(this, QString::fromStdWString(m_engine.adapterName()), m_data);
    m_computerWindow->open();
}

void MainWindow::tryCard() {
    if (m_cardWindow || m_tasks->busy()) return;
    if (m_player->playing()) m_player->pause();
    m_cardWindow = new CardWindow(this, m_data + QStringLiteral("/card"));
    m_cardWindow->onSend = [this](const QString &s) { openReport(); if (m_reportWindow) m_reportWindow->textField()->setPlainText(tx("help.gpu") + u'\n' + s); };
    m_cardWindow->open();
}

void MainWindow::openReport() {
    if (m_reportWindow) return;
    core::CrashWhere w;
    w.kind = "help";
    w.app = LAS_VERSION;
    w.action = currentAction();
    w.display = QString::fromStdWString(m_engine.adapterName()).toStdString();
    w.time = core::nowMs();
    w.data = core::fs::path(QDir::toNativeSeparators(m_data).toStdWString());
    w.settings = core::fs::path(QDir::toNativeSeparators(m_settings.path()).toStdWString());
    // Отчёт собирается в фоне и сам дождётся записи настроек
    auto wrote = std::make_shared<std::promise<void>>();
    m_settings.saveSoon([wrote](bool) { wrote->set_value(); });
    // Проект — как на экране, вместе с несохранённым; снимок данных бесплатный, пишется в фоне
    std::function<void(const core::fs::path &)> project;
    if (m_workspace->hasProject()) {
        core::Meta m;
        m.project = m_workspace->session().id();
        m.mark = core::Id::make();
        m.app = LAS_VERSION;
        project = [m, state = m_workspace->session().doc.state(), name = m_workspace->name()](const core::fs::path &dir) {
            core::writeProject(dir / (name + QStringLiteral(".lsub")).toStdWString(), state, m);
        };
    }
    const QString folder = QDir::fromNativeSeparators(QString::fromStdWString(core::reportsFolder(w.data).wstring())) + QStringLiteral("/manual-%1").arg(w.time);
    m_reportWindow = new ReportWindow(this, ReportWindow::Help, folder, m_reports, [w, folder, project, ready = wrote->get_future().share()] {
        ready.wait_for(std::chrono::seconds(3));
        if (core::Log *l = core::theLog()) l->drain(1000);
        report::makeCase(w, folder, project);
    });
    m_reportWindow->onResult = [this](ReportSender::Result r, const QString &, std::function<void()>) {
        m_messages->show(r == ReportSender::Sent ? core::MessageKind::Done : core::MessageKind::Info, r == ReportSender::Sent ? tx("report.sent") : tx("report.later"));
    };
    m_reportWindow->open();
}

namespace {
QStringList droppedFiles(const QMimeData *m) {
    QStringList r;
    for (const QUrl &u : m->urls()) if (const QString f = u.toLocalFile(); !f.isEmpty()) r << f;
    return r;
}
}  // namespace

struct MainWindow::Reading {
    QStringList files;
    std::promise<std::vector<fileimport::Probed>> made;
    std::shared_future<std::vector<fileimport::Probed>> all = made.get_future().share();
    std::vector<core::NewFile> good;          // прочитано: чем станут на таймлайне
};

std::shared_ptr<MainWindow::Reading> MainWindow::read(const QStringList &files) {
    auto r = std::make_shared<Reading>();
    for (const QString &f : files) if (const auto k = fileimport::kindOf(f); k != fileimport::Kind::Subs && k != fileimport::Kind::Project) r->files << f;
    if (r->files.isEmpty()) return {};
    report::background(this, [r] {
        std::vector<fileimport::Probed> all;
        for (const QString &f : r->files) all.push_back(fileimport::probe(f));
        r->made.set_value(std::move(all));
    }, [this, r] {
        for (const auto &p : r->all.get()) if (p.fail == media::Fail::None) for (auto &f : p.files()) r->good.push_back(std::move(f));
        if (m_reading == r) dragOver(m_dragAt);            // мышь может стоять на месте
    });
    return r;
}

void MainWindow::importFiles(const QStringList &files, std::optional<core::DropAt> at) {
    if (m_voice->refuse()) return;
    using fileimport::Kind;
    QStringList list, subs;
    for (const QString &f : files) {
        const Kind k = fileimport::kindOf(f);
        if (k == Kind::Project) return m_workspace->open(f);     // проект и другие файлы вместе — только проект
        if (k == Kind::Subs) subs << f; else list << f;
    }
    if (list.isEmpty()) return loadSubs(subs);
    ++m_importing;
    auto got = std::make_shared<std::vector<fileimport::Probed>>();
    auto reading = std::exchange(m_reading, {});
    if (!reading || reading->files != list) reading = read(list);
    const core::fs::path place = m_workspace->session().dataFolder();
    const core::Id id = m_workspace->session().id();
    report::background(this, [got, reading, place, id, saved = !m_workspace->session().file().empty()] {
        *got = reading->all.get();
        for (auto &p : *got) if (!p.layers.empty()) {      // слои Photoshop ложатся картинками в папку данных
            if (!fileimport::saveLayers(p, place)) p.fail = media::Fail::Broken;
            else if (saved) core::markDataFolder(place, id);
        }
    }, [this, got, at, id = m_workspace->session().opened(), files, place, subs] {
        --m_importing;
        if (m_workspace->session().opened() != id) return;           // пока читали, открыли другой проект
        if (m_workspace->session().dataFolder() != place && std::any_of(got->begin(), got->end(), [](const auto &p) { return !p.layers.empty(); })) return importFiles(files, at);   // сохранили, и папка переехала
        std::vector<core::NewFile> good;
        std::vector<const fileimport::Probed *> bad;
        for (const auto &p : *got) if (p.fail == media::Fail::None) {
            for (auto &f : p.files()) good.push_back(std::move(f));
            if (p.blends) m_messages->show(core::MessageKind::Info, tx("psd.blend").arg(QFileInfo(p.path).fileName()), tx("psd.blend.text"));
        } else bad.push_back(&p);
        // Субтитры, брошенные с видео, встают тем же шагом
        const auto added = [this, good, at] {
            core::Names names;
            names.frame = [this](core::Project p, int w, int h) { return core::withFrame(std::move(p), w, h, frameTools()); };
            core::Added a = at ? core::addFilesAt(m_workspace->project(), good, *at, names) : core::addFiles(m_workspace->project(), good, m_player->cursor(), names);
            if (optionOn(m_settings, "fitLoud")) a.project = core::withFitMark(a.project, m_workspace->project(), core::Id::make());
            return a;
        };
        if (!subs.isEmpty()) loadSubs(subs, good.empty() ? std::function<core::Added()>() : added);
        else if (!good.empty()) {
            const bool first = m_player->empty();
            std::vector<subsin::Source> inside;
            for (const auto &p : *got) if (p.fail == media::Fail::None && !p.subs.empty()) inside.push_back({p.path, p.subs});
            m_voice->later([this, added, first, inside] {
                const core::Added a = added();
                m_workspace->edit(a.project, tx("step.add"));
                if (!a.clips.empty()) if (const auto x = m_workspace->project().get<core::Clip>(a.clips.back())) m_timeline->revealTrack(x->track);      // новое видно сразу
                core::Picked pictures;                     // картинка после импорта выделена
                for (const core::Id &c : a.clips) if (const auto x = a.project.get<core::Clip>(c)) if (const auto m = a.project.get<core::Media>(x->media); m && m->type == int(core::MediaType::Image)) pictures.insert(c);
                if (!pictures.empty()) m_timeline->setPicked(pictures);
                if (!pictures.empty()) setTab(Tab::Decor);        // её настройки там
                else if (first) setTab(Tab::Subs);
                if (!inside.empty()) offerInside(inside, a);
            });
        }
        if (bad.empty()) return;
        QStringList names;
        for (const auto *p : bad) names << QFileInfo(p->path).fileName();
        if (bad.size() == 1) m_messages->show(core::MessageKind::Error, tx("import.fail").arg(names[0]), fileimport::reason(*bad[0]));
        else m_messages->show(core::MessageKind::Error, tx("import.fail.many").arg(bad.size()), names.mid(0, 5).join(QStringLiteral(", ")) + (names.size() > 5 ? QStringLiteral("…") : QString()));
    });
}

void MainWindow::dragEnterEvent(QDragEnterEvent *e) {
    const QStringList files = droppedFiles(e->mimeData());
    if (files.isEmpty() || m_workspace->question() || m_settingsWindow || QApplication::activeModalWidget()) return;
    e->acceptProposedAction();
    if (!m_editing) return m_start->setDropHot(true);
    if (!droppedProject(e->mimeData()).isEmpty() || fileimport::dropText(files).isEmpty()) return;
    QWidget *over = m_preview->isVisible() ? static_cast<QWidget *>(m_preview) : m_timeline->isVisible() ? static_cast<QWidget *>(m_timeline) : this;
    m_drop->showOver({over->mapToGlobal(QPoint()), over->size()}, files);
    m_reading = read(files);
    dragOver((dropFrom ? dropFrom : this)->mapToGlobal(e->position()).toPoint());
}
void MainWindow::dragOver(const QPoint &global) {
    m_dragAt = global;
    if (!m_drop->names()->isVisible() && !m_drop->isVisible()) return;
    const bool lanes = m_reading && m_timeline->dropOver(global, m_reading->good).has_value();
    m_drop->setZone(!lanes);
    m_drop->moveNames(global);
}
void MainWindow::dragMoveEvent(QDragMoveEvent *e) {
    e->acceptProposedAction();
    dragOver((dropFrom ? dropFrom : this)->mapToGlobal(e->position()).toPoint());
}
void MainWindow::dragLeaveEvent(QDragLeaveEvent *) { m_start->setDropHot(false); m_drop->hideAll(); m_timeline->dropLeave(); m_reading.reset(); }
void MainWindow::dropEvent(QDropEvent *e) {
    m_start->setDropHot(false);
    const auto at = m_reading && m_drop->names()->isVisible() ? m_timeline->dropOver((dropFrom ? dropFrom : this)->mapToGlobal(e->position()).toPoint(), {}) : std::nullopt;
    m_timeline->dropLeave();
    m_drop->hideAll();
    const QStringList files = droppedFiles(e->mimeData());
    if (files.isEmpty()) return;
    e->acceptProposedAction();
    // Проводник ждёт, пока мы не ответим, — открываем после
    QTimer::singleShot(0, this, [this, files, at] { importFiles(files, at); });
}

void MainWindow::quit() { m_workspace->leave([this] { m_quit = true; close(); }, Leaving::Quit); }

void MainWindow::closeEvent(QCloseEvent *e) {
    if (m_cues) { m_cues->finish(true); finishText(true); }
    if (!m_quit && m_editing) {
        // Первый крестик ведёт к списку проектов, второй закрывает программу
        e->ignore();
        m_workspace->leave([this] { showStart(); });
        return;
    }
    if (!m_quit && m_tasks->blocks(Leaving::Quit)) { e->ignore(); return quit(); }
    if (previewFull()) setPreviewFull(false);
    m_quit = false;
    savePlaces();
    m_quit = true;
    m_settings.save();
    m_loading = true;  // дальше окна закрываются, их места уже записаны
    for (Slot &s : m_panel) if (s.window) s.window->hide();
    e->accept();
    qApp->quit();
}

bool MainWindow::event(QEvent *e) {
    const bool r = FrameWindow::event(e);
    if (e->type() == QEvent::MouseButtonPress) {
        if (QApplication::focusWidget()) QApplication::focusWidget()->clearFocus();
        // Пустое место кадра и таймлайна снимает выделение. В боковых панелях правят выбранное: щелчок мимо поля его не трогает
        const QPoint at = static_cast<QMouseEvent *>(e)->position().toPoint();
        const auto in = [&](QWidget *w) { return w && w->window() == this && w->isVisible() && QRect(w->mapTo(this, QPoint(0, 0)), w->size()).contains(at); };
        const Slot &view = m_panel[int(Panel::Preview)];       // поле вокруг кадра — тоже просмотр
        const bool margin = m_built && m_editing && !view.floating && !view.hidden && m_fullWindow != this && q(core::layout(layoutIn()).preview).contains(at);
        if (m_built && static_cast<QMouseEvent *>(e)->button() == Qt::LeftButton && (in(m_preview) || in(m_timeline) || margin)) m_timeline->setPicked({});
    }
    return r;
}

void MainWindow::raiseFromOther() {
    const HWND h = hwnd();
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
    activateWindow();
}
