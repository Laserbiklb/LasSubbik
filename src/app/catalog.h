#pragma once
// Список плагинов VST3 программы: хранится в папке данных, обновляется в фоне по просьбе.
#include "../core/plugins.h"
#include <QObject>
#include <memory>
#include <thread>

class PluginCatalog : public QObject {
    Q_OBJECT
public:
    // folder — папка данных программы; folders — где искать, пусто — обычные папки VST3
    explicit PluginCatalog(const std::filesystem::path &folder, std::vector<std::filesystem::path> folders = {}, QObject *parent = nullptr);
    ~PluginCatalog() override;
    const core::PluginList &list() const { return *m_list; }
    bool known() const { return m_known; }             // поиск уже был: при первом открытии меню начинается сам
    bool searching() const { return m_searching; }
    int done() const { return m_done; }
    int total() const { return m_total; }
    void search();                                     // «Обновить список плагинов»

signals:
    void changed();                                    // список или ход поиска
    void finished();

private:
    void take(std::shared_ptr<const core::PluginList> l);
    const std::filesystem::path m_file;
    const std::vector<std::filesystem::path> m_folders;
    std::shared_ptr<const core::PluginList> m_list;
    bool m_known = false, m_searching = false;
    int m_done = 0, m_total = 0;
    std::jthread m_thread;
};
