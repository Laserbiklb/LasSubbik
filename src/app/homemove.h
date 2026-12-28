#pragma once
// Перенос «Данных» в другое место. Настройки и журнал заняты, пока программа открыта, поэтому идёт отдельным запуском:
// LasSubbik2.exe --move папка --wait номер [--open файл] — дождаться конца программы, перенести и открыть её снова.
#include "dialog.h"
#include "storage.h"
#include <QApplication>
#include <QTimer>
#include <thread>

class HomeMoveWindow : public Dialog {
public:
    using Run = std::function<core::FolderMove::Out(std::stop_token, const std::function<void(std::uint64_t, std::uint64_t)> &)>;
    explicit HomeMoveWindow(Run run);
    ~HomeMoveWindow() override;
    void open();
    std::function<void(const core::FolderMove::Out &)> onEnd;
    Button *stopButton() const { return m_stop; }
    QString percentText() const { return m_percent->text(); }

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    void arrange();
    void tick();
    Run m_run;
    Label *m_percent, *m_doing, *m_note;
    ProgressBar *m_bar;
    Button *m_stop;
    std::atomic<std::uint64_t> m_done = 0, m_all = 0;
    std::atomic<bool> m_ended = false;
    core::FolderMove::Out m_out;
    std::jthread m_thread;
    QTimer m_timer;
};

int runHomeMove(QApplication &app, const QStringList &args);
