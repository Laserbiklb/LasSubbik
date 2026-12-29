#pragma once
// «Персонажи»: цвет, имя, число реплик; объединить, удалить. Не мешает работать. Лист WinChars.
#include "controls.h"
#include "dialog.h"
#include "person.h"

namespace people {
QColor edge(int color);                            // точка в меню и полоса у реплики
std::function<void(QPainter &, const QRectF &, const QColor &)> dot(int color);     // −1 — «Никто», пустой кружок
}  // namespace people

class PersonWindow : public Dialog {
public:
    explicit PersonWindow(QWidget *owner);
    void refresh(const core::Project &p);
    int rows() const { return int(m_people.size()); }
    core::Id idAt(int row) const { return row >= 0 && row < rows() ? m_people[std::size_t(row)]->id : core::Id{}; }
    int rowAt(const QPoint &p) const;              // −1 — мимо
    QRect rowRect(int row) const;
    QRect colorRect(int row) const;
    core::Id current() const { return m_current; }
    void setCurrent(const core::Id &id);
    void editName(int row);
    TextField *field() const { return m_field; }
    Button *merge() const { return m_merge; }
    Button *drop() const { return m_drop; }
    QList<MenuItem> mergeMenu();
    QList<MenuItem> colorMenu(const core::Id &id);

    std::function<void(const core::Id &)> onPick;  // выделить реплики
    std::function<void(const core::Id &, const QString &)> onName;
    std::function<void(const core::Id &, int)> onColor;
    std::function<void(QWidget *at, const QRect &where, int now, std::function<void(int)> set)> pickColor;
    std::function<void(const core::Id &from, const core::Id &into)> onMerge;
    void dropNow();                            // удалить выбранного; его реплики остаются
    std::function<void(const core::Id &)> onDrop;

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    QRect listRect() const;
    int maxScroll() const;
    void closeName(bool write);
    void open(const QList<MenuItem> &items, const QPoint &at, int otherY);
    std::vector<std::shared_ptr<const core::Person>> m_people;
    std::vector<int> m_counts;
    core::Id m_current, m_naming;
    int m_hot = -1, m_scroll = 0, m_top = 0, m_barAt = -1, m_barFrom = 0;
    Label *m_hint;
    TextField *m_field = nullptr;
    Button *m_merge, *m_drop;
};
