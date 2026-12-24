#pragma once
// Поиск плагинов VST3 на этом компьютере. Каждый файл открывает отдельный процесс: упавший никому не мешает.
#include "plugins.h"
#include <functional>
#include <stop_token>

namespace sound {

std::vector<std::filesystem::path> pluginFolders();                    // обычные папки VST3 Windows, 64-битные
std::vector<std::filesystem::path> findPlugins(const std::vector<std::filesystem::path> &folders);
// known — прежний список: не изменившиеся файлы, и негодные тоже, заново не проверяются. progress — готово N из M и список на этот миг,
// по одному разу за раз. Долго: в своём потоке. Остановили — что успели; остальное как было
core::PluginList scanPlugins(const core::PluginList &known, const std::vector<std::filesystem::path> &folders, std::stop_token stop,
                             const std::function<void(int done, int total, const core::PluginList &now)> &progress = {}, int wait = 60000);

}  // namespace sound
