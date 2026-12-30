// Окно программы и гайд: открыть, «Попробовать», показ главы при первом заходе на вкладку.
#include "guide.h"
#include "mainwindow.h"
#include "options.h"
#include <QApplication>
#include <QTimer>

namespace {
// Какая глава у вкладки, от нуля
int chapterOf(Tab t) { return t == Tab::Clean ? 8 : t == Tab::Decor ? 11 : t == Tab::Sound ? 12 : 3; }
std::optional<Tab> tabOf(const QString &s) {
    if (s == u"subs") return Tab::Subs;
    if (s == u"clean") return Tab::Clean;
    if (s == u"decor") return Tab::Decor;
    if (s == u"sound") return Tab::Sound;
    return {};
}
}  // namespace

void MainWindow::openGuide(int chapter) {
    if (previewFull()) setPreviewFull(false);
    if (m_light) m_light->close();
    if (!m_guide) {
        const auto key = [this](const QString &id) { return m_commands.key(id); };
        m_guide = new GuideWindow(this, guideChapters(key), optionOn(m_settings, "guideFirst"));
        m_guide->choose(chapter < 0 ? m_settings.value(QStringLiteral("guideChapter")).toInt(0) : chapter);
        m_guide->onChapter = [this](int i) { m_settings.set(QStringLiteral("guideChapter"), i); };
        m_guide->onFirst = [this](bool on) { guideFirst(on); };
        m_guide->onTry = [this](int i) { tryGuide(i); };
    } else if (chapter >= 0) m_guide->choose(chapter);
    if (m_guide->isVisible()) { m_guide->raise(); m_guide->activateWindow(); return; }
    // Там, где оставили; с самого начала — посередине
    const QSize b = m_guide->body().size();
    QPoint at((width() - b.width()) / 2, qMax(0, (height() - b.height()) / 2));
    if (const QJsonArray a = m_settings.value(QStringLiteral("guidePlace")).toArray(); a.size() == 2) at = {a[0].toInt(), a[1].toInt()};
    const QRect room = screen()->availableGeometry().translated(-mapToGlobal(QPoint()));
    at = {qBound(room.left(), at.x(), qMax(room.left(), room.right() - b.width())), qBound(room.top(), at.y(), qMax(room.top(), room.bottom() - b.height()))};
    m_guide->openAt(at, false, false);
    connect(m_guide, &Dialog::closed, this, &MainWindow::keepGuidePlace, Qt::UniqueConnection);
}

void MainWindow::keepGuidePlace() {
    if (!m_guide) return;
    const QPoint p = mapFromGlobal(m_guide->mapToGlobal(m_guide->body().topLeft()));
    m_settings.set(QStringLiteral("guidePlace"), QJsonArray{p.x(), p.y()});
}

void MainWindow::guideFirst(bool on) {
    m_settings.set(QStringLiteral("guideFirst"), on);
    if (m_guide) m_guide->firstBox()->setChecked(on);
    if (m_settingsWindow) m_settingsWindow->help()->setGuideFirst(on);
}

// Сама в проекте ничего не меняет: только открывает вкладку и показывает место
void MainWindow::tryGuide(int chapter) {
    if (!m_guide) return;
    const GuideChapter c = m_guide->now();
    if (c.film && (!m_editing || m_player->empty())) { m_messages->show(core::MessageKind::Info, tx("pen.no.video")); return; }
    if (m_player->recording()) return void(m_voice->refuse());
    if (m_player->playing()) m_player->pause();
    if (m_settingsWindow) m_settingsWindow->close();
    m_guide->hide();
    if (m_editing) {
        setPencil(false);
        if (const auto t = tabOf(c.tab)) { seenGuide(*t); setTab(*t); }
    }
    raise();
    activateWindow();
    // Вкладка встаёт на место за один проход
    QTimer::singleShot(0, this, [this, c, chapter] {
        motion::hush(this);
        QWidget *w = guideTarget(this, c.targets);
        if (!w && m_editing) {                                  // панель спрятана
            for (const Panel p : {Panel::Left, Panel::Right, Panel::Timeline}) setPanelVisible(p, true);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
            w = guideTarget(this, c.targets);
        }
        if (!w) return openGuide(chapter);
        if (!w->isEnabled() && c.tab == u"subs" && m_timeline->picked().empty()) {      // панель надписи ждёт надпись — берём первую
            const core::Cue *first = nullptr;
            m_workspace->project().each<core::Cue>([&](const core::Cue &x) { if (!first || x.start < first->start) first = &x; });
            if (first) {
                m_timeline->setPicked({first->id});
                QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
                if (QWidget *again = guideTarget(this, c.targets)) w = again;
            }
        }
        if (!w->isEnabled()) {                                  // показывать на кнопку, которую не нажать, незачем
            openGuide(chapter);
            return void(m_messages->show(core::MessageKind::Info, tx("guide.not.now"), c.tab == u"subs" && !m_workspace->project().table(core::Kind::Cue).size() ? tx("guide.no.subs") : QString()));
        }
        m_light = new GuideLight(this, w, c.head, c.text);
        m_light->onBack = [this, chapter] { openGuide(chapter); };
        m_light->open();
    });
}

void MainWindow::seenGuide(Tab t) {
    QJsonArray seen = m_settings.value(QStringLiteral("guideSeen")).toArray();
    if (seen.contains(int(t))) return;
    seen.append(int(t));
    m_settings.set(QStringLiteral("guideSeen"), seen);
}

// Первый заход на вкладку: глава откроется, когда ничто не мешает — ни ролик, ни запись, ни другое окно
void MainWindow::offerGuide() {
    if (!m_guides) return;
    if (!m_guideWait) {
        m_guideWait = new QTimer(this);
        m_guideWait->setInterval(400);
        connect(m_guideWait, &QTimer::timeout, this, [this] {
            const bool wanted = m_editing && !m_player->empty() && optionOn(m_settings, "guideFirst") && !m_settings.value(QStringLiteral("guideSeen")).toArray().contains(int(m_tab));
            if (!wanted) { if (m_editing && !m_player->empty()) m_guideWait->stop(); return; }
            if (m_player->playing() || m_player->recording() || importing() || previewFull() || m_light || QApplication::activeModalWidget() || QApplication::activePopupWidget() || QApplication::activeWindow() != this || QApplication::mouseButtons()) return;
            m_guideWait->stop();
            seenGuide(m_tab);
            openGuide(chapterOf(m_tab));
        });
    }
    m_guideWait->start();
}
void MainWindow::allowGuides() { m_guides = true; offerGuide(); }
