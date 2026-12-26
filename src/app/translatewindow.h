#pragma once
// Окна перевода: выбор способа (лист WinTranslate) и чат ChatGPT или Gemini (лист WinTranslateGPT).
#include "dialog.h"
#include "settingspages.h"
#include "translate.h"

class WayCard : public Control {
public:
    WayCard(const QString &title, const QString &text, QWidget *parent);
    int place(int x, int y, int w, int extra);     // extra — место внизу под поле; вернёт высоту
    QString text() const { return m_text->text(); }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    Label *m_title, *m_text;
};

class TranslateWindow : public Dialog {
public:
    enum Way { ChatGpt, Gemini, DeepL, Here };
    // here — что сказать о нейросети на этом компьютере
    TranslateWindow(QWidget *owner, const QString &title, Way now, const QString &key, const QString &here);
    void ask();
    Way way() const;
    WayCard *card(Way w) const { return m_cards[w]; }
    TextField *field() const { return m_field; }
    Button *okButton() const { return m_ok; }
    Button *cancelButton() const { return m_cancel; }
    Button *whereButton() const { return m_where; }
    std::function<bool(Way, const QString &key)> onRun;        // ложь — ключ не сохранился, окно остаётся
    std::function<void()> onWhere;

protected:
    void keyPressEvent(QKeyEvent *e) override;

private:
    void place();
    void check();
    WayCard *m_cards[4];
    TextField *m_field;
    Label *m_note;
    Button *m_where, *m_ok, *m_cancel;
};

class ChatWindow : public Dialog {
public:
    ChatWindow(QWidget *owner, const QString &service, const core::ToTranslate &what, const core::ChatRules &rules);
    void ask();
    std::function<core::Project()> view;           // что сейчас в проекте там, где начали
    std::function<int(const std::vector<core::Translated> &)> onApply;     // сколько вставлено; −1 — сейчас нельзя
    std::function<void()> onSite;
    std::function<void(const QString &)> putText;  // буфер обмена; автотест подставляет свой
    std::function<QString()> takeText;
    void look();                                   // проект изменился: отмена снимает «переведено»
    bool unapplied() const { return !m_field->toPlainText().trimmed().isEmpty(); }
    QString service() const { return m_service; }

    int part() const { return m_at; }
    int parts() const { return int(m_parts.size()); }
    bool translated(int i) const { return m_parts[std::size_t(i)].done; }
    void go(int part);
    QTextEdit *field() const { return m_field; }
    QString status() const { return m_status->text(); }
    QString head() const { return m_head->text(); }
    Button *button(int i) const { return m_buttons[i]; }       // 0 копировать, 1 сайт, 2 вставить ответ, 3 закрыть, 4 вставить перевод, 5 и 6 — стрелки

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    struct Print { core::Id id; std::string before, after; };
    struct Part { std::vector<core::CueToTranslate> cues; std::vector<Print> last; bool done = false; };
    std::string printNow(const core::Project &p, const core::Id &id) const;
    void copy();
    void check();
    void apply();
    void place();
    const QString m_service;
    const core::ChatRules m_rules;
    std::vector<Part> m_parts;
    core::ChatAnswer m_answer;
    int m_at = 0;
    bool m_copied = false, m_opened = false;
    Label *m_head, *m_steps[3], *m_status;
    Button *m_buttons[7];
    PromptField *m_field;
    int m_rows[3]{};
};
