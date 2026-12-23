#pragma once
// Лёгкая копия тяжёлого видео — только для просмотра: H.264, 8 бит, не больше 1080p, частые опорные кадры.
// Кадров столько же, сколько в оригинале, и под теми же номерами. Цвет, поворот и чересстрочное уже приведены к обычным.
// Прозрачность — вторая дорожка, серая маска.
#include "reader.h"
#include <string>

struct ID3D11DeviceContext;

namespace media {

struct LightTag { int showWidth = 0, showHeight = 0; bool alpha = false; };   // что было у оригинала; лежит в самой копии
bool lightTag(const Info &copy, LightTag &out);                              // ложь — это не наша копия

// Поможет ли копия: обычное H.264 до 1080p она не ускорит
bool lightHelps(const Info &i, const core::FrameIndex &x, bool onGpu);
// Размер копии: меньшая сторона не больше less, большая — less · 16 / 9; крупнее оригинала не бывает
void lightSize(const Info &i, int less, int &w, int &h);

struct LightJob {
    std::filesystem::path from, to;            // пишется рядом с to и получает его имя, только когда готово
    std::shared_ptr<const core::FrameIndex> index;
    ID3D11Device *device = nullptr;
    ID3D11DeviceContext *context = nullptr;
    int less = 1080;
    std::string encoder;                       // пусто — подобрать самому
    std::function<void(double)> progress;
    std::function<bool()> wait;                // правда — постоять: идёт воспроизведение
};
struct LightResult { Fail fail = Fail::None; bool full = false; std::string encoder, detail; int w = 0, h = 0; };   // full — кончилось место
LightResult makeLight(const LightJob &job, std::stop_token stop = {});

}  // namespace media
