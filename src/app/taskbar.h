#pragma once
// Полоска хода на значке программы в панели задач Windows
#include <QWidget>

class Taskbar {
public:
    enum State { None, Going, Unknown, Waits, Failed };        // зелёная, бегущая, жёлтая, красная
    explicit Taskbar(QWidget *window) : m_window(window) {}
    ~Taskbar();
    void set(State s, double part = 0);
    State state() const { return m_state; }
    int percent() const { return m_percent; }

private:
    QWidget *m_window;
    struct ITaskbarList3 *m_list = nullptr;
    State m_state = None;
    int m_percent = 0;
    bool m_tried = false;
};
