#pragma once
// Готовит миниатюры и волну: два тихих потока, готовое — в памяти и в кэше проекта.
#include "mixer.h"                             // готовый звук разовых эффектов — оттуда же
#include "feed.h"
#include "pictures.h"
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace strips {

class Store final : public engine::Strips {
public:
    // changed — готово ещё что-то, пора нарисовать; из чужого потока
    Store(std::shared_ptr<player::Indexes> indexes, std::shared_ptr<const sound::EditStore> edits, std::function<void()> changed);
    ~Store() override;
    void setFolder(const std::filesystem::path &folder, std::function<void()> make);   // кэш проекта; пусто — только в памяти
    void close();                              // остановить потоки: дальше отдаётся пустое. Больше ничего не зовётся
    void forget();                             // другой проект: отпустить файлы и всё запомненное
    void editsChanged();                       // досчитан звук после разового эффекта
    std::function<bool()> wait;                // правда — постоять: идёт воспроизведение. Задать до первого рисования

    void begin(ID3D11Device *shown) override;
    void end() override;
    double shape(const core::Media &m) override;
    PicturePtr picture(const core::Media &m, std::int64_t time, std::int64_t step) override;
    WavePtr wave(const core::Media &m, const core::Clip &c) override;
    WavePtr block(const core::Media &m, const core::Clip &c, std::int64_t number) override;

    struct Stats { int read = 0, loaded = 0, waves = 0, blocks = 0; bool quiet = false; };     // read — кадров прочитано из видео, loaded — из кэша
    Stats stats() const;

private:
    struct Film {                              // один видеофайл
        std::string path;
        double shape = 0;
        bool bad = false, open = false;        // open — указатель и размеры известны
        std::shared_ptr<const core::FrameIndex> index;
        std::map<int, PicturePtr> have;        // номер кадра — миниатюра
        std::map<int, std::uint64_t> used;
        std::set<int> failed;
        // Только для потока миниатюр
        std::filesystem::path disk;
        std::map<int, std::pair<std::uint64_t, int>> saved;    // где в файле кэша
    };
    struct Sound {                             // один звук: файл, дорожка, каналы и разовые эффекты
        core::Media media;
        core::Clip clip;
        std::string key;                       // пусто в clip.edits — это сам файл
        WavePtr whole;
        bool bad = false, done = false;
        std::map<std::int64_t, WavePtr> blocks;
        std::map<std::int64_t, std::uint64_t> used;
    };
    using FilmPtr = std::shared_ptr<Film>;
    using SoundPtr = std::shared_ptr<Sound>;
    struct Shot { FilmPtr film; int frame = 0; };
    struct Part { SoundPtr sound; std::int64_t number = 0; };

    static std::string soundKey(const core::Media &m, const core::Clip &c);
    SoundPtr soundOf(const core::Media &m, const core::Clip &c);   // под замком
    void films(std::stop_token stop);
    void sounds(std::stop_token stop);
    void trim();                               // под замком: лишнее — забыть
    bool serve(std::stop_token stop);          // куски крупным планом; правда — что-то посчитано
    void count(const SoundPtr &s, std::stop_token stop);
    std::filesystem::path fileFor(const std::string &path, const std::string &more, const wchar_t *end) const;

    const std::shared_ptr<player::Indexes> m_indexes;
    const std::shared_ptr<const sound::EditStore> m_edits;
    const std::function<void()> m_changed;
    mutable std::mutex m_lock;
    std::condition_variable_any m_wakeFilms, m_wakeSounds;
    std::filesystem::path m_folder;
    std::function<void()> m_make;
    std::map<std::string, FilmPtr> m_films;
    std::map<std::string, SoundPtr> m_sounds;
    std::vector<Shot> m_shots, m_askedShots;   // что нужно: готовое к работе и собираемое сейчас
    std::vector<FilmPtr> m_open, m_askedOpen;
    std::vector<Part> m_parts, m_askedParts;
    std::vector<SoundPtr> m_whole, m_askedWhole;
    std::uint64_t m_tick = 0;
    int m_turn = 0;                            // какой по счёту проект
    bool m_closed = false;
    std::optional<LUID> m_card;
    Stats m_stats;
    bool m_filmsBusy = false, m_soundsBusy = false;
    std::jthread m_filmThread, m_soundThread;
};

}  // namespace strips
