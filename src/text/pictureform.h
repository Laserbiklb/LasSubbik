#pragma once
// Лист картинки на кадре: изгиб, углы и сетка. Сам лист и расчёты — те же, что у надписи, а вид лежит у клипа (picturelook.h).
// Углы записаны для картинки величиной «Целиком»: её увеличили — форма выросла вместе с ней
#include "captiondrag.h"
#include "picturelook.h"

namespace letters {

// shape — ширина картинки на высоту. Время — где курсор
Form pictureForm(const core::ProjectSettings &z, const core::Placement &at, const core::CueStyle &look, double shape);
Form pictureForm(const core::Project &p, const core::Clip &c, double shape, std::int64_t time);
bool pictureLeans(const core::Project &p, const core::Id &clip);          // углы есть хоть на каком-то кадре
bool pictureBent(const core::Project &p, const core::Id &clip);           // сетка или изгиб
bool straightenPicture(core::Project &p, const core::Id &clip, bool mesh);
bool unbendPicture(core::Project &p, const core::Id &clip, double shape);  // изгиб — в ту же форму сеткой
bool choosePictureBend(core::Project &p, const std::vector<core::Id> &clips, const core::KeyPlace &at, int shape, bool *replaced = nullptr);
bool splitPicture(core::Project &p, const core::Id &clip, std::int64_t time, double u, double v);
bool dropPictureLine(core::Project &p, const core::Id &clip, std::int64_t time, int pin);

// Тянут угол, точку сетки или сам лист
class PictureDrag {
public:
    PictureDrag(const core::Project &p, const core::Id &clip, const CaptionHit &hit, double shape, double x, double y, const core::KeyPlace &at);
    const core::Project &to(double x, double y, bool even = false);
    const core::Project &now() const { return m_now; }

private:
    const core::Project m_base;                    // тянут сетку изогнутой — изгиб уже переведён в неё
    const core::Id m_id;
    const CaptionHit m_hit;
    const core::KeyPlace m_at;
    core::Placement m_place;
    core::CueStyle m_look;
    double m_shape;
    core::Ride m_ride;
    core::Spot m_from;
    core::Project m_now;
};

}  // namespace letters
