#pragma once
// «Проверить мою видеокарту»: вопрос, ход, итог. Глава «Меню, клавиши…».
#include "cardcheck.h"
#include "dialog.h"
#include <atomic>
#include <thread>

class CardWindow : public Dialog {
public:
    enum class Step { Ask, Going, Done };
    CardWindow(QWidget *owner, const QString &temp);
    ~CardWindow() override;
    void open();
    Step step() const { return m_step; }
    QString text() const { return m_text->text(); }
    Button *yes() const { return m_yes; }                      // «Начать», потом «Закрыть»
    Button *no() const { return m_no; }                        // «Отмена», потом «Отправить итог»
    std::function<void(const QString &)> onSend;               // итог словами — в отчёт
    using Check = std::function<std::vector<render::CardResult>(const std::filesystem::path &, const std::function<void(double)> &, std::stop_token)>;
    Check check = render::checkCards;                          // автотест подставляет свою

protected:
    void paintEvent(QPaintEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void closeEvent(QCloseEvent *e) override;

private:
    void begin();
    void finish(const std::vector<render::CardResult> &all);
    void arrange();
    const QString m_temp;
    Step m_step = Step::Ask;
    Label *m_text;
    Button *m_yes, *m_no;
    QString m_report;
    QRect m_bar;
    std::atomic<double> m_part{0};
    class QTimer *m_tick;
    std::jthread m_thread;
};
