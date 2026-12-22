#pragma once
#include "engine.h"
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QWidget>

// Место, где рисует только движок. Qt здесь ничего не рисует.
class EngineView : public QWidget {
public:
    EngineView(Engine &engine, Scene scene, QWidget *parent = nullptr);
    ~EngineView() override;
    HWND hwnd() const { return m_hwnd; }
    int recreated() const { return m_recreated; }
    QPaintEngine *paintEngine() const override { return nullptr; }

protected:
    bool event(QEvent *e) override;
    void paintEvent(QPaintEvent *) override {}
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;

private:
    void bind();
    Engine &m_engine;
    Scene m_scene;
    HWND m_hwnd = nullptr;
    int m_recreated = 0;
};

// Поле правки текста с кнопками. Два способа показать его над просмотром:
// дочернее окно внутри просмотра или отдельное окошко поверх.
class TextEditor : public QWidget {
public:
    TextEditor(QWidget *over, bool child);
    QTextEdit *edit() const { return m_edit; }
    QPushButton *bold() const { return m_bold; }

private:
    QTextEdit *m_edit;
    QPushButton *m_bold;
};

class MainWindow : public QWidget {
public:
    explicit MainWindow(Engine &engine);
    EngineView *preview() const { return m_preview; }
    EngineView *timeline() const { return m_timeline; }
    QWidget *floating() const { return m_floating; }
    QMenu *menu() const { return m_menu; }
    QWidget *toast() const { return m_toast; }
    TextEditor *editor() const { return m_editor; }

    void setDetached(bool detached);
    void showMenu();
    void showToast(bool show);
    void showEditor(bool show, bool child);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
    void closeEvent(QCloseEvent *e) override;

private:
    void placeOverlays();
    void updateInfo();
    Engine &m_engine;
    EngineView *m_preview = nullptr, *m_timeline = nullptr;
    QWidget *m_dock = nullptr, *m_floating = nullptr, *m_toast = nullptr;
    QVBoxLayout *m_dockLayout = nullptr;
    QMenu *m_menu = nullptr;
    TextEditor *m_editor = nullptr;
    QPushButton *m_detach = nullptr;
    QLabel *m_info = nullptr;
};

double refreshMs(HWND hwnd);
