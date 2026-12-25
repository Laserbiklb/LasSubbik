#pragma once
// Субтитры из файлов в проекте: на какие дорожки встают, что убирает «Заменить», что идёт в сохранённый файл.
#include "cuefile.h"

namespace core {

bool hasCues(const Project &p);
struct CueSource { std::vector<FileCue> cues; std::int64_t at = 0; };      // at — откуда на таймлайне начинается время файла
struct LaidCues { Project project; int cues = 0, tracks = 0; };
// files — по порядку имён, дорожки следующего файла выше.
// replace: старые реплики убраны с незапертых и видимых дорожек, новые занимают опустевшие снизу вверх
LaidCues loadCues(const Project &p, const std::vector<CueSource> &files, bool replace, const Names &names = {});
// Реплики видимых дорожек по времени, при равном начале — сначала с нижней дорожки
std::vector<SavedCue> cuesToSave(const Project &p);
bool nameBefore(std::string_view a, std::string_view b);       // как в Проводнике: серия 2 раньше серии 10

}  // namespace core
