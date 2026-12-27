#pragma once
// Готовый звук после разовых эффектов: папка с файлами, счёт недостающего в фоне, чтение клипа.
// Файлы — только запас: пропали — звук считается заново по шагам, записанным в клипе.
#include "project.h"
#include "sound.h"
#include "wav.h"
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace sound {

struct ReadyEdit { std::int64_t from = 0, to = 0; std::shared_ptr<WavFile> file; std::filesystem::path path; };
enum class Baked { Done, Stopped, NoSource, NoSpace, Failed };

// Готовые фон и голос («Отделить голос от музыки»), открываются по мере надобности
class SplitReader {
public:
    static bool have(const core::Edits &e);        // все нужные файлы на месте
    bool read(const std::string &file, std::int64_t from, float *out, int count);
    core::EditChain::Files files() { return [this](const std::string &f, std::int64_t at, float *o, int n) { return read(f, at, o, n); }; }

private:
    std::map<std::string, std::unique_ptr<media::Sound>> m_open;
};

class EditStore {
public:
    using Progress = std::function<void(double)>;  // 0…1
    static constexpr std::int64_t kSpare = 48000 * 10;     // запас с каждой стороны клипа: немного вытянуть край можно сразу
    EditStore();
    ~EditStore();
    // Папка проекта; make создаёт её, когда есть что положить. Пусто — готового звука нет, считать некуда
    void setFolder(const std::filesystem::path &folder, std::function<void()> make);
    // Чего не хватает этому проекту — досчитать в стороне. Ненужное больше не считается
    void want(const core::Project &p);
    std::function<void()> onChange;                // досчитано или не вышло; из чужого потока, задать до первого want
    enum class State { Ready, Working, Lost };     // Lost — посчитать нельзя: нет файла или места
    State state(const core::Clip &c, const core::Media &m) const;
    double progress() const { return m_progress; } // того, что считается сейчас
    // Лучший готовый кусок для этого места; нет — пусто
    std::shared_ptr<const ReadyEdit> find(const std::string &key, core::Span need) const;
    // Посчитать сейчас, в этом потоке. Готовое раньше берётся как есть
    Baked bake(const core::Media &m, const core::Edits &e, core::Span need, std::stop_token stop = {}, const Progress &progress = {});
    // Стереть всё, кроме нужного: имена — core::editsKey
    void sweep(const std::set<std::string> &keep);

private:
    struct Job { std::string key, path; core::Media media; core::Edits edits; core::Span need; };
    void run(std::stop_token stop);
    void scan();                                   // какие файлы уже есть; замок на это время не держится
    mutable std::mutex m_lock;
    std::condition_variable_any m_wake;
    std::filesystem::path m_folder;
    std::function<void()> m_make;
    bool m_scanned = true;
    std::multimap<std::string, std::shared_ptr<const ReadyEdit>> m_files;
    std::vector<Job> m_jobs;
    std::set<std::string> m_failed;                // ключ и путь
    std::string m_now;                             // что считается
    std::stop_source m_stop;
    int m_turn = 0;
    std::atomic<double> m_progress{0};
    std::jthread m_thread;
};

// Звук клипа до его каналов: файл как есть или после разовых эффектов
class ClipFile {
public:
    // live — чего нет готового, считать на месте (готовое видео и измерения); иначе там звучит исходный звук
    bool open(const core::Media &m, const core::Clip &c, std::shared_ptr<const EditStore> store, bool live);
    void read(std::int64_t from, float *out, int count);
    bool refresh();                                // появился готовый кусок получше; правда — звук изменился
    const std::string &key() const { return m_key; }

private:
    bool source();
    std::shared_ptr<const EditStore> m_store;
    std::shared_ptr<const ReadyEdit> m_ready;
    core::Media m_media;
    core::Edits m_edits;
    core::Span m_need;
    std::string m_key;
    bool m_live = false, m_center = false, m_tried = false, m_good = false;
    int m_stream = 0;
    media::Sound m_file;
    SplitReader m_split;
    bool m_direct = false;                         // всё видимое — в готовом фоне или голосе: считать нечего
    std::unique_ptr<core::EditChain> m_chain;
};

// Звук клипа перед разделением: файл с этими шагами и каналами. Пусто — файла нет. Чтение: ложь — остановлено
using EditRead = std::function<bool(std::int64_t from, float *out, int count)>;
EditRead readEdits(const core::Media &m, const core::Edits &e, core::Channels channels, int stream, std::stop_token stop = {});
// Измерить то, к чему применят: для чисел в окне
bool editLevels(const core::Media &m, const core::Clip &c, const core::EditStep &e, core::EditLevels &out, std::stop_token stop = {}, const EditStore::Progress &progress = {});
// Применить: посчитать величины и готовый звук. Долго — в своём потоке; клип потом меняет core::withEdit
struct EditMade {
    enum class Result { Done, Silent, Nothing, Stopped, NoSource, NoSpace, Failed } result = Result::Done;     // Nothing — щелчков или перегруза не нашлось
    core::EditStep step;
};
EditMade makeEdit(const core::Media &m, const core::Clip &c, core::EditStep e, EditStore &store, std::stop_token stop = {}, const EditStore::Progress &progress = {});

}  // namespace sound
