#pragma once
// Надпись мышью прямо на видео: рамка, ручки, перенос, размер, поворот, ширина и высота. Глава «Субтитры», «Правка на видео».
#include "captionform.h"

namespace letters {

// Рамка надписи в точках кадра проекта: растянутая и повёрнутая; pad — поле вокруг. cx, cy — вокруг чего она крутится
core::FrameBox captionBox(const Shown &s, int width, int height, Fonts &fonts, double pad = 0);
// Side: corner — сторона: 0 верх, 1 право, 2 низ, 3 лево
// Lean — угол перспективы (corner), Pin — точка сетки (corner — её номер), Leaf — сам лист за место (u, v)
struct CaptionHit { enum What { None, Turn, Corner, Side, Body, Lean, Pin, Leaf } what = None; int corner = -1; double u = 0, v = 0; bool shape() const { return what >= Lean; } };
CaptionHit captionHit(const core::FrameBox &b, double w, double h, double x, double y, double reach, double far_, const core::FrameBox *sides = nullptr);      // sides — сама рамка, если ручки сдвинуты от края окна внутрь

// Лист потянули из одного места в другое: новые углы или сетка. unit — точек кадра в единице углов
struct FormPull { core::Spot from, to; bool even = false; };
core::CueStyle reshaped(const Form &form, const core::Frame &flat, core::CueStyle s, const CaptionHit &hit, const FormPull &w, double unit);

class CaptionDrag {
public:
    // shift — в миг нажатия: угол и сторона тянут сами буквы. picked — выбранные; взятая всегда среди них
    CaptionDrag(const core::Project &p, const core::Picked &picked, const core::Id &cue, const CaptionHit &hit, bool shift, double x, double y, std::int64_t time, std::shared_ptr<Fonts> fonts, bool record = false, const std::optional<core::Ride> &ride = {});       // record — запись ключей; ride — за маской едет водяной знак
    struct Where { double x = 0, y = 0; bool straight = false, magnet = true, even = false; };       // straight — Shift сейчас: одна ось, поворот по 15°; even — ровная перспектива
    const core::Project &to(const Where &w);
    const core::Project &by(double dx, double dy);         // стрелками: столько точек кадра
    const core::Project &now() const { return m_now; }
    std::optional<double> lineX() const { return m_lineX; }                // за что зацепилось, точки кадра
    std::optional<double> lineY() const { return m_lineY; }
    CaptionHit::What what() const { return m_hit.what; }
    bool parted() const { return m_parted; }       // стояла поверх других и получила свой вид

private:
    struct One { Shown shown; Laid laid; core::Level level; };
    core::CueStyle turned(const One &o, const core::Spot &from, const Where &w, bool grabbed);     // всё — в собственных координатах надписи
    const core::Project m_base;                    // тянут сетку изогнутой — изгиб уже переведён в неё
    const CaptionHit m_hit;
    const bool m_shift;
    double m_x, m_y;
    const core::KeyPlace m_at;
    std::shared_ptr<Fonts> m_fonts;
    int m_w, m_h;
    std::vector<One> m_all;                        // взятая — первой
    bool m_parted = false;
    core::Project m_now;
    std::optional<double> m_lineX, m_lineY;
};

// Alt + стрелки: сдвиг в единицах кадра. Правда — что-то сдвинулось
bool nudge(core::Project &p, const core::Picked &picked, const core::Id &cue, std::int64_t time, double dx, double dy, std::shared_ptr<Fonts> fonts, bool record = false);
// «Верх», «Центр», «Низ». У надписи с ключами места край прежний, а место пересчитано от него
bool putAt(core::Project &p, core::Level level, const core::Picked &cues, core::CueStyle::Edge e, const core::KeyPlace &at, Fonts &fonts);
// Двойной щелчок по стороне: размер рамки снова по тексту. Ложь — своего размера и не было
bool resetSide(core::Project &p, const core::Id &cue, bool sideways);

}  // namespace letters
