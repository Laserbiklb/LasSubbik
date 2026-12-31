#pragma once
// Плашки, колокольчик и сообщения в строке подсказок. Правила — в core/messages.
#include "controls.h"
#include "messages.h"
#include "popup.h"
#include <QHash>
#include <QTimer>

struct MessageAction { QString text; std::function<void()> run; std::function<bool()> valid; };

class Messages : public QObject {
    Q_OBJECT
public:
    explicit Messages(QWidget *window);
    ~Messages() override;
    int show(core::MessageKind kind, const QString &title, const QString &text = {}, const QList<MessageAction> &actions = {}, bool sticky = false, bool card = false);
    void close(int id);
    void retext(int id, const QString &text);         // вторая строка той же плашки; места ей — сколько было при показе
    bool open(int id) const;                          // на экране или ждёт места
    const core::MessageCenter &center() const { return m_center; }
    QList<QWidget *> toastWindows() const;
    void openBell(QWidget *button);
    QWidget *bellWindow() const { return m_bell; }
    void place();
    enum class Spot { BottomRight, BottomLeft, TopRight, TopLeft, Center };
    void setSpot(Spot s) { m_spot = s; place(); }

signals:
    void changed();

private:
    friend class Toast;
    friend class BellList;
    void sync();
    void run(int action);
    QWidget *m_window;
    core::MessageCenter m_center;
    QHash<int, MessageAction> m_actions;
    int m_nextAction = 1;
    QList<class Toast *> m_toasts;
    QPointer<Popup> m_bell;
    Spot m_spot = Spot::BottomRight;
    QTimer m_timer;
};

// Строка внизу окна: слева подсказка вкладки, справа колокольчик
class HintBar : public QWidget {
    Q_OBJECT
public:
    HintBar(Messages &messages, QWidget *parent);
    void setHint(const QString &s);                   // постоянная подсказка вкладки
    void unflash() { m_timer.stop(); m_label->setText(m_hint); }     // начался режим: его подсказка важнее
    void flash(const QString &s, int ms = 4000);      // «Скопировано клипов: 3»
    QString shown() const { return m_label->text(); }
    QWidget *bell() const { return m_bell; }
    // Полоска задач между подсказкой и колокольчиком; need — её ширина, 0 — задач нет
    void setSide(QWidget *w, std::function<int()> need) { m_side = w; m_need = std::move(need); arrange(); }
    void arrange();

protected:
    void resizeEvent(QResizeEvent *) override { arrange(); }
    void paintEvent(QPaintEvent *) override;

private:
    Messages &m_messages;
    Label *m_label;
    QAbstractButton *m_bell;
    QString m_hint;
    QTimer m_timer;
    QWidget *m_side = nullptr;
    std::function<int()> m_need;
};
