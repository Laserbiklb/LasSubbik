#pragma once
// «Собрать проект» и «Не нашлись файлы проекта»: листы WinCollect и WinMissing.
#include "dialog.h"
#include "filetools.h"

class CollectWindow : public Dialog {
public:
    CollectWindow(QWidget *owner, const QString &to);
    void setPlan(const core::PackPlan &plan);      // посчитано: до этого вместо размеров «…»
    void open();
    QString to() const { return m_to->text(); }
    Button *goButton() const { return m_go; }
    Button *browseButton() const { return m_browse; }
    QStringList rows() const;                      // «Видео 2 — 1,8 ГБ»
    QString totalText() const { return m_total->text(); }
    std::function<QString(const QString &now)> pick;       // «Обзор»
    std::function<void(const QString &to)> onGo;

protected:
    void paintEvent(QPaintEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    struct Row { QString icon, name; int count; QString size; };
    void arrange();
    QList<Row> m_rows;
    Label *m_text, *m_total, *m_lost;
    TextField *m_to;
    Button *m_browse, *m_cancel, *m_go;
    int m_list = 0, m_field = 0;                   // где список и строка «Куда»
};

class MissingWindow : public Dialog {
public:
    struct Row { QString path; int type = 0; QString found; };
    // opening — при открытии проекта: «Открыть без них», иначе «Готово»
    MissingWindow(QWidget *owner, QList<Row> rows, bool opening);
    void open();
    void setFound(const QString &path, const QString &now);
    void setBusy(bool on);                         // идёт поиск
    const QList<Row> &rows() const { return m_rows; }
    Button *pointButton(int row) const;            // «Указать…»
    Button *restButton() const { return m_rest; }
    Button *searchButton() const { return m_search; }
    std::function<void(int row)> onPoint;
    std::function<void()> onSearch;

protected:
    void paintEvent(QPaintEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    void arrange();
    QRect listRect() const;
    QList<Row> m_rows;
    QList<Button *> m_points;
    Label *m_text;
    Button *m_rest, *m_search;
    int m_scroll = 0;
    bool m_opening;
};
