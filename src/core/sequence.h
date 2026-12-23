#pragma once
// Что стоит на таймлайне: сетка кадров, длина ролика, что видно и слышно в этот миг, куда встают новые файлы.
#include "project.h"
#include <span>
#include <string>
#include <vector>

namespace core {

enum class MediaType { Video, Audio, Image, Cube };
enum class TrackType { Video, Audio, Subs, Image, Mask };

// Сетка кадров проекта всегда начинается с нуля. Время кадра считается от его номера: ошибка не копится.
struct Grid {
    std::int64_t num = 30, den = 1;
    explicit Grid(const Project &p) : num(p.settings()->fpsNum), den(p.settings()->fpsDen) {}
    Grid(std::int64_t n, std::int64_t d) : num(n), den(d) {}
    std::int64_t time(std::int64_t frame) const;
    std::int64_t frame(std::int64_t time) const;   // кадр, который виден в этот миг
    std::int64_t nearest(std::int64_t time) const; // номер ближайшего кадра
    std::int64_t snap(std::int64_t t) const { return time(nearest(t)); }
};

// 29,87 с телефона → 29,97: ближайшая из стандартных частот
void standardFps(std::int64_t num, std::int64_t den, std::int64_t &outNum, std::int64_t &outDen);

std::int64_t projectEnd(const Project &p);         // конец последнего клипа, реплики или маски

struct Layer {
    std::shared_ptr<const Clip> clip;
    std::shared_ptr<const Media> media;
    std::int64_t at = 0;                           // время внутри файла
};
// Время внутри файла для этого мига таймлайна
std::int64_t insideFile(const Clip &c, std::int64_t time);
std::vector<Layer> layersAt(const Project &p, std::int64_t time);  // видео и картинки, снизу вверх
std::vector<Layer> soundsIn(const Project &p, std::int64_t from, std::int64_t to);  // звучащие клипы отрезка

// Файл, который добавляют. Сведения прочитаны заранее.
struct NewFile {
    Media media;                                   // без номера
    std::int64_t fpsNum = 0, fpsDen = 1;
    int width = 0, height = 0;                     // как видно
    bool sound = false;                            // у видео есть звук
};
struct Names { std::string video = "Видео", audio = "Аудио", image = "Картинки"; };
struct Added {
    Project project;
    std::vector<Id> clips;                         // новые клипы, без сцеплённого звука
    std::int64_t start = 0;                        // начало первого
};
// Видео — подряд в конец нижней видеодорожки, звук — от курсора на свободную, картинка — от курсора на 5 секунд.
// Несколько звуков или картинок сразу встают друг за другом
Added addFiles(Project p, std::span<const NewFile> files, std::int64_t cursor, const Names &names = {});

}  // namespace core
