#pragma once
// «Обложка через ChatGPT»: кадр и промт — в буфер обмена, готовая картинка — оттуда. Лист WinCoverGPT.
#include "dialog.h"
#include <QImage>

class CoverWindow : public Dialog {
public:
    CoverWindow(QWidget *owner, const QImage &frame, const QString &prompt);
    void ask();
    std::function<void()> onSite;                              // открыть ChatGPT в браузере
    // Картинка из буфера: записать и поставить обложкой; done — ложь, если не вышло
    std::function<void(const QImage &, std::function<void(bool)> done)> onPaste;
    // Буфер обмена; автотест подставляет свой
    std::function<bool(const QImage &)> putImage;
    std::function<void(const QString &)> putText;
    std::function<QImage()> takeImage;

    // Обычный промт и соотношение сторон в конце
    static QString prompt(const QString &own, int width, int height);
    QString status() const { return m_status->text(); }
    Button *button(int i) const { return m_buttons[i]; }       // 0 сайт, 1 промт, 2 вставить, 3 кадр ещё раз, 4 закрыть
    static constexpr int kPicture = 356;

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    void copyFrame();
    void say(const char *text);
    const QImage m_frame;
    const QString m_prompt;
    Label *m_steps[3], *m_status;
    Button *m_buttons[5];
    int m_lines[3]{};                                          // черта над шагом
    QRect m_picture;
    bool m_busy = false;
};
