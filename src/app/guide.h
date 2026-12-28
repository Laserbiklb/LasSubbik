#pragma once
// Гайд: главы с картинкой, шагами и «Попробовать». Листы WinGuide и WinGuideTry, глава «Уточнения», «Гайд внутри программы».
// Тексты — res/guide/guide.txt, картинки снимает с самой программы tests/guide_window_tests.cpp.
#include "dialog.h"

struct GuideChapter {
    QString title, about;
    QStringList steps;
    QString note;                              // «Важно»
    QString tab;                               // subs, clean, decor, sound; any — на какой угодно
    QStringList targets;                       // имя кнопки; нет первой — следующая
    QString head, text;                        // подсказка у неё
    bool film = false;                         // без видео не попробовать
};
// key — нынешняя клавиша команды; не назначена — скобок с ней нет
QList<GuideChapter> guideChapters(const std::function<QString(const QString &)> &key);

class GuideWindow : public Dialog {
public:
    static constexpr int kWide = 880, kTall = 680;
    GuideWindow(QWidget *owner, QList<GuideChapter> chapters, bool first);
    void choose(int i);                        // глава от нуля
    int chapter() const { return m_at; }
    int count() const { return int(m_chapters.size()); }
    const GuideChapter &now() const { return m_chapters[m_at]; }
    std::function<void(int)> onTry, onChapter;
    std::function<void(bool)> onFirst;         // «Открывать главу при первом заходе на вкладку»
    TextField *find() const { return m_find; }
    Button *tryButton() const { return m_try; }
    Button *backButton() const { return m_back; }
    Button *nextButton() const { return m_next; }
    CheckBox *firstBox() const { return m_first; }
    QList<Control *> rows() const { return m_rows; }

protected:
    void paintEvent(QPaintEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    void filter(const QString &s);
    void step(int by);
    const QList<GuideChapter> m_chapters;
    int m_at = 0;
    QList<Control *> m_rows;
    TextField *m_find;
    Label *m_none;
    QWidget *m_page;
    class QScrollArea *m_scroll;
    Button *m_try, *m_back, *m_next;
    CheckBox *m_first;
};

// «Попробовать»: всё темнеет, кнопка остаётся светлой, рядом подсказка. Щелчок по ней работает как обычно
class GuideLight : public QWidget {
public:
    GuideLight(QWidget *owner, QWidget *target, const QString &head, const QString &text);
    ~GuideLight() override;
    void open();
    QRect hole() const { return m_hole; }      // в координатах окна программы
    QRect card() const { return m_card; }
    Button *backButton() const { return m_back; }
    std::function<void()> onBack;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void place();
    QWidget *m_owner;
    QPointer<QWidget> m_target;
    Label *m_head, *m_text;
    Button *m_back;
    QRect m_hole, m_card;
};
// Видимая кнопка, поле или список с этим именем в окне программы и в оторванных панелях
QWidget *guideTarget(QWidget *window, const QStringList &names);
