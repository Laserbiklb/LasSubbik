#pragma once
// Кадр видео под маской для нейросетей «Стереть» — той же сборкой, что и ролик, но без надписей и масок. Своё устройство, один поток.
#include "bank.h"
#include "feed.h"

namespace player {

class Stage;

class Shooter {
public:
    explicit Shooter(Indexes &indexes);
    ~Shooter();
    struct Shot { const core::Project *project = nullptr; std::uint64_t version = 0; double under = 0; core::Grid grid{30, 1}; std::int64_t frame = 0; int w = 0, h = 0; };       // видео ниже дорожки under
    // Ложь — остановили, видеодрайвер перезапустился или кадр не собрался. aside зовётся, пока кадр ждёт: истина — что-то сделано, ждать дальше
    bool shoot(const LUID &card, const Shot &s, core::Pixels &out, std::stop_token stop, const std::function<bool()> &aside = {});
    bool lost() const;                                     // видеодрайвер перезапустился: стоит попробовать ещё раз
    bool open() const { return bool(m_stage); }
    void close();                                          // отдать видеопамять

private:
    Indexes &m_indexes;
    std::mutex m_lock;
    std::condition_variable_any m_wake;
    std::atomic<bool> m_came{false};
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_context;
    std::unique_ptr<Stage> m_stage;
    std::uint64_t m_version = 0;
    double m_under = 0;
    int m_w = 0, m_h = 0;
    core::Grid m_grid{30, 1};
};

LUID cardOf(ID3D11Device *device);                         // нет — нули

}  // namespace player
