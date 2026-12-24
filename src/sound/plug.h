#pragma once
// Плагин VST3 со стороны программы: свой процесс, обмен звуком, сбои. Сам плагин живёт в LasSubbik2Plug.exe.
#include "soundfx.h"
#include "json.h"
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sound {

enum class PlugState { Loading, Ready, Missing, Failed, Crashed, Slow, Hung };
// Почему не загрузился: module — файл не открылся, class — в файле нет такого, start — отказался, audio — не умеет обрабатывать звук,
// crash — упал, time — не ответил за минуту

class Plug {
public:
    enum class Kind { State, Late, Changed, Closed };  // Late — кусок прошёл мимо; Changed — покрутили ручку
    struct Event { Kind kind; std::shared_ptr<const core::PluginUse> use; int x = 0, y = 0; bool byHand = false; };
    using Say = std::function<void(const Event &)>;    // зовётся из чужого потока

    // path — откуда на самом деле загружать
    Plug(std::shared_ptr<const core::PluginUse> use, const std::string &path, bool offline, Say say);
    ~Plug();                                           // не ждёт: помощник закрывается сам
    Plug(const Plug &) = delete;
    Plug &operator=(const Plug &) = delete;

    PlugState state() const;
    std::string why() const;
    int delay() const;
    int epoch() const;                                 // растёт с каждой загрузкой и сменой задержки: прежний звук не годится
    bool hasWindow() const;
    unsigned long process() const;                     // номер процесса; 0 — нет
    void give(const std::shared_ptr<const core::PluginUse> &use);      // что сейчас в проекте: отмена и наборы доходят до плагина
    void show(const std::string &title, const core::Json &place);
    void hide();

    // Дальше — только для потока сведения.
    // at — место звука, счёт сплошной. Уже обработанное место отдаётся готовым; dry — тот же звук без плагина, с его задержкой
    void pass(int epoch, std::int64_t at, float *s, int count, const float *dry);
    void forget() { m_fresh = true; }                  // следующий звук — с нового места
    struct Patience { double until = 0; bool strict = false; std::shared_ptr<void> cancel; };     // strict — срывы считаются
    void setPatience(const Patience *p) { m_patience = p; }

    static void setHost(std::filesystem::path exe);    // обычно — рядом с программой
    static std::filesystem::path host();

private:
    struct Life;
    bool exchange(const float *in, float *out, int count, std::int64_t at);
    std::shared_ptr<Life> m_life;
    const bool m_offline;
    const Patience *m_patience = nullptr;
    bool m_fresh = true, m_reset = true, m_busy = false, m_wet = false;
    int m_epoch = -1, m_misses = 0;
    std::int64_t m_front = 0, m_since = 0;             // докуда обработано; сколько обработано с нового места
    std::vector<float> m_tape;                         // отданное за последнее время, по кругу
    float m_lastIn[2]{}, m_lastOut[2]{}, m_slipIn[2]{}, m_slipOut[2]{};
    int m_slipInLeft = 0, m_slipOutLeft = 0;
};

double nowClock();                                     // мс

// Маленькое: спросить у отдельного процесса, что внутри файла
struct Checked { std::string why; core::Json effects; };
Checked checkPlugin(const std::filesystem::path &file, const std::atomic<bool> &stop, int wait = 60000);

}  // namespace sound
