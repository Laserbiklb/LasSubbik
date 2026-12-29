// «Просмотр на втором мониторе»: ролик на весь тот экран, в главном окне просмотр остаётся.
// Глава «Меню, клавиши…», меню «Вид». Кадр уже собран главным просмотром — здесь он только рисуется ещё раз, без ручек.
#include "mainwindow.h"
#include "secondview.h"
#include <QScreen>

SecondView::SecondView(engine::Engine &engine, std::shared_ptr<player::Stage> stage, const core::ProjectSettings &s, QWidget *owner)
    : QWidget(owner, Qt::Window | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint), m_painter(std::make_shared<Again>(stage)), m_stage(std::move(stage)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tx("view.second"));
    engine::PreviewScene scene;
    scene.back = 0;
    scene.painter = m_painter;
    scene.frameW = s.width;
    scene.frameH = s.height;
    m_view = new EngineView(engine, scene, this);
    m_stage->setPainted([v = m_view] { v->refresh(); });
}
SecondView::~SecondView() { leave(); }
void SecondView::leave() { if (m_stage) m_stage->setPainted({}); m_stage.reset(); }

void SecondView::setFrame(const core::ProjectSettings &s) {
    auto scene = std::get<engine::PreviewScene>(m_view->scene());
    if (scene.frameW == s.width && scene.frameH == s.height) return;
    scene.frameW = s.width;
    scene.frameH = s.height;
    m_view->setScene(scene);
}

void SecondView::resizeEvent(QResizeEvent *) { m_view->setGeometry(rect()); }

// ---------------------------------------------------------------- окно программы

QList<QScreen *> MainWindow::otherScreens() const {
    QList<QScreen *> r = screens ? screens() : QGuiApplication::screens();
    r.removeOne(screen());
    return r;
}

void MainWindow::setSecond(QScreen *to) {
    if (m_second) { m_second->leave(); m_second->close(); m_second = nullptr; if (!to) return; }
    if (!to || !m_editing) return;
    m_second = new SecondView(m_engine, m_player->stagePtr(), *m_workspace->project().settings(), this);
    m_second->setScreen(to);
    m_second->setGeometry(to->geometry());
    m_second->show();
    connect(to, &QObject::destroyed, m_second, &QWidget::close);     // монитор отключили
    m_preview->refresh();
    activateWindow();                                          // работа остаётся здесь
}

QList<MenuItem> MainWindow::secondMenu() {
    QList<MenuItem> l;
    for (QScreen *s : otherScreens()) {
        MenuItem m;
        const QString name = s->model().trimmed().isEmpty() ? s->name() : s->model().trimmed();
        m.text = name + QStringLiteral(", %1×%2").arg(qRound(s->size().width() * s->devicePixelRatio())).arg(qRound(s->size().height() * s->devicePixelRatio()));
        m.checked = m_second && m_second->screen() == s;
        m.run = [this, s = QPointer<QScreen>(s)] { if (s) setSecond(m_second && m_second->screen() == s ? nullptr : s.data()); };
        l << m;
    }
    return l;
}
