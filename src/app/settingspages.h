#pragma once
// Разделы «Настроек»: «Общее», «Звук», «Перевод и автосубтитры», «Промты для чатов», «Словарь проверки».
// Листы WinSet, WinSetEnd, WinSetSound, WinSetTranslate, WinSetPrompts, WinSetWords.
#include "audiodevices.h"
#include "commands.h"
#include "diskpages.h"
#include "messages.h"
#include "options.h"
#include <QAbstractScrollArea>
#include <QPointer>
#include <QSet>
#include <QTextEdit>

class Question;

// Что нужно разделам от программы
struct SettingsLinks {
    Settings &settings;
    Commands &commands;
    KeyFilter &keys;
    std::function<void()> tryNotify;          // пробное уведомление
    std::function<void(core::MessageKind, const QString &title, const QString &text)> tell;
    std::function<void(const QString &url)> openUrl;
};

class GeneralPage : public ScrollPage {
public:
    GeneralPage(const SettingsLinks &l, QWidget *parent);
    void refresh();
    Switch *silent() const { return m_silent; }
    ComboBox *autosave() const { return m_auto; }
    Switch *gaps() const { return m_gaps; }
    Switch *touchpad() const { return m_touchpad; }
    Switch *notify() const { return m_notify; }
    Button *tryButton() const { return m_try; }
    ComboBox *steps() const { return m_steps; }
    ComboBox *spot() const { return m_spot; }
    Segmented *time() const { return m_time; }
    Segmented *playMode() const { return m_play; }
    Button *saveButton() const { return m_save; }
    Button *loadButton() const { return m_load; }
    Button *oldButton() const { return m_old; }
    std::function<void()> onOld;
    Button *resetButton() const { return m_reset; }
    Question *question() const { return m_question; }
    std::function<void()> onSave, onLoad;

private:
    SettingsLinks m_l;
    Switch *m_silent, *m_notify, *m_touchpad, *m_gaps, *m_start, *m_motion;
    ComboBox *m_auto, *m_steps, *m_spot;
    Segmented *m_time, *m_play;
    Button *m_try, *m_save, *m_old, *m_load, *m_reset;
    QPointer<Question> m_question;
};

class SoundPage : public ScrollPage {
public:
    SoundPage(const SettingsLinks &l, QWidget *parent);
    void refresh();
    ComboBox *box(AudioDevices::Kind k) const { return m_box[k]; }
    Switch *loud() const { return m_loud; }
    AudioDevices &devices() { return m_devices; }

private:
    SettingsLinks m_l;
    AudioDevices m_devices{this};
    ComboBox *m_box[2];
    Switch *m_loud;
};

// Поле ключа: точками, пока в него не печатают. Записывается, когда поле теряет фокус
class KeyField : public TextField {
public:
    KeyField(const QString &name, const QString &service, const SettingsLinks &l, QWidget *parent);
    void refresh();
    void commit();

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;
    void hideEvent(QHideEvent *e) override { commit(); TextField::hideEvent(e); }

private:
    SettingsLinks m_l;
    QString m_service;
    bool m_edited = false;
};

class TranslatePage : public ScrollPage {
public:
    TranslatePage(const SettingsLinks &l, QWidget *parent);
    ~TranslatePage() override;
    void refresh();
    KeyField *field(int i) const { return m_field[i]; }  // Groq, AssemblyAI, DeepL
    ComboBox *asr() const { return m_asr; }
    ComboBox *offline() const { return m_offline; }
    Segmented *words() const { return m_words; }
    Button *where(int i) const { return m_where[i]; }

private:
    SettingsLinks m_l;
    KeyField *m_field[3];
    ComboBox *m_asr, *m_offline;
    Segmented *m_words;
    Button *m_where[3];
};

// Поле на несколько строк с высотой строки 1,55, как на листе
class PromptField : public QTextEdit {
public:
    PromptField(const QString &name, QWidget *parent);
    void setText(const QString &t);
    void setLine(qreal h) { m_line = h; }     // высота строки; действует со следующего setText
    static constexpr int kMax = 20000;

protected:
    void insertFromMimeData(const QMimeData *m) override;
    void focusInEvent(QFocusEvent *e) override { QTextEdit::focusInEvent(e); parentWidget()->update(); }
    void focusOutEvent(QFocusEvent *e) override { QTextEdit::focusOutEvent(e); parentWidget()->update(); }

private:
    qreal m_line = 20.15;
};

class PromptsPage : public QWidget {
public:
    PromptsPage(const SettingsLinks &l, QWidget *parent);
    ~PromptsPage() override { commit(); }
    void refresh();
    void commit();
    PromptField *field(int i) const { return m_field[i]; }  // перевод, обложка
    Button *back(int i) const { return m_back[i]; }
    static QString usual(int i);
    static QString prompt(const Settings &s, int i);        // свой или обычный — для копирования в чат

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void hideEvent(QHideEvent *e) override { commit(); QWidget::hideEvent(e); }

private:
    SettingsLinks m_l;
    Label *m_top, *m_title[2], *m_note[2];
    Button *m_back[2];
    PromptField *m_field[2];
    QTimer m_timer;
    bool m_quiet = false;
};

// Список слов: рисуются только видимые, поэтому 5000 слов листаются так же легко, как восемь
class WordList : public QAbstractScrollArea {
public:
    static constexpr int kRow = 32, kPad = 6;
    explicit WordList(QWidget *parent);
    void set(const QStringList &words);
    const QStringList &words() const { return m_words; }
    QStringList picked() const;
    void pick(const QString &w);              // выбрать и показать
    int rowAt(int y) const;
    std::function<void()> onPick, onDelete;

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override { range(); }
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    bool viewportEvent(QEvent *e) override;

private:
    void range();
    void select(int row, Qt::KeyboardModifiers m, bool drag = false);
    void show(int row);
    QStringList m_words;
    QSet<QString> m_picked;
    int m_current = -1, m_anchor = -1, m_hot = -1;
};

class WordsPage : public QWidget {
public:
    static constexpr int kMax = 5000;
    WordsPage(const SettingsLinks &l, QWidget *parent);
    void refresh();
    void add();
    void remove();
    TextField *field() const { return m_new; }
    WordList *list() const { return m_list; }
    Button *addButton() const { return m_add; }
    Button *removeButton() const { return m_remove; }
    QString count() const { return m_count->text(); }
    static QStringList clean(const QStringList &words);     // строчными, без повторов, по алфавиту
    static QStringList words(const Settings &s);

protected:
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    SettingsLinks m_l;
    Label *m_top, *m_count;
    TextField *m_new;
    Button *m_add, *m_remove;
    WordList *m_list;
};
