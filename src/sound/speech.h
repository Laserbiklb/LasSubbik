#pragma once
// Где в звуке говорят: ищет помощник LasSubbik2Neuro.exe, найденное хранится в памяти и в кэше проекта.
#include "duck.h"
#include "edits.h"
#include <condition_variable>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

namespace sound {

class SpeechStore {
public:
    using Progress = std::function<void(double)>;
    explicit SpeechStore(std::shared_ptr<const EditStore> edits = {});
    ~SpeechStore();
    static void setHelper(std::filesystem::path exe);          // автотест подставляет своего; пусто — рядом с программой
    // Папка кэша проекта; make создаёт её. Пусто — хранится только в памяти
    void setFolder(const std::filesystem::path &folder, std::function<void()> make);
    void want(const core::Project &p);             // найти речь на всех дорожках, под которые тихнут; ненужное больше не ищется
    std::function<void()> onChange;                // нашлось ещё или не вышло; из чужого потока, задать до первого want
    std::shared_ptr<const core::Voice> find(const core::Media &m, const core::Clip &c) const;
    std::optional<double> share(const core::Media &m, int stream) const;      // какая часть файла — речь; пусто — ещё не слушали или не вышло
    enum class State { Ready, Working, Lost };
    State state(const core::Project &p, const core::Id &lead) const;      // Lost — искали, но не вышло
    // Дождаться всего: перед готовым видео и измерением. Файла нет — речи в нём нет, его не ждут
    enum class Waited { Done, Stopped, Failed };
    Waited finish(const core::Project &p, std::stop_token stop = {}, const Progress &progress = {});

private:
    struct Job { std::string key; core::Media media; core::Clip clip; core::Span parts; bool only = false; };      // only — лишь для «Что в звуке»
    static std::vector<Job> jobsOf(const core::Project &p, const core::Id &only = {});
    void run(std::stop_token stop);
    void load(const Job &j);
    void store(const std::string &key);
    bool ready(const Job &j) const;                // под замком
    const std::shared_ptr<const EditStore> m_edits;
    mutable std::mutex m_lock;
    std::condition_variable_any m_wake;
    std::filesystem::path m_folder;
    std::function<void()> m_make;
    std::map<std::string, std::shared_ptr<const core::Voice>> m_voices;
    std::set<std::string> m_given;                 // «Что в звуке»: послушать не вышло, до другого проекта больше не пробуем
    std::set<std::string> m_looked, m_failed, m_silent;    // что уже искали в кэше; не вышло; файла нет
    std::vector<Job> m_jobs, m_urgent;             // urgent — ждёт finish
    int m_turn = 0;
    std::jthread m_thread;
};

// Речь одного файла для распознавания: моно, 16 кГц, без громкости и эффектов. Места — отсчёты 16 кГц от нуля файла
inline constexpr std::int64_t kHeardRate = 16000;
class FileSpeech {
public:
    FileSpeech();
    ~FileSpeech();
    bool open(const core::Media &m);
    std::vector<float> read(std::int64_t from, std::int64_t to, std::stop_token stop = {});
    // Где говорят. Пусто — остановлено или помощник не справился
    std::optional<core::Spans> find(std::int64_t from, std::int64_t to, std::stop_token stop = {}, const std::function<void(double)> &progress = {});

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace sound
