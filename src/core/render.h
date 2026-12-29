#pragma once
// Правила рендера: что с чем сочетается, размер и число кадров, качество в числах, пресеты, имя файла, прикидки размера и времени.
#include "json.h"
#include "sequence.h"
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace core {

enum class RenderBox { Mp4, Mov, Mkv, WebM };
enum class RenderCodec { H264, H265, Av1, Vp9, ProRes422, ProRes4444 };
enum class RenderSize { Project, P720, P1080, P1440, P2160, Hd, Uhd, Tall, Own };  // Hd, Uhd, Tall — ровно 1920×1080, 3840×2160, 1080×1920; Own — вписали сами
enum class RenderQuality { High, Usual, Small };
enum class RenderSound { Aac, Opus, Plain };
enum class RenderNorm { Keep, Net, Tv };                       // не трогать, −14, −23 LUFS
enum class RenderMaker { Nvenc, Amf, Qsv, Cpu };

struct RenderSetup {
    RenderBox box = RenderBox::Mp4;
    RenderCodec codec = RenderCodec::H264;
    RenderSize size = RenderSize::Project;
    RenderQuality quality = RenderQuality::Usual;
    int ownW = 0, ownH = 0;                                    // «Свой…»
    std::int64_t fpsNum = 0, fpsDen = 1;                       // 0 — как в проекте
    bool cpu = false, quick = false, ten = false, clear = false;   // clear — прозрачный фон
    RenderSound sound = RenderSound::Aac;
    RenderNorm norm = RenderNorm::Keep;
    bool subs = true;                                          // «Субтитры в картинке»; в пресет не входит
    bool operator==(const RenderSetup &) const = default;
};
Json renderJson(const RenderSetup &s);
RenderSetup renderSetup(const Json &j);                        // незнакомое — обычное

// Что умеет записывать видеокарта: по проверке при запуске
struct RenderCan {
    struct One { bool on = false, ten = false; int most = 0; };    // most — наибольшая сторона
    RenderMaker maker = RenderMaker::Cpu;
    One h264, h265, av1;
    const One *of(RenderCodec c) const;                        // кодека у видеокарт не бывает — nullptr
};

std::vector<RenderCodec> renderCodecs(RenderBox b);            // первый — обычный для формата
std::vector<RenderSound> renderSounds(RenderBox b);
bool renderCpuOnly(RenderCodec c);                             // ProRes и VP9
bool renderCanClear(RenderBox b, RenderCodec c);
enum class TenBits { Free, Never, Always };
TenBits renderTen(const RenderSetup &s);                       // можно ли менять галочку
int renderMost(RenderCodec c);                                 // больше стороны кодек не запишет
enum class GpuNo { Fine, Codec, Ten, Size };                   // почему «Видеокарта» серая
GpuNo renderGpu(const RenderSetup &s, const RenderCan &can, int w, int h);
// Приводит к возможному: кодек и звук — первые подходящие, лишние галочки сняты, чего видеокарта не умеет — процессор
RenderSetup renderFit(RenderSetup s, const RenderCan &can, int projectW, int projectH);

// Кадр ролика и место картинки в нём
struct RenderFrame {
    int w = 0, h = 0, x = 0, y = 0, picW = 0, picH = 0;
    bool bars() const { return picW != w || picH != h; }
    bool operator==(const RenderFrame &) const = default;
};
RenderFrame renderFrame(RenderSize s, int projectW, int projectH, int ownW = 0, int ownH = 0);
RenderFrame renderFrame(const RenderSetup &s, int projectW, int projectH);
bool renderSizeFits(RenderSize s, RenderCodec c, int projectW, int projectH);
void renderRate(double fps, std::int64_t &num, std::int64_t &den);     // «23,976» — это 24000/1001

// Что рендерится: весь ролик или отрезок. Кадр to не входит
struct RenderSpan {
    std::int64_t from = 0, to = 0;
    bool part = false;
    bool operator==(const RenderSpan &) const = default;
};
std::optional<RenderSpan> renderPart(const Project &p);        // отрезок I–O; не задан или короче 0,1 с — пусто
RenderSpan renderWhole(const Project &p);
struct RenderClock {
    std::int64_t from = 0, num = 30, den = 1, frames = 0;
    std::int64_t time(std::int64_t frame) const { return from + Grid(num, den).time(frame); }      // какой миг проекта показан
};
RenderClock renderClock(const Project &p, const RenderSetup &s, const RenderSpan &span);
// Сетка ролика от начала проекта; first — какой её кадр стоит в ролике нулевым
Grid renderGrid(const RenderClock &c, std::int64_t &first);
// Участки по пять секунд от начала проекта, чтобы сделанный раньше подошёл и в другой раз. from — кадр ролика
struct RenderPiece {
    std::int64_t from = 0, count = 0;
    bool fits = true;                                          // ложь — край отрезка обрезал участок: в другой раз не пригодится
    bool operator==(const RenderPiece &) const = default;
};
std::vector<RenderPiece> renderPieces(const RenderClock &c, bool part);

int renderNumber(RenderMaker m, RenderCodec c, RenderQuality q);   // CRF, cq, qp или global_quality; у ProRes — 0
int renderSoundRate(RenderSound s);                            // бит в секунду
double renderLoudness(RenderNorm n);                           // LUFS

// Пресеты. Встроенные подстраиваются под проект и видеокарту
struct RenderPreset { std::string name; RenderSetup setup; };
enum class BuiltIn { YouTube, YouTube4K, Shorts, Telegram };
inline constexpr BuiltIn kRenderPresets[] = {BuiltIn::YouTube, BuiltIn::YouTube4K, BuiltIn::Shorts, BuiltIn::Telegram};
RenderSetup renderPreset(BuiltIn b, const RenderCan &can, int projectW, int projectH);
bool renderSame(RenderSetup a, RenderSetup b);                 // одно и то же, если не смотреть на субтитры

// Имя файла: без недопустимых знаков, точек и пробелов по краям, набранного расширения; занятое Windows — с «_»
std::string renderName(std::string typed);
std::string renderSuffix(RenderBox b);                         // «.mp4»
bool renderNameFits(const std::string &name, RenderBox b);     // вместе с « (2)» и «.part» — до 255 знаков
std::string renderPartName(std::string name, bool part);       // добавить или убрать «_отрезок»

// Прикидки: программа учится на каждом рендере
struct RenderLessons {
    std::map<std::string, double> size, speed;                 // поправка размера; секунд на мегапиксель
    Json json() const;
    static RenderLessons read(const Json &j);
};
struct RenderJob {
    RenderSetup setup;
    RenderFrame frame;
    RenderClock clock;
    bool sound = true;                                         // звуковая дорожка будет
    bool cpu() const { return setup.cpu || renderCpuOnly(setup.codec); }
    double seconds() const { return double(clock.frames) * double(clock.den) / double(clock.num); }
};
double renderVideoBytes(const RenderJob &j, double k = 1);
double renderSoundBytes(const RenderJob &j);
double renderBytes(const RenderJob &j, const RenderLessons &l);
struct RenderTime { double seconds = 0; bool known = false; };   // known — по прошлым рендерам, иначе первая прикидка
RenderTime renderTime(const RenderJob &j, const RenderLessons &l);
void renderLearnSize(RenderLessons &l, const RenderJob &j, double bytes);
void renderLearnSpeed(RenderLessons &l, const RenderJob &j, double seconds);   // короче 3 с — не учит
// Для показа: до 20 МБ — целые, дальше до 5 МБ, от гигабайта — десятые
struct ShownSize { double value = 0; bool giga = false; };
ShownSize renderShownSize(double bytes);
struct ShownTime { int hours = 0, minutes = 0, seconds = 0; };   // секунды — только если меньше минуты
ShownTime renderShownTime(double seconds);

// Ход рендера: процент назад не идёт, даже если рендер начался сначала, и 100 — только у готового файла
class RenderPace {
public:
    void add(double now, double part);                         // секунды; сделанная доля 0…1
    void restart() { m_marks.clear(); }                        // рендер начался сначала: скорость считается заново
    int percent() const { return m_percent; }
    std::optional<double> left() const;                        // секунд до конца по последним десяти; пусто — ещё рано судить

private:
    std::deque<std::pair<double, double>> m_marks;
    int m_percent = 0;
};

}  // namespace core
