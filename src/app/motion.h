#pragma once
// Движение окон и кнопок. Действие происходит сразу, движение лишь дорисовывает его следом.
// Выключается в «Настройках»: «Анимация интерфейса». Пока программа не разрешила (проверки), всё встаёт на место мгновенно.
#include <QWidget>
#include <functional>

class QScrollArea;

namespace motion {
void allow(bool on);           // main.cpp: настоящая программа
void set(bool on);             // настройка
bool on();
double nowMs();
double ease(double k);         // быстро в начале, мягко в конце

// Дело на ms миллисекунд: step получает 0…1, последней всегда 1. Без движения — сразу 1
void run(QObject *owner, int ms, std::function<void(double k)> step);

// Число, которое доезжает до цели. Спрашивают его прямо в рисовании: сменилась цель — поехало, а перерисовку закажет само
class Glide {
public:
    double follow(QWidget *w, double target, int ms);
    void jump(double v) { m_from = m_to = v; m_since = -1e9; m_fresh = false; }
    double now() const;
    bool moving() const { return nowMs() < m_since + m_ms; }
    bool fresh() const { return m_fresh; }

private:
    double m_from = 0, m_to = 0, m_since = -1e9;
    int m_ms = 1;
    bool m_fresh = true;       // первый раз — сразу на место
};

QColor mix(const QColor &a, const QColor &b, double k);

void appear(QWidget *window, const QPoint &from);      // окошко проступает, подъезжая со сдвига from. Звать до показа
void leave(QWidget *window);                            // окошко сейчас скроется: его отпечаток гаснет сам, мышь сквозь него
void fadeAway(QWidget *window);                         // погасить само окно и удалить; щелчки уже идут сквозь него
void hush(QWidget *window);                             // убрать листы сейчас: кто ищет настоящие кнопки, видит их
void arrive(QWidget *panel);                            // содержимое панели сменилось: мягко проступает

// Панель до и после перестройки: строки раздвигаются или смыкаются. Высота та же — ничего не происходит
class Flow {
public:
    explicit Flow(QWidget *page, const QString &section = {});     // section — у чего раздвигать: свойство «section» его заголовка
    ~Flow();
    Flow(const Flow &) = delete;
    Flow &operator=(const Flow &) = delete;

private:
    QScrollArea *m_area = nullptr;
    QString m_section;
    QPixmap m_before;
    int m_high = 0, m_at = 0;
};
}  // namespace motion
