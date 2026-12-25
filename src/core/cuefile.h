#pragma once
// Файлы субтитров .srt, .vtt, .ass и .ssa: время, текст и у слов — жирный, курсив, подчёркнутый, зачёркнутый. Глава «Субтитры».
#include "richtext.h"
#include "sequence.h"
#include <cstdint>
#include <optional>

namespace core {

enum class CueFormat { Srt, Vtt, Ass };
struct FileCue {
    std::int64_t start = 0, end = 0;               // мс
    RichText text;
    int layer = 0;                                 // только .ass
};
struct CueFile {
    enum State { Good, Unreadable, Empty } state = Empty;      // Unreadable — не текст; Empty — реплик нет
    CueFormat format = CueFormat::Srt;
    std::vector<FileCue> cues;                     // по порядку, см. план
};
std::optional<std::string> textOf(std::string_view bytes);     // в UTF-8; пусто — не текст
CueFormat formatOf(std::string_view utf8);
CueFile readCues(std::string_view bytes);
// Дорожка субтитров внутри видео: одна запись — одна реплика. Время — мс от начала картинки, length ≤ 0 — длина не записана
struct RawCue { std::int64_t start = 0, length = 0; std::string bytes; };
enum class RawKind { Srt, Vtt, Mov, Ass };         // Mov — текст .mp4 и .mov
CueFile readTrack(const std::vector<RawCue> &raw, RawKind kind, std::string_view header = {});    // header — начало .ass со стилями

// Место в проекте: время на кадрах, дорожка снизу вверх с нуля
struct LaidCue { std::int64_t start = 0, end = 0; int lane = 0; std::size_t cue = 0; };
std::vector<LaidCue> layCues(const std::vector<FileCue> &cues, const Grid &grid);

struct SavedCue { std::int64_t start = 0, end = 0; RichText text; };      // флики
std::string writeCues(const std::vector<SavedCue> &cues, CueFormat format, const Grid &grid);    // с BOM; пусто — сохранять нечего

}  // namespace core
