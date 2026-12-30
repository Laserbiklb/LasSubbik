// «Убрать фон» и «Вернуть фон» у картинок: счёт в фоне, файл — в папку данных проекта, один шаг отмены.
#include "cutout.h"
#include "decortab.h"
#include "follower.h"
#include "library.h"
#include "log.h"
#include "pictureform.h"
#include "mainwindow.h"
#include "report.h"
#include "smallpic.h"
#include "voiceover.h"
#include "workspace.h"
#include <QFileInfo>

namespace {
QString named(const std::string &path) { return QString::fromStdString(path).section(u'/', -1).section(u'\\', -1); }
}  // namespace
struct MainWindow::CutJob {
    core::Media source, cut;
    std::vector<core::Id> clips;
    bool good = false, lost = false, broken = false;           // lost — файл не прочитан или не записан, broken — подвела нейросеть
    bool thing = false;                                        // вырезали предмет, а не ровный фон
    QImage read() { QImage i = SmallPictures::read(core::realPath(source.path), 1 << 20).convertToFormat(QImage::Format_RGBA8888); lost = i.isNull(); return i; }
    void store(const QImage &i, const core::fs::path &to, const core::Id &project, bool saved) {
        std::error_code ec;
        core::fs::create_directories(to, ec);
        if (saved) core::markDataFolder(to, project);
        const std::string name = core::freeCut(to, core::toUtf8(core::fromUtf8(core::toUtf8(core::realPath(source.path))).stem()));
        const core::fs::path file = to / core::fromUtf8(name);
        core::fs::create_directories(file.parent_path(), ec);
        const QString q = QString::fromStdWString(file.wstring());
        if (!i.save(q, "PNG", 70)) { core::fs::remove(file, ec); core::fs::remove(file.parent_path(), ec); lost = true; return; }
        const fileimport::Probed got = fileimport::probe(q);
        cut = got.file.media;
        cut.path = core::dataName(name);
        good = got.fail == media::Fail::None && cut.type == int(core::MediaType::Image);
        lost = !good;
    }
};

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
    runCuts(jobs, [data = s.dataFolder(), id = s.id(), saved = !s.file().empty()](CutJob &j) {
        QImage i = j.read();
        if (j.lost) return;
        // Уже вырезали — годится, если фон и правда ровный: предмет в прошлый раз могли выбрать другой
        const core::Media was = std::exchange(j.cut, {});
        if (!core::cutFlat({i.bits(), std::size_t(i.sizeInBytes())}, i.width(), i.height())) return;
        std::error_code ec;
        if (was.id && core::fs::exists(core::realPath(was.path), ec)) { j.cut = was; j.good = true; return; }
        j.store(i, data, id, saved);
    });
}

void MainWindow::runCuts(std::shared_ptr<std::vector<CutJob>> jobs, std::function<void(CutJob &)> work) {
    core::Session &s = m_workspace->session();
    m_cutting = true;
    m_hint->flash(tx("cut.busy"), 60000);
    holdPaint();
    showDecor();
    report::background(this, [jobs, work] { for (CutJob &j : *jobs) work(j); }, [this, jobs, hold = s.holdData(), at = m_workspace->at(), id = s.opened(), data = s.dataFolder()] {
        m_cutting = false;
        holdPaint();
        m_hint->unflash();
        if (!(m_workspace->session().opened() == id)) return showDecor();
        // Проект за это время сохранили в другое место: готовое — туда же
        if (const core::fs::path now = m_workspace->session().dataFolder(); now != data) for (const CutJob &j : *jobs) if (const std::string head = core::dataName(""); j.good && j.cut.path.starts_with(head)) {
            const core::fs::path name = core::fromUtf8(j.cut.path.substr(head.size()));
            std::error_code ec;
            if (core::fs::exists(now / name, ec)) continue;
            core::fs::create_directories((now / name).parent_path(), ec);
            core::fs::create_hard_link(data / name, now / name, ec);
            if (ec) core::fs::copy_file(data / name, now / name, ec);
        }
        m_voice->later([this, jobs, hold, at] {
            core::Project q = viewAt(at);
            if (!q.settings()) return showDecor();
            bool any = false;
            QStringList flat, lost;
            for (CutJob &j : *jobs) {
                if (j.good) any = core::putCut(q, j.clips, j.source.id, j.cut) || any;
                else (j.lost ? lost : flat) << named(j.source.path);
            }
            m_hint->unflash();
            if (any) editAt(at, std::move(q), tx("decor.cut"));
            else showDecor();
            if (!lost.isEmpty()) m_messages->show(core::MessageKind::Error, tx("cut.failed"), lost.join(QStringLiteral(", ")));
            if (flat.isEmpty()) return;
            const CutJob &one = jobs->front();
            if (one.thing) {
                const MessageAction again{tx("cut.again"), [this, clip = one.clips.front()] { aimCut(clip); }, [this, clip = one.clips.front()] { const auto c = m_workspace->project().get<core::Clip>(clip); return m_editing && !m_cutting && c && core::canCut(m_workspace->project(), *c); }};
                m_messages->show(one.broken ? core::MessageKind::Error : core::MessageKind::Info, tx(one.broken ? "cut.failed" : "cut.nothing"), tx(one.broken ? "read.no.net.text" : "cut.nothing.text"), {again});
            } else if (jobs->size() == 1) {
                m_messages->show(core::MessageKind::Info, tx("cut.motley"), tx("cut.motley.text"));
                aimCut(one.clips.front());
            } else m_messages->show(core::MessageKind::Info, tx(flat.size() > 1 ? "cut.motley.many" : "cut.motley.one"), flat.join(QStringLiteral(", ")) + QStringLiteral("\n") + tx("cut.motley.each"));
        });
    });
}

// ---------------------------------------------------------------- предмет с пёстрого фона

void MainWindow::aimCut(const core::Id &clip) {
    const auto c = m_workspace->project().get<core::Clip>(clip);
    if (!c || !m_editing || m_player->empty()) return;
    if (m_player->playing()) m_player->pause();
    // Картинку надо видеть
    const std::int64_t at = m_player->place(), end = c->start + c->length;
    if (at < c->start || at >= end) m_player->go(c->start + std::min<std::int64_t>(c->length / 2, core::kFlicks), false);
    if (!m_timeline->picked().contains(clip)) m_timeline->setPicked(m_timeline->unit(clip));
    aimBox(clip);
}

// Щелчок или рамка на видео — в доли самой картинки: с учётом места, поворота, обрезки, формы и маски, за которой она едет
void MainWindow::cutAround(const core::Id &clip, const core::Spot &from, const core::Spot &to, bool click) {
    const core::Project &p = m_workspace->project();
    const auto c = p.get<core::Clip>(clip);
    const auto m = c ? p.get<core::Media>(c->media) : nullptr;
    const std::int64_t time = m_player->place();
    const double shape = c ? shapeOf(c->media) : 0;
    if (!m || shape <= 0 || !core::canCut(p, *c) || time < c->start || time >= c->start + c->length) return void(stopFrameBox());
    const core::Ride ride = core::rideNow(p, c->bind, time);
    const core::Placement at = core::placementAt(*c, core::Grid(p).snap(time));
    const letters::Form form = letters::pictureForm(p, *c, shape, time);
    bool on = false;
    const auto inside = [&](double x, double y) {
        const core::Spot q = ride.flat() ? core::Spot{x, y} : ride.back({x, y});
        double u, v;
        if (form.at(q.x, q.y, u, v)) on = on || (u >= 0 && u <= 1 && v >= 0 && v <= 1);
        else { const core::Spot z = form.under(q.x, q.y); u = z.x; v = z.y; }
        return core::Spot{at.left + std::clamp(u, 0., 1.) * (1 - at.left - at.right), at.top + std::clamp(v, 0., 1.) * (1 - at.top - at.bottom)};
    };
    std::vector<neuro::FormPoint> points;
    if (click) {
        points = {{inside(from.x, from.y), 1}};
        if (!on) { m_frameBox.emplace(FrameBox{{}, {}, clip}); showGrips(p); return m_hint->flash(tx("cut.aside"), 4000); }       // мимо картинки — ждём дальше
    } else {
        core::Spot a{1, 1}, b{0, 0};
        for (const auto &[x, y] : {std::pair(from.x, from.y), {to.x, from.y}, {to.x, to.y}, {from.x, to.y}}) { const core::Spot q = inside(x, y); a = {std::min(a.x, q.x), std::min(a.y, q.y)}; b = {std::max(b.x, q.x), std::max(b.y, q.y)}; }
        if (b.x - a.x < .005 || b.y - a.y < .005) { m_frameBox.emplace(FrameBox{{}, {}, clip}); showGrips(p); return m_hint->flash(tx("cut.aside"), 4000); }
        points = {{a, 2}, {b, 3}};
    }
    stopFrameBox();
    const auto go = [this, clip, points, media = m->id, project = m_workspace->session().opened()] {
        const core::Project &now = m_workspace->project();
        const auto k = now.get<core::Clip>(clip);
        if (!m_editing || m_cutting || !(m_workspace->session().opened() == project) || !k || !(k->media == media) || !core::canCut(now, *k)) return;
        core::Session &s = m_workspace->session();
        auto jobs = std::make_shared<std::vector<CutJob>>(1);
        jobs->front().source = *now.get<core::Media>(media);
        jobs->front().clips = {clip};
        jobs->front().thing = true;
        m_hint->flash(tx("cut.busy"), 60000);
        runCuts(jobs, [this, look = formLook(), points, data = s.dataFolder(), id = s.id(), saved = !s.file().empty()](CutJob &j) {
            QImage i = j.read();
            if (j.lost) return;
            // Прозрачное для нейросети — серое
            core::Dots d{i.width(), i.height(), std::vector<std::uint8_t>(std::size_t(i.width()) * std::size_t(i.height()) * 3)};
            const std::uint8_t *from_ = i.constBits();
            for (std::size_t k = 0; k < d.rgb.size() / 3; ++k) for (std::size_t n = 0; n < 3; ++n) d.rgb[k * 3 + n] = std::uint8_t((from_[k * 4 + n] * from_[k * 4 + 3] + 128 * (255 - from_[k * 4 + 3])) / 255);
            try {
                const auto t = neuro::findThing(d, points, look, {});
                if (t && core::cutThing({i.bits(), std::size_t(i.sizeInBytes())}, i.width(), i.height(), t->mask, t->side, t->where)) j.store(i, data, id, saved);
            } catch (const std::exception &) { j.broken = true; core::warn("cut.failed"); }
        });
    };
    if (formNet) return go();
    m_library->need(tx("cut.need"), tx("cut.need.note"), {m_library->find("edgetam")}, {tx("decor.cut"), go});
}

// Файл картинки переписали снаружи — вырезанное больше не о нём
void MainWindow::checkFiles() {
    if (m_checkingFiles || !m_editing) return;
    auto files = std::make_shared<std::map<core::Id, std::string>>();
    m_workspace->project().each<core::Media>([&](const core::Media &m) { if (!core::isCompound(m)) files->emplace(m.id, m.path); });
    if (files->empty()) return;
    m_checkingFiles = true;
    auto now = std::make_shared<std::map<core::Id, std::string>>();
    report::background(this, [files, now] { for (const auto &[id, path] : *files) { const auto there = core::stampOf(core::realPath(path)); now->emplace(id, there ? there->text() : std::string()); } }, [this, now, id = m_workspace->session().opened()] {
        m_checkingFiles = false;
        if (!(m_workspace->session().opened() == id)) return;
        std::vector<core::Id> other;
        for (const auto &[media, mark] : *now) {
            if (mark.empty()) { m_fileMarks[media] = mark; continue; }
            const auto was = m_fileMarks.find(media);
            if (was != m_fileMarks.end() ? was->second != mark : m_player->missing().contains(media)) other.push_back(media);
            m_fileMarks[media] = mark;
        }
        if (!other.empty()) m_player->reread(other);
    });
}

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
    }, [this, found, id = m_workspace->session().opened()] {
        m_checkingCuts = false;
        if (found->empty() || !(m_workspace->session().opened() == id)) return;
        m_voice->later([this, found] {
            if (m_workspace->session().doc.canRedo()) return;      // шаг стёр бы отменённое
            std::erase_if(*found, [this](const New &n) { return !m_cutsTold.insert(n.print).second; });     // предложили и отменили
            core::Project q = m_workspace->project();
            QStringList names;
            for (const New &n : *found) if (core::renewSource(q, n.media, n.size, n.print)) names << named(n.path);
            if (names.isEmpty() || !m_workspace->edit(std::move(q), tx("cut.changed.step"))) return;
            m_messages->show(core::MessageKind::Info, tx("cut.changed"), names.join(QStringLiteral(", ")));
        });
    });
}
