#pragma once
// Вкладка «Видео и картинки», выбрана картинка: место, обводка и тень, фон и свечение, анимация, эффекты, движение.
// Строки и правила — те же, что у реплики; вид и ключи — у самой картинки
#include "pictureform.h"
#include "picturelook.h"
#include "procue.h"

class ProPicture : public ProCue {
public:
    ProPicture(QWidget *page, Settings &settings, QObject *parent) : ProCue(page, settings, parent, QStringLiteral("pictureOpen")) { m_usual = {QStringLiteral("place")}; }
    void leave();                                              // страницу забирает видео
    std::function<void()> onCut;                               // «Убрать фон» или «Вернуть фон»
    std::function<bool()> cutting;                             // фон как раз убирается
    void showPictures(const core::Project &p, const std::vector<core::Id> &clips);
    void timeMoved() override;
    std::function<void(const core::Id &)> onReplace;
    std::function<double(const core::Id &media)> shapeOf;      // ширина на высоту; 0 — ещё не известно

protected:
    core::CueStyle styleIn(const core::Project &p) const override;
    void restyle(core::Project &p, const core::Restyle &f) const override { core::restyleLook(p, m_clips, place(), f); }
    std::vector<core::Id> pictures() const override { return m_clips; }
    QString shape() const override;
    void buildRight() override;
    void head(QBoxLayout *v);
    void sections(QBoxLayout *v) override;
    core::KeyMark markOf(const core::Id &id, const std::string &row, std::int64_t at) const override;
    bool under(const core::Id &id, std::int64_t at) const override;
    void toggleKey(core::Project &p, const core::Id &id, const std::string &row, std::int64_t at) const override { core::toggleKey(p, id, rowOf(row), at); }
    void repaint(core::Project &p, core::Paint what, const core::Gradient &g) const override { core::repaintLook(p, m_clips, place(), what, g); }
    void arrange(core::Project &p, const std::vector<int> &order, const core::Outline *add) const override { core::editAsCues(p, m_clips, [&](core::Project &q, const core::Picked &all) { return core::arrangeStrokes(q, core::Level::Cue, all, order, add); }); }
    void bend(core::Project &p, int shape, bool *replaced) const override { letters::choosePictureBend(p, m_clips, place(), shape, replaced); }
    QString away() const override { return tx("pro.key.away.picture"); }

private:
    static std::string rowOf(const std::string &row);          // имя среди ключей клипа
    double unitHigh(const core::Clip &c) const;                // высота «Целиком» в единицах
    void where_(QBoxLayout *v);
    std::vector<core::Id> m_clips;
};
