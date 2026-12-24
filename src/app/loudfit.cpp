#include "loudfit.h"
#include "files.h"
#include "report.h"
#include <QFileInfo>
#include <windows.h>

LoudFit::LoudFit(QObject *parent) : QObject(parent) {
    m_timer.setSingleShot(true);
    m_timer.setInterval(250);                  // импорт уже на экране, и правки подряд не мешают
    connect(&m_timer, &QTimer::timeout, this, [this] { next(); });
}

void LoudFit::look(const core::Project &p, const core::Id &project) {
    if (!(project == m_id)) { m_id = project; m_got.clear(); m_done.clear(); m_lost.clear(); m_stop.request_stop(); m_stop = {}; m_busy = false; }
    // Файлу указали другое место — ищем снова
    for (auto i = m_lost.begin(); i != m_lost.end();) { const auto a = m_project.get<core::Media>(*i), b = p.get<core::Media>(*i); if (!a || !b || a->path != b->path) i = m_lost.erase(i); else ++i; }
    m_project = p;
    if (!m_busy) m_timer.start();
}

void LoudFit::next() {
    if (m_busy) return;
    const core::FitWait wait = core::fitWaiting(m_project);
    for (const auto &[import, files] : wait.media) {
        if (m_done.contains(import)) continue;
        std::map<core::Id, std::optional<core::FitSound>> ready;
        QList<File> names;
        for (const core::Id &id : files) {
            if (m_lost.contains(id)) continue;             // пропавший остальных не задерживает
            const auto media = m_project.get<core::Media>(id);
            if (!media) continue;
            if (const auto i = m_got.find(id); i != m_got.end()) {
                ready[id] = i->second.sound;
                if (i->second.sound) names << i->second.file;
                continue;
            }
            std::error_code ec;
            if (!core::fs::exists(core::realPath(media->path), ec)) { m_lost.insert(id); continue; }
            // Меряется файл целиком: стерео, первая дорожка
            m_busy = true;
            auto got = std::make_shared<Got>();
            report::background(this, [got, m = *media, stop = m_stop.get_token()] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
                core::Project p;
                core::Track t;
                t.id = {1, 1};
                t.type = int(core::TrackType::Audio);
                p.put(t);
                p.put(m);
                core::Clip c;
                c.id = {1, 2};
                c.track = t.id;
                c.media = m.id;
                c.length = m.duration;
                p.put(c);
                const sound::Fitted f = sound::fitClip(p, c.id, stop);
                using R = sound::Fitted::Result;
                got->file = {QFileInfo(QString::fromStdString(m.path)).fileName(), f.lufs, f.effects};
                got->bad = f.result == R::Broken;
                if (f.result == R::Done) got->sound = core::FitSound{f.clip.volume, f.clip.sounds};
            }, [this, got, id, project = m_id] {
                if (!(project == m_id)) return;
                m_busy = false;
                if (got->bad && failed) failed(got->file.name);
                m_got[id] = std::move(*got);
                next();
            });
            return;
        }
        if (ready.empty()) continue;
        // Идёт тяга или запись, есть что повторить — ждём, чтобы ничего не стереть
        if (free && !free()) { m_timer.start(); return; }
        // Кто-то пропал — остальные получают своё сейчас, а он — отдельным шагом, когда найдётся
        if (std::none_of(files.begin(), files.end(), [&](const core::Id &id) { return m_lost.contains(id); })) m_done.insert(import);
        core::Project p = core::withFit(m_project, import, ready);
        if (names.isEmpty()) continue;                     // ставить нечего: шага не будет
        if (apply) apply(std::move(p));                    // look придёт отсюда же
        if (told) told(names);
        m_timer.start();
        return;
    }
}
