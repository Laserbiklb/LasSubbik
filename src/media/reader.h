#pragma once
// Чтение видео через FFmpeg. Кадр остаётся в памяти видеокарты; чего она не умеет, читает процессор.
// Один Reader — один поток. Указатель кадров строится отдельно, в стороне.
#include "frameindex.h"
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <vector>

struct AVFrame;
struct ID3D11Device;
struct ID3D11Texture2D;
struct D3D11_TEXTURE2D_DESC;

namespace media {

enum class Fail { None, NotFound, Busy, NotMedia, NoVideo, NoSound, NoDecoder, Broken, Stopped };

enum class Matrix { Rgb, Bt601, Bt709, Bt2020 };
enum class Curve { Sdr, Pq, Hlg };
struct Color {
    Matrix matrix = Matrix::Bt709;
    Curve curve = Curve::Sdr;
    bool wide = false;                 // цвета BT.2020
    bool full = false;                 // 0–255, а не 16–235
    bool operator==(const Color &) const = default;
};
// Меток в файле нет: от 1280 в ширину или выше 576 — BT.709, иначе BT.601
Matrix guessMatrix(int w, int h);

struct AudioTrack {
    int stream = -1;
    int channels = 0, rate = 0;
    std::string language, title, codec;
    std::int64_t start = 0;            // флики от нуля файла: звук может начинаться позже картинки
    std::int64_t duration = 0;
};

struct SubTrack {
    int stream = -1;
    bool text = false, ass = false;    // text — ложь: субтитры картинками (PGS, VobSub)
    std::string language, title;
};

struct Info {
    bool video = false, still = false; // still — картинка
    std::string container, codec;
    int width = 0, height = 0;         // как хранится
    int showWidth = 0, showHeight = 0; // как видно: с поворотом и неквадратными точками
    int turn = 0;                      // повернуть по часовой: 0, 90, 180, 270
    bool mirror = false;               // отразить слева направо до поворота
    int bits = 8;
    bool alpha = false, interlaced = false;
    std::int64_t fpsNum = 0, fpsDen = 1;
    std::int64_t duration = 0;         // флики, примерно: точное — у указателя
    Color color;
    std::vector<AudioTrack> audio;
    std::vector<SubTrack> subs;        // текстом и картинками; незнакомых нет
    std::string comment;               // примечание в файле: по нему узнаются свои лёгкие копии
};

// Память ушедших кадров: новая заводится, только когда свободной нет. Из любого потока
struct Spare {
    ~Spare();
    ID3D11Texture2D *take(const D3D11_TEXTURE2D_DESC &d);  // пусто — свободной нет
    void give(ID3D11Texture2D *t);
    void clear();
    static constexpr std::size_t kMost = 24;
    std::mutex lock;
    std::vector<ID3D11Texture2D *> list;
};

// Кадр. Держит свою память, пока жив; копия — та же память.
class Frame {
public:
    Frame() = default;
    // забирает кадр себе; live — счётчик живых кадров читателя
    explicit Frame(AVFrame *f, std::shared_ptr<std::atomic<int>> live = {});
    explicit operator bool() const { return bool(m_f); }
    const AVFrame *av() const { return m_f.get(); }
    bool alone() const { return m_f.use_count() == 1; }
    bool onGpu() const;                // data[0] — ID3D11Texture2D, data[1] — номер слоя
    Frame toCpu() const;               // копия в обычной памяти; только для проверок и процессорных кодировщиков
    // Своя копия вне запаса декодера: таких можно держать сколько угодно. Кадр процессора и так свой
    Frame own(const std::shared_ptr<Spare> &spare = {}) const;
    std::size_t bytes() const;         // сколько памяти занимает
    int index = -1;                    // номер кадра в указателе
    bool mine = false;                 // своя память, а не из запаса декодера
    bool damaged = false;              // кадр испорчен или вместо него отдан соседний
    std::shared_ptr<const Frame> mask; // лёгкая копия: прозрачность отдельным серым кадром

private:
    std::shared_ptr<AVFrame> m_f;
};

class Reader {
public:
    Reader();
    ~Reader();
    Reader(const Reader &) = delete;
    Reader &operator=(const Reader &) = delete;

    // device — устройство движка, пусто — читать процессором
    Fail open(const std::filesystem::path &file, ID3D11Device *device = nullptr, int video = -1, bool loose = false);   // loose — открытый файл можно стереть; video — которая видеодорожка по счёту, −1 — главная
    const Info &info() const;
    bool onGpu() const;                // читает видеокарта
    std::string decoder() const;       // чем читается, для журнала
    std::string detail() const;        // что сказал FFmpeg, для журнала

    void setIndex(std::shared_ptr<const core::FrameIndex> index);
    // Кадры видеокарты берутся из запаса декодера: снаружи можно держать не больше kHold, иначе вернётся пусто.
    static constexpr int kHold = 4;
    // Точный кадр по номеру. Испорчен — ближайший прошлый с пометкой; пусто — прочитать нельзя совсем.
    Frame read(int i, std::stop_token stop = {});
    int surfaces() const;              // кадров в запасе декодера видеокарты
    int decoded() const;               // сколько кадров раскодировано: по нему видно лишнюю работу

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

// Указатель кадров, без раскодирования. MP4 и MOV — только таблица из файла, остальные читаются целиком.
// progress — от 0 до 1.
Fail indexFile(const std::filesystem::path &file, core::FrameIndex &out, std::stop_token stop = {},
               const std::function<void(double)> &progress = {}, bool table = true, int video = -1);  // table = false — читать целиком, для проверок

}  // namespace media
