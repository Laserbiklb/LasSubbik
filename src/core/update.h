#pragma once
// Обновления без сети и окна: номера версий, «Что нового», подписанный список файлов, решение «ставить или нет».
// Этим же пользуется запускающий файл.
#include "download.h"
#include <compare>
#include <optional>

namespace core {

struct Version {
    int major = 0, minor = 0, patch = 0;
    static std::optional<Version> parse(std::string_view s);  // «2.0.1» или «v2.0.1», ничего лишнего
    std::string text() const;
    auto operator<=>(const Version &) const = default;
};

// «Что нового»: файл res/whatsnew.md. «# 2.0.1 — 2027-01-08», ниже строки «- …». Новые сверху.
struct VersionNote {
    Version version;
    std::string date;                         // «2027-01-08»; пусто — без даты
    std::vector<std::string> lines;
};
std::vector<VersionNote> parseNotes(std::string_view text);

struct UpdateFile {
    Version version;                          // какую версию даёт
    bool delta = false;                       // только отличия от прошлой
    Version from;                             // от какой — у отличий
    RemoteFile file;
};
struct UpdateList {
    Version version;
    std::string notes;
    std::vector<UpdateFile> files;
    const UpdateFile *full() const;           // целиком; есть всегда
    // Отличия по порядку от версии now до новой; пусто — их нет или целиком выгоднее
    std::vector<const UpdateFile *> path(const Version &now) const;
};
// Список: первая строка — подпись, дальше сам текст. false — подпись не сошлась или в списке чепуха
bool readUpdateList(std::string_view text, const std::string &key, const std::string &program, const std::string &base, UpdateList &out);
std::string signedList(const std::string &body, const std::string &secret);   // для выпуска

// Что скачано и что пробовали поставить. Пишут по очереди программа и запускающий файл
struct UpdateState {
    std::string ready, package, sha256;       // готовая версия и её файл
    std::string attempt;                      // эту версию начали ставить
    std::string failed, why;                  // не встала — сказать об этом
    std::string seen;                         // какая версия работала в прошлый раз
    static fs::path path(const fs::path &data) { return data / "update.json"; }
    static UpdateState load(const fs::path &data);
    Error save(const fs::path &data) const;
};
enum class Install { No, Yes, Failed };       // Failed — прошлая попытка не удалась, сейчас не ставить
Install shouldInstall(UpdateState &s, const Version &now);
// Почему обновление не встало: по записям обновлятора. Имя надписи
std::string installTrouble(std::string_view log);

// Сколько раз подряд программа не пережила запуск и восстановление
struct StartCount {
    int starts = 0, restores = 0;
    static StartCount load(const fs::path &data);
    void save(const fs::path &data) const;    // нули — файла нет
    bool trouble() const { return starts >= 2 || restores >= 2; }
};

}  // namespace core
