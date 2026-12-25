// «Убрать фон» и «Вернуть фон» у картинок: счёт в фоне, файл — в папку данных проекта, один шаг отмены.
#include "cutout.h"
#include "decortab.h"
#include "mainwindow.h"
#include "report.h"
#include "smallpic.h"
#include "voiceover.h"
#include "workspace.h"
#include <QFileInfo>

namespace {
QString named(const std::string &path) { return QString::fromStdString(path).section(u'/', -1).section(u'\\', -1); }
struct CutJob {
    core::Media source, cut;
    std::vector<core::Id> clips;
    bool good = false, lost = false;
};
}  // namespace

// Среди выделенных есть картинка с фоном — «Убрать фон»; у всех уже убран — «Вернуть фон»
MainWindow::CutCan MainWindow::cutCan() const {
    const core::Project &p = m_workspace->project();
    bool pictures = false, back = false;
    for (const core::Id &id : m_timeline->picked()) {
        const auto c = p.get<core::Clip>(id);
        const auto m = c ? p.get<core::Media>(c->media) : nullptr;
        if (!m || m->type != int(core::MediaType::Image)) continue;
        pictures = true;
        if (core::canCut(p, *c)) return m_cutting ? CutCan::Busy : CutCan::Cut;
        back = back || core::canUncut(p, *c);
    }
    return !pictures ? CutCan::No : back ? CutCan::Return : CutCan::Locked;
}

MenuItem MainWindow::cutItem() {
    const CutCan can = cutCan();
    MenuItem m;
    m.text = tx(can == CutCan::Return ? "decor.uncut" : "decor.cut");
    m.enabled = can == CutCan::Cut || can == CutCan::Return;
    if (!m.enabled) m.hint = tx(can == CutCan::Busy ? "cut.busy" : "cut.locked");
    m.run = [this] { cutBack(); };
    return m;
}

void MainWindow::cutBack() {
    if (m_voice->refuse()) return;
    const CutCan can = cutCan();
    const core::Project &p = m_workspace->project();
    if (can == CutCan::Return) {
        core::Project q = p;
        if (core::dropCut(q, {m_timeline->picked().begin(), m_timeline->picked().end()})) m_workspace->edit(std::move(q), tx("decor.uncut"));
        return;
    }
    if (can != CutCan::Cut) return;
    core::Session &s = m_workspace->session();
    if (s.saving()) { m_workspace->whenIdle([this] { cutBack(); }); return; }      // папка как раз может переезжать
    auto jobs = std::make_shared<std::vector<CutJob>>();
    for (const core::Id &id : m_timeline->picked()) if (const auto c = p.get<core::Clip>(id); c && core::canCut(p, *c)) {
        const auto was = std::find_if(jobs->begin(), jobs->end(), [&](const CutJob &j) { return j.source.id == c->media; });
        if (was != jobs->end()) { was->clips.push_back(id); continue; }
        CutJob j;
        j.source = *p.get<core::Media>(c->media);
        if (const core::Id ready = core::cutFor(p, j.source)) j.cut = *p.get<core::Media>(ready);
        j.clips = {id};
        jobs->push_back(std::move(j));
    }
    m_cutting = true;
    showDecor();
    report::background(this, [jobs, data = s.dataFolder(), id = s.id(), saved = !s.file().empty()] {
        std::error_code ec;
        for (CutJob &j : *jobs) {
            const core::fs::path from = core::realPath(j.source.path);
            if (j.cut.id && core::fs::exists(core::realPath(j.cut.path), ec)) { j.good = true; continue; }      // эту картинку уже вырезали
            j.cut = {};
            QImage i = SmallPictures::read(from, 1 << 20).convertToFormat(QImage::Format_RGBA8888);
            if (i.isNull()) { j.lost = true; continue; }
            if (!core::cutFlat({i.bits(), std::size_t(i.sizeInBytes())}, i.width(), i.height())) continue;
            core::fs::create_directories(data, ec);
            if (saved) core::markDataFolder(data, id);
            const std::string name = core::freeCut(data, core::toUtf8(core::fromUtf8(core::toUtf8(from)).stem()));
            const core::fs::path file = data / core::fromUtf8(name);
            core::fs::create_directories(file.parent_path(), ec);
            const QString q = QString::fromStdWString(file.wstring());
            if (!i.save(q, "PNG", 70)) { core::fs::remove(file, ec); core::fs::remove(file.parent_path(), ec); j.lost = true; continue; }
            const fileimport::Probed got = fileimport::probe(q);
            j.cut = got.file.media;
            j.cut.path = core::dataName(name);
            j.good = got.fail == media::Fail::None && j.cut.type == int(core::MediaType::Image);
            j.lost = !j.good;
        }
    }, [this, jobs, id = s.id(), data = s.dataFolder()] {
        m_cutting = false;
        if (!(m_workspace->session().id() == id) || m_workspace->session().dataFolder() != data) return showDecor();
        m_voice->later([this, jobs] {
            core::Project q = m_workspace->project();
            bool any = false;
            QStringList flat, lost;
            for (CutJob &j : *jobs) {
                if (j.good) any = core::putCut(q, j.clips, j.source.id, j.cut) || any;
                else (j.lost ? lost : flat) << named(j.source.path);
            }
            if (any) m_workspace->edit(std::move(q), tx("decor.cut"));
            else showDecor();
            if (!flat.isEmpty()) m_messages->show(core::MessageKind::Info, tx(flat.size() > 1 ? "cut.motley.many" : "cut.motley"), flat.size() > 1 || jobs->size() > 1 ? flat.join(QStringLiteral(", ")) : tx("cut.motley.text"));
            if (!lost.isEmpty()) m_messages->show(core::MessageKind::Error, tx("cut.failed"), lost.join(QStringLiteral(", ")));
        });
    });
}

// Файл картинки переписали снаружи — вырезанное больше не о нём
void MainWindow::checkCuts() {
    if (m_checkingCuts || !m_editing || m_workspace->session().readOnly()) return;
    auto list = std::make_shared<std::vector<core::CutSource>>(core::cutSources(m_workspace->project()));
    if (list->empty()) return;
    m_checkingCuts = true;
    struct New { core::Id media; std::string path; std::int64_t size; std::string print; };
    auto found = std::make_shared<std::vector<New>>();
    report::background(this, [list, found] {
        for (const core::CutSource &s : *list) {
            const core::fs::path file = core::realPath(s.path);
            const auto there = core::stampOf(file);
            if (!there) continue;                          // файла нет: вырезанное цело, трогать нечего
            const std::string print = core::printOf(file);
            if (!print.empty() && print != s.taken) found->push_back({s.media, s.path, std::int64_t(there->size), print});
        }
    }, [this, found, id = m_workspace->session().id()] {
        m_checkingCuts = false;
        if (found->empty() || !(m_workspace->session().id() == id)) return;
        m_voice->later([this, found] {
            core::Project q = m_workspace->project();
            QStringList names;
            for (const New &n : *found) if (core::renewSource(q, n.media, n.size, n.print)) names << named(n.path);
            if (names.isEmpty() || !m_workspace->edit(std::move(q), tx("cut.changed.step"))) return;
            m_messages->show(core::MessageKind::Info, tx("cut.changed"), names.join(QStringLiteral(", ")));
        });
    });
}
