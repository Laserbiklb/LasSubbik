// «Перевести»: выбор способа, чат, DeepL в фоне, вставка готового. Правила — в core/translate, запросы — в hear/services.
#include "log.h"
#include "mainwindow.h"
#include "options.h"
#include "settingswindow.h"
#include "translatewindow.h"
#include "voiceover.h"
#include "tongue.h"
#include <QApplication>
#include <QLineEdit>

namespace {
QString ending(int n, const char *one, const char *few, const char *many) { const int a = n % 10, b = n % 100; return tx(a == 1 && b != 11 ? one : a >= 2 && a <= 4 && (b < 12 || b > 14) ? few : many).arg(n); }
const char *const kWays[] = {"chatgpt", "gemini", "deepl", "here"};
QString skipped(int n) { return n ? tx("trans.skipped").arg(n) : QString(); }
}  // namespace

struct MainWindow::Translating {
    core::Id project, at;                          // какой проект и что было открыто на таймлайне
    core::ToTranslate what;
    std::vector<core::Translated> got;
    std::optional<hear::ServiceTrouble> trouble;
    std::optional<neuro::Interpreted> here;        // переводила нейросеть на этом компьютере
    qint64 began = 0;
};

core::Project MainWindow::viewAt(const core::Id &at) const {
    if (m_workspace->at() == at) return m_workspace->project();
    if (at && !m_workspace->whole().get<core::Media>(at)) return {};           // составной удалили
    return core::viewOf(m_workspace->whole(), at);
}

bool MainWindow::editAt(const core::Id &at, core::Project p, const QString &title) {
    return m_workspace->at() == at ? m_workspace->edit(std::move(p), title) : m_workspace->editWhole(core::wholeOf(p), title);
}

namespace {
core::ToTranslate chosenOf(const core::Project &p, const std::set<core::Id> &only) {
    core::ToTranslate r = core::toTranslate(p);
    if (!only.empty()) std::erase_if(r.cues, [&](const core::CueToTranslate &c) { return !only.contains(c.id); });
    return r;
}
}  // namespace

void MainWindow::translate() {
    if (!m_editing || m_voice->refuse()) return;
    if (m_translateChat) { m_translateChat->raise(); m_translateChat->activateWindow(); return; }
    if (m_translating.lock()) return void(m_messages->show(core::MessageKind::Info, tx("trans.busy")));
    closeText();
    // Выделены реплики, хотя бы одна, — переводятся только они
    std::set<core::Id> only;
    for (const core::Id &id : m_timeline->picked()) if (m_workspace->project().get<core::Cue>(id)) only.insert(id);
    const int n = int(chosenOf(m_workspace->project(), only).cues.size());
    if (!n) return void(m_messages->show(core::MessageKind::Info, tx("trans.nothing")));
    int now = 0;
    for (int i = 0; i < 4; ++i) if (option(m_settings, "translateWay").toString() == QLatin1String(kWays[i])) now = i;
    const int model = m_library->find(kOffline[offlineModel(m_settings)]);
    const bool have = model >= 0 && m_library->item(model).state == Library::State::Ready;
    auto *w = new TranslateWindow(this, tx("trans.title").arg(ending(n, "trans.cue.one", "trans.cue.few", "trans.cue.many")), TranslateWindow::Way(now), m_settings.secret(QStringLiteral("deepl")),
                                  have ? tx("trans.here.ready") : tx("trans.here.text").arg(sizeText(model < 0 ? 0 : m_library->models()[std::size_t(model)].size())));
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->onWhere = [this] { if (openUrl) openUrl(QStringLiteral("https://www.deepl.com/pro-api")); };
    w->onRun = [this, only](TranslateWindow::Way way, const QString &key) {
        if (way == TranslateWindow::DeepL && !m_settings.setSecret(QStringLiteral("deepl"), key)) return false;
        m_settings.set(QStringLiteral("translateWay"), QLatin1String(kWays[way]));
        m_settings.saveSoon();
        // Сначала закроется окно выбора
        QTimer::singleShot(0, this, [this, way, only] { if (way == TranslateWindow::DeepL) translateDeepl(only); else if (way == TranslateWindow::Here) translateHere(only); else translateChat(way == TranslateWindow::Gemini, only); });
        return true;
    };
    m_translateWindow = w;
    w->ask();
}

void MainWindow::translateChat(bool gemini, const std::set<core::Id> &only) {
    if (!m_editing || m_translateChat) return;
    const core::ToTranslate what = chosenOf(m_workspace->project(), only);
    if (what.cues.empty()) return;
    const core::ChatRules rules{PromptsPage::prompt(m_settings, 0).toStdString(), tx("trans.rules.format").toStdString(), tx("trans.rules.tags").toStdString(), tx("trans.rules.part").toStdString()};
    auto *w = new ChatWindow(this, tx(gemini ? "trans.gemini" : "trans.gpt"), what, rules);
    w->setAttribute(Qt::WA_DeleteOnClose);
    const core::Id at = m_workspace->at();
    m_chatProject = m_workspace->session().opened();
    w->view = [this, at] { return m_workspace->hasProject() && m_workspace->session().opened() == m_chatProject ? viewAt(at) : core::Project(); };
    w->onSite = [this, gemini] { if (openUrl) openUrl(gemini ? QStringLiteral("https://gemini.google.com/app") : QStringLiteral("https://chatgpt.com/")); };
    w->onApply = [this, at](const std::vector<core::Translated> &all) {
        if (m_voice->refuse()) return -1;
        closeText();
        core::PlacedTranslation r = core::placeTranslated(viewAt(at), all);
        if (r.done && !editAt(at, std::move(r.project), tx("step.translate").arg(ending(r.done, "trans.of.one", "trans.of.many", "trans.of.many")))) return -1;
        m_hint->flash(tx("trans.done").arg(r.done) + skipped(r.skipped) + (r.done ? QStringLiteral(". ") + tx("trans.done.text") : QString()), 6000);
        return r.done;
    };
    m_translateChat = w;
    w->ask();
}

std::shared_ptr<MainWindow::Translating> MainWindow::beginTranslate(const std::set<core::Id> &only) {
    if (!m_editing || m_translating.lock()) return nullptr;
    closeText();
    auto l = std::make_shared<Translating>();
    l->project = m_workspace->session().opened();
    l->at = m_workspace->at();
    l->what = chosenOf(m_workspace->project(), only);
    if (l->what.cues.empty()) return nullptr;
    m_translating = l;
    return l;
}

void MainWindow::runTranslate(const std::shared_ptr<Translating> &l, bool gpu, std::function<void(TaskControl &)> work) {
    TaskSpec t;
    t.lane = gpu ? core::TaskLane::Gpu : core::TaskLane::Free;
    t.kind = "translate";
    t.text = {tx("trans.task"), tx("trans.task.note"), tx("trans.task.stop"), tx("trans.task.stop.text"), tx("trans.task.busy"), tx("trans.task.busy.text"), tx("trans.task.name")};
    t.work = std::move(work);
    t.done = [this, l](bool stopped) {
        m_translating.reset();
        if (!(m_workspace->session().opened() == l->project)) return;
        m_voice->later([this, l, stopped] { if (m_workspace->session().opened() == l->project) translatedBy(*l, stopped); });
    };
    m_tasks->start(std::move(t));
}

void MainWindow::translateHere(const std::set<core::Id> &only) {
    const int size = offlineModel(m_settings), model = m_library->find(kOffline[size]);
    if (model < 0) return;
    // Пока модель скачивалась, проект мог измениться: что переводить, смотрится заново
    m_library->need(tx("trans.need"), tx("trans.need.note"), {model}, {tx("subs.translate"), [this, size, model, only] {
        if (m_voice->refuse()) return;
        const auto l = beginTranslate(only);
        if (!l) return;
        const neuro::Tongue say = tongue ? tongue() : neuro::realTongue(m_library->file(model, m_library->models()[std::size_t(model)].files[0].name.c_str()), neuro::Hunyuan(size));
        runTranslate(l, true, [l, say, bench = m_bench](TaskControl &c) {
            l->began = core::nowMs();
            l->here = neuro::interpret(*bench, say, l->what, c.stop(), [&](const neuro::Interpreting &i) {
                c.part(double(i.now - 1) / i.of);
                if (i.loading) return c.doing(tx(i.gpu ? "trans.do.load.gpu" : "trans.do.load.cpu"));
                c.doing(tx("trans.do.here").arg(i.now).arg(i.of));
            });
            l->got = l->here->got;
            l->began = core::nowMs() - l->began;   // дальше — сколько заняло
        });
    }});
}

void MainWindow::translateDeepl(const std::set<core::Id> &only) {
    const auto l = beginTranslate(only);
    if (!l) return;
    hear::Call call;
    call.wire = wire;
    call.key = m_settings.secret(QStringLiteral("deepl")).toStdString();
    call.secondMs = serviceSecond;
    runTranslate(l, false, [l, call](TaskControl &c) mutable {
        l->began = core::nowMs();
        call.stop = c.stop();
        const auto &cues = l->what.cues;
        try {
            for (std::size_t i = 0; i < cues.size();) {
                // До 40 реплик, а длинных — меньше: запрос у DeepL не больше 128 КБ
                std::vector<std::string> texts;
                std::size_t to = i, bytes = 0;
                for (; to < cues.size() && to - i < 40; ++to) {
                    std::string s = core::markupOf(cues[to].from, true);
                    if (to > i && bytes + s.size() > 60000) break;
                    bytes += s.size();
                    texts.push_back(std::move(s));
                }
                c.part(double(i) / double(cues.size()));
                c.doing(tx("trans.do").arg(i + 1).arg(to).arg(cues.size()));
                const auto done = hear::askDeepl(call, texts, core::before(l->what, cues[i].number, 6));
                for (std::size_t k = i; k < to; ++k) if (core::RichText r = core::fromMarkup(done[k - i], cues[k].from); !r.text.empty()) l->got.push_back({cues[k].id, cues[k].was, std::move(r)});
                i = to;
            }
        } catch (const hear::ServiceTrouble &e) { l->trouble = e; } catch (const hear::ServiceStopped &) {}
        l->began = core::nowMs() - l->began;       // дальше — сколько заняло
    });
}

void MainWindow::translatedBy(const Translating &l, bool stopped) {
    using K = core::MessageKind;
    using T = hear::ServiceTrouble;
    // Открытое поле помнит прежний текст и записало бы его поверх перевода; правят другую реплику — печатать не мешаем
    const core::Id open = videoText() ? videoText()->id() : m_cues->editor() ? m_cues->editor()->id() : core::Id();
    if (open && std::any_of(l.got.begin(), l.got.end(), [&](const core::Translated &t) { return t.id == open; })) closeText(); else writeOpen();
    core::PlacedTranslation r = core::placeTranslated(viewAt(l.at), l.got);
    if (r.done && !editAt(l.at, std::move(r.project), tx("step.translate").arg(ending(r.done, "trans.of.one", "trans.of.many", "trans.of.many")))) return;
    const QString part = (r.done ? tx("trans.part.ready").arg(r.done).arg(l.what.cues.size()) : QString()) + (r.done ? skipped(r.skipped) : QString());
    if (l.here && l.here->fellBack) { core::warn("translate.card"); if (!stopped) m_messages->show(K::Info, tx("trans.card.failed")); }
    if (l.here && !l.here->trouble.empty()) {
        core::warn("translate.here");
        return void(tell(K::Error, tx(l.here->kind == neuro::Trouble::NoHelper ? "subs.fail.helper" : l.here->kind == neuro::Trouble::Memory ? "trans.fail.memory" : "trans.fail"), part, {}, false, false, l.began));
    }
    if (!l.trouble) {
        if (stopped) tell(K::Info, tx("trans.stopped"), part, {}, false, false, l.began);
        else tell(r.done ? K::Done : K::Info, tx("trans.done").arg(r.done) + skipped(r.skipped), r.done ? (l.here ? tx("trans.here.on").arg(tx(l.here->gpu && l.here->cpu ? "subs.on.both" : l.here->gpu ? "subs.on.gpu" : "subs.on.cpu")) + QStringLiteral(" ") : QString()) + tx("trans.done.text") : QString(), {}, false, false, l.began);
        return;
    }
    core::warn("translate.online");
    const T &t = *l.trouble;
    const QString name = tx("trans.deepl"), why = QString::fromUtf8(t.what()).simplified();
    if (t.kind == T::NoLink && !QApplication::activeModalWidget()) {
        if (!part.isEmpty()) m_messages->show(K::Info, part);
        std::set<core::Id> left;
        for (const auto &c : l.what.cues) left.insert(c.id);
        for (const auto &c : l.got) left.erase(c.id);
        auto go = [this, left, id = l.project, at = l.at](bool) { if (m_workspace->session().opened() == id && m_workspace->at() == at) translateHere(left); };
        m_subsQuestion = new Question(this, tx("subs.lost.title").arg(name), tx(l.got.empty() ? "trans.lost.all" : "trans.lost.rest"), {{tx("cancel"), {}}, {tx("trans.lost.here"), std::move(go)}});
        m_subsQuestion->setAttribute(Qt::WA_DeleteOnClose);
        m_subsQuestion->ask();
        return;
    }
    QString title;
    QList<MessageAction> actions;
    switch (t.kind) {
    case T::Key: title = tx("trans.bad.key"); actions << MessageAction{tx("set.key.deepl"), [this] { openSettings(SettingsWindow::Translate); }, {}}; break;
    case T::Limit: title = tx("trans.bad.limit"); break;
    case T::NoLink: title = tx("subs.lost.title").arg(name); break;
    default: title = t.code ? tx("subs.bad.code").arg(name).arg(t.code) + (why.isEmpty() ? QString() : QStringLiteral(": ") + why) : tx("subs.bad.tls").arg(name, why); break;
    }
    tell(K::Error, title, part, actions, false, false, l.began);
}

// Проект закрывают, а в поле — ответ, который не вставили
bool MainWindow::keepChat(std::function<void()> again) {
    if (!m_translateChat) return false;
    if (!m_translateChat->unapplied()) return false;
    auto *q = new Question(this, tx("trans.leave").arg(m_translateChat->service()), tx("trans.leave.text"), {{tx("cancel"), {}}, {tx("chat.close"), [this, again = std::move(again)](bool) {
        if (m_translateChat) { m_translateChat->field()->clear(); m_translateChat->close(); }
        again();
    }}});
    q->setAttribute(Qt::WA_DeleteOnClose);
    m_subsQuestion = q;
    q->ask();
    return true;
}
