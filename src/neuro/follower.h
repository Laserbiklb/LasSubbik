#pragma once
// Слежение «По форме» и «По объекту»: EdgeTAM помнит, как предмет выглядел на прошлых кадрах. Правила — в core/follow.
#include "bench.h"
#include "follow.h"
#include "reading.h"
#include <atomic>
#include <optional>

namespace neuro {

inline constexpr int kFormSide = 1024, kFormMask = 256;    // что видит нейросеть и чем отвечает
struct FormPoint { core::Spot at; int kind = 1; };         // доли кадра; 1 — «это он», 0 — «это не он», 2 и 3 — углы рамки
std::vector<FormPoint> formPoints(const core::FollowStart &s, bool click);       // щелчок — без рамки
std::vector<float> formPixels(const core::Dots &picture);
// Следующий кадр: точки — только на первом. Ответ kFormMask², больше нуля — предмет; пусто — его не видно. Бросает Stopped и Trouble
using FormNet = std::function<std::vector<float>(const std::vector<float> &pixels, const std::vector<FormPoint> &points, std::stop_token stop)>;

// Настоящая. Память — своя у каждого слежения; между кадрами нейросети свободны для других дел
class FormMemory {
public:
    FormMemory(std::shared_ptr<Bench> bench, std::filesystem::path folder) : m_bench(std::move(bench)), m_folder(std::move(folder)) {}
    std::vector<float> step(const std::vector<float> &pixels, const std::vector<FormPoint> &points, std::stop_token stop);
    const Bench::Done &how() const { return m_how; }

private:
    struct Seen { std::vector<float> tokens, places, pointer; };
    const std::shared_ptr<Bench> m_bench;
    const std::filesystem::path m_folder;
    std::optional<Seen> m_first;
    std::vector<Seen> m_past;                              // новые в конце
    bool m_cpu = false;                                    // видеокарта не справилась: дальше — процессор
    Bench::Done m_how;
};

// Один взгляд на картинку, без памяти о прошлом: ответ — квадрат, больше нуля — предмет; пусто — его не видно
using FormLook = std::function<std::vector<float>(const core::Dots &picture, const std::vector<FormPoint> &points, std::stop_token stop)>;
FormLook lookWith(std::function<FormNet()> make);          // make — у каждого взгляда своя нейросеть

// SAM 3: точнее EdgeTAM, но только по одному кадру и только видеокартой от 4 ГБ — процессору нужно полминуты.
// Кадр, на который уже смотрели, помнит: следующий щелчок по нему видеокарты не просит
class SharpEye {
public:
    SharpEye(std::shared_ptr<Bench> bench, std::filesystem::path folder) : m_bench(std::move(bench)), m_folder(std::move(folder)) {}
    // Ничего — видеокарта не подходит; подвела — до перезапуска программы больше не пробуем. Бросает Stopped
    std::optional<std::vector<float>> look(const core::Dots &picture, const std::vector<FormPoint> &points, std::stop_token stop);
    int looked() const { return m_looked; }                // сколько раз считала видеокарта
    static constexpr int kSide = 1008, kMask = 288;

private:
    const std::shared_ptr<Bench> m_bench;
    const std::filesystem::path m_folder;
    std::mutex m_lock;                                     // взгляды — по одному
    core::Dots m_picture;
    std::vector<Tensor> m_seen;
    std::atomic<int> m_looked = 0;
    bool m_off = false;
};
FormLook sharpLook(std::shared_ptr<SharpEye> eye, FormLook other);         // не вышло у SAM 3 — смотрит other

struct FollowJob {
    core::FollowStart start;
    std::int64_t from = 0, to = 0;                         // кадры таймлайна, оба входят; to меньше from — назад
    double aspect = 16. / 9;
    // Пусто — кадра не будет: остановили или не собрался. Зовётся из разных потоков, но по одному
    std::function<std::shared_ptr<const core::Dots>(std::int64_t frame)> picture;
};
struct FollowEnd {
    std::vector<core::FormAt> found;
    int missed = 0;                                        // кадров без предмета между найденными
    std::int64_t lost = -1;                                // последний кадр, где он ещё был; −1 — не терялся
    bool stopped = false;                                  // остановил человек: найденное — в found
    bool broken = false;                                   // сбой посреди работы: найденное — в found
    int looked = 0;                                        // сколько кадров смотрела нейросеть
};
// progress(пройдено кадров, всего, контур этого кадра или пусто)
FollowEnd followForm(const FollowJob &job, const FormNet &net, std::stop_token stop, const std::function<void(int, int, const core::FormAt *)> &progress = {});
// Форма на одном кадре; пусто — не нашлась
std::vector<core::Spot> findForm(const core::Dots &picture, const std::vector<FormPoint> &points, const FormNet &net, std::stop_token stop);
std::vector<core::Spot> findForm(const core::Dots &picture, const std::vector<FormPoint> &points, const FormLook &look, std::stop_token stop);

// Предмет на картинке для «Убрать фон»: полный ответ нейросети по участку where. Смотрит дважды: целиком и крупно на найденное.
// make — нейросеть без памяти о прошлом: у каждого взгляда своя. Пусто — не нашёлся
struct Thing { std::vector<float> mask; core::Cell where; int side = 0; };  // mask — side × side
std::optional<Thing> findThing(const core::Dots &picture, const std::vector<FormPoint> &points, const FormLook &look, std::stop_token stop);
std::optional<Thing> findThing(const core::Dots &picture, const std::vector<FormPoint> &points, const std::function<FormNet()> &make, std::stop_token stop);

}  // namespace neuro
