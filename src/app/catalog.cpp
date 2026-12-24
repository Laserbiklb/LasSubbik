#include "catalog.h"
#include "log.h"
#include "plugs.h"
#include "plugscan.h"

PluginCatalog::PluginCatalog(const std::filesystem::path &folder, std::vector<std::filesystem::path> folders, QObject *parent)
    : QObject(parent), m_file(folder / "plugins.json"), m_folders(folders.empty() ? sound::pluginFolders() : std::move(folders)) {
    std::error_code ec;
    m_known = std::filesystem::exists(m_file, ec);
    take(std::make_shared<core::PluginList>(core::PluginList::load(m_file)));
}
PluginCatalog::~PluginCatalog() {
    m_thread.request_stop();                           // проверка прерывается сразу
    if (m_thread.joinable()) m_thread.join();
    sound::Plugs::setFinder({});
}

void PluginCatalog::take(std::shared_ptr<const core::PluginList> l) {
    m_list = std::move(l);
    // Плагин переехал или проект с другого компьютера: место находится по номеру
    sound::Plugs::setFinder([list = m_list](const std::string &cid) { return list->pathOf(cid); });
}

void PluginCatalog::search() {
    if (m_searching) return;
    m_searching = true;
    m_done = m_total = 0;
    m_thread = std::jthread([this, was = m_list](std::stop_token stop) {
        const auto say = [&](int done, int total, const core::PluginList &now, bool last) {
            QMetaObject::invokeMethod(this, [this, done, total, last, l = std::make_shared<const core::PluginList>(now)] {
                m_done = done;
                m_total = total;
                take(l);
                if (last) { m_searching = false; m_known = true; core::note("plugins.list", {{"found", l->effects().size()}, {"failed", l->failed().size()}}); }
                emit changed();
                if (last) emit finished();
            }, Qt::QueuedConnection);
        };
        int count = 0;
        const auto r = sound::scanPlugins(*was, m_folders, stop, [&](int done, int total, const core::PluginList &now) { count = total; say(done, total, now, false); });
        if (stop.stop_requested()) return;
        r.save(m_file);
        say(count, count, r, true);
    });
    emit changed();
}
