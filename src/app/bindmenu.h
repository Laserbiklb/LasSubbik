#pragma once
// «Привязать к маске»: пункт в меню правой кнопки, список масок и строки в панели. Листы StLists, AllText, AllMask.
#include "controls.h"
#include "lead.h"
#include "popup.h"
#include <optional>

// Правка привязки: шаг отмены, что меняется, что написать внизу
using BindEdit = std::function<void(const char *title, const std::function<void(core::Project &)> &f, const char *said)>;

QString leadName(const core::Project &p, const core::Id &mask);                // «Размытие, 00:29»
QString riderName(const core::Project &p, const core::Id &id);                 // первые слова реплики, имя файла, рисунка, маски
QString riderIcon(const core::Project &p, const core::Id &id);
bool rideable(const core::Project &p, const core::Id &id);                     // привязывается и не заперт
// Маски для списка: ближайшие к курсору времени и та, что выбрана сейчас. now — за кем едет; пусто — у выбранных разное
constexpr int kLeadsShown = 14;
QList<MenuItem> leadItems(const core::Project &p, const std::vector<core::Id> &ids, std::int64_t time, const core::Id &now, std::function<void(const core::Id &)> pick);
MenuItem bindItem(const core::Project &p, const std::vector<core::Id> &picked, std::int64_t time, const BindEdit &edit);
void follow(const BindEdit &edit, const std::vector<core::Id> &ids, const core::Id &mask, std::int64_t time);      // пусто — отцепить

// «К маске», «Что повторять за маской», «Дрожание», «Отцепить»
class BindBox : public QWidget {
public:
    explicit BindBox(QWidget *parent = nullptr);
    void show(const core::Project &p, std::vector<core::Id> ids, std::int64_t time);
    BindEdit onEdit;
    std::function<std::int64_t()> live;                        // где курсор сейчас: цепляется на этом кадре
    ComboBox *mask() const { return m_mask; }
    ComboBox *calm() const { return m_calm; }
    CheckBox *part(int i) const { return m_parts[i]; }         // место, поворот, размер, перспектива
    bool full() const { return !m_more->isHidden(); }          // привязано: видны все строки

private:
    core::Project m_project;
    std::vector<core::Id> m_ids;
    std::int64_t m_time = 0;
    std::int64_t time() const { return live ? live() : m_time; }
    ComboBox *m_mask, *m_calm;
    CheckBox *m_parts[4];
    QWidget *m_more;
};

// «Прицеплено к маске»: значок и имя; их может быть сколько угодно, рисуются только видимые
class RiderList : public QWidget {
public:
    static constexpr int kRow = 27;
    explicit RiderList(QWidget *parent = nullptr);
    void show(const core::Project &p, std::vector<core::Id> ids);
    const std::vector<core::Id> &ids() const { return m_ids; }
    std::function<void(const core::Id &)> onPick;
    std::function<void(const core::Id &)> onFree;              // крестик справа: отцепить
    QRect cross(int row) const { return {width() - 26, row * kRow + (kRow - 22) / 2, 22, 22}; }
    QSize sizeHint() const override { return {200, int(m_ids.size()) * kRow}; }

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override { m_hot = -1; m_crossHot = false; update(); }

private:
    int at(const QPoint &p) const { const int i = p.y() < 0 ? -1 : p.y() / kRow; return i < int(m_ids.size()) ? i : -1; }
    core::Project m_project;
    std::vector<core::Id> m_ids;
    int m_hot = -1;
    bool m_crossHot = false;
};
