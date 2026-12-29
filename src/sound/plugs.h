#pragma once
// Все плагины проекта: кого запустить, кого закрыть, кто сломался. Спрашивать можно из любого потока.
#include "plug.h"
#include "project.h"
#include <map>
#include <mutex>
#include <optional>
#include <stop_token>

namespace sound {

struct PlugSeat { std::shared_ptr<Plug> plug; int delay = 0, epoch = 0; };     // пусто — звук идёт мимо
struct PlugEvent { core::Id owner; int id = 0; Plug::Event what; PlugState state = PlugState::Loading; std::string why; };
struct PlugInfo { PlugState state; std::string why; int delay; bool window; };
// Готовое видео не досчитать: плагин упал или не ответил за минуту
struct PlugFailure { core::Id owner; int id = 0; std::string name; std::int64_t at = 0; bool hung = false; };

class Plugs {
public:
    explicit Plugs(bool offline = false);
    ~Plugs();
    bool offline() const { return m_offline; }
    static constexpr int kMost = 32;                   // столько клиповых плагинов держится сразу: ближайшие к месту просмотра
    // Где искать плагин, которого нет на прежнем месте: по номеру. Пусто — не нашёлся
    static void setFinder(std::function<std::string(const std::string &cid)> f);

    std::function<void(const PlugEvent &)> onEvent;    // из чужого потока; задать до первого want
    void want(const core::Project &p, std::int64_t place, std::int64_t to = -1);     // to — до какого места понадобится; −1 — одно место
    // Дождаться загрузки всех; ложь — остановлено
    bool wait(const std::stop_token &stop, const std::function<void()> &slow = {});     // slow — придётся ждать
    std::vector<std::string> missing() const;          // включённые, но не загрузившиеся: имена
    std::optional<PlugFailure> failure() const;

    std::optional<PlugInfo> info(const core::Id &owner, int id) const;
    void retry(const core::Id &owner, int id);         // «Попробовать снова»
    void retryLost();                                  // список плагинов обновился: вдруг нашлись те, которых не было
    void show(const core::Id &owner, int id, const std::string &title, const core::Json &place);
    void hide(const core::Id &owner, int id);
    unsigned long process(const core::Id &owner, int id) const;

    // Поток сведения. Перемены видны только после settle: цепочка собрана с прежними задержками
    void settle();
    PlugSeat seat(const core::Id &owner, int id) const;
    void setPatience(double ms, bool strict);
    void forget();                                     // пуск или переход: звук с нового места
    void cancel();                                     // не ждать больше никого
    void at(std::int64_t place) { m_at = place; }

private:
    struct Entry { std::shared_ptr<Plug> plug; std::shared_ptr<const core::PluginUse> use; bool on = true; PlugSeat seat; };
    using Key = std::pair<core::Id, int>;
    void start(const Key &k, Entry &e);
    const bool m_offline;
    mutable std::mutex m_lock;
    std::map<Key, Entry> m_all;
    Plug::Patience m_patience;
    std::int64_t m_at = 0;
};

}  // namespace sound
