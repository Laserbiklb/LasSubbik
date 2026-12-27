#pragma once
// Разовые эффекты звука: обработка меняет звук клипа насовсем, но исходный файл цел — хранится список шагов,
// и звук после них всегда можно посчитать заново. Все места — в отсчётах исходного файла при 48 кГц.
#include "level.h"
#include "soundfx.h"
#include <functional>
#include <set>
#include <stop_token>

namespace core {

struct Media;
struct State;

enum class SoundEdit { Amplify, Normalize, FadeIn, FadeOut, Clicks, Clipping, Gate, Split, Clean };
inline constexpr int kEdits = 7;                       // сколько их в меню; Split — «Отделить голос от музыки», см. splitting.h; Clean — чистка нейросетью, см. better.h
const SoundFxKind &editKind(SoundEdit t);               // имя для файла и настройки с пределами

// Места настроек в EditStep::v
namespace ed {
enum Norm { Peak, Center };                        // пик, дБ; «Выровнять волну по центру»
enum Click { Threshold, Width };
enum Clip { Part, Lower };                         // порог в % от самого громкого; «Убавить», дБ
enum Gate { Level, Reduction, Attack, Hold, Release };
}

struct EditStep {
    SoundEdit type = SoundEdit::Amplify;
    std::array<double, 5> v{};
    // Посчитанное, когда эффект применяли: усиление, смещение нуля, порог перегруза. Заново не считается
    double gain = 1, center[2]{}, top[2]{};
    bool whole = true;                             // весь клип, а не отрезок
    std::int64_t from = 0, to = 0;                 // область
    bool atStart = true, atEnd = true;             // край области совпал с краем клипа
    bool back = false;                             // клип шёл назад: «раньше» и «позже» поменялись местами
    Channels channels = Channels::Both;            // что было выбрано у клипа перед этим шагом
    int stream = 0;
    // Split: готовый файл с фоном или голосом, закрывает from…to. Не кэш: заново сам не считается. Clean — так же, но файл чистый, а v[0] — сколько его, %
    std::string file;
    bool voice = false;
    std::string pair;                              // общий номер фона и голоса
    bool better = false;                           // поставлен «Улучшить голос»: следующее улучшение его заменит
    bool operator==(const EditStep &) const = default;
};
using Edits = std::vector<EditStep>;

Json editsJson(const Edits &e);
Edits parseEdits(const Json &j);
std::string editsKey(const Media &m, const Edits &e);       // имя готового звука: тот же файл и те же шаги — то же имя

std::set<std::string> editsIn(const State &s);             // все имена, нужные проекту и его истории; долго

struct Span { std::int64_t from = 0, to = 0; bool operator==(const Span &) const = default; };
Span heardOf(const Clip &c);                       // видимая часть клипа в файле
// Новый шаг с обычными настройками; без отрезка — на весь клип
EditStep newEdit(const Clip &c, SoundEdit t, std::optional<Span> part = {});
// Пока считали, клип могли изменить: другой звук, начало, длина — тогда пусто. Громкость, место и эффекты — не помеха
std::optional<Clip> withEdit(const Clip &now, const Clip &was, const EditStep &step);
// «Послушать»: только этот клип, что бы ни было выключено
Project alone(const Project &p, const Clip &c);

void takeChannels(Channels c, float *stereo, int count);    // центр выбирается при чтении файла

// Звук после всех шагов. Считается большими кусками, всегда одинаковыми: с какого места ни начни, выйдет то же до бита
class EditChain {
public:
    using Read = std::function<bool(std::int64_t from, float *out, int count)>;     // звук файла; ложь — остановлено
    using Files = std::function<bool(const std::string &file, std::int64_t from, float *out, int count)>;      // готовый фон или голос, от начала его файла
    EditChain(Edits steps, std::int64_t length, Read source, Files files = {});
    bool read(std::int64_t from, float *out, int count);                            // после всех шагов
    bool before(std::int64_t from, float *out, int count);                          // перед последним шагом
    static constexpr int kPart = 1 << 18;

private:
    struct Part { std::int64_t at = INT64_MIN; std::uint64_t used = 0; std::vector<float> s; };
    bool get(std::size_t level, std::int64_t from, float *out, int count);          // после level шагов
    bool input(std::size_t step, std::int64_t from, float *out, int count);
    bool make(std::size_t step, std::int64_t at, float *out);
    void amplify(const EditStep &e, std::int64_t at, float *out) const;
    bool clicks(std::size_t step, std::int64_t at, float *out);
    bool clipping(std::size_t step, std::int64_t at, float *out);
    bool gate(std::size_t step, std::int64_t at, float *out);
    bool split(const EditStep &e, std::int64_t at, float *out) const;
    const Edits m_steps;
    const std::int64_t m_length;
    const Read m_source;
    const Files m_files;
    std::vector<std::vector<Part>> m_parts;
    std::uint64_t m_turn = 0;
};

// Что есть в области перед последним шагом
struct EditLevels {
    double low[2]{}, high[2]{}, mean[2]{};
    double peak() const;
    double centered() const;                       // пик, если вычесть смещение нуля
    double top(int c) const;
};
bool levelsBefore(EditChain &c, const EditStep &last, EditLevels &out, const std::function<bool(double)> &progress = {});   // progress: ложь — остановиться
void measured(EditStep &e, const EditLevels &l);   // записать посчитанное в шаг
double usualGain(const EditLevels &l);             // «Усилить» по умолчанию: пик станет 0 дБ

}  // namespace core
