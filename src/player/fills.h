#pragma once
// «Стереть» для просмотра и ролика: готовые куски дорисованного видео на диске и в памяти, счёт недостающих.
// Кто сколько просит, решает сцена (Stage): на паузе — кадр под курсором, в рендере — кадр за кадром.
#include "erasing.h"
#include "feed.h"
#include <atomic>
#include <list>
#include <optional>
#include <set>

struct ID3D11Device;

namespace player {

class Stage;

class Fills {
public:
    using Net = std::function<std::vector<std::vector<float>>(const std::vector<core::FillSheet> &, std::stop_token)>;
    Fills() : m_bank([this] { came(); }) {}
    core::Bank &bank() { return m_bank; }
    void setNet(Net n);                                    // пусто — нейросеть не скачана: место закрывает размытие
    bool able() const { std::lock_guard g(m_lock); return bool(m_net); }
    // Зовутся из чужих потоков; ставятся до первой сцены
    std::function<void(bool)> onBusy;                      // считается кадр просмотра
    std::function<void(const std::string &)> onTrouble;    // просмотр: нейросеть не справилась
    std::function<void()> onAsked;                         // просмотр: понадобилась, а её нет

    core::PixelsPtr take(const std::string &code) const;   // уже в памяти; пусто — читается с диска или не готов
    bool has(const std::string &code) const;
    std::string stamp(const std::string &path);            // размер и дата файла; помнит две секунды

    struct Order {                                         // кадр, на котором чего-то не хватает
        core::Project project;
        std::uint64_t version = 0;
        double under = 0;                                  // берётся видео ниже этой дорожки
        core::Grid grid{30, 1};
        std::int64_t frame = 0;
        int w = 0, h = 0;                                  // какого размера кадр видит нейросеть
        std::vector<core::Erasing> all;
        std::vector<std::pair<std::size_t, std::string>> need;     // какая маска и код её куска
    };
    // Место одной сцены: что ей скоро понадобится и что для неё посчитать. Свой поток, своё устройство
    class Seat {
    public:
        Seat(std::shared_ptr<Fills> all, Indexes &indexes, std::function<void()> ready, bool film);
        ~Seat();
        void want(std::vector<std::string> codes);
        // Новый список вместо прежнего; пусто — ничего не нужно. На паузе счёт начинается, когда кадр постоял 300 мс
        void order(std::vector<Order> list, ID3D11Device *shown);
        std::string trouble() const { std::lock_guard g(m_lock); return m_trouble; }      // счёт сорвался; не пусто — больше не пробует
        bool working() const { return m_working; }
        static constexpr double kStill = 300;              // мс

    private:
        friend class Fills;
        void run(std::stop_token stop);
        bool shoot(const Order &o, core::Pixels &out, std::stop_token stop);
        const std::shared_ptr<Fills> m_all;
        Indexes &m_indexes;
        const std::function<void()> m_ready;
        const bool m_film;
        mutable std::mutex m_lock;
        std::condition_variable_any m_wake;
        std::vector<Order> m_list;
        double m_since = 0;
        LUID m_card{};
        std::string m_trouble;
        std::stop_source m_job;                            // счёт того, что уже не нужно, прерывается
        std::set<std::string> m_doing, m_failed;
        std::atomic<bool> m_working{false}, m_came{false};
        // Только для своего потока
        Microsoft::WRL::ComPtr<ID3D11Device> m_device;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_context;
        std::unique_ptr<Stage> m_stage;
        std::uint64_t m_version = 0;
        double m_under = 0;
        int m_w = 0, m_h = 0;
        std::jthread m_thread;
    };

private:
    void came();
    void keep(const std::string &code, core::PixelsPtr p, bool store);
    mutable std::mutex m_lock;
    Net m_net;
    std::list<std::pair<std::string, core::PixelsPtr>> m_fresh;    // только что посчитанные
    std::map<std::string, std::pair<std::string, double>> m_stamps;
    std::mutex m_seatLock, m_putLock;
    std::map<const Seat *, std::vector<std::string>> m_seats;
    core::Bank m_bank;                                     // последним: его потоки зовут came
};

}  // namespace player
