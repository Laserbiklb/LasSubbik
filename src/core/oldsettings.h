#pragma once
// Настройки старого LasSubbik (settings.json рядом с ним) — словами новой программы. Файл только читается.
// Глава «Меню, клавиши…», «Перенос из старого LasSubbik». Ключи сервисов в журнал и сообщения не попадают.
#include "cuestyle.h"
#include "fontshelf.h"
#include <map>
#include <string>
#include <vector>

namespace core {

struct OldSettings {
    std::vector<NamedStyle> styles;
    std::string freshStyle;                        // стиль для новых проектов; пусто — обычный
    std::map<std::string, std::vector<std::string>> keys;      // только изменённые, команды и клавиши — по-новому
    std::vector<std::string> words, colors;        // цвета — #RRGGBB
    FontShelf fonts;                               // избранные, категории, недавние
    std::string promptTranslate, promptCover;
    std::string deepl, groq, assembly;
    Json other;                                    // остальные настройки: имя у новой программы — значение
};
bool oldSettings(const std::string &text, OldSettings &out);           // ложь — это не настройки старой программы
CueStyle oldStyle(const Json &j);
std::string oldKey(const std::string &name);       // «Return» → «Enter»; пусто — такой у новой нет

// Стили складываются: занятое имя получает suffix, одинаковый пропускается. Сколько добавлено; renamed — прежнее имя → новое
int addStyles(std::vector<NamedStyle> &own, const std::vector<NamedStyle> &from, const std::string &suffix, std::map<std::string, std::string> &renamed);
// Избранное и категории складываются, цвет категории остаётся нынешний
void addShelf(FontShelf &own, const FontShelf &from);

}  // namespace core
