#pragma once
// Кадр ролика с надписью небольшой картинкой: карточка окна «Шрифты». Собирается в стороне, просмотру не мешает.
#include "cuestyle.h"
#include "project.h"
#include "richtext.h"
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>
#include <windows.h>

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace player {

class Indexes;

class Still {
public:
    struct Shot {
        core::Project project;
        std::uint64_t version = 0;                         // какая версия проекта: та же — кадр уже собран
        std::int64_t time = 0;
        int width = 0, height = 0;                         // место в точках; кадр ложится в него целиком
        std::optional<std::pair<core::RichText, core::CueStyle>> caption;
        bool captions = false, mark = false;               // свои надписи ролика и водяной знак: обложка
        bool film = false, clear = false;                  // «Сохранить кадр»: как в готовом ролике, в размере проекта; clear — пустое прозрачное
    };
    // width = 0 — не вышло; height тогда 2 — «Стереть»: нейросеть не справилась, 1 — кадр не собрался вовремя, 0 — видеокарта. Зовётся из своего потока
    using Done = std::function<void(int width, int height, std::vector<std::uint32_t> bgra)>;
    Still(Indexes &indexes, std::function<std::optional<LUID>()> card) : m_indexes(indexes), m_card(std::move(card)) {}
    ~Still();
    void rest();                                           // больше не нужен: просьба снята, видеопамять отдаётся. Не ждёт
    void ask(Shot s, Done done);                           // прежняя просьба, до которой не дошло, снимается

private:
    void run(std::stop_token stop);
    void film(const Shot &s, const Done &done, ID3D11Device *device, ID3D11DeviceContext *context, const std::stop_token &stop);
    Indexes &m_indexes;
    const std::function<std::optional<LUID>()> m_card;
    std::mutex m_lock;
    std::condition_variable_any m_wake;
    std::optional<std::pair<Shot, Done>> m_next;
    bool m_ready = false, m_rest = false;
    std::jthread m_thread;
};

}  // namespace player
