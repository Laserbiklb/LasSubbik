#pragma once
// «Перед рендером»: чего не хватает ролику, всё сразу. Лист WinBefore.
#include "dialog.h"

class BeforeWindow : public Dialog {
public:
    struct Row { QString icon, title, text; bool find = false; };      // find — кнопка «Найти файлы…»
    BeforeWindow(QWidget *owner, const QList<Row> &rows);
    void ask();
    const QList<Row> &rows() const { return m_rows; }
    Button *goButton() const { return m_go; }
    Button *cancelButton() const { return m_cancel; }
    Button *findButton() const { return m_find; }
    std::function<void()> onGo, onFind;

protected:
    void paintEvent(QPaintEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    QList<Row> m_rows;
    QList<QRect> m_places;
    Button *m_go, *m_cancel, *m_find = nullptr;
};
