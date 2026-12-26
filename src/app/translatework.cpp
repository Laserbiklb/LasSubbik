// «Перевести»: выбор способа, чат, DeepL в фоне, вставка готового. Правила — в core/translate, запросы — в hear/services.
#include "log.h"
#include "mainwindow.h"
#include "options.h"
#include "settingswindow.h"
#include "translatewindow.h"
#include "voiceover.h"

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

void MainWindow::translate() {
    if (!m_editing || m_voice->refuse()) return;
    if (m_translateChat) { m_translateChat->raise(); m_translateChat->activateWindow(); return; }
    if (m_translating.lock()) return void(m_messages->show(core::MessageKind::Info, tx("trans.busy")));
    if (m_cues) { m_cues->finish(true); finishText(true); }
    const int n = int(core::toTranslate(m_workspace->project()).cues.size());
    if (!n) return void(m_messages->show(core::MessageKind::Info, tx("trans.nothing")));
    int now = 0;
    for (int i = 0; i < 4; ++i) if (option(m_settings, "translateWay").toString() == QLatin1String(kWays[i])) now = i;
    const int model = m_library->find("hy-mt3-1.8b");
    auto *w = new TranslateWindow(this, tx("trans.title").arg(ending(n, "trans.cue.one", "trans.cue.few", "trans.cue.many")), TranslateWindow::Way(now), m_settings.secret(QStringLiteral("deepl")),
                                  tx("trans.here.text").arg(sizeText(model < 0 ? 0 : m_library->models()[std::size_t(model)].size())));
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->onWhere = [this] { if (openUrl) openUrl(QStringLiteral("https://www.deepl.com/pro-api")); };
    w->onRun = [this](TranslateWindow::Way way, const QString &key) {
        if (way == TranslateWindow::DeepL && !m_settings.setSecret(QStringLiteral("deepl"), key)) return false;
        m_settings.set(QStringLiteral("translateWay"), QLatin1String(kWays[way]));
        m_settings.saveSoon();
        // Сначала закроется окно выбора
        QTimer::singleShot(0, this, [this, way] { if (way == TranslateWindow::DeepL) translateDeepl(); else if (way != TranslateWindow::Here) translateChat(way == TranslateWindow::Gemini); });
        return true;
    };
    m_translateWindow = w;
    w->ask();
}

void MainWindow::translateChat(bool gemini) {
    if (!m_editing || m_translateChat) return;
    const core::ToTranslate what = core::toTranslate(m_workspace->project());
    if (what.cues.empty()) return;
    const core::ChatRules rules{PromptsPage::prompt(m_settings, 0).toStdString(), tx("trans.rules.format").toStdString(), tx("trans.rules.tags").toStdString(), tx("trans.rules.part").toStdString()};
    auto *w = new ChatWindow(this, tx(gemini ? "trans.gemini" : "trans.gpt"), what, rules);
    w->setAttribute(Qt::WA_DeleteOnClose);
    const core::Id at = m_workspace->at();
    m_chatProject = m_workspace->session().id();
    w->view = [this, at] { return m_workspace->hasProject() && m_workspace->session().id() == m_chatProject ? viewAt(at) : core::Project(); };
    w->onSite = [this, gemini] { if (openUrl) openUrl(gemini ? QStringLiteral("https://gemini.google.com/app") : QStringLiteral("https://chatgpt.com/")); };
    w->onApply = [this, at](const std::vector<core::Translated> &all) {
        if (m_voice->refuse()) return -1;
        if (m_cues) { m_cues->finish(true); finishText(true); }
        core::PlacedTranslation r = core::placeTranslated(viewAt(at), all);
        if (r.done && !editAt(at, std::move(r.project), tx("step.translate").arg(ending(r.done, "trans.of.one", "trans.of.many", "trans.of.many")))) return -1;
        m_hint->flash(tx("trans.done").arg(r.done) + skipped(r.skipped) + (r.done ? QStringLiteral(". ") + tx("trans.done.text") : QString()), 6000);
        return r.done;
    };
    m_translateChat = w;
    w->ask();
}

void MainWindow::translateDeepl() {
    if (!m_editing || m_translating.lock()) return;
    auto l = std::make_shared<Translating>();
    l->project = m_workspace->session().id();
    l->at = m_workspace->at();
    l->what = core::toTranslate(m_workspace->project());
    if (l->what.cues.empty()) return;
    m_translating = l;
    TaskSpec t;
    t.kind = "translate";
    t.text = {tx("trans.task"), tx("trans.task.note"), tx("trans.task.stop"), tx("trans.task.stop.text"), tx("trans.task.busy"), tx("trans.task.busy.text"), tx("trans.task.name")};
    hear::Call call;
    call.wire = wire;
    call.key = m_settings.secret(QStringLiteral("deepl")).toStdString();
    call.secondMs = serviceSecond;
    t.work = [l, call](TaskControl &c) mutable {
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
    };
    t.done = [this, l](bool stopped) {
        m_translating.reset();
        if (!(m_workspace->session().id() == l->project)) return;
        m_voice->later([this, l, stopped] { if (m_workspace->session().id() == l->project) translatedBy(*l, stopped); });
    };
    m_tasks->start(std::move(t));
}

void MainWindow::translatedBy(const Translating &l, bool stopped) {
    using K = core::MessageKind;
    using T = hear::ServiceTrouble;
    core::PlacedTranslation r = core::placeTranslated(viewAt(l.at), l.got);
    if (r.done && !editAt(l.at, std::move(r.project), tx("step.translate").arg(ending(r.done, "trans.of.one", "trans.of.many", "trans.of.many")))) return;
    const QString part = (r.done ? tx("trans.part.ready").arg(r.done).arg(l.what.cues.size()) : QString()) + (r.done ? skipped(r.skipped) : QString());
    if (!l.trouble) {
        if (stopped) tell(K::Info, tx("trans.stopped"), part, {}, false, false, l.began);
        else tell(r.done ? K::Done : K::Info, tx("trans.done").arg(r.done) + skipped(r.skipped), r.done ? tx("trans.done.text") : QString(), {}, false, false, l.began);
        return;
    }
    core::warn("translate.online");
    const T &t = *l.trouble;
    const QString name = tx("trans.deepl"), why = QString::fromUtf8(t.what()).simplified();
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
