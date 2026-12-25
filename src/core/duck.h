#pragma once
// «Тише под речь»: где на ведущей дорожке говорят и насколько тише в это время приглушаемая. Глава «Звук» плана.
#include "project.h"
#include <memory>
#include <vector>

namespace core {

// Вероятности речи в звуке файла после разовых эффектов и выбора каналов: по числу на каждые 32 мс от нуля файла.
// Считаются кусками по 30 с, каждый — сам по себе: где клип подрезан, на них не влияет
inline constexpr int kVoiceStep = 1536;                // отсчётов 48 кГц
inline constexpr int kVoicePart = 960;                 // чисел в куске
struct Voice {
    std::vector<std::shared_ptr<const std::vector<std::uint16_t>>> parts;      // пусто — ещё не искали
    bool has(std::int64_t part) const { return part >= 0 && part < std::int64_t(parts.size()) && parts[std::size_t(part)]; }
    double at(std::int64_t step) const { return has(step / kVoicePart) ? (*parts[std::size_t(step / kVoicePart)])[std::size_t(step % kVoicePart)] / 65535. : 0; }
};
std::string voiceKey(const Media &m, const Clip &c);       // один и тот же звук — одно имя
Span voiceParts(const Clip &c, const Media &m);            // какие куски нужны видимой части

// Начало файла, по которому видно, говорят ли в нём: для «Что в звуке». Клип с этим звуком целиком, но не дольше 5 минут
inline constexpr std::int64_t kListen = 300 * kFlicks;
Clip opening(const Media &m, int stream);
double speechShare(const Voice &v, const Clip &c);         // какая часть видимого звука — речь, 0…1

using Spans = std::vector<Span>;                           // отсчёты по порядку, не пересекаются
// Речь клипа в отсчётах файла: только видимая часть. sense — «Чуткость», 10…90
Spans spoken(const Voice &v, const Clip &c, int sense);
// Речь на дорожке в отсчётах таймлайна, с нахлёстом и склеенными паузами. voice — что уже найдено; нет — пусто
using VoiceOf = std::function<std::shared_ptr<const Voice>(const Media &m, const Clip &c)>;
Spans spokenOn(const Project &p, const Id &track, int sense, int pause, const VoiceOf &voice);

// Приглушение дорожки на каждый отсчёт таймлайна
class DuckLevel {
public:
    DuckLevel() = default;
    DuckLevel(Spans speech, const Ducking &d);
    void apply(std::int64_t from, float *stereo, int count) const;
    double db(std::int64_t at) const;
    bool empty() const { return m_speech.empty() || !m_deep; }
    const Spans &speech() const { return m_speech; }

private:
    double from(const Span *before, const Span *after, std::int64_t at) const;
    Spans m_speech;
    double m_deep = 0;
    std::int64_t m_fall = 1, m_rise = 1;
};

// Дорожка, под которую тихнет эта; нет, удалена или сама не годится — пусто
std::shared_ptr<const Track> leadOf(const Project &p, const Track &t);
bool leads(const Project &p, const Id &track);             // под неё уже кто-то тихнет
// Под кого можно: звуковые, кроме самой и тех, что тихнут сами; если эта уже ведёт — никого
std::vector<Id> leadsFor(const Project &p, const Id &track);
void forgetLead(Project &p, const Id &track);              // ведущую удалили

}  // namespace core
