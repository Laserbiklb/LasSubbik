#pragma once
// «Отделить голос от музыки»: звук клипа → готовые файлы голоса и фона. Голос находит нейросеть, фон — «весь звук минус голос».
#include "edits.h"
#include "splitting.h"

namespace sound {

using SplitRead = std::function<bool(std::int64_t from, float *out, int count)>;            // ложь — остановлено
using SplitWrite = std::function<bool(const float *voice, int count)>;                      // подряд; ложь — остановиться
// Ложь — остановлено. Может бросить исключение — оно уйдёт наружу, а файлов не останется
using VoiceOf = std::function<bool(std::int64_t length, const SplitRead &read, const SplitWrite &write, const EditStore::Progress &progress)>;

struct Separated {
    Baked result = Baked::Failed;
    core::SplitFiles files;                        // как хранятся в проекте
    bool wide = false;                             // громче 0 дБ: WAV 32 бита вместо FLAC 24
};
// folder — «audio/separated» папки данных; make — пометить её своей. Ждёт до конца: из своего потока
Separated separate(const core::SplitJob &job, const std::filesystem::path &folder, const VoiceOf &voice, std::stop_token stop = {}, const EditStore::Progress &progress = {}, const std::function<void()> &make = {});

struct MovedOut { std::filesystem::path voice, back; };            // пусто — перенести не вышло
// Клип за это время изменили: файлы — рядом с исходным видео, нельзя — в папку spare. Занятое имя получает номер
MovedOut moveOut(const core::SplitFiles &files, const std::filesystem::path &source, const std::filesystem::path &spare, const std::string &voice, const std::string &back);

}  // namespace sound
