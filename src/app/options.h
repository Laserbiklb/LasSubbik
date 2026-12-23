#pragma once
// Переключатели и списки «Настроек»: имя в файле и обычное значение. По этому списку работают «Вернуть обычные настройки» и перенос в файл.
#include "settings.h"
#include <vector>

struct Option {
    const char *key;
    QJsonValue usual;
    bool resets = true;                       // «Вернуть обычные настройки» его трогает
};

const std::vector<Option> &options();
QJsonValue option(const Settings &s, const char *key);  // нет в файле или не того вида — обычное
inline bool optionOn(const Settings &s, const char *key) { return option(s, key).toBool(); }

inline constexpr int kUndoSteps[] = {100, 500, 1000, 5000};
// Где показывать сообщения: порядок — как в списке
inline constexpr const char *kMessageSpots[] = {"br", "bl", "tr", "tl", "c"};
