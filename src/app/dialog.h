#pragma once
// Окошки поверх программы: вопросы, «История», «Настройки». Вид — с листов WinAskSave и WinSmall.
// Это отдельные окна: просмотр рисует движок, обычный виджет над ним не виден.
#include "controls.h"
#include <QPointer>
#include <functional>

class Dialog : public QWidget {
    Q_OBJECT
public:
    static constexpr int kMargin = 80;        // поле вокруг под тень
    static constexpr int kHeader = 46;
    void setSide(int px) { m_side = px; setBodyWidth(body().width()); }        // поля слева и справа: обычно 20
    Dialog(QWidget *owner, const QString &title, int width);
    QRect body() const { return rect().adjusted(kMargin, kMargin, -kMargin, -kMargin); }
    void setBodyWidth(int w);
    Button *addHeaderButton(const QString &icon, const QString &name);  // левее крестика
    void setBodyHeight(int h) { resize(width(), h + 2 * kMargin); }
    // Место левого верхнего угла внутри окна программы
    void setVisible(bool on) override;
    void openAt(const QPoint &inOwner, bool dark, bool modal);
    Button *closeButton() const { return m_close; }
    QString title() const { return m_title->text(); }

signals:
    void closed();

protected:
    bool grabbed() const { return m_dragging; }
    void paintEvent(QPaintEvent *) override;
    void closeEvent(QCloseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;

private:
    Label *m_title;
    Button *m_close, *m_extra = nullptr;
    QPixmap m_shadow;
    QPointer<QWidget> m_dark;
    QPoint m_grab;
    int m_side = 20;
    bool m_dragging = false;
};

// Вопрос: кнопки справа, последняя — синяя, её нажимает Enter. Esc и крестик — ответ «closed».
class Question : public Dialog {
public:
    struct Answer { QString text; std::function<void(bool checked)> run; };  // без run — «Отмена»
    // Ошибка (лист WinError): «Подробнее» с исходным текстом и кнопка слева; от неё окошко не закрывается
    struct Extra { QString details; Answer left; };
    Question(QWidget *owner, const QString &title, const QString &text, const QList<Answer> &answers, const QString &check = {}, const Extra &extra = {});
    void ask();                               // показать посередине окна программы, остальное затемнить
    bool checked() const { return m_check && m_check->isChecked(); }
    QList<Button *> buttons() const { return m_buttons; }
    Button *leftButton() const { return m_leftButton; }
    Button *moreButton() const { return m_more; }
    Button *copyButton() const { return m_copy; }
    CheckBox *check() const { return m_check; }
    QString text() const { return m_text->text(); }
    std::function<void()> onCancel;

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void paintEvent(QPaintEvent *e) override;

private:
    void answer(int i);
    void arrange();
    Label *m_text;
    CheckBox *m_check = nullptr;
    Button *m_more = nullptr, *m_copy = nullptr, *m_leftButton = nullptr;
    Label *m_details = nullptr;
    QList<Button *> m_buttons;
    QList<Answer> m_answers;
};
