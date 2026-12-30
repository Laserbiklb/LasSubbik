#pragma once
#include <optional>
// Раскрытая строка правки в списке реплик: текст, английский, начало и конец; оформление букв — в панели справа (looktab.h).
#include "checker.h"
#include "controls.h"
#include "project.h"
#include "richtext.h"
#include "popup.h"
#include "sequence.h"
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QTextEdit>
#include <QTextLayout>

QTextLayout::FormatRange wavy(const std::string &text, const core::Slip &s);         // волнистая черта под ошибкой

// Поле с оформлением слов. Буквы — как видны, «<» остаётся буквой
class CueField : public QTextEdit {
public:
    explicit CueField(QWidget *parent);
    void setRich(const core::RichText &t);
    core::RichText rich() const;                               // края обрезаны
    enum Mark { Bold, Italic, Under, Strike };
    bool marked(Mark m) const;                                 // всё выделенное, без выделения — буква перед курсором
    void toggle(Mark m);
    void setSize(int percent);                                 // 100 — как у строки
    void joinNext() { m_join = true; }                         // следующая правка — продолжение прежней: одна отмена на весь подбор цвета
    void setColor(const QString &color);                       // пусто — как у строки
    void setBack(const QString &color);                        // пусто — без маркера
    void setFace(const QString &face);                         // пусто — как у строки
    void plain();                                              // убрать оформление у выделенного, без выделения — у всей реплики
    core::WordLook look() const;                               // под курсором
    int wantedHeight() const;                                  // от одной до пяти строк
    std::function<void()> onEnter, onEscape;
    std::function<void(bool back)> onTab;
    void setSpelling(TextCheck *t);                            // подчёркивать ошибки и предлагать замены
    std::function<void(const QString &)> onRemember;           // «Это не ошибка — запомнить слово»
    std::function<void(std::size_t byte)> onSplit;             // «Разделить здесь»: место в тексте реплики
    std::size_t byteAt(int position) const;                    // место в поле — в байтах того, что запишется
    int positionAt(std::size_t byte) const;                    // и обратно
    std::string tail() const;                                  // пробелы и переносы в конце: не записываются, но курсор их проходит
    void openMenu(const QPoint &global, int at);               // at < 0 — с клавиатуры
    void follow(const core::RichText &t);                      // реплику изменили со стороны: выделение остаётся
    const std::vector<core::Slip> &slips() const { return m_slips; }
    QList<MenuItem> mending(int at);                           // пункты об ошибке в этом месте; пусто — ошибки нет

protected:
    void initViewport();
    void paintEvent(QPaintEvent *e) override;                  // выделенное — своими цветами, а не белым
    void keyPressEvent(QKeyEvent *e) override;
    bool canInsertFromMimeData(const QMimeData *m) const override;
    void insertFromMimeData(const QMimeData *m) override;
    void contextMenuEvent(QContextMenuEvent *e) override;

private:
    void apply(const std::function<void(core::WordLook &)> &f, bool all = false);
    void askSlips();
    void showSlips();
    QPointer<TextCheck> m_spelling;
    std::string m_text;                                        // для какого текста ошибки
    std::vector<core::Slip> m_slips;
    bool m_join = false;
    bool m_typing = false;                                     // слово у курсора ещё не дописано
    QTimer m_pause;
};

class CueEditor : public QWidget {
public:
    CueEditor(const core::Cue &c, const core::Grid &grid, bool frames, bool original, QWidget *parent, bool video = false);     // video — на видео: без времени и персонажа
    core::Id id() const { return m_id; }
    void writeTimes();
    bool timesTouched() const;                             // время набрали, но не записали, и его можно разобрать
    void beginTime() { m_time[0]->setFocus(); m_time[0]->selectAll(); }
    void begin();                                              // фокус в поле, всё выделено
    void beginOriginal();                                      // только английский: перевод виден строкой, времени и имени нет
    bool only() const { return m_only; }
    void showOriginal();
    TextField *under() const { return m_under; }               // английский под переводом; пусто — его тут не показывают
    void originalWritten() { if (m_under) m_under->setModified(false); }
    std::optional<QString> newOriginal() const;                // поправленный; не трогали — пусто
    // Время или текст изменились со стороны; открытое поле не трогается
    void setTimes(const core::Cue &c);
    void setWho(const QString &name, int color);               // пусто — имени нет
    Button *whoButton() const { return m_who; }
    std::function<QList<MenuItem>()> who;
    std::function<void()> onLetters;                           // выделили другие буквы или сменилось их оформление: панель справа — о них
    core::RichText text() const { return m_field->rich(); }
    int wantedHeight() const;
    CueField *field() const { return m_field; }
    TextField *start() const { return m_time[0]; }
    TextField *end() const { return m_time[1]; }

    std::function<void()> onLive;                              // текст или оформление меняются прямо сейчас
    std::function<void()> onResize;                            // текст стал выше или ниже
    std::function<void(int step)> onDone;                      // записать и закрыть: 0 — остаться на строке, 1 — к следующей
    std::function<void()> onCancel;
    std::function<QString(std::int64_t start, std::int64_t end)> onTime;       // записать время; непусто — почему нельзя
    std::function<void(const QString &)> onBad;                // почему время не записано — словами в строку внизу
    std::function<void()> onText;                              // ушли в поле времени: записать текст, строка остаётся

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *e) override { e->accept(); }         // щелчок между кнопками — не щелчок по списку
    void mouseDoubleClickEvent(QMouseEvent *e) override { e->accept(); }
    void contextMenuEvent(QContextMenuEvent *e) override { e->accept(); }
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    int side() const { return m_video ? 4 : kSide; }           // поле вокруг: на видео и таймлайне — поуже
    static constexpr int kSide = 8;

    QString shown(std::int64_t t) const;
    const core::Id m_id;
    const core::Grid m_grid;
    const bool m_frames, m_video;
    QString m_original;                                        // на видео и таймлайне — строкой, без правки
    TextField *m_under = nullptr;
    bool m_only = false;
    std::int64_t m_start, m_end;
    CueField *m_field;
    Button *m_who;
    QString m_name;
    int m_tint = -1;
    TextField *m_time[2]{};
};
