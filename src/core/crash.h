#pragma once
// Падение и зависание: правила сторожа и копия для отчёта, которую он снимает сразу.
#include "files.h"
#include "log.h"

namespace core {

// Окно живо, пока растёт счётчик. Считаются только секунды, которые сторож сам не спал: сон компьютера не в счёт.
class HangWatch {
public:
    enum class Event { None, Hung, Revived };
    static constexpr std::int64_t kLimit = 30000, kAgain = 60000, kStep = 2000;
    Event tick(std::int64_t nowMs, std::uint64_t beat);
    void wait();                              // «Подождать»: следующий раз через минуту
    bool hung() const { return m_hung; }

private:
    std::uint64_t m_beat = 0;
    std::int64_t m_last = -1, m_still = 0, m_limit = kLimit;
    bool m_hung = false;
};

// Программа закончилась не сама. Завершили в «Диспетчере задач» или Windows выключается — не падение.
bool isCrash(std::uint32_t exitCode, bool hasDump);
inline constexpr std::uint32_t kExitRestart = 0x4C53;  // «Перезапустить» у зависшей

// Что было открыто
struct CrashWhere {
    std::string kind;                         // «crash» или «hang»
    std::string app;                          // версия
    std::string action;                       // последнее действие
    std::string display;                      // чем рисуется просмотр
    std::uint32_t code = 0;
    std::int64_t time = 0;
    fs::path data;                            // «LasSubbik 2 Data»
    fs::path settings;                        // settings.json
    fs::path project;                         // пусто — проект не сохраняли
    std::string id;                           // номер проекта; пусто — проекта нет
};

// Папка одного случая: case.json и files — то, что может уйти. Всё лишнее вырезается ещё здесь.
fs::path reportsFolder(const fs::path &data);
Error collectCase(const fs::path &folder, const CrashWhere &w, const fs::path &dump, const std::vector<std::string> &secrets);
bool readCase(const fs::path &folder, CrashWhere &w);

// Из дампа стираются пути, имена, ключи и русский текст. Длина не меняется, дамп остаётся рабочим.
void scrubDump(std::string &bytes, const std::vector<std::string> &secrets);

// Настройки без ключей сервисов, путей, контактов и списка последних проектов
std::string settingsForReport(std::string_view json);

}  // namespace core
