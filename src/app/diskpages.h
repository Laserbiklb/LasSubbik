#pragma once
// «Настройки → Модели и ускорение» и «Место на диске»: листы WinSetModels и WinSetDisk.
#include "cards.h"
#include "library.h"
#include <QScrollArea>

class ScrollPage : public QScrollArea {       // карточки, которые не помещаются, прокручиваются
public:
    explicit ScrollPage(QWidget *parent);
    CardPage *page() const { return m_page; }

protected:
    void resizeEvent(QResizeEvent *e) override { QScrollArea::resizeEvent(e); fit(); }
    void fit();
    CardPage *m_page;
};

class ModelsPage : public ScrollPage {
public:
    ModelsPage(Library &library, Tasks &tasks, const QString &adapter, QWidget *parent);
    void refresh();
    Button *button(int model) const { return m_buttons.value(model); }

private:
    QString shape() const;                    // от чего зависит вид кнопок
    void values();
    Library &m_lib;
    Tasks &m_tasks;
    QString m_adapter, m_shape;
    QHash<int, Button *> m_buttons;
    QHash<int, QPair<int, int>> m_at;         // где строка модели
};

class DiskPage : public ScrollPage {
public:
    DiskPage(Library &library, QWidget *parent);
    void refresh();
    Button *chooseButton(Library::Place p) const { return m_choose[p]; }
    Button *backButton(Library::Place p) const { return m_back[p]; }
    ComboBox *limitBox() const { return m_limit; }
    NumberField *limitField() const { return m_own; }
    QList<Button *> clearButtons() const { return m_clear; }
    Button *allButton() const { return m_all; }
    Button *fontsButton() const { return m_fonts; }
    Button *everythingButton() const { return m_everything; }

private:
    Library &m_lib;
    Button *m_choose[3], *m_back[2];          // m_back — вернуть к остальным файлам
    ComboBox *m_limit;
    NumberField *m_own;
    QList<Button *> m_clear;
    Button *m_all, *m_fonts, *m_everything;
    bool m_custom = false;
};
