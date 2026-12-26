#pragma once
// Вкладка «Профи», выбрана реплика: все настройки надписи по разделам. Листы TabPro и AllText; градиент — WinGrad.
#include "bindmenu.h"
#include "gradientpopup.h"
#include "looktab.h"
#include "protab.h"

class ProCue : public LookTab {
public:
    ProCue(QWidget *page, Settings &settings, QObject *parent) : LookTab(page, settings, parent, QStringLiteral("proCueOpen")) {}
    void leave();                                              // страницу забирает видео
    std::function<void(bool mesh)> onShape;                    // «Углы», «Сетка»
    std::function<void()> onFlat;                              // «Вернуть ровную»
    std::function<bool()> bent;                                // есть ли перспектива или сетка
    BindEdit onBind;
    BindBox *binding() const { return m_bind; }
    GradientPopup *gradients() const { return m_gradient; }

protected:
    void buildRight() override;
    QString shape() const override;

private:
    using Names = std::vector<std::string>;
    struct Num { double low, high; QString unit; bool curved = false; int decimals = 1; double k = 1; };      // пределы ползунка; k — во сколько раз показанное больше
    QHBoxLayout *number(QBoxLayout *v, const char *name, const std::string &key, const Num &n, const char *title, std::function<double &(core::CueStyle &)> at, const char *tip = nullptr);
    void key(QHBoxLayout *h, const QString &name, std::function<Names(const core::CueStyle &)> rows);
    void space(QHBoxLayout *h);                                // место ромба у строк без ключа
    QHBoxLayout *toggle(QBoxLayout *v, const char *name, const char *title, std::function<bool &(core::CueStyle &)> at);
    void paint(QBoxLayout *v, const char *name, const char *title, core::Paint what, std::function<std::string &(core::CueStyle &)> at);
    QBoxLayout *part(QBoxLayout *v, const QString &key_, const QString &name, std::function<QString(const core::Project &)> right);
    void letters(QBoxLayout *v);
    void outlines(QBoxLayout *v);
    void back(QBoxLayout *v);
    void spot(QBoxLayout *v);
    void motion(QBoxLayout *v);
    void effects(QBoxLayout *v);
    void stick(QBoxLayout *v);
    core::CueStyle in(const core::Project &p) const { return styleIn(p); }
    QPointer<GradientPopup> m_gradient;
    QPointer<BindBox> m_bind;
};
