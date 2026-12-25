// Главное окно и шрифты: слежение за папками, окно «Шрифты», примерка на видео, кадр для карточки.
#include "captiondrag.h"
#include "fontwindow.h"
#include "library.h"
#include "looktab.h"
#include "mainwindow.h"
#include "procue.h"
#include "stage.h"
#include "still.h"
#include "timelinepanel.h"
#include "workspace.h"
#include <QGuiApplication>

void MainWindow::makeFonts() {
    m_fonts = new FontShop(m_settings, this);
    m_fonts->setFolder(m_library->folder(Library::Models));
    connect(m_library, &Library::changed, this, [this] { m_fonts->setFolder(m_library->folder(Library::Models)); });
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) { if (s == Qt::ApplicationActive) m_fonts->look(); });
    connect(m_fonts, &FontShop::changed, this, [this] {
        m_player->stage().refresh();                           // надписи — новыми буквами
        showSubs();
        showPro();
    });
    for (LookTab *t : {m_look, static_cast<LookTab *>(m_pro->cues)}) {
        if (!t) continue;
        t->fonts = m_fonts;
        t->onFontMenu = [this] { m_player->pause(); };
        t->onFonts = [this, t] { openFonts(t); };
    }
}

void MainWindow::openFonts(LookTab *tab) {
    if (m_fontWindow) return;
    m_player->pause();
    const core::Project project = m_workspace->project();
    const std::int64_t time = m_player->place();
    // Чью надпись показать в карточке: выбранную, иначе видимую под курсором, иначе — слова из «Образца»
    core::Id shown = tab->current();
    if (!shown) if (const auto all = letters::cuesAt(project, time); !all.empty()) shown = all.back()->id;
    const auto cue = shown ? project.get<core::Cue>(shown) : nullptr;
    FontWindow::Links l;
    l.now = QString::fromStdString(tab->style().face);
    if (cue) l.sample = QString::fromStdString(cue->text).section(u'\n', 0, 0).trimmed();
    l.bold = tab->style().bold;
    l.italic = tab->style().italic;
    l.live = [this, tab = QPointer<LookTab>(tab)](const QString &f) { if (tab) m_player->showLive(f.isEmpty() ? m_workspace->project() : tab->withFont(f)); };
    l.apply = [this, tab = QPointer<LookTab>(tab)](const QString &f) {
        if (!tab) return;
        if (tab->setFont(f)) m_hint->flash(tx("font.applied").arg(f));
    };
    if (!m_shots) m_shots = std::make_unique<player::Still>(m_player->stage().indexes(), [this]() -> std::optional<LUID> { const auto *b = m_player->stage().baker(); return b ? b->card() : std::nullopt; });
    l.picture = [this, project, time, cue, version = ++m_shotsOf](const QString &font, const QString &sample, const QSize &px, std::function<void(const QImage &)> done) {
        player::Still::Shot s;
        s.project = project;
        s.version = version;
        s.time = time;
        s.width = px.width();
        s.height = px.height();
        if (!font.isEmpty()) {
            core::CueStyle look = cue ? core::withKeys(core::styleOf(project, *cue), *cue, time) : core::generalStyle(project);
            look.face = font.toStdString();
            s.caption = {cue ? core::RichText{cue->text, core::wordsFrom(cue->words, cue->text.size())} : core::RichText{sample.toStdString(), {}}, look};
        }
        m_shots->ask(std::move(s), [done = std::move(done)](int w, int h, std::vector<std::uint32_t> dots) {
            QImage i;
            if (w > 0) i = QImage(reinterpret_cast<const uchar *>(dots.data()), w, h, w * 4, QImage::Format_RGB32).copy();
            QMetaObject::invokeMethod(qApp, [done, i] { done(i); }, Qt::QueuedConnection);
        });
    };
    m_fontWindow = new FontWindow(this, *m_fonts, std::move(l));
    m_fontWindow->ask();
}
