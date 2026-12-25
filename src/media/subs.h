#pragma once
// Дорожки субтитров внутри видео: что есть и записи одной дорожки.
#include "cuefile.h"
#include "reader.h"
#include <functional>
#include <stop_token>

namespace media {

struct RawTrack { core::RawKind kind = core::RawKind::Srt; std::string header; std::vector<core::RawCue> cues; };
// Читает файл насквозь: из любого потока, кроме окна. part — сколько прочитано, 0…1
Fail readSubs(const std::filesystem::path &file, int stream, RawTrack &out, std::stop_token stop, const std::function<void(double)> &part = {});

}  // namespace media
