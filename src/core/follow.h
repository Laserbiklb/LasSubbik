#pragma once
// Слежение «По форме»: откуда начать, точки «это он» и «это не он», что из найденного становится ключами. Глава «Чистка кадра».
#include "lead.h"
#include <functional>

namespace core {

// Точка на кадре time: рядом с прежней — убирает её, на другом кадре — точки начинаются заново
void putHint(Project &p, const Id &mask, std::int64_t time, double x, double y, bool yes);
void dropHints(Project &p, const Id &mask);
bool hintsHere(const Project &p, const Mask &m, const Hints &h, std::int64_t time);

struct FollowStart { Spot from, to; std::vector<HintDot> dots; };          // рамка и точки для нейросети, доли кадра
std::optional<FollowStart> followStart(const Project &p, const Id &mask, std::int64_t time);       // пусто — маска целиком за кадром

// Верхний видеоклип ниже дорожки order, чья картинка задевает место от from до to (доли кадра); shape — ширина картинки файла на высоту
std::shared_ptr<const Clip> clipUnder(const Project &p, std::int64_t time, double order, Spot from, Spot to, const std::function<double(const Id &media)> &shape);
// Куда идти от линии: до конца маски или клипа. Кадры, оба входят; одинаковые — некуда
struct FollowWay { std::int64_t from = 0, to = 0; };
FollowWay followWay(const Project &p, const Mask &m, const Clip &under, std::int64_t time, bool back);
Project followStage(const Project &p, double order, int most = 1024);          // что видит нейросеть: только видео под маской, длинная сторона most

struct FormAt { std::int64_t frame = 0; std::vector<Spot> line; };         // кадр таймлайна и контур на экране, доли кадра
// Найденное за один проход; begin — кадр, с которого следили. Прежние ключи меняются только на этом отрезке. Сколько вышло ключей
int putForms(Project &p, const Id &mask, const std::vector<FormAt> &found, std::int64_t begin);
// Форма одного кадра: у маски без ключей она просто становится такой
bool putForm(Project &p, const Id &mask, const FormAt &found);

// Всё, от чего зависит слежение: маска, за кем она едет, видео под ней. Стало другим — найденное уже не о том
std::string followCode(const Project &p, const Id &mask);

}  // namespace core
