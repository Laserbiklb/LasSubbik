#pragma once
// Правила плашек и колокольчика. Время даёт тот, кто вызывает: так их можно проверить без часов.
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace core {

enum class MessageKind { Info, Done, Error };

struct Message {
    int id = 0;
    MessageKind kind = MessageKind::Info;
    std::u32string title, text;
    std::vector<int> actions;  // номера кнопок, что они делают — знает окно
    bool sticky = false;       // «пока не закроют»
    bool card = false;         // крупная карточка: «Видео готово»
    int count = 1;             // «×2»
    std::int64_t when = 0;     // мс, часы компьютера — для колокольчика
    bool read = false;
};

// 3 с и ещё 1 с на каждые 15 букв, от 4 до 10 с, с кнопкой — не меньше 8 с
int toastDurationMs(const Message &m);

class MessageCenter {
public:
    static constexpr int kVisible = 3, kHistory = 100;

    // Возвращает номер плашки: новой или той, что получила «×2»
    int add(Message m, std::int64_t nowMs);
    void close(int id);
    void retext(int id, const std::u32string &text);  // «Скачано 37 %» меняется на месте, время плашки не продлевает
    void hover(int id, bool on, std::int64_t nowMs);  // мышь на плашке останавливает время
    bool tick(std::int64_t nowMs);                    // true — что-то исчезло
    std::int64_t nextEvent() const;                   // когда вызвать tick, −1 — незачем

    struct Shown { Message m; std::int64_t left = 0, since = 0; bool paused = false; };
    const std::vector<Shown> &visible() const { return m_shown; }
    bool open(int id) const;                          // на экране или ждёт места
    const std::deque<Message> &history() const { return m_history; }  // новые впереди
    bool unreadErrors() const;
    void markRead();
    void clear() { m_history.clear(); }

private:
    void fill(std::int64_t nowMs);
    std::vector<Shown> m_shown;  // старые впереди
    std::deque<Message> m_wait, m_history;
    int m_next = 1;
};

}  // namespace core
