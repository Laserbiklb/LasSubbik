#pragma once
// Правая панель «Субтитров»: чей вид меняется, стиль, шрифт, размер, обводка, тень, фон, место. Лист TabSubs.
#include "animpopup.h"
#include "board.h"
#include "cuekeys.h"
#include "letterlook.h"
#include "stack.h"
#include <QPointer>
#include <map>

class FontShop;

class LookTab : public Board {
public:
    // key — под каким именем помнятся открытые разделы
    LookTab(QWidget *page, Settings &settings, QObject *parent, const QString &key = QStringLiteral("lookSections"));
    // Проект или выбор изменились; current — та реплика, по которой щёлкнули последней
    void show(const core::Project &p, const core::Picked &picked, const core::Id &current);
    core::Level level() const { return m_level; }
    const core::Picked &picked() const { return m_picked; }
    void setLevel(core::Level l);
    core::CueStyle style() const {                             // что показывают поля; пока панель заполняется, считается один раз
        if (!m_filling) return styleIn(m_project);
        if (m_styleNo != m_fillNo) { m_styleNow = styleIn(m_project); m_styleNo = m_fillNo; }
        return m_styleNow;
    }
    QString styleName() const;
    QList<core::Level> scopes() const;
    void pickStyle(int i);                                     // номер в списке стилей: сначала чей вид, потом сохранённые
    QList<MenuItem> menu();                                    // «…» справа от списка стилей
    void put(const core::CueStyle &s);
    // Правят текст, и в нём выделены буквы: панель та же, но меняет только их; чего буквам не бывает — серое
    std::function<class CueField *()> field;                   // открытое поле правки; пусто — не правят
    std::function<bool()> placed;                              // правят прямо в надписи: и выделенное целиком — буквы
    std::function<core::Id()> typed;                           // чей текст в поле
    void lettersChanged();
    bool lettersOn() const { return m_lettersOn; }
    virtual void timeMoved();                                          // курсор времени: у надписи с ключами другие числа
    AnimPopup *anims() const { return m_anims; }
    mutable core::CueStyle m_styleNow;
    mutable int m_styleNo = -1;
    void resize(core::CueStyle &s, double size) const;         // рамка растёт вместе с буквами; размер в ключах — рамка одна на всю реплику и стоит
    std::function<QRect()> shownAt;                            // где на экране выбранная надпись; пусто — не видна
    core::Id current() const { return m_current; }
    core::Project withFont(const QString &name) const;         // проект, каким он станет с этим шрифтом
    bool setFont(const QString &name, bool recent = true);     // шаг отмены; ложь — сейчас нельзя
    QList<MenuItem> fontMenu();                                // недавние и «Все шрифты…»; пусто — недавних нет
    FontShop *fonts = nullptr;
    std::function<void()> onFontMenu;                          // открылось меню недавних: пауза
    std::function<void()> onFonts;                             // окно «Шрифты»
    std::function<void(const core::Id &cue)> onOriginal;       // «Изменить только английский»
    std::function<core::KeyPlace()> where;                     // курсор времени и запись ключей
    std::function<void(const core::Project &, const letters::Demo &)> onDemo;  // сыграть анимации на видео, время стоит
    std::function<void()> onDemoEnd;
    std::function<void(const QString &)> onHint;
    std::function<void(std::function<void(const QString &)>)> askName;         // «Сохранить стиль…»
    std::function<void()> onNewStyle;                          // сменился стиль для новых проектов

    // Свои стили — в настройках программы
    static std::vector<core::NamedStyle> own(const Settings &s);
    static core::Json forNew(const Settings &s);               // общий вид нового проекта; пусто — исходный

protected:
    void buildRight() override;
    virtual void adorn(QBoxLayout *) {}                        // «Оформление букв»: обводки, тень, фон и остальное
    virtual void stick(QBoxLayout *) {}                        // «Ехать за маской» под местом и анимацией
    virtual void more(QBoxLayout *) {}                         // разделы под главным: свёрнуты
    virtual void diamond(QHBoxLayout *, const QString &, const std::vector<std::string> &) {}       // точка движения у главных строк
    virtual QString shape() const;                             // от чего зависит состав панели
    void onlyLetters(QBoxLayout *v);                           // «Меняются выделенные буквы» и «Убрать оформление»
    void wholeOnly(QLayout *l);                                // буквам этого не бывает: пока они выделены — серое
    void words(QBoxLayout *v);                                 // черта и маркер
    void relook(const char *title, const std::function<void(core::WordLook &)> &f, const QString &merge = {});
    core::CueStyle lineStyle(const core::Project &p, const core::Id &cue) const;          // вид реплики, поверх которого — буквы
    bool onLetters(core::Project &p, const std::function<void(core::Project &, const core::Id &, std::size_t, std::size_t)> &f) const;      // f — над выделенным, набранное уже в проекте
    void whose(QBoxLayout *v);                                 // шапка: текст надписи и чей вид меняется
    void settle();                                             // готовую панель — на страницу
    void pickFont(ComboBox *box);
    bool closed() const { return m_shut || (m_all && m_picked.empty() && m_level != core::Level::All); }      // выбранное заперто
    virtual core::CueStyle styleIn(const core::Project &p) const;
    virtual void restyle(core::Project &p, const core::Restyle &f) const;
    std::vector<core::Id> along() const { return m_level == core::Level::Cue ? m_along : std::vector<core::Id>(); }      // картинки, выбранные вместе с надписями: вид персонажа и общий их не касаются
    virtual std::vector<core::Id> pictures() const { return {}; }              // правится вид картинок, а не реплик
    core::KeyPlace place() const { return where ? where() : core::KeyPlace{}; }
    void motionLine(QBoxLayout *v);
    void openAnims(ComboBox *box, core::AnimPart part = core::AnimPart::In);
    void set(const char *title, const core::Restyle &f, const QString &merge = {});
    void color(QHBoxLayout *h, const char *name, const char *title, std::function<std::string &(core::CueStyle &)> at);
    QString whose_() const;
    void keep(const std::vector<core::NamedStyle> &all);
    std::shared_ptr<const core::Person> person(bool *all = nullptr) const;     // чей персонаж показать; all — все выбранные его
    QWidget *m_page;
    core::Picked m_picked;                                     // незапертые
    core::Id m_current;
    std::vector<core::Id> m_along;
    core::Level m_level = core::Level::All;
    bool m_shut = false;                                       // менять нечего: не выбрано или заперто
    core::Level scopeOf(const core::Project &p) const;
    QString m_shape;
    mutable std::optional<bool> m_moving;                      // есть ли у выбранных точки движения; пусто — ещё не смотрели
    int m_all = 0;                                             // выбрано всего

    bool translated() const;
    bool m_lettersOn = false;                                  // меняются только выделенные буквы

private:
    std::map<QString, core::CueStyle> m_before;
    bool m_lettersSome = false, m_lettersPart = false;
    QPointer<AnimPopup> m_anims;
};
