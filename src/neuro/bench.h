#pragma once
// Счёт нейросетей со стороны программы. Помощник один на все модели: упал или кончилась память — пострадает только он.
//   bench.work(stop, [&](neuro::Room &r) { auto m = r.load(файл); auto y = m->run({{"x", x}}, {"y"}); });
#include "link.h"
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>

namespace neuro {

struct Tensor {
    Type type = Type::Float;
    std::vector<std::int64_t> dims;
    std::vector<char> data;
    Tensor() = default;
    template <class T> Tensor(Type t, std::vector<std::int64_t> d, const T *from) : type(t), dims(std::move(d)) {
        const std::size_t n = std::size_t(bytesOf(type, dims));
        data.resize(n);
        if (n) std::memcpy(data.data(), from, n);
    }
    Tensor(std::vector<std::int64_t> d, const std::vector<float> &v) : Tensor(Type::Float, check(std::move(d), v.size()), v.data()) {}
    Tensor(std::vector<std::int64_t> d, const std::vector<std::int64_t> &v) : Tensor(Type::Int64, check(std::move(d), v.size()), v.data()) {}
    template <class T> const T *as() const { return reinterpret_cast<const T *>(data.data()); }
    std::size_t count() const { return data.size() / sizeOf(type); }

private:
    static std::vector<std::int64_t> check(std::vector<std::int64_t> d, std::size_t n) {
        if (bytesOf(Type::Byte, d) != n) throw std::runtime_error("размер таблицы не совпал с числом чисел");
        return d;
    }
};
std::uint16_t toHalf(float x);
float fromHalf(std::uint16_t x);

struct Card {
    std::string name;
    std::uint32_t vendor = 0;                      // 0x10DE — NVIDIA, 0x8086 — Intel, 0x1002 — AMD
    std::uint64_t own = 0;                         // собственная память, байт
    int index = 0;
};
enum class Level { None, Weak, Middle, Strong };   // None — видеокарты нет, считает процессор
Level levelOf(const Card &c);
const Card *bestCard(const std::vector<Card> &all);        // с наибольшей собственной памятью

struct Stopped {};                                 // остановил человек
struct Trouble : std::runtime_error {              // не вышло; what() — для отчёта
    enum Kind { Failed, Memory, Lost, Crashed, NoHelper } kind;
    Trouble(Kind k, const std::string &text) : std::runtime_error(text), kind(k) {}
};

class Room;
class Link;
// Таблица, оставленная там, где считалась. Живёт, пока жив помощник, и освобождается сама
class Kept {
public:
    Kept(std::shared_ptr<Link> l, std::uint64_t id, Type t, std::vector<std::int64_t> d);
    ~Kept();
    Kept(const Kept &) = delete;
    Kept &operator=(const Kept &) = delete;
    std::uint64_t id() const { return m_id; }
    bool from(const std::shared_ptr<Link> &l) const { return m_link == l; }
    const Type type;
    const std::vector<std::int64_t> dims;

private:
    std::shared_ptr<Link> m_link;
    std::uint64_t m_id;
};
using KeptPtr = std::shared_ptr<const Kept>;

struct Input {
    std::string name;
    const Tensor *value = nullptr;                 // либо это, либо отложенное
    KeptPtr kept;
    Input(std::string n, const Tensor &v) : name(std::move(n)), value(&v) {}
    Input(std::string n, Tensor &&) = delete;
    Input(std::string n, KeptPtr k) : name(std::move(n)), kept(std::move(k)) {}
};
struct Want { std::string name; bool keep = false; };
struct Got { Tensor value; KeptPtr kept; };

class Model {
public:
    struct Slot { std::string name; Type type; std::vector<std::int64_t> dims; };      // −1 — сторона любая
    Model(std::shared_ptr<Link> l, std::uint32_t id) : m_link(std::move(l)), m_id(id) {}
    std::vector<Slot> ins, outs;
    std::vector<Got> run(const std::vector<Input> &in, const std::vector<Want> &out);
    // Модель, которая идёт кадр за кадром и помнит прошлое в state. in — дорожки × кадры × …; дорожки считаются сразу, каждая с начала
    Tensor steps(const Tensor &in, const std::string &name, const std::string &state, const std::string &out, const std::string &next);

private:
    friend class Room;
    std::shared_ptr<Link> m_link;
    std::uint32_t m_id;
};

// Модель, которая читает и пишет текст (.gguf), а бывает, и слушает
class Talk {
public:
    Talk(std::shared_ptr<Link> l, std::uint32_t id) : m_link(std::move(l)), m_id(id) {}
    // Там, где в вопросе kSound, встанет звук: моно 16 кГц. most — меток в ответе самое большее.
    // progress(прочитано 0…1, написано меток)
    static constexpr char kSound[] = "<|звук|>";
    std::string answer(const std::string &question, const std::vector<float> &sound, int most, const std::function<void(double, int)> &progress = {});

private:
    friend class Room;
    std::shared_ptr<Link> m_link;
    std::uint32_t m_id;
};

// Один помощник и всё, что в нём загружено. Дают только на время работы
class Room {
public:
    Room(std::filesystem::path helper, std::stop_token stop, std::filesystem::path cuda = {});
    ~Room();
    const std::vector<Card> &cards() const { return m_cards; }
    int card() const { return m_card; }            // на чём считать сейчас; −1 — процессор
    // Загруженная раньше берётся готовой. cpu — считать процессором, даже если есть видеокарта
    // sizes — закрепить стороны, которые в модели любые (имя стороны и число): видеокарта готовится один раз и берёт меньше памяти
    // apart — действие за действием: слитая в одно, большая модель берёт память с округлением до степени двойки
    using Sizes = std::map<std::string, std::int64_t>;
    std::shared_ptr<Model> load(const std::filesystem::path &file, bool cpu = false, const Sizes &sizes = {}, bool apart = false, int threads = 0, bool viaCuda = false);      // threads 0 — половина всех; viaCuda — только после cuda()
    // Есть ли дополнение CUDA и годится ли ему эта видеокарта. Первый вопрос подключает его: около секунды
    bool cuda();
    // sound — звуковая часть, пусто — не слушает; room — сколько меток вмещают вопрос и ответ вместе
    std::shared_ptr<Talk> talk(const std::filesystem::path &text, const std::filesystem::path &sound, int room);
    bool has(const std::filesystem::path &file) const;         // уже загружена там, где сейчас считаем
    void unload(const std::filesystem::path &file);
    bool holds(const KeptPtr &k) const { return k && k->from(m_link); }        // оставлена этим помощником, не прежним
    // Выгрузить всё: место нужно другой нейросети. Помощник запускается заново: иначе DirectML оставляет видеопамять за собой
    void clear();
    void brief() { m_brief = true; }               // занято много видеопамяти: после работы держать недолго
    void check() const;                            // остановили — бросает Stopped

private:
    friend class Bench;
    const std::filesystem::path m_helper;
    std::shared_ptr<Link> m_link;
    std::vector<Card> m_cards;
    int m_card = -1;
    const std::filesystem::path m_cudaAt;
    int m_cuda = -1;                               // −1 — ещё не спрашивали
    bool m_cudaEver = false;                       // её библиотеки и память уже у этого помощника
    std::function<void()> m_enter;                 // вот-вот займёт видеопамять через CUDA
    bool m_brief = false;
    bool m_cudaOff = false, m_cudaUsed = false;    // в этой работе: нельзя; понадобилась
    std::map<std::pair<std::filesystem::path, std::pair<int, Sizes>>, std::shared_ptr<Model>> m_models;
    std::map<std::pair<std::filesystem::path, int>, std::shared_ptr<Talk>> m_talks;
};

class Bench {
public:
    explicit Bench(std::chrono::milliseconds idle = std::chrono::minutes(5));
    ~Bench();
    static void setHelper(std::filesystem::path exe);      // автотест подставляет своего; пусто — рядом с программой
    // Папка дополнения CUDA; пусто — нет. Сменилась — свободные помощники закрываются и отпускают его файлы
    static void setCuda(std::filesystem::path folder);
    void setCpuOnly(bool on);                      // «Видеокарта: не использовать»
    struct Done { bool gpu = false, fellBack = false; std::string why; };      // fellBack — видеокарта не справилась
    // Работы идут по одной. CUDA не справилась — job зовётся ещё раз без неё, видеокарта не справилась — на процессоре: сделанное пусть помнит сама.
    // Бросает Stopped и Trouble.
    // На видеокартах слабее 8 ГБ тяжёлая работа занимает видеокарту одна. Light — не ждёт: занято — считает процессором.
    // Heavy — ждёт своей очереди с самого начала, Cuda — только когда дойдёт до cuda(): без дополнения ей видеокарта не нужна
    enum class Use { Light, Cuda, Heavy };
    // big — эта работа знает про большую модель, оставленную brief(); перед любой другой помощник её выгружает
    Done work(std::stop_token stop, const std::function<void(Room &)> &job, Use use = Use::Light, bool big = false);
    void release();                                // память нужна просмотру: выгрузить, если сейчас не считает
    bool loaded() const;
    std::vector<Card> cards(std::stop_token stop = {});

private:
    void open(std::stop_token stop, bool gpu);
    void clearOthers(bool all);                    // закрыть свободных соседей: all — всех, иначе только с CUDA
    std::chrono::milliseconds idle() const;
    const std::chrono::milliseconds m_idle;
    mutable std::mutex m_lock;                     // над m_room, m_busy, m_used
    std::condition_variable_any m_wake;
    std::unique_ptr<Room> m_room;
    bool m_busy = false, m_cpuOnly = false, m_cudaBad = false;     // m_cudaBad — подвела: до перезапуска программы без неё
    std::chrono::steady_clock::time_point m_used;
    std::jthread m_watch;
};

}  // namespace neuro
