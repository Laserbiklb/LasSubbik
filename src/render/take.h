#pragma once
// Рендер целиком: звук, кадры, готовый файл на своём месте. Всё по снимку проекта, правки во время рендера в него не попадают.
#include "film.h"
#include "original.h"
#include "soundtrack.h"
#include <set>

namespace render {

enum class TakeStep { Sound, Film, Finish };
struct TakeNow {
    TakeStep step = TakeStep::Sound;
    sound::Doing sound = sound::Doing::Mix;                // чем занят шаг Sound
    std::int64_t done = 0, all = 0;                        // кадры
    int percent = 0;                                       // назад не идёт; 100 — только у готового файла
    std::optional<double> left;                            // секунд до конца; пусто — ещё неизвестно
};
struct TakeJob {
    core::Project project;                                 // снимок
    core::RenderSetup setup;
    core::RenderSpan span;
    std::filesystem::path to;                              // готовый файл
    bool replace = false;                                  // такой файл уже был, и заменить его разрешили
    std::filesystem::path temp;                            // папка для временного звука и пометок «что стереть после падения»
    player::Indexes *indexes = nullptr;
    // Своё устройство видеокарты, см. player::quietDevice. Потерялось — просится ещё раз
    std::function<bool(Microsoft::WRL::ComPtr<ID3D11Device> &, Microsoft::WRL::ComPtr<ID3D11DeviceContext> &)> device;
    sound::Stores have;
    std::function<void(const TakeNow &)> progress;         // из потока рендера
    // Эти плагины не загрузились: ложь — рендер отменяется. Ждать ответа здесь же, но не дольше остановки
    std::function<bool(const std::vector<std::string> &names, std::stop_token)> agree;
    std::filesystem::path coder;                           // ffmpeg.exe; пусто — ещё не скачан
    // Видеокарта не смогла, а ffmpeg.exe нет: предложить скачать и дождаться.
    // Пусто — отменили рендер, пустой путь — не скачалось
    std::function<std::optional<std::filesystem::path>(std::stop_token)> fetch;
    std::function<bool()> wait;                            // просмотр рисует: уступить
    std::function<bool(const std::filesystem::path &)> used;   // этот файл стоит в проекте — уже в нынешнем, а не в снимке
    std::function<FilmResult(const FilmJob &, std::stop_token)> film = makeFilm;     // автотест подставляет сбои
    std::shared_ptr<sound::FitStore> fits;                 // измеренные файлы; пусто — рендер меряет сам
    std::function<FilmResult(const FilmJob &, const Original &, std::stop_token)> copy = copyFilm;
};
// Erase — «Стереть»: нейросеть не справилась
// Source — исходник пропал посреди рендера; TooBig — диск FAT32 не хранит файлы больше 4 ГБ;
// Name — файл записан целиком, но не получил имени: лежит в file
enum class TakeFail { None, Stopped, Plugin, Speech, Device, Encoder, Disk, Full, TooBig, Source, Stuck, Name, Erase };
enum class Renamed { No, Busy, Appeared, Used };           // почему файл получил «(2)»: прежний занят; появился сам; его добавили в проект
struct TakeResult {
    TakeFail fail = TakeFail::None;
    std::filesystem::path file;                            // готовый файл; при Disk, Full и TooBig — что не удалось записать
    Renamed renamed = Renamed::No;
    std::string source;                                    // пропавший исходник: путь, как в проекте
    bool sounded = false;                                  // в файле есть звуковая дорожка
    bool copied = false;                                   // картинка взята из исходника без пересжатия
    bool cpuInstead = false;                               // видеокарта не справилась, кодировал процессор
    bool cardInstead = false;                              // просили процессор, но без ffmpeg.exe кодировала видеокарта
    bool cpuCould = false;                                 // Encoder: помог бы ffmpeg.exe
    bool noCover = false;                                  // обложка включена, но её нет или она не читается
    std::set<core::Id> fitted;                             // импорты, которым громкость к −14 поставлена в самом ролике
    std::vector<std::string> unfit;                        // файлы, чью громкость измерить не удалось
    int restarts = 0;
    std::vector<std::pair<std::string, int>> damaged;      // файл и сколько в нём испорченных кадров
    SoundResult sound;
    FilmResult film;
    double seconds = 0, filmed = 0;                        // занял весь рендер; только кадры
};
// Ждёт до конца: звать из своего потока. При неудаче и остановке временного не оставляет
TakeResult takeAll(const TakeJob &job, std::stop_token stop = {});

bool soundsIn(const core::Project &p);                     // будет ли в файле звуковая дорожка
// После падения программы: недоделанные файлы и временный звук. Идущий рендер другой программы не трогает
void sweepTemps(const std::filesystem::path &temp);
// Готовый файл — на место. Возвращает, куда встал; пусто — остался там, где был
std::filesystem::path settle(const std::filesystem::path &part, const std::filesystem::path &to, bool replace, const std::function<bool(const std::filesystem::path &)> &used, Renamed &why);

}  // namespace render
