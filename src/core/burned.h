#pragma once
// Поиск вшитых субтитров: какая надпись на соседних кадрах та же самая, где у неё первый и последний кадр, куда она едет.
// Кадры здесь — номера кадров таймлайна. Глава «Автосубтитры и перевод», «Чтение с кадра, точнее».
#include "frametext.h"
#include "mask.h"
#include <functional>
#include <map>

namespace core {

double alike(std::string_view a, std::string_view b);      // 0…1, без регистра: 2 × совпавшие буквы / все буквы (Ратклифф — Обершелп)

struct SeenText { std::string text; Part box; };
struct BurnedAt { std::int64_t frame = 0; Part box; };
// Надпись, пока её ищут: все прочтения и места на просмотренных кадрах
struct Burning { std::vector<std::string> texts; std::vector<BurnedAt> track; Part box; };
class BurnedSearch {
public:
    void see(std::int64_t frame, const std::vector<SeenText> &now);
    int count() const { return int(m_open.size() + m_gone.size()); }
    // Короче 350 мс (с учётом шага step) — не субтитр. По порядку начала
    std::vector<Burning> done(double fps, std::int64_t step) const;

private:
    std::vector<Burning> m_open, m_gone;
};

struct Burned {
    std::int64_t from = 0, to = 0;                 // кадры: первый и тот, где надписи уже нет
    std::string text;                              // как прочитано чаще всего
    Part box;                                      // где побывала
    std::vector<BurnedAt> keys;                      // едет — место на каждом кадре; стоит — пусто
};
// lines — рамки строк рядом с этим местом на этом кадре; margin — насколько шире искать
using LinesNear = std::function<std::vector<Part>(std::int64_t frame, const Part &where)>;
Part searchField(const Part &box, double margin);
std::optional<Part> sameNear(const std::vector<Part> &lines, const Part &box);         // строки той же высоты — одной рамкой
// all — всё найденное, which — какая надпись; begin и end — что искали. Рядом с краем на том же месте другая надпись —
// чей это кадр, решает текст (texts): рамки у соседних субтитров бывают одинаковые
using TextsNear = std::function<std::vector<SeenText>(std::int64_t frame, const Part &where)>;
Burned refined(const std::vector<Burning> &all, std::size_t which, std::int64_t begin, std::int64_t end, std::int64_t step, const LinesNear &lines, const TextsNear &texts);

// Где искать на таймлайне: что закрыто и невидимо, туда не входит. Без масок, надписей, картинок и эффектов
Project burnedStage(const Project &p, int width);
struct BurnedSpan { std::int64_t from = 0, to = 0; bool operator==(const BurnedSpan &) const = default; };
std::vector<BurnedSpan> burnedWhere(const Project &p);        // кадры с видео, внутри I–O
bool sameUnder(const Project &was, const Project &now, std::int64_t time);           // верхнее видео в этот миг то же и стоит так же

struct BurnedLook { MaskWay way = MaskWay::Blur; double strength = 40; std::string color = "#000000"; bool cues = true; };
struct PlacedBurned { Project project; int count = 0; };
PlacedBurned placeBurned(const Project &p, const std::vector<Burned> &all, const BurnedLook &l, const Names &names = {});

}  // namespace core
