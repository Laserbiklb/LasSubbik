#pragma once
// Панель реплики на вкладке «Субтитры»: наверху главное (looktab.h), под ним остальное свёрнутыми разделами.
// Градиент — лист WinGrad.
#include "bindmenu.h"
#include "pictureform.h"
#include "gradientpopup.h"
#include "looktab.h"
#include "protab.h"

class ProCue : public LookTab {
public:
    ProCue(QWidget *page, Settings &settings, QObject *parent, const QString &key) : LookTab(page, settings, parent, key) {}
    ProCue(QWidget *page, Settings &settings, QObject *parent) : LookTab(page, settings, parent, QStringLiteral("cueOpen")) {}
    std::function<void(bool mesh)> onShape;                    // «Углы», «Сетка»
    std::function<void()> onFlat;                              // «Вернуть ровную»
    std::function<int()> pulling;                              // что тянут на видео: 1 — углы, 2 — сетку
    std::function<bool()> bent;                                // есть ли перспектива или сетка
    BindEdit onBind;
    BindBox *binding() const { return m_bind; }
    GradientPopup *gradients() const { return m_gradient; }

protected:
    using Names = std::vector<std::string>;
    void more(QBoxLayout *v) override;
    void diamond(QHBoxLayout *h, const QString &name, const Names &rows) override { key(h, name, [rows](const core::CueStyle &) { return rows; }); }
    virtual bool joined() const { return true; }               // главное уже есть наверху панели — в разделах не повторяется
    bool points() const;                                       // раздел «Движение по точкам» открыт или точки есть: у чисел видны ромбы
    void words(QBoxLayout *v, const char *name);               // подзаголовок внутри раздела
    void moving(QBoxLayout *v);
    QString shape() const override;
    virtual void sections(QBoxLayout *v);
    // Ключи и градиент: у картинки — свои
    virtual core::KeyMark markOf(const core::Id &id, const std::string &row, std::int64_t at) const;
    virtual bool under(const core::Id &id, std::int64_t at) const;      // курсор на ней
    virtual void toggleKey(core::Project &p, const core::Id &id, const std::string &row, std::int64_t at) const { core::toggleKey(p, id, row, at); }
    virtual void repaint(core::Project &p, core::Paint what, const core::Gradient &g) const {
        core::repaint(p, m_level, m_picked, place(), what, g);
        if (what != core::Paint::Letters && !along().empty()) core::repaintLook(p, along(), place(), what, g);
    }
    virtual void bend(core::Project &p, int shape, bool *replaced) const {
        letters::chooseBend(p, m_level, m_picked, place(), shape, replaced);
        bool also = false;
        if (!along().empty()) letters::choosePictureBend(p, along(), place(), shape, &also);
        if (replaced) *replaced = *replaced || also;
    }
    virtual QString away() const { return tx("pro.key.away.cue"); }

    struct Num { double low, high; QString unit; bool curved = false; int decimals = 1; double k = 1; bool dial = false; };      // пределы ползунка; k — во сколько раз показанное больше
    QHBoxLayout *number(QBoxLayout *v, const char *name, const std::string &key, const Num &n, const char *title, std::function<double &(core::CueStyle &)> at, const char *tip = nullptr);
    void key(QHBoxLayout *h, const QString &name, std::function<Names(const core::CueStyle &)> rows);
    void space(QHBoxLayout *h);                                // место ромба у строк без ключа
    // Угол, как в Photoshop: 90° — свет сверху, −90° — снизу
    QHBoxLayout *angle(QBoxLayout *v, const char *name, const std::string &key, const char *title, std::function<double &(core::CueStyle &)> at, const char *tip) { Num n{-180, 180, QStringLiteral("°")}; n.dial = true; return number(v, name, key, n, title, std::move(at), tip); }
    void fade(QBoxLayout *v, const char *title, std::function<std::string &(core::CueStyle &)> at);         // непрозрачность — у самого цвета
    void choice(QBoxLayout *v, const char *name, const std::string &key, const char *title, const QStringList &all, std::function<int(const core::CueStyle &)> get, std::function<void(core::CueStyle &, int)> set);
    QHBoxLayout *toggle(QBoxLayout *v, const char *name, const char *title, std::function<bool &(core::CueStyle &)> at);
    void paint(QBoxLayout *v, const char *name, const char *title, core::Paint what, std::function<std::string &(core::CueStyle &)> at);
    QBoxLayout *part(QBoxLayout *v, const QString &key_, const QString &name, std::function<QString(const core::Project &)> right);
    void letters(QBoxLayout *v);
    void outlines(QBoxLayout *v);
    void back(QBoxLayout *v);
    void spot(QBoxLayout *v);
    void shaped(QBoxLayout *v);                                // изгиб, углы и сетка
    void motion(QBoxLayout *v);
    void effects(QBoxLayout *v);
    void stick(QBoxLayout *v);
    core::CueStyle in(const core::Project &p) const { return styleIn(p); }

private:
    QPointer<GradientPopup> m_gradient;
    QPointer<BindBox> m_bind;
};
