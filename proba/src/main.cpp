#include "autotest.h"
#include "window.h"
#include <QApplication>
#include <QMessageBox>
#include <QTimer>

// proba.exe [--gpu auto|nvidia|intel|warp] [--test папка] [--short] [--queue 1..3] [--interval 1..4]
int main(int argc, char **argv) {
    QApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    QApplication app(argc, argv);
    const QStringList a = app.arguments();
    auto value = [&](const QString &name) {
        const auto i = a.indexOf(name);
        return i > 0 && i + 1 < a.size() ? a[i + 1] : QString();
    };
    const QString gpu = value("--gpu"), out = value("--test");
    try {
        Engine engine(gpu == "nvidia" ? Adapter::Nvidia : gpu == "intel" ? Adapter::Intel
                      : gpu == "warp" ? Adapter::Warp : Adapter::Auto,
                      qBound(1, value("--queue").toInt(), 3), qBound(1, value("--interval").toInt(), 4));
        MainWindow w(engine);
        w.show();
        if (!out.isEmpty())
            QTimer::singleShot(800, &w, [&] { app.exit(runAutotest(engine, w, out, a.contains("--short"))); });
        return app.exec();
    } catch (const std::exception &e) {
        if (out.isEmpty()) QMessageBox::critical(nullptr, QStringLiteral("Опытный образец"), QString::fromUtf8(e.what()));
        else qCritical("%s", e.what());
        return 2;
    }
}
