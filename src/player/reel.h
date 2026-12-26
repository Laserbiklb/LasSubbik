#pragma once
// Кадры таймлайна один за другим обычной картинкой в памяти: для нейросетей. Размер — кадра проекта, который дали.
// Живёт в потоке задачи, просмотру не мешает.
#include "project.h"
#include "reading.h"
#include <condition_variable>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <windows.h>
#include <wrl/client.h>

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace player {

class Indexes;
class Stage;

class Reel {
public:
    Reel(Indexes &indexes, std::optional<LUID> card, core::Project p);
    ~Reel();
    bool good() const { return bool(m_stage); }            // ложь — видеокарта не далась
    // Кадр сетки проекта. Пусто — остановили или не собрался за полминуты. Последние кадры помнятся
    std::shared_ptr<const core::Dots> frame(std::int64_t n, std::stop_token stop);

private:
    core::Project m_project;
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_context;
    std::unique_ptr<Stage> m_stage;
    std::mutex m_lock;
    std::condition_variable_any m_wake;
    bool m_ready = false;
    std::list<std::pair<std::int64_t, std::shared_ptr<const core::Dots>>> m_kept;
};

}  // namespace player
