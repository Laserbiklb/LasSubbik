// Окно программы и проверка текста: счётчик ошибок над списком, окно «Проверка текста», исправления.
#include "cueplace.h"
#include "mainwindow.h"
#include "spellwindow.h"
#include <QCoreApplication>

void MainWindow::makeSpelling() {
    m_text = new TextCheck(m_settings, QCoreApplication::applicationDirPath() + QStringLiteral("/dictionaries"), this);
    m_cues->setSpelling(m_text);
    m_cues->onRemember = [this](const QString &w) { rememberWord(w); };
    connect(m_text, &TextCheck::changed, this, [this] { showErrors(); });
}

void MainWindow::showErrors() {
    m_cues->viewport()->update();
    if (auto *b = dynamic_cast<Button *>(m_left->page(Tab::Subs)->findChild<QWidget *>(QStringLiteral("errors")))) {
        const int n = m_text->count(), a = n % 10, h = n % 100;
        b->setText(tx(a == 1 && h != 11 ? "spell.count.one" : a >= 2 && a <= 4 && (h < 12 || h > 14) ? "spell.count.few" : "spell.count.many").arg(n));
        b->setVisible(n);
        b->updateGeometry();
    }
}

void MainWindow::rememberWord(const QString &w) {
    if (!m_text->remember(w)) tell(core::MessageKind::Info, tx("set.dict.full"), tx("set.dict.full.text").arg(5000), {}, false, false, 0);
}

void MainWindow::openSpelling() {
    if (m_spell) { m_spell->raise(); m_spell->activateWindow(); return; }
    if (m_text->lines().empty()) return m_hint->flash(tx("spell.empty"));
    m_spell = new SpellWindow(this, *m_text);
    m_spell->number = [this](const core::Id &id) { return m_cues->numberOf(id); };
    m_spell->locked = [this](const core::Id &id) { const auto c = m_workspace->project().get<core::Cue>(id); const auto t = c ? m_workspace->project().get<core::Track>(c->track) : nullptr; return !t || t->locked; };
    m_spell->onPick = [this](const core::Id &id) {
        const auto c = m_workspace->project().get<core::Cue>(id);
        if (!c || m_player->recording()) return;
        m_player->pause();
        setTab(Tab::Subs);
        m_timeline->setPicked(m_timeline->unit(id));
        const core::Grid g(m_workspace->project());
        m_player->go(g.snap(c->start + std::min(core::kFlicks / 5, (c->end - c->start) / 2)), false);
    };
    m_spell->onFix = [this](const SpellRow &r, const std::string &with) {
        if (m_voice->refuse()) return true;
        m_cues->finish(true);                      // открытая правка записывается первой
        finishText(true);
        core::Project p = m_workspace->project();
        const auto was = p.get<core::Cue>(r.cue);
        const auto t = was ? p.get<core::Track>(was->track) : nullptr;
        if (!t || t->locked || was->text != r.text) return false;
        core::RichText rich{was->text, core::wordsFrom(was->words, was->text.size())};
        if (!core::mend(rich, r.slip.from, r.slip.to, r.text.substr(r.slip.from, r.slip.to - r.slip.from), with) || rich.text.empty()) return false;
        core::Cue c = *was;
        c.text = rich.text;
        c.words = rich.words.empty() ? core::Json() : core::toJson(rich.words);
        p.put(std::move(c));
        return m_workspace->edit(std::move(p), tx("step.spell"));
    };
    m_spell->onRemember = [this](const QString &w) { rememberWord(w); };
    m_spell->onAgain = [this] { checkText(true); };
    connect(m_spell, &Dialog::closed, this, [this] { if (m_spellTask) m_tasks->stop(m_spellTask); });
    checkText(false);
    m_spell->open();
}

// all — всё заново; иначе только то, что ещё не видел LanguageTool: проверенное на лету показывается сразу
void MainWindow::checkText(bool all) {
    if (m_spellTask) return;
    auto texts = m_text->unchecked(all);
    if (texts.empty()) return;
    auto out = std::make_shared<TextChecked>();
    TaskSpec s;
    s.kind = "spell";
    s.window = false;                              // ход виден в самом окне и в полоске внизу
    s.ask = false;
    s.text.name = tx("spell.title");
    const auto say = [this](const QString &t) { if (m_spell) m_spell->setDoing(t); };
    s.work = [this, out, texts = std::move(texts), run = m_text->job(), say](TaskControl &c) mutable {
        *out = run(std::move(texts), c.stop(), [this, &c, say](int part, int of) {
            const QString t = of ? tx("spell.part").arg(part).arg(of) : tx("spell.words");
            c.doing(t);
            if (of) c.part(double(part - 1) / of);
            QMetaObject::invokeMethod(this, [this, say, t] { if (m_spellTask) say(t); }, Qt::QueuedConnection);
        });
    };
    s.done = [this, out, say](bool stopped) {
        m_spellTask = 0;
        if (m_spell) m_spell->setStopped(stopped);
        if (!stopped) m_text->take(std::move(*out));
        else if (m_spell) m_hint->flash(tx("spell.stopped"));
        say({});
    };
    if (m_spell) m_spell->setDoing(tx("spell.start"));
    m_spellTask = m_tasks->start(std::move(s));
}
