#pragma once
#include "engine.h"
#include <QWidget>

// Место, где рисует только движок. Qt здесь ничего не рисует.
class EngineView : public QWidget {
public:
    EngineView(engine::Engine &engine, engine::Scene scene, QWidget *parent = nullptr);
    ~EngineView() override;
    HWND hwnd() const { return m_hwnd; }
    int recreated() const { return m_recreated; }
    void setScene(const engine::Scene &scene);
    const engine::Scene &scene() const { return m_scene; }
    engine::Engine &engine() const { return m_engine; }
    QPaintEngine *paintEngine() const override { return nullptr; }

protected:
    bool event(QEvent *e) override;
    void paintEvent(QPaintEvent *) override {}
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;

private:
    void bind();
    engine::Engine &m_engine;
    engine::Scene m_scene;
    HWND m_hwnd = nullptr;
    int m_recreated = 0;
};
