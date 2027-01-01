#pragma once
// Проверка текста реплик в стороне от окна: LanguageTool, без связи — словарь на компьютере.
// Глава «Субтитры», «Проверка орфографии на лету». Правила слов и память проверенного — в core/spell.
#include "arrange.h"
#include "project.h"
#include "settings.h"
#include "spell.h"
#include <QObject>
#include <QTimer>
#include <functional>
#include <memory>
#include <set>
#include <stop_token>
#include <tuple>

class SpellNet {                              // куда уходит текст; в проверках — подделка
public:
    struct Reply { int code = 0; std::string body; };      // code 0 — связи нет
    virtual ~SpellNet() = default;
    virtual Reply post(const std::string &form, std::stop_token stop) = 0;
    int pauseMs = 3000, busyMs = 8000;        // между частями; когда сервер просит подождать
};
std::shared_ptr<SpellNet> languageTool();

struct TextChecked {                          // итог одной проверки
    std::vector<std::string> texts;
    std::vector<std::vector<core::Slip>> found;
    std::vector<char> online;                 // какие проверил LanguageTool
    bool stopped = false;
};

class TextCheck : public QObject {
    Q_OBJECT
public:
    static constexpr int kQuiet = 1500;       // сколько ждать после последней правки
    TextCheck(Settings &settings, const QString &dictionaries, QObject *parent);
    ~TextCheck() override;
    void goOnline(std::shared_ptr<SpellNet> net);          // без этого — только словарь

    struct Line { core::Id id; std::string text; };
    void setLines(std::vector<Line> lines);   // реплики в порядке списка
    const std::vector<Line> &lines() const { return m_lines; }
    std::vector<core::Slip> slips(const core::Id &id, const std::string &text) const;       // без пропущенных и слов словаря
    int count() const { return m_count; }
    bool known(const std::string &text) const { return m_book.known(text); }
    bool allOnline() const;                   // все реплики проверил LanguageTool
    std::vector<std::string> unchecked(bool all) const;    // чего не хватает для окна

    // Поле правки: сразу словарём; ответ — в потоке окна, если owner ещё есть
    void ask(QObject *owner, const std::string &text, std::function<void(std::vector<core::Slip>)> done);
    bool remember(const QString &word);       // в свой словарь; ложь — словарь полон
    void skip(const core::Id &id, const std::string &piece, core::Flaw kind);
    void clearSkipped();

    // Зовётся в стороне: doing(часть, всего); всего 0 — пошёл словарь
    using Doing = std::function<void(int part, int of)>;
    std::function<TextChecked(std::vector<std::string>, std::stop_token, Doing)> job() const;
    void take(TextChecked r);

    static QString kindName(const core::Slip &s);
    static QString why(const core::Slip &s);  // пояснение словами
    static bool spelling(const core::Slip &s) { return s.kind == core::Flaw::Spelling; }
    QTimer &quiet() { return m_quiet; }

signals:
    void changed();

private:
    struct Tools;
    void live();
    void recount();
    void own();
    double now() const;
    Settings &m_settings;
    std::shared_ptr<Tools> m_tools;
    core::SpellBook m_book;
    std::vector<Line> m_lines;
    std::set<std::tuple<core::Id, std::string, int>> m_skipped;
    std::stop_source m_stop;
    QTimer m_quiet, m_again;
    bool m_busy = false;
    void renew();                                          // тексты проекта — в память проверки
    bool m_stale = false;
    int m_count = 0;
};

int utf16(const std::string &s, std::size_t byte);         // место в QString
