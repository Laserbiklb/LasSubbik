// Главное окно и шрифты: слежение за папками, окно «Шрифты», примерка на видео, кадр для карточки.
#include "captiondrag.h"
#include "cueeditor.h"
#include "cuelist.h"
#include "fontwindow.h"
#include "decortab.h"
#include "http.h"
#include "library.h"
#include "looktab.h"
#include "mainwindow.h"
#include "procue.h"
#include "stage.h"
#include "still.h"
#include "tasks.h"
#include "timelinepanel.h"
#include "voiceover.h"
#include "workspace.h"
#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>

void MainWindow::makeFonts() {
    m_fonts = new FontShop(m_settings, this);
    m_fonts->setFolder(m_library->folder(Library::Models));
    connect(m_library, &Library::changed, this, [this] { m_fonts->setFolder(m_library->folder(Library::Models)); });
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) { if (s == Qt::ApplicationActive) m_fonts->look(); });
    connect(m_fonts, &FontShop::changed, this, [this] {
        m_player->stage().refresh();                           // надписи — новыми буквами
        if (auto *b = m_player->stage().baker()) b->replan();
        showSubs();
        showPro();
        giveFonts();
    });
    m_fonts->net.tasks = m_tasks;
    m_fonts->net.http = [net = std::shared_ptr<core::Http>()]() mutable { if (!net) net = std::make_shared<WinHttp>(12000); return net; };       // молчит 12 с — запасной адрес
    m_fonts->net.tell = [this](const QString &s) { tell(core::MessageKind::Error, s, {}, {}, false, true, 0); };
    m_fonts->pickFiles = [](QWidget *over) { return QFileDialog::getOpenFileNames(over, tx("font.add.title"), {}, tx("font.add.filter")); };
    connect(m_fonts, &FontShop::failed, this, [this](const QStringList &names) {
        std::erase_if(m_later, [&](const Later &l) { return names.contains(QString::fromStdString(l.what.font), Qt::CaseInsensitive); });
        std::erase_if(m_laterWords, [&](const LaterWords &l) { return names.contains(l.font, Qt::CaseInsensitive); });
    });
    connect(m_workspace, &Workspace::openedProject, this, [this] { m_later.clear(); m_laterWords.clear(); });
    m_laterTimer.setInterval(100);
    connect(&m_laterTimer, &QTimer::timeout, this, [this] { giveFonts(); });
    m_library->fontSets = [this] {
        // Нужен проекту: шрифт надписи, персонажа, общего вида или слов — по файлу, которым программа рисует
        const core::Project &p = m_workspace->whole();
        std::set<std::string> faces{core::generalStyle(p).face, core::markOf(p).style.face};
        p.each<core::Person>([&](const core::Person &x) { if (!x.style.isNull()) faces.insert(core::styleFrom(x.style).face); });
        p.each<core::Cue>([&](const core::Cue &c) {
            faces.insert(core::styleOf(p, c).face);
            for (const auto &w : core::wordsFrom(c.words, c.text.size())) if (!w.look.face.empty()) faces.insert(w.look.face);
        });
        QSet<QString> used;
        if (m_workspace->hasProject()) for (const std::string &f : faces) for (const bool bold : {false, true}) for (const bool italic : {false, true})
            if (const auto face = letters::systemFonts()->face({f, bold, italic})) used << QFileInfo(QString::fromStdString(face->file().path)).fileName().toLower();
        QList<Library::FontSet> l;
        for (const QString &n : m_fonts->names()) {
            Library::FontSet s{n, {}, false};
            for (const QString &f : m_fonts->filesOf(n)) { s.files << QFileInfo(f).fileName(); s.used = s.used || used.contains(s.files.last().toLower()); }
            if (!s.files.isEmpty()) l << s;
        }
        return l;
    };
    // Знак тоже здесь: вкладка «Оформление» делается раньше шрифтов
    for (LookTab *t : {static_cast<LookTab *>(m_look), static_cast<LookTab *>(m_decor->mark())}) {
        if (!t) continue;
        t->fonts = m_fonts;
        t->before = [this] { writeOpen(); };
        // Показ без правки: на видео остаётся то, что сейчас в открытом поле
        t->onLive = [this, show = t->onLive](const core::Project &p) { core::Project q = p; putTyped(q); if (show) show(q); };
        t->onFontMenu = [this] { m_player->pause(); };
        t->onFonts = [this, t] { if (t->lettersOn() && typing()) openWordFonts(typing()); else openFonts(t); };
    }
}

core::Project MainWindow::fontStage(const core::FontLater &l) const {
    const core::Project &p = m_workspace->project();
    return l.was.contains(core::kMark) ? core::markStage(p, core::markOf(p)) : p;
}

void MainWindow::keepFonts() {
    if (!m_workspace->hasProject()) m_later.clear();
    std::erase_if(m_later, [this](Later &l) { return l.at == m_workspace->at() && !core::keepLater(fontStage(l.what), l.what); });       // открыт другой составной — подождёт
}

void MainWindow::giveFonts() {
    if (m_later.empty() && m_laterWords.empty()) return m_laterTimer.stop();
    const auto here = [this](const QString &f) { const auto *x = m_fonts->find(f); return x && x->here; };
    bool wait = false;
    const auto free = [this](const FontWindow *own) {
        if (!m_editing || m_voice->active() || m_workspace->busy() || m_timeline->busy() || QApplication::mouseButtons() != Qt::NoButton || QApplication::activePopupWidget()) return false;
        for (QWidget *w : QApplication::topLevelWidgets()) if (w != own && w->isVisible() && dynamic_cast<Dialog *>(w)) return false;
        return true;
    };
    for (std::size_t i = 0; i < m_laterWords.size();) {
        const LaterWords l = m_laterWords[i];
        if (!l.field && !(l.at == m_workspace->at())) { ++i; continue; }       // открыт другой составной: подождёт
        if (!l.field && here(l.font)) {                        // правку закрыли раньше: слова — в самой реплике
            if (!free(l.window) || videoText() || m_cues->editor()) { ++i; wait = true; continue; }       // печатают — подождёт
            m_laterWords.erase(m_laterWords.begin() + std::ptrdiff_t(i));
            const core::Project &p = m_workspace->project();
            const auto c = p.get<core::Cue>(l.cue);
            const auto t = c ? p.get<core::Track>(c->track) : nullptr;
            CueEditor e(c ? *c : core::Cue(), core::Grid(p), false, false, nullptr, true);
            if (!t || t->locked || e.field()->toPlainText() != l.text) continue;       // реплику изменили или удалили
            QTextCursor q = e.field()->textCursor();
            q.setPosition(l.from);
            q.setPosition(l.to, QTextCursor::KeepAnchor);
            e.field()->setTextCursor(q);
            e.field()->setFace(l.font);
            if (l.window) l.window->close();
            m_cues->onText(l.cue, e.text());
            m_fonts->used(l.font);
            m_hint->flash(tx("font.applied").arg(l.font));
            continue;
        }
        if (!l.field) { ++i; continue; }                       // ещё качается
        const auto same = [&] { const QTextCursor c = l.field ? l.field->textCursor() : QTextCursor(); return l.field && l.field->toPlainText() == l.text && c.selectionStart() == l.from && c.selectionEnd() == l.to; };
        if (same() && !here(l.font)) { ++i; continue; }
        if (same() && !free(l.window)) { ++i; wait = true; continue; }
        m_laterWords.erase(m_laterWords.begin() + std::ptrdiff_t(i));
        if (!same()) continue;
        if (l.window) l.window->close();
        l.field->setFace(l.font);
        m_fonts->used(l.font);
        m_hint->flash(tx("font.applied").arg(l.font));
    }
    for (std::size_t i = 0; i < m_later.size();) {
        const Later l = m_later[i];
        const QString font = QString::fromStdString(l.what.font);
        if (l.at != m_workspace->at() || !here(font)) { ++i; continue; }
        if (!free(l.window)) { ++i; wait = true; continue; }
        m_later.erase(m_later.begin() + std::ptrdiff_t(i));
        if (l.window) l.window->close();
        core::Project p = m_workspace->project();
        if (l.what.was.contains(core::kMark)) {                // водяной знак
            core::Project stage = fontStage(l.what);
            if (core::putLater(stage, l.what)) { core::setMark(p, core::markFrom(stage, core::markOf(p))); m_workspace->edit(std::move(p), tx("step.mark.font")); }
        } else if (core::putLater(p, l.what)) m_workspace->edit(std::move(p), tx("step.look.font"));
        m_fonts->used(font);
        m_hint->flash(tx("font.applied").arg(font));
        i = 0;                                                 // правка могла снять соседей
    }
    if (wait) m_laterTimer.start(); else m_laterTimer.stop();
}

void MainWindow::showFonts(FontWindow *w) {
    m_fontWindow = w;
    w->ask();
}

void MainWindow::openWordFonts(CueField *field) {
    if (m_fontWindow) return;
    m_player->pause();
    const auto f = QPointer<CueField>(field);
    const QTextCursor c = field->textCursor();
    const int from = c.selectionStart(), to = c.selectionEnd();
    const QString text = field->toPlainText();
    const core::Id cue = videoText() && videoText()->field() == field ? videoText()->id() : m_cues->editor() ? m_cues->editor()->id() : core::Id();
    const auto same = [f, from, to, text] { return f && f->toPlainText() == text && f->textCursor().selectionStart() == from && f->textCursor().selectionEnd() == to; };
    FontWindow::Links l;
    const std::string own = field->look().face;
    l.now = QString::fromStdString(own.empty() ? m_look->style().face : own);
    l.sample = (c.hasSelection() ? c.selectedText().replace(QChar(0x2029), u' ') : text.section(u'\n', 0, 0)).trimmed();
    l.bold = m_look->style().bold;
    l.italic = m_look->style().italic;
    l.live = [this, f, cue](const QString &font) {
        core::Project p = m_workspace->project();
        const auto was = p.get<core::Cue>(cue);
        if (!f || !was) return m_player->showLive(p);
        core::Cue c = *was;
        core::RichText t = f->rich();
        if (!font.isEmpty()) {
            // Выделенное, а без выделения — слово под курсором; места в поле считаются буквами, в реплике — байтами
            QTextCursor k = f->textCursor();
            if (!k.hasSelection()) k.select(QTextCursor::WordUnderCursor);
            const QString all = f->toPlainText();
            qsizetype lead = 0;
            while (lead < all.size() && all[lead].isSpace()) ++lead;
            const auto byte = [&](int at) { return std::size_t(QStringView(all).mid(lead, std::max<qsizetype>(0, at - lead)).toUtf8().size()); };
            const std::size_t a = byte(k.selectionStart()), b = byte(k.selectionEnd());
            core::RichText n;
            for (std::size_t i = 0; i < t.text.size();) {
                std::size_t e = i + 1;
                while (e < t.text.size() && (static_cast<unsigned char>(t.text[e]) & 0xC0) == 0x80) ++e;
                core::WordLook look = t.at(i);
                if (i >= a && i < b) look.face = font.toStdString();
                n.add(std::string_view(t.text).substr(i, e - i), look);
                i = e;
            }
            t = std::move(n);
        }
        c.text = t.text;
        c.words = t.words.empty() ? core::Json() : core::toJson(t.words);
        p.put(std::move(c));
        m_player->showLive(p);
    };
    const auto w = std::make_shared<QPointer<FontWindow>>();
    l.apply = [this, same, f](const QString &font) {
        std::erase_if(m_laterWords, [&](const LaterWords &x) { return x.field == f; });
        if (!same()) return;
        f->setFace(font);
        f->setFocus();
        m_fonts->used(font);
        m_hint->flash(tx("font.applied").arg(font));
    };
    l.later = [this, f, text, from, to, w, cue](const QString &font) {
        std::erase_if(m_laterWords, [&](const LaterWords &x) { return x.field == f; });
        m_laterWords.push_back({m_workspace->at(), cue, font, f, text, from, to, *w});
    };
    l.waits = [this, f, from, to](const QString &font) { return std::any_of(m_laterWords.begin(), m_laterWords.end(), [&](const LaterWords &x) { return x.field == f && x.from == from && x.to == to && x.font == font; }); };
    *w = new FontWindow(this, *m_fonts, std::move(l));
    showFonts(*w);
}

void MainWindow::openFonts(LookTab *tab) {
    if (m_fontWindow) return;
    m_player->pause();
    const core::Project project = m_workspace->project();
    const std::int64_t time = m_player->place();
    // Чью надпись показать в карточке: выбранную, иначе видимую под курсором, иначе — слова из «Образца»
    const bool mark = m_decor && tab == m_decor->mark();
    core::Id shown = mark ? core::Id() : tab->current();
    if (!shown) if (const auto all = letters::cuesAt(project, time); !all.empty()) shown = all.back()->id;
    const auto cue = shown ? project.get<core::Cue>(shown) : nullptr;
    FontWindow::Links l;
    l.now = QString::fromStdString(tab->style().face);
    if (mark) l.sample = QString::fromStdString(core::markOf(project).text);
    if (cue) l.sample = QString::fromStdString(cue->text).section(u'\n', 0, 0).trimmed();
    l.bold = tab->style().bold;
    l.italic = tab->style().italic;
    l.live = [this, tab = QPointer<LookTab>(tab)](const QString &f) {
        if (!tab) return;
        core::Project p = m_workspace->project();
        if (!f.isEmpty()) { if (m_decor && tab == m_decor->mark()) core::setMark(p, core::markFrom(tab->withFont(f), core::markOf(p))); else p = tab->withFont(f); }
        m_player->showLive(p);
    };
    // Кому применить, запоминается сейчас: пока качается, выделить могут другое
    const core::FontLater target = core::fontLater(mark ? core::markStage(project, core::markOf(project)) : project, tab->level(), tab->picked(), {time, m_autokey}, {});
    const auto w = std::make_shared<QPointer<FontWindow>>();
    const auto drop = [this, target, at = m_workspace->at()] {
        std::vector<core::FontLater> one(1);
        std::erase_if(m_later, [&](Later &x) { if (x.at != at) return false; one = {x.what}; core::dropLater(one, target); if (one.empty()) return true; x.what = one[0]; return false; });
    };
    l.later = [this, target, drop, at = m_workspace->at(), w](const QString &f) {
        drop();
        Later x{target, at, *w};
        x.what.font = f.toStdString();
        if (core::keepLater(fontStage(x.what), x.what)) m_later.push_back(std::move(x));
    };
    l.waits = [this, target](const QString &f) { return std::any_of(m_later.begin(), m_later.end(), [&](const Later &x) { return x.what.font == f.toStdString() && core::sameTargets(x.what, target); }); };
    l.apply = [this, drop, tab = QPointer<LookTab>(tab)](const QString &f) {
        drop();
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
    *w = new FontWindow(this, *m_fonts, std::move(l));
    showFonts(*w);
}
