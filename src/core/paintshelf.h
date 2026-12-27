#pragma once
// «Стереть», «Хорошо»: готовые куски в папке данных проекта. Кусок — один файл: кадры участка один за другим, каждый сжат сам по себе.
// Сами отсюда не уходят: чистит сохранение проекта.
#include "bank.h"
#include <list>

namespace core {

class PaintShelf {
public:
    // ready зовётся из чужих потоков: прочитан кадр, который ждали, появился кусок или просмотрена папка
    explicit PaintShelf(std::function<void()> ready = {});
    ~PaintShelf();
    PaintShelf(const PaintShelf &) = delete;
    // Где лежат куски; пишется в первую, читается из всех. make зовётся перед записью
    void setFolders(std::vector<fs::path> folders, std::function<void()> make = {});
    bool loading() const { std::lock_guard g(m_lock); return m_scan; }
    bool has(const std::string &code) const;
    int age() const { std::lock_guard g(m_lock); return m_age; }           // растёт, когда меняется состав

    using Key = std::pair<std::string, int>;               // отпечаток куска и номер кадра в нём
    void want(std::vector<Key> keys);                      // что скоро понадобится; остальное из памяти уходит
    PixelsPtr take(const Key &k) const;                    // уже в памяти; пусто — ещё читается или нет
    // Ложь — на диск не легло: кусок остаётся в памяти, пока программа открыта
    bool put(const std::string &code, const std::vector<Pixels> &frames);
    // Проект сохранён: чего нет ни в keep, ни среди бывшего в деле с открытия проекта, то лишнее
    int sweep(const std::set<std::string> &keep);
    std::uint64_t reserve = 1'000'000'000;                 // столько на диске остаётся свободным

private:
    void run(std::stop_token stop);
    static fs::path name(const fs::path &folder, const std::string &code);
    static std::string packed(const std::vector<Pixels> &frames);
    static PixelsPtr read(const fs::path &file, int frame);
    static PixelsPtr read(const std::string &all, int frame);

    std::function<void()> m_ready;
    mutable std::mutex m_lock;
    std::condition_variable_any m_wake;
    std::vector<fs::path> m_folders;
    std::function<void()> m_make;
    std::map<std::string, fs::path> m_index;
    std::map<std::string, std::shared_ptr<const std::string>> m_loose;     // не легли на диск
    mutable std::set<std::string> m_used;
    bool m_scan = false;
    int m_turn = 0, m_seen = 0, m_age = 0;
    std::vector<Key> m_want;
    std::map<Key, PixelsPtr> m_have;
    std::set<Key> m_bad;
    std::jthread m_thread;                                 // последним
};

}  // namespace core
