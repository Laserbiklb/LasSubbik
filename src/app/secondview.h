#pragma once
// Просмотр на втором мониторе: secondwork.cpp
#include "engineview.h"
#include "stage.h"

class SecondView : public QWidget {
public:
    SecondView(engine::Engine &engine, std::shared_ptr<player::Stage> stage, const core::ProjectSettings &s, QWidget *owner);
    ~SecondView() override;
    void setFrame(const core::ProjectSettings &s);             // сменился размер кадра проекта
    EngineView *view() const { return m_view; }
    void leave();                                              // больше не следит за просмотром: его место займёт другое окно

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    // Тот же кадр ещё раз, в размер этого экрана
    struct Again : engine::Painter {
        explicit Again(std::shared_ptr<player::Stage> s) : stage(std::move(s)) {}
        void paint(ID3D11Device *, ID3D11DeviceContext *, ID3D11RenderTargetView *target, const D3D11_RECT &frame, double) override { stage->again(target, frame); }
        void again(ID3D11RenderTargetView *target, const D3D11_RECT &frame) override { stage->again(target, frame); }
        void lost() override {}                                // своего на видеокарте нет
        std::shared_ptr<player::Stage> stage;
    };
    std::shared_ptr<Again> m_painter;
    std::shared_ptr<player::Stage> m_stage;
    EngineView *m_view;
};
