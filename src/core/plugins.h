#pragma once
// Список плагинов VST3 на этом компьютере: что нашлось и что не загрузилось. Сами плагины здесь не запускаются.
#include "files.h"
#include "json.h"
#include <string>
#include <vector>

namespace core {

struct PluginClass { std::string cid, name, vendor, version, kind; bool operator==(const PluginClass &) const = default; };
struct PluginFile {
    std::string path;                          // файл .vst3 или папка .vst3, как её видит человек
    std::int64_t size = 0, time = 0;           // изменилось — проверяется снова
    // Пусто — загрузился. crash — упал, time — не ответил, bits — не 64-битный, module — это не плагин или ему чего-то не хватает
    std::string why;
    std::vector<PluginClass> effects;          // в одном файле бывает несколько; синтезаторов здесь нет
    bool operator==(const PluginFile &) const = default;
};
struct PluginFound { const PluginFile *file; const PluginClass *effect; };

struct PluginList {
    std::vector<PluginFile> files;
    std::vector<PluginFound> effects() const;                   // по производителю и имени, без повторов
    std::vector<const PluginFile *> failed() const;             // «Не загрузились»
    std::string pathOf(const std::string &cid) const;           // пусто — такого нет
    Json json() const;
    static PluginList parse(const Json &j);
    static PluginList load(const fs::path &file);               // нет или испорчен — пустой
    Error save(const fs::path &file) const;
};

}  // namespace core
