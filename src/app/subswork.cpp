// Окно программы и файлы субтитров: загрузить, вместе с видео и без, сохранить. Меню «Автосубтитры ▾».
#include "procue.h"
#include "bindmenu.h"
#include "board.h"
#include "cueplace.h"
#include "colorpopup.h"
#include "dialog.h"
#include "mainwindow.h"
#include "subs.h"
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QStandardPaths>

namespace {
struct Read_ { QString path; core::CueFile file; bool lost = false; };       // lost — не открылся
using Reads = std::vector<Read_>;
QString nameOf(const QString &path) { return QFileInfo(path).fileName(); }
QString counted(int n, const char *one, const char *few, const char *many) { const int a = n % 10, b = n % 100; return tx(a == 1 && b != 11 ? one : a >= 2 && a <= 4 && (b < 12 || b > 14) ? few : many).arg(n); }
}  // namespace

QString MainWindow::subsFolder() const {
    if (const QString f = m_settings.value(QStringLiteral("subsFolder")).toString(); !f.isEmpty() && QDir(f).exists()) return f;
    if (const auto &f = m_workspace->session().file(); !f.empty()) return QFileInfo(QString::fromStdWString(f.wstring())).path();
    if (const QString v = firstVideo(); !v.isEmpty() && QDir(QFileInfo(v).path()).exists()) return QFileInfo(v).path();
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

QString MainWindow::firstVideo() const {
    std::int64_t best = INT64_MAX;
    QString r;
    const core::Project &p = m_workspace->project();
    p.each<core::Clip>([&](const core::Clip &c) { if (const auto m = p.get<core::Media>(c.media); m && m->type == int(core::MediaType::Video) && c.start < best) { best = c.start; r = QString::fromStdString(m->path); } });
    return r;
}

void MainWindow::makeSubs() {
    // Под кнопками — счётчик и список; пока реплик нет, на их месте «Субтитров пока нет»
    auto *v = static_cast<QVBoxLayout *>(m_left->page(Tab::Subs)->layout());
    auto *all = new QWidget;
    all->setObjectName(QStringLiteral("cues"));
    auto *in = new QVBoxLayout(all);
    in->setContentsMargins(0, 0, 0, 0);
    in->setSpacing(6);
    auto *head = new QHBoxLayout;
    head->setContentsMargins(4, 0, 4, 0);
    auto *count = new Label({}, 12.5, 400, theme::kGray);
    count->setObjectName(QStringLiteral("count"));
    count->setFixedHeight(26);
    count->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    head->setSpacing(8);
    head->addWidget(count);
    auto *errors = new Button(Button::Link, {});
    errors->setObjectName(QStringLiteral("errors"));
    errors->setColor(QColor(0xf0, 0xb4, 0x29));
    errors->setPadding(0, 0);
    errors->setFontSize(12.5, 400);
    errors->setToolTip(tx("spell.count.tip"));
    errors->hide();
    connect(errors, &QAbstractButton::clicked, this, [this] { openSpelling(); });
    head->addWidget(errors);
    head->addStretch(1);
    auto *add = new Button(Button::Link, tx("cue.add"), QStringLiteral("plus"));
    add->setIconSize(13);
    add->setGap(4);
    add->setPadding(0, 0);
    add->setFontSize(12.5, 400);
    add->setToolTip(tx("cue.add.tip"));
    connect(add, &QAbstractButton::clicked, this, [this] { addCue(); });
    head->addWidget(add);
    in->addLayout(head);
    m_cues = new CueList;
    m_cues->setMinimumHeight(120);
    in->addWidget(m_cues, 1);
    board::addWide(v, all, 4, 1);
    all->hide();
    m_cues->onText = [this](const core::Id &id, const core::RichText &t) {
        core::Project p = m_workspace->project();
        const auto was = p.get<core::Cue>(id);
        const core::Json words = t.words.empty() ? core::Json() : core::toJson(t.words);
        if (!was || (was->text == t.text && was->words.dump() == words.dump())) return false;
        core::Cue c = *was;
        c.text = t.text;
        c.words = words;
        p.put(std::move(c));
        return m_workspace->edit(std::move(p), tx("step.cue.text"));
    };
    m_cues->onOriginal = [this](const core::Id &id, const QString &s) {
        core::Project p = m_workspace->project();
        const auto was = p.get<core::Cue>(id);
        if (!was || QString::fromStdString(was->original).trimmed().replace(u'\n', u' ') == s) return;
        core::Cue c = *was;
        c.original = s.toStdString();
        c.originalWords = {};                                  // оформление было у прежних слов
        p.put(std::move(c));
        m_workspace->edit(std::move(p), tx("step.cue.original"));
    };
    // Надпись на видео меняется, пока печатают. Всё стёрли — остаётся прежняя
    m_cues->onLive = [this](const core::Id &id, const core::RichText &t) {
        core::Project p = m_workspace->project();
        const auto was = id ? p.get<core::Cue>(id) : nullptr;
        if (!id) { if (m_cuesLive) { m_player->showLive(p); showGrips(p); } m_cuesLive = false; return; }
        if (!was) return;
        const bool placed = videoText() && m_look && m_look->placed && m_look->placed();
        if (placed) {
            core::Cue c = *was;
            c.text = t.text.empty() ? " " : t.text;
            c.words = t.words.empty() ? core::Json() : core::toJson(t.words);
            if (core::CueStyle look = core::styleOf(p, c); look.in || look.out || look.loop) { look.in = look.out = look.loop = 0; c.style = core::toJson(look); }
            p.put(std::move(c));
        } else if (!t.text.empty()) { core::Cue c = *was; c.text = t.text; c.words = t.words.empty() ? core::Json() : core::toJson(t.words); p.put(std::move(c)); }
        m_player->showLive(p, m_player->cursor());
        showGrips(p);                                          // рамка — по тому, что набрано
        m_cuesLive = true;
    };
    m_cues->onTime = [this](const core::Id &id, std::int64_t a, std::int64_t b) {
        core::Project p = m_workspace->project();
        const core::Retimed r = core::retime(p, id, a, b);
        if (r == core::Retimed::NoRoom) return tx("cue.time.room");
        if (r == core::Retimed::Short) return tx("cue.time.short");
        if (r == core::Retimed::Done && m_workspace->edit(std::move(p), tx("step.cue.time")) && !m_player->playing())
            if (const auto c = m_workspace->project().get<core::Cue>(id); c && (m_player->cursor() < c->start || m_player->cursor() >= c->end)) m_player->go(c->start, false);       // реплика уехала из-под курсора — её всё равно видно
        return QString();
    };
    makeSpelling();
    makeLook();
    m_cues->onLetters = [this] { showLetters(); };
    m_cues->who = [this] { const MenuItem m = whoItem(); return m.sub ? m.sub() : QList<MenuItem>(); };
    m_timeline->whoSpeaks = [this] { return whoItem(); };
    m_timeline->stick = [this] { return bindMenu(); };
    m_cues->onSplit = [this](const core::Id &id, std::size_t byte) { splitCue(id, byte); };
    m_cues->onBegin = [this] { finishText(true); };
    m_cues->keeps = [this](const QWidget *w) { return m_right->isAncestorOf(w); };
    m_cues->onEditing = [this] {
        // Какой реплика была, когда её открыли: иначе первую же правку вида из панели поле не заметит и запишет по-старому
        const auto *e = m_videoText ? nullptr : m_cues->editor();
        if (const auto c = e ? m_workspace->project().get<core::Cue>(e->id()) : nullptr) { m_typedOf = e->id(); m_typedWas = core::richOf(*c); }
        showLetters(); showHint(); if (!m_cues->editor()) m_hint->flash({}, 0);      // закрыли — сообщение о правке больше не нужно
    };
    m_cues->onBad = [this](const QString &s) { m_hint->flash(s); };
    m_cues->menu = [this](const core::Id &id) { return cueMenu(id); };
    m_cues->menuUnder = [this](const core::Id &id) { return originalMenu(id); };
    m_cues->onPick = [this](const core::Picked &s, const core::Id &id) {
        core::Picked units;                                    // вместе с соединёнными, как щелчок по таймлайну
        for (const core::Id &x : s) for (const core::Id &u : m_timeline->unit(x)) units.insert(u);
        m_timeline->setPicked(units, id);
        const auto c = id ? m_workspace->project().get<core::Cue>(id) : nullptr;
        if (c && !m_player->playing()) m_player->go(c->start, false);
    };
    pickSubs = [this] {
        const QStringList f = QFileDialog::getOpenFileNames(this, tx("subs.pick"), subsFolder(), tx("subs.filter"));
        return f;
    };
    pickSubsSave = [this](const QString &name) {
        QString kind;
        const QString f = QFileDialog::getSaveFileName(this, tx("subs.save.title"), name, tx("subs.save.srt") + QStringLiteral(";;") + tx("subs.save.vtt"), &kind);
        return std::pair{f, kind == tx("subs.save.vtt")};
    };
    if (auto *b = m_left->page(Tab::Subs)->findChild<QAbstractButton *>(QStringLiteral("load"))) connect(b, &QAbstractButton::clicked, this, [this] { m_commands.trigger(QStringLiteral("subs.load")); });
    if (auto *b = m_left->page(Tab::Subs)->findChild<QAbstractButton *>(QStringLiteral("own"))) connect(b, &QAbstractButton::clicked, this, [this] { addCue(); });
    m_timeline->onCueText = [this](const core::Id &id) { QTimer::singleShot(0, this, [this, id] { setTab(Tab::Subs); editOnLane(id); }); };
    m_timeline->onPress = [this] { finishText(true); };       // щёлкнули мимо поля — записано
    m_timeline->onText = [this](std::int64_t at, const core::Id &lane) { addCueAt(at, lane); };
    if (auto *b = m_left->page(Tab::Subs)->findChild<QAbstractButton *>(QStringLiteral("source"))) connect(b, &QAbstractButton::pressed, this, [this, b] {
        auto *m = new Menu(b);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->set(subsMenu());
        m->setChecks(true);
        m->setMinWidth(318);
        connect(m, &Menu::closed, b, [b] { b->setDown(false); });
        QWidget *first = b->parentWidget()->findChild<QWidget *>(QStringLiteral("auto"));
        const QPoint at = (first ? first : b)->mapToGlobal(QPoint(0, 0));
        m->popupAt(at + QPoint(0, b->height() + 4), at.y() - 4);
    });
}

void MainWindow::showSubs() {
    if (!m_cues) return;
    const core::Project &p = m_workspace->project();
    const core::Id shown = m_workspace->at() ? m_workspace->at() : m_workspace->session().opened();
    const bool other = !(shown == m_cuesIn);
    bool changed = std::exchange(m_cuesAgain, false) || other;
    const auto differs = [&](const core::ObjectPtr &, const core::ObjectPtr &) { changed = true; };
    for (const core::Kind k : {core::Kind::Cue, core::Kind::Track, core::Kind::Person}) if (!changed) core::Table::diff(m_cuesOf.table(k), p.table(k), differs);
    if (changed) {
        m_cues->show(p, {optionOn(m_settings, "timeInFrames"), optionOn(m_settings, "showOriginal"), optionOn(m_settings, "motion")}, other);
        m_cuesOf = p;
        m_cuesIn = shown;
        const int n = m_cues->count();
        m_text->setLines(m_cues->lines());
        QWidget *page = m_left->page(Tab::Subs);
        const auto part = [&](const char *name) { return page->findChild<QWidget *>(QLatin1String(name)); };
        part("empty")->setVisible(!n);
        part("cues")->setVisible(n);
        if (auto *l = dynamic_cast<Label *>(part("count"))) l->setText(counted(n, "cue.one", "cue.few", "cue.many"));
        // Синим — следующий шаг: распознать, потом перевести
        bool foreign = false;
        p.each<core::Cue>([&](const core::Cue &c) {
            if (foreign || !c.original.empty()) return;
            int latin = 0, russian = 0;
            for (const char x : c.text) { const auto k = static_cast<unsigned char>(x); latin += (k >= 'a' && k <= 'z') || (k >= 'A' && k <= 'Z'); russian += k >= 0xD0 && k <= 0xD3; }     // первый байт русской буквы
            if (latin <= russian) return;
            const auto t = p.get<core::Track>(c.track);
            foreign = t && !t->locked;
        });
        for (const char *name : {"auto", "source"}) if (auto *b = dynamic_cast<Button *>(part(name))) b->setKind(n ? Button::Normal : Button::Primary);
        if (auto *b = dynamic_cast<Button *>(part("translate"))) { b->setKind(foreign ? Button::Primary : Button::Normal); b->setEnabled(n > 0); }
    }
    followTyped(p);
    m_cues->setPicked(m_timeline->picked(), m_timeline->taken());
    if (m_look) m_look->show(p, m_timeline->picked(), m_timeline->taken());
    if (videoText() && !p.get<core::Cue>(videoText()->id())) finishText(false);      // реплику удалили
    else if (videoText() && !m_timeline->picked().contains(videoText()->id())) finishText(true);      // выбрали другое
    if (m_look) showGrips(p);
}

CueField *MainWindow::typing() const { return videoText() ? videoText()->field() : m_cues && m_cues->editor() ? m_cues->editor()->field() : nullptr; }
void MainWindow::showLetters() {
    if (m_look) m_look->lettersChanged();
}

void MainWindow::makeLook() {
    m_look = new ProCue(m_right->page(Tab::Subs), m_settings, this);
    m_look->field = [this] { return typing(); };
    m_look->placed = [this] { return m_videoText && !m_textLane; };
    m_look->typed = [this] { return videoText() ? videoText()->id() : m_cues && m_cues->editor() ? m_cues->editor()->id() : core::Id(); };
    m_look->refuse = [this] { return m_voice->refuse(); };
    m_look->onOriginal = [this](const core::Id &id) { editOriginal(id); };
    m_look->onEdit = [this](core::Project p, const QString &title, const QString &merge) { if (!m_workspace->edit(std::move(p), title, merge)) { m_player->showLive(m_workspace->project()); showSubs(); } };
    m_look->onLive = [this](const core::Project &p) { m_player->showLive(p); showGrips(p); };
    m_look->shownAt = [this] {
        const core::Project &p = m_workspace->project();
        const core::Id one = m_timeline->picked().size() == 1 ? *m_timeline->picked().begin() : m_timeline->taken();      // выделили рамкой — щелчка не было
        for (const auto &s : letters::shownAt(p, letters::cuesAt(p, m_player->place()), m_player->place(), *letters::systemFonts())) if (s.cue->id == one) {
            const core::FrameBox b = captionBox(p, s);
            const core::Rect f = m_player->frameRect();
            const double k = m_preview->devicePixelRatioF(), x = double(f.w) / p.settings()->width / k, y = double(f.h) / p.settings()->height / k;
            const auto [l, r] = std::minmax({b.x[0], b.x[1], b.x[2], b.x[3]});
            const auto [t, d] = std::minmax({b.y[0], b.y[1], b.y[2], b.y[3]});
            return QRect(m_preview->mapToGlobal(QPoint(qRound(f.x / k + l * x), qRound(f.y / k + t * y))), QSize(qRound((r - l) * x), qRound((d - t) * y)));
        }
        return QRect();
    };
    m_look->where = [this] { return core::KeyPlace{m_player->place(), m_autokey}; };
    m_look->onDemo = [this](const core::Project &p, const letters::Demo &d) {
        if (m_player->playing()) return;
        double length = 0;
        const auto all = letters::shownAt(p, letters::cuesAt(p, m_player->place()), m_player->place(), *letters::systemFonts());
        for (const auto &s : all) length = std::max(length, letters::demoLength(s, d));
        if (all.empty()) m_hint->flash(tx("appear.no.cue"));
        else m_player->playDemo(d, length);
    };
    m_look->onDemoEnd = [this] { m_player->stopDemo(); };
    m_look->onHint = [this](const QString &s) { if (s.isEmpty()) showHint(); else m_hint->setHint(s); };
    m_look->askName = [this](std::function<void(const QString &)> then) {
        auto *w = new NameDialog(this, tx("style.save.title"), tx("style.save.name"));
        w->setAttribute(Qt::WA_DeleteOnClose);
        w->field()->setMaxLength(40);
        w->field()->setText(m_look->styleName());          // стоит сохранённый — его и перезаписать
        w->onName = std::move(then);
        m_nameDialog = w;
        w->ask();
    };
    m_look->onNewStyle = [this] { m_workspace->session().subs = LookTab::forNew(m_settings); };
    m_look->onNewStyle();
    m_look->show({}, {}, {});
}

void MainWindow::splitCue(const core::Id &id, std::size_t byte) {
    if (m_voice->refuse()) return;
    core::Project p = m_workspace->project();
    const core::Split r = core::splitCue(p, id, byte);
    if (r != core::Split::Done) return void(m_messages->show(core::MessageKind::Info, tx("cue.split.no"), tx(r == core::Split::Short ? "cue.split.short" : "cue.split.word")));
    m_workspace->edit(std::move(p), tx("cue.split"));
}
void MainWindow::joinCue(const core::Id &id) {
    if (m_voice->refuse()) return;
    core::Project p = m_workspace->project();
    if (core::joinCue(p, id) && m_workspace->edit(std::move(p), tx("cue.join"))) m_timeline->setPicked({id});
}

// Правится только английский: в списке слева
void MainWindow::editOriginal(const core::Id &id) {
    if (m_voice->refuse()) return;
    if (!optionOn(m_settings, "showOriginal")) m_settings.set(QStringLiteral("showOriginal"), true);
    if (m_panel[int(Panel::Left)].hidden) setPanelVisible(Panel::Left, true);
    finishText(true);
    m_cues->editOriginal(id);
}
// Правая кнопка по серой строке: только о ней
QList<MenuItem> MainWindow::originalMenu(const core::Id &id) {
    const auto c = m_workspace->project().get<core::Cue>(id);
    const auto t = c ? m_workspace->project().get<core::Track>(c->track) : nullptr;
    const bool open = t && !t->locked;
    QList<MenuItem> l;
    const auto item = [&](const char *text, bool can, std::function<void()> run) { MenuItem m; m.text = tx(text); m.enabled = can; m.run = std::move(run); l << m; };
    if (!c) return l;
    item("cue.original.edit", open, [this, id] { editOriginal(id); });
    item("cue.original.copy", true, [this, s = QString::fromStdString(c->original).trimmed()] { QApplication::clipboard()->setText(s); m_hint->flash(tx("cue.original.copied")); });
    l << MenuItem::separator();
    item("cue.original.drop", open, [this, id] { if (!m_voice->refuse()) m_cues->onOriginal(id, {}); });
    item("cue.original.hide", true, [this] { m_settings.set(QStringLiteral("showOriginal"), false); });
    return l;
}

QList<MenuItem> MainWindow::cueMenu(const core::Id &id) {
    const core::Project &p = m_workspace->project();
    const auto c = p.get<core::Cue>(id);
    const auto t = c ? p.get<core::Track>(c->track) : nullptr;
    const bool open = t && !t->locked, foreign = c && !QString::fromStdString(c->original).trimmed().isEmpty();
    QList<MenuItem> l;
    const auto item = [&](const char *text, std::function<void()> run, bool ready = true, bool on = false) { MenuItem m; m.text = tx(text); m.enabled = bool(run); if (!ready) m.hint = tx("not.ready"); m.checked = on; m.run = std::move(run); l << m; };
    item("cue.edit", open ? std::function<void()>([this, id] { m_cues->edit(id); }) : nullptr);
    item(foreign ? "cue.original.edit" : "cue.original.add", open ? std::function<void()>([this, id] { editOriginal(id); }) : nullptr);
    l << whoItem();
    l << MenuItem::separator();
    if (foreign) item("cue.original.copy", [this, s = QString::fromStdString(c->original).trimmed()] { QApplication::clipboard()->setText(s); m_hint->flash(tx("cue.original.copied")); });
    item("cue.original.show", [this] { m_settings.set(QStringLiteral("showOriginal"), !optionOn(m_settings, "showOriginal")); }, true, optionOn(m_settings, "showOriginal"));
    item("cue.look.copy", [this, id] { copyLook(id); });
    item("cue.look.paste", open && m_lookCopied ? std::function<void()>([this] { pasteLook(); }) : nullptr);
    l << MenuItem::separator();
    item("cue.split", open ? std::function<void()>([this, id] { splitCue(id, core::kMiddle); }) : nullptr);
    l.last().hint = tx("cue.split.tip");
    item("cue.join", open && core::nextCue(p, id) ? std::function<void()>([this, id] { joinCue(id); }) : nullptr);
    item("menu.duplicate", open ? std::function<void()>([this] { m_timeline->duplicateMarked(); }) : nullptr);
    item("menu.delete", open ? std::function<void()>([this] { m_timeline->erasePicked(); }) : nullptr);
    return l;
}

MenuItem MainWindow::bindMenu() {
    const core::Picked &s = m_timeline->picked();
    return bindItem(m_workspace->project(), {s.begin(), s.end()}, m_player->place(), [this](const char *title, const std::function<void(core::Project &)> &f, const char *said) { editBind(title, f, said); });
}
void MainWindow::editBind(const char *title, const std::function<void(core::Project &)> &f, const char *said) {
    bool done = false;
    if (!m_voice->refuse()) { core::Project p = m_workspace->project(); f(p); done = m_workspace->edit(std::move(p), tx(title)); }
    if (done && said) m_hint->flash(tx(said), 5000);
    if (!done) { showPro(); showDecor(); showClean(); }        // галочка в панели уже переключилась — вернуть как было
    showGrips(m_workspace->project());
}

MenuItem MainWindow::whoItem() {
    const core::Project &p = m_workspace->project();
    core::Picked cues;                             // незапертые реплики выделения
    for (const core::Id &id : m_timeline->picked()) if (const auto c = p.get<core::Cue>(id)) if (const auto t = p.get<core::Track>(c->track); t && !t->locked) cues.insert(id);
    MenuItem m;
    m.text = tx("cue.who");
    m.enabled = !cues.empty();
    m.subWidth = 190;
    if (cues.empty()) return m;
    m.sub = [this, cues] {
        const core::Project &now = m_workspace->project();
        std::set<core::Id> speak;
        for (const core::Id &id : cues) if (const auto c = now.get<core::Cue>(id)) speak.insert(core::speakerOf(now, *c) ? c->speaker : core::Id{});
        const auto set = [this, cues](const core::Id &who) {
            core::Project next = m_workspace->project();
            if (core::setSpeaker(next, cues, who)) m_workspace->edit(std::move(next), tx("step.person.cue"));
        };
        QList<MenuItem> l;
        const auto item = [&](const QString &text, std::function<void()> run) -> MenuItem & { MenuItem x; x.text = text; x.run = std::move(run); l << x; return l.last(); };
        const auto one = [&](const core::Id &who, const QString &name, int color) {
            MenuItem &x = item(name, [set, who] { set(who); });
            x.picture = people::dot(color);
            x.checked = speak.size() == 1 && *speak.begin() == who;
        };
        for (const auto &x : core::persons(now)) one(x->id, QString::fromStdString(x->name), x->color);
        one({}, tx("cue.nobody"), -1);
        l << MenuItem::separator();
        item(tx("person.new"), [this, cues] {
            core::Project next = m_workspace->project();
            core::setSpeaker(next, cues, core::newPerson(next, tx("person.word").toStdString()));
            m_workspace->edit(std::move(next), tx("step.person.new"));
        });
        item(tx("person.all"), [this] { openPeople(); });
        return l;
    };
    return m;
}

void MainWindow::openPeople() {
    if (m_people) { m_people->raise(); m_people->activateWindow(); return; }
    m_people = new PersonWindow(this);
    const auto change = [this](const char *step, const std::function<bool(core::Project &)> &f) { core::Project p = m_workspace->project(); if (f(p)) m_workspace->edit(std::move(p), tx(step)); };
    m_people->onPick = [this](const core::Id &who) {
        core::Picked cues;
        m_workspace->project().each<core::Cue>([&](const core::Cue &c) { if (c.speaker == who) cues.insert(c.id); });
        setTab(Tab::Subs);
        m_timeline->setPicked(cues);
    };
    m_people->onName = [change](const core::Id &who, const QString &name) { change("step.person.name", [&](core::Project &p) { return core::rename(p, who, name.toStdString()); }); };
    m_people->onColor = [change](const core::Id &who, int color) {
        change("step.person.color", [&](core::Project &p) { const auto x = p.get<core::Person>(who); if (!x || x->color == color) return false; core::Person n = *x; n.color = color; p.put(std::move(n)); return true; });
    };
    m_people->pickColor = [this](QWidget *at, const QRect &where, int now, std::function<void(int)> set) {
        auto *c = new ColorPopup(this, m_settings, QColor::fromRgb(QRgb(now) | 0xff000000u).name());
        c->onDone = [set](const QString &s) { set(int(QColor(s.left(7)).rgb() & 0xffffff)); };
        c->onHint = m_look->onHint;
        c->openAt(at, where);
    };
    // Реплики персонажа есть и внутри составных: правится весь проект
    m_people->onMerge = [this](const core::Id &from, const core::Id &into) {
        core::Project p = m_workspace->whole();
        core::mergePersons(p, from, into);
        m_workspace->editWhole(std::move(p), tx("step.person.merge"));
        if (m_people) m_people->setCurrent(into);
    };
    m_people->onDrop = [this](const core::Id &who) {
        core::Project p = m_workspace->whole();
        core::erasePerson(p, who);
        m_workspace->editWhole(std::move(p), tx("step.person.drop"));
    };
    m_people->refresh(m_workspace->project());
    // Выбрана реплика с персонажем — он и выбран
    if (const auto c = m_workspace->project().get<core::Cue>(m_cues->current())) if (core::speakerOf(m_workspace->project(), *c)) m_people->setCurrent(c->speaker);
    m_people->openAt({qBound(8, m_left->window() != this ? 8 : m_left->x() < width() / 2 ? m_left->geometry().right() + 18 : m_left->x() - 388, qMax(8, width() - 388)), 120}, false, false);
}

QList<MenuItem> MainWindow::subsMenu() {
    QList<MenuItem> l;
    const auto head = [&](const char *text) { if (!l.isEmpty()) l << MenuItem::separator(); MenuItem m; m.text = tx(text); m.enabled = false; l << m; };
    const auto item = [&](const char *text, const char *right = nullptr, std::function<void()> run = {}) { MenuItem m; m.text = tx(text); if (right) m.right = tx(right); m.enabled = bool(run); if (!run) m.hint = tx("not.ready"); m.run = std::move(run); l << m; };
    head("subs.from.speech");
    const auto place = [&](const char *text, const char *right, const char *where) { const QString w = QLatin1String(where); item(text, right, [this, w] { chooseAsr(w); }); l.last().checked = asrWhere() == w; };
    place("subs.here", nullptr, "here");
    place("subs.groq", "subs.groq.how", "groq");
    place("subs.assembly", "subs.assembly.how", "assemblyai");
    head("subs.from.picture");
    item("subs.burned", "subs.burned.how", [this] { findBurned(); });
    l.last().enabled = !m_player->empty();
    item("subs.frame", "subs.frame.how", [this] { readFrame(); });
    l.last().enabled = !m_player->empty();
    // Оба считаются на этом компьютере. Включили при онлайн-сервисе, а модели нет — предложить её сразу, а не посреди распознавания
    head("subs.during");
    const bool away = asrWhere() != QStringLiteral("here");
    const auto flip = [&](const char *text, const char *key, const char *model, const char *title) {
        item(text, nullptr, [this, away, key, model, title] {
            const bool on = !optionOn(m_settings, key);
            m_settings.set(QString::fromLatin1(key), on);
            if (on && away) m_library->need(tx(title), tx("subs.during.note"), {m_library->find(model)}, {});
        });
        l.last().checked = optionOn(m_settings, key);
    };
    flip("subs.who.now", "asrWho", "community-1", "who.need");
    flip("subs.words.now", "asrWords", "aligner-ultra", "subs.need.words");
    if (!away) { l.last().checked = true; l.last().enabled = false; l.last().hint = tx("subs.words.here"); }       // на этом компьютере время слов и так считается точно
    head("subs.who");
    item("subs.who.later", nullptr, [this] { nameVoices(); });
    if (!canName()) { l.last().enabled = false; l.last().hint = tx("who.empty"); }
    head("subs.file");
    item("subs.file.load", nullptr, [this] { m_commands.trigger(QStringLiteral("subs.load")); });
    item("subs.file.save", nullptr, [this] { m_commands.trigger(QStringLiteral("subs.save")); });
    l.last().enabled = m_commands.item(QStringLiteral("subs.save")).enabled;
    return l;
}

// «+ Реплика»: на месте курсора, сразу в правке. Воспроизведение не останавливается
void MainWindow::addCue() { addCueAt(m_player->playing() ? m_player->place() : m_player->cursor(), {}); }

// «Добавить текст здесь»: курсор переходит туда же, иначе надпись не видно, пока её пишут
void MainWindow::addCueAt(std::int64_t at, const core::Id &lane) {
    if (m_voice->refuse()) return;
    core::Project p = m_workspace->project();
    const core::Id id = core::addCue(p, at, tx("cue.new").toStdString(), {}, 2 * core::kFlicks, lane);
    const std::int64_t start = p.get<core::Cue>(id)->start;
    bool beside = false;
    p.each<core::Cue>([&](const core::Cue &c) { beside = beside || (!(c.id == id) && c.track == p.get<core::Cue>(id)->track && c.style.isNull()); });
    if (!beside) { core::Cue c = *p.get<core::Cue>(id); c.style = core::toJson(core::generalStyle(p)); p.put(std::move(c)); }
    if (!m_workspace->edit(std::move(p), tx("step.cue.add"))) return;
    if (!m_player->playing() && m_player->cursor() != start) m_player->go(start, false);
    setTab(Tab::Subs);
    m_timeline->setPicked({id});
    m_cues->edit(id);
}

// Читает в стороне. after — что сделать с прочитанным: добавить видео тем же шагом
void MainWindow::loadSubs(const QStringList &files, std::function<core::Added()> with) {
    if (files.isEmpty() || m_voice->refuse()) return;
    m_player->pause();
    m_settings.set(QStringLiteral("subsFolder"), QFileInfo(files[0]).path());
    auto got = std::make_shared<Reads>();
    ++m_importing;
    report::background(this, [got, files] {
        for (const QString &f : files) {
            Read_ r{f, {}, false};
            std::string bytes;
            r.lost = core::readFile(f.toStdWString(), bytes) != core::Error::None;
            if (!r.lost) r.file = core::readCues(bytes);
            got->push_back(std::move(r));
        }
        std::stable_sort(got->begin(), got->end(), [](const Read_ &a, const Read_ &b) { return core::nameBefore(nameOf(a.path).toStdString(), nameOf(b.path).toStdString()); });
    }, [this, got, with, id = m_workspace->session().opened()] {
        --m_importing;
        if (m_workspace->session().opened() != id) return;
        // Не загрузились: один файл — словами о нём, несколько — одной плашкой
        QStringList bad;
        std::vector<std::pair<QString, std::vector<core::FileCue>>> good;
        int count = 0;
        for (Read_ &r : *got) {
            using S = core::CueFile;
            if (!r.lost && r.file.state == S::Good) { count += int(r.file.cues.size()); good.push_back({r.path, std::move(r.file.cues)}); continue; }
            const bool empty = !r.lost && r.file.state == S::Empty;
            if (got->size() == 1) m_messages->show(empty ? core::MessageKind::Info : core::MessageKind::Error, tx(empty ? "subs.no.cues" : "subs.unread"), nameOf(r.path));
            else bad << tx(empty ? "subs.bad.empty" : "subs.bad.unread").arg(nameOf(r.path));
        }
        if (!bad.isEmpty()) m_messages->show(core::MessageKind::Error, tx("subs.bad"), bad.join(QStringLiteral("; ")));
        if (good.empty()) { if (with) m_voice->later([this, with] { m_workspace->edit(with().project, tx("step.add")); }); return; }
        const auto put = [this, good, with, files = int(good.size())](bool replace, bool load) {
            m_voice->later([this, good, with, replace, load, files] {
                const bool first = m_player->empty() && !core::hasCues(m_workspace->project());
                core::Added a;
                if (with) a = with(); else a.project = m_workspace->project();
                if (!load) { m_workspace->edit(a.project, tx("step.add")); return; }
                // Рядом с видео: у кого имя то же — от его начала, остальные — от начала первого
                std::vector<core::CueSource> sources;
                for (const auto &[path, cues] : good) {
                    std::int64_t at = with && !a.clips.empty() ? a.start : 0;
                    for (const core::Id &c : a.clips) {
                        const auto clip = a.project.get<core::Clip>(c);
                        const auto m = clip ? a.project.get<core::Media>(clip->media) : nullptr;
                        if (m && m->type == int(core::MediaType::Video) && nameOf(path).startsWith(QFileInfo(QString::fromStdString(m->path)).completeBaseName() + QLatin1Char('.'), Qt::CaseInsensitive)) { at = clip->start; break; }
                    }
                    sources.push_back({cues, at});
                }
                const core::LaidCues r = core::loadCues(a.project, sources, replace);
                m_workspace->edit(r.project, tx(with ? "step.add" : "step.subs.load"));
                if (first) setTab(Tab::Subs);
                m_timeline->fitAll();
                m_hint->flash(files > 1 ? tx("subs.loaded.files").arg(r.cues).arg(files) : r.tracks > 1 ? tx("subs.loaded.tracks").arg(r.cues).arg(r.tracks) : tx("subs.loaded").arg(r.cues), 5000);
            });
        };
        if (!core::hasCues(m_workspace->project())) return put(false, true);
        m_subsQuestion = new Question(this, tx(good.size() > 1 ? "subs.ask.many" : "subs.ask").arg(count), tx("subs.ask.text"),
                                      {{tx("cancel"), {}}, {tx("subs.ask.over"), [put](bool) { put(false, true); }}, {tx("subs.ask.replace"), [put](bool) { put(true, true); }}});
        if (with) m_subsQuestion->onCancel = [put] { put(false, false); };        // видео добавляется и без субтитров
        m_subsQuestion->ask();
    });
}

void MainWindow::offerInside(const std::vector<subsin::Source> &videos, const core::Added &a) {
    const auto tracks = subsin::tracks(videos);
    const int pictures = subsin::pictures(videos);
    if (tracks.empty()) { if (pictures) m_messages->show(core::MessageKind::Info, tx("subs.in.only.pictures"), tx("subs.in.only.pictures.text")); return; }
    if (m_subsIn) m_subsIn->close();
    QStringList names;
    for (const auto &t : tracks) names << t.name;
    m_subsIn = new SubsInWindow(this, names, pictures, [this, tracks, a](int i) {
        const auto &t = tracks[std::size_t(i)];
        for (const core::Id &c : a.clips) {
            const auto clip = a.project.get<core::Clip>(c);
            const auto m = clip ? a.project.get<core::Media>(clip->media) : nullptr;
            if (m && m->path == core::toUtf8(core::fs::path(t.path.toStdWString()))) return takeInside(t, c, clip->start);
        }
    });
    m_subsIn->ask();
}

void MainWindow::takeInside(const subsin::Track &t, const core::Id &clip, std::int64_t at) {
    struct Out { media::Fail fail = media::Fail::None; core::CueFile file; };
    auto out = std::make_shared<Out>();
    TaskSpec s;
    s.kind = "subs.in";
    s.text = {tx("subs.in.task"), tx("subs.in.note"), tx("subs.in.stop"), tx("subs.in.stop.text"), tx("subs.in.busy"), tx("subs.in.busy.text"), {}};
    s.work = [t, out](TaskControl &c) {
        media::RawTrack raw;
        out->fail = media::readSubs(t.path.toStdWString(), t.stream, raw, c.stop(), [&c](double p) { c.part(p); });
        if (out->fail == media::Fail::None) out->file = core::readTrack(raw.cues, raw.kind, raw.header);
    };
    s.done = [this, out, clip, at, open = m_workspace->at(), name = nameOf(t.path), id = m_workspace->session().opened()](bool stopped) {
        if (stopped || m_workspace->session().opened() != id) return;
        if (out->fail != media::Fail::None) { m_messages->show(core::MessageKind::Error, tx("subs.in.failed"), name); return; }
        if (out->file.state != core::CueFile::Good) { m_messages->show(core::MessageKind::Info, tx("subs.in.empty"), name); return; }
        const int count = int(out->file.cues.size());
        const auto put = [this, out, clip, at, open, count](bool replace) {
            m_voice->later([this, out, clip, at, open, count, replace] {
                const core::Project p = viewAt(open);
                if (!p.settings()) return;
                const auto now = p.get<core::Clip>(clip);          // пока доставали, клип могли передвинуть
                const core::LaidCues r = core::loadCues(p, {{out->file.cues, now ? now->start : at}}, replace);
                if (!editAt(open, r.project, tx("step.subs.in").arg(count))) return;
                m_hint->flash(r.tracks > 1 ? tx("subs.loaded.tracks").arg(r.cues).arg(r.tracks) : tx("subs.loaded").arg(r.cues), 5000);
            });
        };
        if (!core::hasCues(viewAt(open))) return put(false);
        m_subsQuestion = new Question(this, tx("subs.in.count").arg(count), tx("subs.ask.text"),
                                      {{tx("cancel"), {}}, {tx("subs.ask.over"), [put](bool) { put(false); }}, {tx("subs.ask.replace"), [put](bool) { put(true); }}});
        m_subsQuestion->ask();
    };
    m_tasks->start(std::move(s));
}

void MainWindow::saveSubs() {
    const auto cues = core::cuesToSave(m_workspace->project());
    const core::Grid grid(m_workspace->project());
    if (core::writeCues(cues, core::CueFormat::Srt, grid).empty()) { m_messages->show(core::MessageKind::Info, tx("subs.nothing")); return; }
    const QString video = firstVideo(), name = video.isEmpty() ? tx("subs.name") : QFileInfo(video).completeBaseName();
    auto [file, vtt] = pickSubsSave(subsFolder() + QLatin1Char('/') + name + QStringLiteral(".srt"));
    if (file.isEmpty()) return;
    // Вид — как выбрали в списке; другое расширение заменяется
    const QString ext = vtt ? QStringLiteral(".vtt") : QStringLiteral(".srt");
    for (const char *x : {".srt", ".vtt", ".ass", ".ssa", ".txt"}) if (file.endsWith(QLatin1String(x), Qt::CaseInsensitive)) { file.chop(4); break; }
    file += ext;
    m_settings.set(QStringLiteral("subsFolder"), QFileInfo(file).path());
    auto failed = std::make_shared<core::Error>(core::Error::None);
    report::background(this, [failed, cues, grid, vtt, to = file.toStdWString()] { *failed = core::writeFile(to, core::writeCues(cues, vtt ? core::CueFormat::Vtt : core::CueFormat::Srt, grid)); },
                       [this, failed, file] { if (*failed == core::Error::None) m_hint->flash(tx("subs.saved"), 3000); else m_messages->show(core::MessageKind::Error, tx("subs.save.failed"), reasonText(*failed, file)); });
}
