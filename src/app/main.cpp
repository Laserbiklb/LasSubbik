#include "app.h"
#include "mainwindow.h"
#include "single.h"
#include <cstring>

// LasSubbik2.exe [--data папка]   — папка настроек, для проверок
int main(int argc, char **argv) {
    QApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    QApplication app(argc, argv);
    const QStringList a = app.arguments();
    const auto i = a.indexOf(QStringLiteral("--data"));
    const QString folder = i > 0 && i + 1 < a.size() ? a[i + 1] : Settings::defaultFolder();
    SingleInstance one(QStringLiteral("LasSubbik2.") + QString::number(qHash(folder.toLower(), 0), 16));
    if (!one.first() && one.callFirst()) return 0;

    QTranslator tr;
    prepareApp(app, tr);
    Settings settings(folder);
    engine::Engine engine;
    const QByteArray font = theme::fontFile();
    std::vector<std::byte> bytes(size_t(font.size()));
    std::memcpy(bytes.data(), font.constData(), bytes.size());
    engine.setFont(std::move(bytes));
    MainWindow w(engine, settings, i > 0 ? folder + QStringLiteral("/Data") : Workspace::defaultData());
    one.onCall = [&] { w.raiseFromOther(); };
    w.open();
    one.listen(w.hwnd());
    return app.exec();
}
