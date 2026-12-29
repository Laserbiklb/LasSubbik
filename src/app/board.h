#pragma once
// Настройки справа на вкладках «Звук» и «Профи»: строки с ползунком и числом, раскрывающиеся разделы.
#include "controls.h"
#include "project.h"
#include "settings.h"
#include <QBoxLayout>
#include <QJsonArray>
#include <functional>
#include <optional>
#include <vector>

namespace board {
Button *flat(const QString &text, QWidget *parent);        // серая кнопка во всю ширину
void clear(QLayout *l);
// Шире остального в столбце на by с каждой стороны: подсветка строки выходит за её слова
void addWide(QBoxLayout *to, QWidget *w, int by, int stretch = 0);
class Rule : public QWidget {                              // черта, around — поле сверху и снизу
public:
    explicit Rule(int around) { setFixedHeight(around * 2 + 1); }

protected:
    void paintEvent(QPaintEvent *) override;
};
}  // namespace board

namespace board {
void settle(QWidget *page);      // строки сразу на местах: без этого новая панель на миг сжата
}

class Board : public QObject {
public:
    std::function<void(core::Project, const QString &title, const QString &merge)> onEdit;
    std::function<void(const core::Project &)> onLive;     // пока тянут
    std::function<void()> before;              // сейчас возьмётся проект: набранное в открытом поле — в него
    std::function<bool()> refuse;
    std::function<void(const QString &title, const QString &text)> say;
    static inline std::function<QString()> whose;          // что выделено: правки разного в один шаг отмены не сливаются

    void openSection(const QString &key, bool on);
    void refresh() { fill(); }                             // значения заново
    // Для проверок
    QWidget *right() const { return m_right; }
    template <class T> T *control(const QString &name) const { for (QWidget *x : m_right->findChildren<QWidget *>()) if (T *w = dynamic_cast<T *>(x); w && w->accessibleName() == name && w->isVisibleTo(m_right)) return w; return nullptr; }

protected:
    // key — под каким именем помнятся открытые разделы
    Board(Settings &settings, const QString &key, QWidget *right, QObject *parent) : QObject(parent), m_settings(settings), m_key(key), m_right(right) {}
    virtual void buildRight() = 0;
    void fill();                                           // значения в уже стоящие поля
    bool m_filling = false;
    int m_fillNo = 0;                                      // который раз заполняем: на это время проект не меняется
    void edit(const char *title, const std::function<void(core::Project &)> &f, const QString &merge = {});
    void live(const std::function<void(core::Project &)> &f);
    QHBoxLayout *line(QBoxLayout *v, const QString &name);
    // Ползунок и поле: число одно, вид разный. read — число из проекта, пусто — у выбранных разные
    struct Range { double min, max, step; int decimals; QString unit; std::function<double(double)> place, value; bool plus = false; std::optional<double> usual{}; };      // place — доля 0…1; plus — «+12»
    QHBoxLayout *amount(QBoxLayout *v, const QString &name, const Range &r, const char *title, std::function<std::optional<double>(const core::Project &)> read, std::function<void(core::Project &, double)> write, int wide = 58, const QString &tip = {});
    QBoxLayout *section(QBoxLayout *v, const QString &key, const QString &name, std::function<QString(const core::Project &)> right);     // пусто — закрыт

    QJsonArray opened() const { return m_settings.value(m_key).isArray() ? m_settings.value(m_key).toArray() : m_usual; }
    QJsonArray m_usual;                                    // какие разделы открыты, пока человек ничего не открывал

    Settings &m_settings;
    const QString m_key;
    core::Project m_project;
    QWidget *m_right, *m_body = nullptr;
    std::vector<std::function<void()>> m_fill;

private:
    class Section;
};
