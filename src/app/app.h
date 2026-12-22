#pragma once
#include "block.h"
#include <QApplication>
#include <QTimer>
#include <QTranslator>
// Общая подготовка программы и автотеста: надписи, шрифт, вид, подсказки
bool prepareApp(QApplication &app, QTranslator &tr);

// Программа с присмотром: в журнал попадает, когда окно не отвечало дольше 50 мс и на каком действии
class App : public QApplication {
public:
    static constexpr double kSlow = 50;
    App(int &argc, char **argv);
    ~App() override;
    bool notify(QObject *o, QEvent *e) override;
    void watch(GuardBlock *block);            // счётчик жизни для сторожа
    void windowsEnds();                       // Windows выключается: это не падение
    std::function<void(double ms, const char *what)> onSlow;  // для проверок

private:
    static LRESULT CALLBACK hook(int code, WPARAM w, LPARAM l);
    void flush();
    static App *s_app;
    HHOOK m_hook = nullptr;
    GuardBlock *m_block = nullptr;
    QTimer m_beat;
    quint64 m_loops = 0;                      // сколько раз забирали сообщения: внутри долгого события мог крутиться свой цикл
    double m_pending = 0;
    const char *m_pendingWhat = "";
    qint64 m_ends = 0;
};

// Действие, которое сейчас выполняется: для журнала и отчёта. id — только имя команды из кода
void noteAction(const QString &id);
const char *currentAction();
GuardBlock *guardBlock();                     // нет сторожа — nullptr
