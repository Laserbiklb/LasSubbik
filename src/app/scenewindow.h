#pragma once
// Окно «Подогнать под сцену»: кусок видео, где тот же герой говорит сам. Листы SoundFit и SoundStates.
#include "dialog.h"
#include "scenefind.h"

// Волна вокруг курсора и отрезок на ней: края тянутся, середина двигает его целиком
class SceneStrip : public QWidget {
public:
    explicit SceneStrip(QWidget *parent);
    void setPeaks(std::vector<float> p) { m_peaks = std::move(p); update(); }      // 0…1, поровну на всю ширину
    void setSpan(double from, double to, double least) { m_from = from; m_to = to; m_least = least; update(); }    // доли ширины
    double from() const { return m_from; }
    double to() const { return m_to; }
    std::function<void(double from, double to, bool done)> onSpan;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;

private:
    enum Part { None, Left, Right, Whole } m_part = None;
    Part at(double x) const;
    std::vector<float> m_peaks;
    double m_from = .3, m_to = .7, m_least = .06, m_grab = 0, m_wasFrom = 0, m_wasTo = 0;
};

class SceneWindow : public Dialog {
public:
    SceneWindow(QWidget *owner, const QString &what);
    enum class Say { Working, Done, Trouble };
    void setSource(const QString &name, std::int64_t from, std::int64_t to);       // что за видео и что видно
    void setSpan(std::int64_t from, std::int64_t to);
    void setResult(Say s, const QString &text, bool loud = false);                 // loud — музыка громче голоса
    void setNeed(bool on, const QString &size);                                    // модели нет: «Скачать»
    void setPlaying(bool on);
    void openAt_(const QPoint &panel);                                             // слева от правой панели
    std::int64_t from() const { return m_from; }
    std::int64_t to() const { return m_to; }
    bool after() const { return m_which->current() == 1; }                         // «Стало»
    bool withFilm() const { return m_how->current() == 1; }                        // «С роликом»
    std::function<void()> onSpan, onHere, onPlay, onHow, onApply, onNeed, onClosed;
    std::function<void(const char *command)> onCommand;
    // Для проверок
    SceneStrip *strip() const { return m_strip; }
    Button *applyButton() const { return m_apply; }
    Button *hereButton() const { return m_here; }
    Button *playButton() const { return m_play; }
    Segmented *which() const { return m_which; }
    ComboBox *how() const { return m_how; }
    QString result() const { return m_result->text(); }
    QString about() const { return m_about->text(); }
    QString range() const { return m_range->text(); }
    Button *needButton() const { return m_need; }

protected:
    void paintEvent(QPaintEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void closeEvent(QCloseEvent *e) override;

private:
    void arrange();
    void showRange();
    QString m_name;
    std::int64_t m_viewFrom = 0, m_viewTo = 1, m_from = 0, m_to = 0;
    bool m_loud = false;
    QRect m_box, m_warn;
    int m_rule = 0;
    Label *m_what, *m_about, *m_range, *m_result, *m_needText;
    SceneStrip *m_strip;
    Button *m_here, *m_play, *m_apply, *m_need;
    Segmented *m_which;
    ComboBox *m_how;
};
