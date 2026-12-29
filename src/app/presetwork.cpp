// Окно программы и пресеты: настройки куска или дорожки скопировать, вставить, сохранить под именем и поставить потом.
#include "presets.h"
#include "captiondrag.h"
#include "mainwindow.h"
#include "procue.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>

namespace {
constexpr const char *kPresets = "presets";
QJsonValue plain(const core::Json &j) { return QJsonDocument::fromJson("[" + QByteArray::fromStdString(j.dump()) + "]").array().at(0); }
core::Json ours(const QJsonValue &v) { core::Json j; core::Json::parse(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact).toStdString(), j); return j.array().empty() ? core::Json() : j.array()[0]; }
}  // namespace

// Сохранённые этого вида, по имени. У текста это те же стили, что в панели «Субтитров»
std::vector<std::pair<QString, core::Json>> MainWindow::presetsOf(core::PresetKind kind) const {
    std::vector<std::pair<QString, core::Json>> r;
    if (kind == core::PresetKind::Text) {
        for (const auto &s : LookTab::own(m_settings)) { core::Json j{core::Json::Object()}; j.set("style", core::toJson(s.style)); r.push_back({QString::fromStdString(s.name), std::move(j)}); }
        return r;
    }
    for (const QJsonValue &v : m_settings.value(kPresets).toArray()) if (const QJsonObject o = v.toObject(); o["kind"].toInt(-1) == int(kind)) r.push_back({o["name"].toString(), ours(o["set"])});
    std::sort(r.begin(), r.end(), [](const auto &a, const auto &b) { return a.first.compare(b.first, Qt::CaseInsensitive) < 0; });
    return r;
}

void MainWindow::keepPreset(core::PresetKind kind, const QString &name, const core::Json &set) {      // пустое — удалить
    if (kind == core::PresetKind::Text) {
        auto all = LookTab::own(m_settings);
        if (set.isNull()) std::erase_if(all, [&](const core::NamedStyle &s) { return s.name == name.toStdString(); }); else core::keepStyle(all, name.toStdString(), core::styleFrom(set["style"]));
        m_settings.set(QStringLiteral("cueStyles"), plain(core::toJson(all)));
        if (m_look) m_look->refresh();
        return;
    }
    QJsonArray all = m_settings.value(kPresets).toArray();
    for (qsizetype i = all.size(); i-- > 0;) if (const QJsonObject o = all[i].toObject(); o["kind"].toInt(-1) == int(kind) && o["name"].toString() == name) all.removeAt(i);
    if (!set.isNull()) all << QJsonObject{{"kind", int(kind)}, {"name", name}, {"set", plain(set)}};
    m_settings.set(kPresets, all);
}

void MainWindow::putPreset(const std::vector<core::Id> &to, core::PresetKind kind, const core::Json &set, const char *title) {
    if (m_voice->refuse()) return;
    core::Project p = m_workspace->project();
    if (kind == core::PresetKind::Text && core::styleFrom(set["style"]).bend) letters::dropMesh(p, core::Level::Cue, {to.begin(), to.end()});      // изгиб и сетка вместе не бывают
    if (core::usePreset(p, to, kind, set)) m_workspace->edit(std::move(p), tx(title)); else m_hint->flash(tx("preset.same"));
}

// «Пресет ▸». from — чьи настройки брать (пусто — неоткуда), to — кому ставить
MenuItem MainWindow::presetItem(core::PresetKind kind, const core::Id &from, const std::vector<core::Id> &to) {
    MenuItem item;
    item.text = tx("preset");
    item.subWidth = 260;
    item.sub = [this, kind, from, to] {
        QList<MenuItem> l;
        const auto add = [&](const QString &text, std::function<void()> run) -> MenuItem & { MenuItem m; m.text = text; m.enabled = bool(run); m.run = std::move(run); l << m; return l.last(); };
        const bool here = m_presetCopied && m_presetCopied->first == kind;
        if (from) add(tx("preset.copy"), [this, kind, from] { m_presetCopied = std::pair(kind, core::presetOf(m_workspace->project(), from)); m_hint->flash(tx("preset.copied")); });
        auto &paste = add(tx("preset.paste"), here && !to.empty() ? std::function<void()>([this, kind, to] { putPreset(to, kind, m_presetCopied->second, "preset.paste"); }) : nullptr);
        if (!here) paste.hint = tx(m_presetCopied ? "preset.paste.other" : "preset.paste.empty");
        l << MenuItem::separator();
        if (from) add(tx("preset.save"), [this, kind, from] {
            auto *w = new NameDialog(this, tx("preset.save.title"), tx("preset.save.name"));
            w->setAttribute(Qt::WA_DeleteOnClose);
            w->field()->setMaxLength(40);
            w->onName = [this, kind, set = core::presetOf(m_workspace->project(), from)](const QString &typed) { if (const QString n = typed.trimmed(); !n.isEmpty()) { keepPreset(kind, n, set); m_hint->flash(tx("preset.saved").arg(n)); } };
            m_nameDialog = w;
            w->ask();
        });
        const auto all = presetsOf(kind);
        if (all.empty()) { add(tx("preset.none"), nullptr); return l; }
        l << MenuItem::separator();
        for (const auto &[name, set] : all) add(name, to.empty() ? std::function<void()>() : [this, kind, to, set = set] { putPreset(to, kind, set, "preset.use"); });
        l << MenuItem::separator();
        auto &drop = add(tx("preset.drop"), [] {});
        drop.sub = [this, kind, all] {
            QList<MenuItem> k;
            for (const auto &x : all) { MenuItem m; m.text = x.first; m.run = [this, kind, name = x.first] { keepPreset(kind, name, {}); m_hint->flash(tx("preset.dropped").arg(name)); }; k << m; }
            return k;
        };
        return l;
    };
    return item;
}

// Куску — и всем выделенным того же вида; дорожке звука — её настройки, остальным дорожкам — всё, что на них лежит
void MainWindow::linkPresets() {
    m_timeline->presets = [this](const core::Id &id) -> std::optional<MenuItem> {
        const core::Project &p = m_workspace->project();
        if (const auto t = p.get<core::Track>(id); t && t->type != int(core::TrackType::Audio)) {
            std::vector<core::Id> all;
            const auto take = [&](const auto &c) { if (c.track == id) all.push_back(c.id); };
            p.each<core::Cue>(take);
            p.each<core::Clip>(take);
            if (all.empty() || t->locked) return {};
            const auto kind = core::presetKind(p, all.front());
            if (!kind) return {};
            MenuItem m = presetItem(*kind, {}, all);
            m.text = tx("preset.lane");
            return m;
        }
        const auto kind = core::presetKind(p, id);
        if (!kind) return {};
        std::vector<core::Id> to{id};
        if (m_timeline->picked().contains(id)) for (const core::Id &x : m_timeline->picked()) if (!(x == id) && core::presetKind(p, x) == kind) to.push_back(x);
        return presetItem(*kind, id, to);
    };
}
